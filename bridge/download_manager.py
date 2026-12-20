# -*- coding: utf-8 -*-
"""模型下载器：断点续传 + 并行 + 国外直链失败自动换国内镜像 + SHA256 校验。

只用标准库（urllib / threading / hashlib），不依赖第三方下载库，
这样 core/ 小内核在联网电脑上也能直接跑下载，不用先装一堆包。

行为：
  - 每个模型一个任务，可同时跑多个（默认并行 3，1-5 可调）。
  - 已装且校验通过（大小对、不是网页、有 sha256 时对上）直接回报
    已安装，不重新下载整包。
  - 按 models_catalog.download_urls 的顺序逐个试：国外官方源优先，
    失败自动切国内镜像兜底；文案只在真有下一个源时才说“换下一个”。
  - 支持 Range 断点续传：已有 .part 文件就从断点接着下。
  - 下完先校验 SHA256（目录里有值才校验，没有就跳过并在状态里写明）。
  - 校验通过才把 .part 改名成正式文件；失败就删掉 .part，等用户重试。
  - 进度通过回调上报：downloaded_bytes / total_bytes / bytes_per_second，
    桥把这些转成 NDJSON 事件发给 C++ 界面画进度条。
"""
from __future__ import annotations

import errno
import hashlib
import os
import threading
import time
import urllib.error
import urllib.request

from process_tools import _pid_alive

CHUNK = 1024 * 64  # 64 KiB 一块：慢速滴流时进度别长时间停在 0
# 同一个 .part 的写锁（跨任务对象）：取消后立刻重下会建新任务，
# 旧线程手里还攥着刚读到的一块要写进 .part 保留断点；没有这把锁
# 新旧两线程交错写会把文件写坏。有锁则新任务等旧线程写完退出。
_part_locks = {}
_part_locks_guard = threading.Lock()


def _part_lock(path):
    with _part_locks_guard:
        lock = _part_locks.get(path)
        if lock is None:
            lock = threading.Lock()
            _part_locks[path] = lock
        return lock


class DownloadError(Exception):
    """下载失败，message 已经是给用户看的人话（桥原样透传）。"""


def _sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


# 目录型权重（Hugging Face transformers 目录）的文件布局：
# (必需文件, 权重文件候选之一)。权重只按家族区分，不写死模型 id。
_DIR_LAYOUTS = {
    "vitmatte": (("config.json", "preprocessor_config.json"),
                 ("pytorch_model.bin", "model.safetensors")),
    "birefnet": (("config.json", "birefnet.py", "BiRefNet_config.py"),
                 ("model.safetensors", "pytorch_model.bin")),
    "pixelmatte": (("config.json",), ("model.safetensors",)),
    "powerpaint": (("realisticVisionV60B1_v51VAE/model_index.json",),
                   ("PowerPaint_Brushnet/diffusion_pytorch_model.safetensors",)),
    "inspyrenet": (("pytorch_model.bin",), ("pytorch_model.bin",)),
}


def installed_bytes(model, dest):
    """已装权重占的字节数：单文件取大小；目录型累加目录内所有文件。"""
    if os.path.isfile(dest):
        return os.path.getsize(dest)
    if not os.path.isdir(dest):
        return 0
    total = 0
    for base, _dirs, files in os.walk(dest):
        for name in files:
            try:
                total += os.path.getsize(os.path.join(base, name))
            except OSError:
                pass
    return total


def _check_dir_installed(model, dest):
    layout = _DIR_LAYOUTS.get(model.get("family"))
    if layout is None:
        return False, "不认识的目录型模型家族：%s" % model.get("family")
    required, weight_names = layout
    missing = [name for name in required
               if not os.path.isfile(os.path.join(dest, name))]
    if missing:
        return False, "目录里缺文件：%s" % "、".join(missing)
    weight = next((name for name in weight_names
                   if os.path.isfile(os.path.join(dest, name))), None)
    if weight is None:
        return False, "目录里没有权重文件（%s 之一）" % " / ".join(weight_names)
    weight_path = os.path.join(dest, weight)
    size = os.path.getsize(weight_path)
    if size == 0:
        return False, "权重文件是空的：%s" % weight
    try:
        with open(weight_path, "rb") as f:
            head = f.read(64)
    except OSError as e:
        return False, "权重文件读不出来：%s" % e
    if head.lstrip()[:1] == b"<":
        return False, "权重文件看起来是网页，不是权重"
    if weight.endswith(".safetensors"):
        import struct as _struct
        _hlen = _struct.unpack("<Q", head[:8])[0] if len(head) >= 8 else 0
        if not (0 < _hlen <= 100 * 1024 * 1024 and head[8:9] == b"{"):
            return False, ("权重文件 %s 文件头不对（不是 safetensors "
                           "格式，可能下坏了）" % weight)
    elif not (head[:2] == b"PK" or head[:1] == b"\x80"):
        return False, "权重文件 %s 文件头不对（不是权重格式）" % weight
    expected = model.get("size_mb")
    if expected:
        want = expected * 1000 * 1000
        if abs(size - want) > max(256 * 1000, want * 0.01):
            return False, ("权重文件大小不对：%.1f MB，目录里写的是 %.1f MB"
                           % (size / 1000000, expected))
    return True, "已安装，目录结构和权重大小校验通过，不用重新下载。"


def check_installed(model, dest):
    """已装文件校验：存在、不是空/网页、大小和目录对得上（容差同下载
    校验 max(256KB, 1%)）、有 sha256 时对上。返回 (ok, 中文说明)。
    目录型权重（model["dir"]）按目录布局和主权重文件校验。
    ok=False 时说明写清哪不对，调用方决定重下还是报错，别假装已装。"""
    if model.get("dir"):
        if not os.path.isdir(dest):
            return False, "还没下载"
        return _check_dir_installed(model, dest)
    if not os.path.isfile(dest):
        return False, "还没下载"
    size = os.path.getsize(dest)
    if size == 0:
        return False, "已装文件是空的"
    try:
        with open(dest, "rb") as f:
            head = f.read(64)
    except OSError as e:
        return False, "已装文件读不出来：%s" % e
    if head.lstrip()[:1] == b"<":
        return False, "已装文件看起来是网页，不是权重"
    # 文件头魔数：无 SHA 模型以前稀疏假文件（truncate 到对的
    # 大小、全零）/随机字节/文本改名都报 already_installed。
    # 已知权重格式必须对上文件头：.pt/.pth/.torchscript 是
    # ZIP（PK）或 pickle（\x80），.safetensors 是 8 字节头长+JSON。
    _name = (model.get("file") or dest).lower()
    if _name.endswith((".pt", ".pth", ".torchscript")):
        if not (head[:2] == b"PK" or head[:1] == b"\x80"):
            return False, ("已装文件文件头不对（不是权重格式，"
                           "可能是稀疏假文件/随机字节/文本改名）")
    elif _name.endswith(".safetensors"):
        import struct as _struct
        _hlen = _struct.unpack("<Q", head[:8])[0] if len(head) >= 8 else 0
        if not (0 < _hlen <= 100 * 1024 * 1024
                and head[8:9] == b"{"):
            return False, ("已装文件文件头不对（不是 safetensors "
                           "格式，可能是稀疏假文件/下坏了）")
    expected = model.get("size_mb")
    if expected:
        want = expected * 1000 * 1000
        if abs(size - want) > max(256 * 1000, want * 0.01):
            return False, ("已装文件大小不对：%.1f MB，目录里写的是 %.1f MB"
                           % (size / 1000000, want / 1000000))
    sha = model.get("sha256")
    if sha:
        try:
            if _sha256_of(dest).lower() != sha.lower():
                return False, "已装文件 SHA256 对不上，文件可能坏了"
        except OSError as e:
            return False, "已装文件读不出来：%s" % e
        return True, "已安装，大小和 SHA256 校验通过，不用重新下载。"
    if expected:
        return True, "已安装，大小校验通过（目录里没有 SHA256，没法验哈希），不用重新下载。"
    return True, "已安装（目录里没写大小和 SHA256，只能确认文件在、不是网页），不用重新下载。"


class DownloadTask:
    """单个模型的下载任务。"""

    def __init__(self, model, dest_dir, on_progress=None, on_done=None):
        self.model = model
        self.dest_dir = dest_dir
        self.dest = os.path.join(dest_dir, model["file"])
        self.part = self.dest + ".part"
        self.on_progress = on_progress  # fn(task) 回调
        self.on_done = on_done  # fn(task) 任务结束（成功/失败/取消）时回调
        self.status = "queued"  # queued/downloading/paused/done/error/cancelled
        self.downloaded = 0
        # R23：size_mb 是十进制 MB（目录里写的值就是这么来的：
        # 实测 sam2.1_hiera_tiny.pt 是 156,008,466 字节 ≈ 156.0 MB，
        # large 是 898,083,611 字节 ≈ 898.1 MB，matanyone2.pth 是
        # 141,429,115 字节 ≈ 141.4 MB）。以前按 1024*1024 当 MiB
        # 算，预期值比真实文件大 4.6%，B11 收紧到 2% 容差之后，
        # 每个下完的模型都会被当成“大小不对”删掉重下——下载功能
        # 实际是坏的，只是测试里 size_mb 是按 MiB 造的假数据，
        # 才一直没露馅。这里改成 1000*1000，回归测试用真实字节数钉住。
        self.total = model.get("size_mb") * 1000 * 1000 if model.get("size_mb") else 0
        self.speed_bps = 0.0
        self.error = ""
        self._stop = threading.Event()
        self._pause = threading.Event()
        self._thread = None
        self._gen = 0  # B12：取消时 +1，写循环认到代数变了就停——
        # 旧线程可能还卡在 resp.read()（socket 超时 60 秒），
        # 立刻重下会起新线程写同一个 .part，两个线程交错写坏文件。
        self.sha256_verified = False  # 下完且有 SHA256 对上才 True
        self.message = ""  # 给界面看的人话（已安装/正在换源等）
        self.already_installed = False  # 点下载时发现已装且校验通过

    def start(self):
        self._stop.clear()
        self._pause.clear()
        self._gen += 1
        self._thread = threading.Thread(target=self._run, daemon=True,
                                        name="download-" + self.model["id"])
        self._thread.start()

    def pause(self):
        # 第三轮：已完成/已失败/已取消的任务点暂停不能置暂停标志——
        # 状态看着没变，标志却留着，下次 start 同一个对象会被当暂停
        # 任务 resume，实际没有线程在等它。
        if self.status not in ("downloading", "queued"):
            return
        self._pause.set()
        self.status = "paused"

    def resume(self):
        # 注意：暂停时下载线程还在 pause 循环里等着，只清标志位让它自己
        # 继续就行；绝不能另起一个线程，否则两个线程同时写同一个 .part。
        self._pause.clear()
        if self.status == "paused":
            self.status = "downloading"

    def cancel(self):
        # 第三轮：已完成/已失败的任务不能被取消改状态——快速连点时
        # 下载刚完成、取消回包后到，状态被改成 cancelled，界面显示
        # “已取消”但文件其实已装好；失败原因也会被取消盖掉。
        if self.status not in ("downloading", "queued", "paused"):
            return
        self._stop.set()
        self._pause.clear()
        self._gen += 1  # B12：让还卡在 read() 里的旧线程醒来就停，别继续写
        self.status = "cancelled"
        # 排队/暂停中取消没有下载线程会再发事件：这里补发一次，
        # 界面和桥客户端的活动下载表才能立刻对上。
        self._report()

    def _report(self):
        if self.on_progress:
            self.on_progress(self)

    def _download_from(self, url):
        """从一个 URL 下载（带断点续传），返回 True 表示下完了。
        全程持有 .part 写锁（见 _part_lock 注释）。"""
        with _part_lock(os.path.abspath(self.part)):
            return self._download_from_locked(url)

    def _download_from_locked(self, url):
        gen = self._gen  # B12：这趟下载的代数；中途被取消就停写
        resume_from = 0
        if os.path.exists(self.part):
            resume_from = os.path.getsize(self.part)
        req = urllib.request.Request(url, headers={"User-Agent": "MatteBox/0.1"})
        if resume_from:
            req.add_header("Range", "bytes=%d-" % resume_from)
        try:
            resp = urllib.request.urlopen(req, timeout=60)
        except urllib.error.HTTPError as e:
            # 416 = Range 超出范围：.part 很可能已经下完了，交给后面的
            # 大小校验 + SHA256 去判断，不要直接报错。
            # 第 27 轮（C-m1）：416 时 downloaded 要记成已有的断点
            # （resume_from），以前停在 0，进度事件看着像没下过。
            if e.code == 416:
                # Content-Range: bytes */总长 能核对断点是不是正好
                # 下完：断点比总长还大说明 .part 是旧版本/拼坏的，
                # 以前照样当下完，没 SHA 的模型直接装坏文件
                # （第2轮实测）。超了就删掉坏断点、报错换源重下；
                # 断点比总长小还回 416 是服务器不一致，留断点换源。
                total_416 = None
                crange = ""
                try:
                    crange = e.headers.get("Content-Range") or ""
                    total_416 = int(crange.rsplit("/", 1)[1])
                except (AttributeError, ValueError, IndexError):
                    total_416 = None
                if total_416 is not None and resume_from > total_416:
                    try:
                        os.remove(self.part)
                    except OSError:
                        pass
                    self.downloaded = 0
                    raise DownloadError(
                        "已下的断点（%d 字节）比这个源的文件总长"
                        "（%d 字节）还大，断点是旧的或拼坏的，已删掉，"
                        "换下一个源重新下。" % (resume_from, total_416))
                if total_416 is not None and resume_from < total_416:
                    raise DownloadError(
                        "这个源说断点超出范围（416），但文件总长是 "
                        "%d 字节、断点才 %d 字节，回包不一致，"
                        "已下的部分留着，换下一个源试。"
                        % (total_416, resume_from))
                self.downloaded = resume_from
                self.total = resume_from
                self._report()
                return True
            raise
        with resp:
            # 下到的必须是文件：有的链接其实是仓库主页，下回来是 HTML，
            # 不检查就会把网页存成权重文件，跑模型时才报看不懂的错。
            ctype = (resp.headers.get("Content-Type") or "").lower()
            if "text/html" in ctype:
                raise DownloadError(
                    "这个链接下到的是网页，不是模型文件：%s\n"
                    "目录里的地址可能只是一个仓库主页，请手动去页面里找 "
                    "具体的 .pth/.safetensors 文件。" % url)
            # 206 必须核对 Content-Range：起点=断点、终点/总长
            # 和 Content-Length 对得上。没给 Content-Range 的 206
            # 也不能盲拼——服务器/代理可能实际从 0 发，append
            # 下去文件拼坏，没 SHA 的模型还会装上坏文件（第2轮
            # 本地服务器实测：206 无 CR 从 0 发，拼出 14242 字节
            # 的坏文件报 done）。回包不对就报错换源，.part 保留。
            range_total = None
            if resp.status == 206:
                crange = resp.headers.get("Content-Range") or ""
                parsed = None
                try:
                    unit, rng = crange.split(None, 1)
                    span, total_text = rng.rsplit("/", 1)
                    start_text, end_text = span.split("-", 1)
                    parsed = (unit.lower(), int(start_text),
                              int(end_text),
                              None if total_text == "*"
                              else int(total_text))
                except (ValueError, IndexError):
                    parsed = None
                if parsed is None or parsed[0] != "bytes" \
                        or parsed[1] != resume_from \
                        or parsed[2] < parsed[1]:
                    raise DownloadError(
                        "这个源的断点续传回包不对（Content-Range=%s，"
                        "断点在 %d）：拼下去文件会坏，已下的部分留着，"
                        "换下一个源试。" % (crange or "（没给）", resume_from))
                range_total = parsed[3]
                _cl = resp.headers.get("Content-Length")
                try:
                    _cl_value = int(_cl) if _cl else None
                except (TypeError, ValueError):
                    _cl_value = None
                if _cl_value is not None and \
                        _cl_value != parsed[2] - parsed[1] + 1:
                    raise DownloadError(
                        "这个源的断点续传回包不对（Content-Range=%s，"
                        "Content-Length=%s 对不上）：已下的部分留着，"
                        "换下一个源试。" % (crange, _cl))
            # 服务器不认 Range 会回 200 并从头开始：这时 .part 要重写。
            if resp.status == 200 and resume_from:
                resume_from = 0
                mode = "wb"
            else:
                mode = "ab"
            content_length = resp.headers.get("Content-Length")
            expected_total = None
            if content_length:
                try:
                    expected_total = resume_from + int(content_length)
                    if expected_total < resume_from:
                        expected_total = None
                except (TypeError, ValueError):
                    # 服务器回了个坏 Content-Length（非数字）：以前
                    # int() 抛 ValueError 打崩下载线程，状态永远卡在
                    # downloading、并行名额也不释放（第二轮实测）。
                    expected_total = None
            if range_total is not None:
                # 206 的总长是文件全长：只发一段（终点<总长-1）时
                # Content-Length 只是这一段，下完一段不等于下完
                # 整个文件（以前当完成装上截断文件）。期望总长按
                # range 总长算，下面的截断检查会拦住并保留断点。
                expected_total = range_total
            if expected_total:
                self.total = expected_total
            # 写入上限：服务器无休止发数据（或 Content-Length 说
            # 10 字节却发 10GB）以前能把磁盘写满。按声明总长 /
            # 目录大小容差封顶，超了就停、报错换源。
            cap_total = expected_total
            _size_mb = self.model.get("size_mb")
            if _size_mb:
                _want = _size_mb * 1000 * 1000
                _cap = int(_want + max(256 * 1000, _want * 0.01)) + CHUNK
                cap_total = _cap if cap_total is None else min(cap_total, _cap)
            self.downloaded = resume_from
            last_time = time.time()
            last_bytes = resume_from
            last_report = 0.0
            # 第 27 轮（C-m8）：只看 Content-Type 不够——有的服务器
            # 下 HTML 也不标 text/html。第一块数据到手就闻一下：
            # 权重是 PK（ZIP）/ \x80（pickle）/ 数字（safetensors）
            # 开头，绝不会以 '<' 开头；以 '<' 开头就是网页。
            # 第一块先读出来验 HTML 再开文件：mode=wb 时先开文件
            # 就把已有断点截没了，验出是网页也回不去了。只在文件
            # 开头（resume_from=0）验：续传的第一块是文件中间的
            # 字节，本来就可能以 '<' 开头，以前会误报网页。
            _pending = None
            if resume_from == 0 and not self._stop.is_set() \
                    and self._gen == gen:
                while self._pause.is_set() and not self._stop.is_set() \
                        and self._gen == gen:
                    time.sleep(0.2)
                if not self._stop.is_set() and self._gen == gen:
                    _read1 = getattr(resp, "read1", None)
                    _pending = _read1(CHUNK) if _read1 else resp.read(CHUNK)
                    if _pending and _pending.lstrip()[:1] == b"<":
                        raise DownloadError(
                            "这个链接下到的是网页，不是模型文件：%s\n"
                            "内容开头是 HTML，请手动去页面里找具体的 "
                            ".pth/.safetensors 文件。" % url)
            with open(self.part, mode) as f:
                while not self._stop.is_set() and self._gen == gen:
                    while self._pause.is_set() and not self._stop.is_set() \
                            and self._gen == gen:
                        time.sleep(0.2)
                    if self._stop.is_set() or self._gen != gen:
                        break
                    # read1 只做一次底层读就返回：慢速滴流时 read(64K)
                    # 会攒满一块才返回，进度长时间停在 0；read1 有
                    # 多少给多少，进度/取消都跟得上。
                    if _pending is not None:
                        chunk, _pending = _pending, None
                    else:
                        read1 = getattr(resp, "read1", None)
                        chunk = read1(CHUNK) if read1 else resp.read(CHUNK)
                    if not chunk:
                        break
                    if cap_total and self.downloaded + len(chunk) > cap_total:
                        raise DownloadError(
                            "这个源发来的数据比声明的还多（已超过 %.1f MB"
                            " 上限），停下来了，免得把磁盘写满。换下一个"
                            "源试，或检查链接。" % (cap_total / 1000000))
                    # 暂停：read 卡住期间点了暂停，这块先攥在手里
                    # 等继续再写，不然界面说暂停了进度还在涨。
                    while self._pause.is_set() and not self._stop.is_set() \
                            and self._gen == gen:
                        time.sleep(0.2)
                    # 取消落在 read 返回之后：已读到的这块写进 .part
                    # 保留断点再退（以前直接丢掉，慢速滴流时一整块
                    # 都白下）。交错写风险由 .part 写锁挡住：新任务
                    # 必须等本线程写完退出才能接着写。
                    f.write(chunk)
                    f.flush()
                    self.downloaded += len(chunk)
                    if self._stop.is_set() or self._gen != gen:
                        self._report()
                        break
                    now = time.time()
                    if now - last_time >= 0.5:
                        self.speed_bps = (self.downloaded - last_bytes) / (now - last_time)
                        last_time, last_bytes = now, self.downloaded
                    # B13：以前每写 256KB 就上报一次，3.45GB 的 SAM3
                    # 要发约 13800 个 NDJSON 事件，UI 被刷爆。
                    # 现在最多 0.5 秒上报一次（速度本身就是按 0.5 秒算的）。
                    if now - last_report >= 0.5:
                        last_report = now
                        self._report()
            self._report()  # 结束时补报一次，别让进度停在 99%
        if self._stop.is_set() or self._gen != gen:
            return False
        # 服务器中途断开（Content-Length 说 500KB、只给了 1KB 就关）：
        # read() 回空和正常下完长得一模一样，以前直接当下完，
        # 没 size_mb/sha 的模型就把截断文件当权重装上（第二轮实测）。
        # .part 留着，换下一个源/重试时从断点续。
        got = os.path.getsize(self.part) if os.path.exists(self.part) else 0
        if got == 0:
            raise DownloadError(
                "这个源下回来的是空文件：%s\n换下一个源试，或者检查链接。"
                % url)
        if expected_total and got > expected_total:
            raise DownloadError(
                "这个源发来的数据比声明的还多：应该有 %.1f MB，"
                "下到了 %.1f MB，文件不可信。换下一个源试。"
                % (expected_total / 1000000, got / 1000000))
        if expected_total and got < expected_total:
            raise DownloadError(
                "下载中途断了：应该有 %.1f MB，只下到 %.1f MB。"
                "已下的部分留着，换源/重试会从断点接着下。"
                % (expected_total / 1000000, got / 1000000))
        return True

    def _verify(self):
        sha = self.model.get("sha256")
        if not sha:
            return True  # 没核对过校验值：跳过，并在状态里写明
        return _sha256_of(self.part).lower() == sha.lower()

    def _run(self):
        try:
            self._run_inner()
        except Exception as e:  # noqa: BLE001 - 线程崩了状态不能卡死
            # 没预料到的异常（坏响应头、磁盘错误等）以前直接打崩
            # 线程：状态永远 downloading、队列名额不释放、界面无提示。
            if self.status not in ("done", "cancelled"):
                self.status = "error"
                self.error = ("下载失败：%s\n检查网络和磁盘后重试；"
                              "已下的部分留着，能断点续传。" % e)
                self._report()
        finally:
            if self.on_done:
                self.on_done(self)

    def _run_inner(self):
        # R14-7：同时开两个 MatteBox 下同一个模型，两个进程会交错
        # 写同一个 .part，拼出来是坏文件。用锁文件互斥：锁里写 PID，
        # 死了的进程留下的锁算陈旧锁，直接删掉重下。
        # 锁是尽力而为的：建锁失败（磁盘满了、目录不可写、锁路径
        # 被别的东西占了）不能让任务卡在 downloading——没有锁也
        # 继续下，下载自己写 .part 时会报真正的错（磁盘满了等）。
        lock = self.dest + ".lock"
        have_lock = False
        try:
            fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        except FileExistsError:
            pid = 0
            try:
                with open(lock, "r") as lf:
                    pid = int(lf.read().strip() or 0)
            except (OSError, ValueError):
                pass
            # 存活探测走 process_tools：Windows 上 os.kill(pid,0)
            # 是发 Ctrl+C 不是探测，会误杀另一个 MatteBox。
            alive = _pid_alive(pid)
            if alive and pid == os.getpid():
                # R20：取消一个下载、立刻点同一个模型重下，旧线程还没
                # 退出（卡在读数据上，最长 60 秒超时），锁还在自己
                # 进程手里——以前直接报“另一个 MatteBox 正在下”，
                # 把自己当成别人。等它收尾放锁，最长 65 秒；等不到
                # 再报错。等的时候用户又点了取消就直接停，别傻等。
                waited = 0.0
                while waited < 65:
                    if self._stop.is_set():
                        self.status = "cancelled"
                        self._report()
                        return
                    if not os.path.exists(lock):
                        break
                    time.sleep(0.2)
                    waited += 0.2
                else:
                    self.status = "error"
                    self.error = ("上一次下载还在收尾，等一下再点下载。"
                                  "如果一直这样，重启 MatteBox 再试。")
                    self._report()
                    return
                try:
                    fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                except OSError:
                    fd = None  # 锁又被抢了：没锁也继续下
                if fd is not None:
                    try:
                        os.write(fd, str(os.getpid()).encode())
                    except OSError:
                        pass
                    os.close(fd)
                    have_lock = True
                try:
                    self._run_inner_locked()
                finally:
                    if have_lock:
                        try:
                            os.remove(lock)
                        except OSError:
                            pass
                return
            if alive:
                self.status = "error"
                self.error = (
                    "另一个 MatteBox（进程 %d）正在下载这个模型，等它下完；"
                    "如果那个进程已经没了，删掉 %s 再试。" % (pid, lock))
                self._report()
                return
            try:
                os.remove(lock)
            except OSError:
                pass
            try:
                fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            except OSError:
                fd = None  # 陈旧锁删不掉/建不出：没锁也继续下
        except OSError:
            fd = None  # 锁建不出来：没锁也继续下
        if fd is not None:
            try:
                os.write(fd, str(os.getpid()).encode())
            except OSError:
                pass
            os.close(fd)
            have_lock = True
        try:
            self._run_inner_locked()
        finally:
            if have_lock:
                try:
                    os.remove(lock)
                except OSError:
                    pass

    def _source_label(self, index, total):
        if index == 0:
            return "国外官方源"
        return "国内镜像（第 %d/%d 个源）" % (index + 1, total)

    def _run_inner_locked(self):
        # 已装且校验通过：直接回报已安装，绝不整包重下（断网点下载
        # 也一样）。校验不过（空文件/网页/大小或 sha 不对）才真下载，
        # 下完 os.replace 覆盖坏文件。
        ok, why = check_installed(self.model, self.dest)
        if ok:
            self.already_installed = True
            self.sha256_verified = bool(self.model.get("sha256"))
            self.downloaded = os.path.getsize(self.dest)
            self.total = self.downloaded
            self.message = why
            self.error = ""
            self.status = "done"
            self._report()
            return
        self.status = "downloading"
        # 源顺序：国外官方源 → 国内镜像 → 更多国内镜像（目录里定义）。
        try:
            from models_catalog import download_urls
            urls = download_urls(self.model)
        except Exception:
            urls = [u for u in (self.model.get("url"),
                                self.model.get("mirror_url")) if u]
        if not urls:
            self.status = "error"
            note = self.model.get("source_note") or ""
            self.error = ("这个模型没有可用的下载链接，请手动下载后放到 "
                          "models/%s/ 里。%s" % (self.model["module"], note))
            self._report()
            return
        errors = []
        for index, url in enumerate(urls):
            if self._stop.is_set():
                self.status = "cancelled"
                self._report()
                return
            label = self._source_label(index, len(urls))
            has_next = index + 1 < len(urls)
            try:
                if self._download_from(url):
                    if self._stop.is_set():
                        # 下载完、校验/改名前点了取消：以前照样验完
                        # 改名装上、状态变 done，取消等于没点。
                        self.status = "cancelled"
                        self._report()
                        return
                    _got0 = (os.path.getsize(self.part)
                             if os.path.exists(self.part) else 0)
                    if _got0 == 0:
                        errors.append("%s下回来的是空文件。" % label)
                        self._note_switch(errors[-1], has_next, index, len(urls))
                        continue
                    expected = self.model.get("size_mb")
                    if expected:
                        got = os.path.getsize(self.part) if os.path.exists(self.part) else 0
                        # R23：size_mb 是十进制 MB，别按 MiB 算。
                        # 容差 max(256KB, 1%)：目录里是四舍五入的 MB 数，
                        # 差几百 KB 正常，差 1% 以上一定是下错/下断了。
                        want = expected * 1000 * 1000
                        if abs(got - want) > max(256 * 1000, want * 0.01):
                            errors.append(
                                "%s下载的大小和目录里写的不一样：下了 %.1f MB，"
                                "目录里写的是 %.1f MB，可能下错了文件，已删除。"
                                % (label, got / 1000000, want / 1000000))
                            if os.path.exists(self.part):
                                os.remove(self.part)
                            self.downloaded = 0
                            self._note_switch(errors[-1], has_next, index, len(urls))
                            continue
                    if self._verify():
                        if self._stop.is_set():
                            self.status = "cancelled"
                            self._report()
                            return
                        # B11：没 SHA 的模型不要谎称“已校验”。
                        self.sha256_verified = bool(self.model.get("sha256"))
                        os.replace(self.part, self.dest)
                        if self.sha256_verified:
                            _check_note = "，SHA256 校验通过"
                        elif expected:
                            _check_note = ("，大小校验通过，目录里没有 "
                                           "SHA256 没法验哈希")
                        else:
                            _check_note = ("，目录里没写大小和 SHA256，"
                                           "只能确认下到了非空文件")
                        self.message = ("下载完成（%s）%s。" % (
                            label, _check_note))
                        self.error = ""
                        self.status = "done"
                        self._report()
                        return
                    errors.append("%s下载完了但 SHA256 对不上，文件可能下坏了，已删除。" % label)
                    if os.path.exists(self.part):
                        os.remove(self.part)
                    self.downloaded = 0
                    self._note_switch(errors[-1], has_next, index, len(urls))
                else:
                    self.status = "cancelled"
                    self._report()
                    return
            except DownloadError as e:
                # 下到网页说明这个源的链接不对；还有下一个源就换下一个
                # 真试，没有才报错（以前直接 break，有镜像也不试）。
                errors.append("%s：%s" % (label, e))
                self._note_switch(errors[-1], has_next, index, len(urls))
                continue
            except (urllib.error.URLError, TimeoutError, OSError) as e:
                # R14-5：磁盘满了换镜像也没用，直接讲清楚要腾地方
                #（.part 留着，腾完能续传）。
                if isinstance(e, OSError) and e.errno == errno.ENOSPC:
                    errors.append(
                        "磁盘满了：%s 所在的磁盘没空间了（这个模型要 %.1f MB）。"
                        "腾点地方再点下载，已下的部分还在，能断点续传。"
                        % (self.dest_dir, (self.model.get("size_mb") or 0)))
                    break
                errors.append("%s下载失败：%s" % (label, e))
                self._note_switch(errors[-1], has_next, index, len(urls))
                continue
        self.status = "error"
        if errors:
            # 文案说实话：试完所有源就说试完了、没有下一个了，
            # 别写“正在换下一个源”却根本没有下一个。
            self.error = ("下载失败，已试完所有下载源（共 %d 个），没有下一个了。\n%s\n"
                          "检查网络后重试；也可以手动下载 %s 放到 models/%s/ 里。"
                          % (len(urls), "\n".join(errors),
                             self.model["file"], self.model["module"]))
        else:
            self.error = "下载失败，请检查网络后重试。"
        self._report()

    def _note_switch(self, err, has_next, index, total):
        """一个源失败后的人话进度：真有下一个才说换下一个。"""
        if has_next:
            self.message = "%s 正在换下一个下载源试（第 %d/%d 个）。" % (
                err, index + 2, total)
            self.error = self.message
        else:
            self.message = err
            self.error = err
        self._report()


class DownloadManager:
    """并行下载管理器：同时跑 N 个任务（默认 3，1-5）。"""

    def __init__(self, models_dir, max_parallel=3, on_progress=None):
        self.models_dir = models_dir
        self.max_parallel = max(1, min(5, max_parallel))
        self.on_progress = on_progress
        self._tasks = {}
        self._queue = []  # 排队等空位的任务 id（按点下载的顺序）
        self._lock = threading.Lock()
        self._installed_cache = {}  # (路径,大小,mtime) → (ok, 说明)

    def start(self, model):
        """开始（或继续）下载一个模型。返回任务。
        并行数到了上限时新任务先排队，等有空位再自动启动，
        不会一下子起几十个线程抢带宽、抢磁盘。"""
        with self._lock:
            task = self._tasks.get(model["id"])
            if task is not None and task.status in ("downloading", "queued"):
                return task
            # 已装且校验通过就直接回报已安装，不起下载线程、不整包重下
            #（以前只有本进程里 done 过的任务才拦；重启软件后文件明明
            # 在、校验也过，点下载还是会完整重下 141MB~3.45GB）。
            dest0 = os.path.join(self.models_dir, *(model.get("rel_path") or (model["module"] + "/" + model["file"])).split("/"))
            dest_dir0 = os.path.dirname(dest0)
            ok, why = self.check_installed(model)
            if ok:
                if task is None:
                    task = DownloadTask(model, dest_dir0,
                                        on_progress=self.on_progress,
                                        on_done=self._task_finished)
                    self._tasks[model["id"]] = task
                task.already_installed = True
                task.sha256_verified = bool(model.get("sha256"))
                task.downloaded = installed_bytes(model, dest0)
                task.total = task.downloaded
                task.message = why
                task.error = ""
                task.status = "done"
                task._report()
                return task
            if task is not None and task.status == "paused":
                if task._thread is not None and task._thread.is_alive():
                    task.resume()
                    return task
                # 线程已经没了（排队时被暂停，还没起过线程；或者线程
                # 在暂停中跑完了）：只清标志位没用，没有线程在等它，
                # 必须重新排队/启动，否则永远卡在 downloading。
                task._pause.clear()
                task._stop.clear()
                # 先改状态再排队/启动：paused 还算占名额，
                # _maybe_start 把自己也数进去会永远排队。
                task.status = "queued"
                self._maybe_start(task)
                return task
            dest_dir = os.path.dirname(os.path.join(self.models_dir, *(model.get("rel_path") or (model["module"] + "/" + model["file"])).split("/")))
            try:
                os.makedirs(dest_dir, exist_ok=True)
            except OSError as e:
                # models/<模块> 被同名文件占住时以前冒英文
                # FileExistsError。讲中文，让用户删掉那个文件。
                raise RuntimeError(
                    "模型目录建不出来：%s\n%s\n这个位置可能被一个"
                    "同名文件占住了，删掉它再点下载。" % (dest_dir, e))
            if task is None or task.status in ("done", "error", "cancelled"):
                task = DownloadTask(model, dest_dir, on_progress=self.on_progress,
                                    on_done=self._task_finished)
                self._tasks[model["id"]] = task
            self._maybe_start(task)
            return task

    def _running_count(self):
        # 暂停的任务线程还活着、还占着 .part，也算占名额：以前
        # 不算，暂停 3 个再开 3 个、恢复后 6 个一起下，超过上限。
        return sum(1 for t in self._tasks.values()
                   if t.status in ("downloading", "paused"))

    def _maybe_start(self, task):
        """有空位就启动，没空位就排队。调用时必须已持有 _lock。
        注意：启动前先把状态同步改成 downloading 再起线程，否则
        连续点几个下载时 _running_count 还没看到新线程，会多启动。"""
        # 计数排除自身：恢复一个暂停任务时它自己还挂着
        # paused/downloading 状态，数进去就把自己挡在门外。
        running = sum(1 for t in self._tasks.values()
                      if t is not task
                      and t.status in ("downloading", "paused"))
        if running < self.max_parallel:
            task.status = "downloading"
            task.start()
        elif task.model["id"] not in self._queue:
            task.status = "queued"
            self._queue.append(task.model["id"])

    def _task_finished(self, task):
        """一个任务结束（成功/失败/取消）时腾出空位，启动排队的下一个。
        只认当前任务对象：取消后立刻重下，_tasks[模型] 已经是新对象，
        旧线程收尾时不能把新对象从队列里踢掉——以前按 id 踢，
        新任务永远卡在 queued，界面看着在排队其实永远轮不到它。"""
        with self._lock:
            if self._tasks.get(task.model["id"]) is task:
                if task.model["id"] in self._queue:
                    self._queue.remove(task.model["id"])
            while self._queue and self._running_count() < self.max_parallel:
                next_id = self._queue.pop(0)
                nxt = self._tasks.get(next_id)
                if nxt is not None and nxt.status == "queued":
                    # 先同步把状态改成 downloading 再起线程，否则连续启动时
                    # _running_count 还没看到新线程，会多启动（和 _maybe_start
                    # 同一个道理）。
                    nxt.status = "downloading"
                    nxt.start()

    def check_installed(self, model):
        """(ok, 说明)：桥在门控校验前先问它——已手动装好的门控模型
        点下载应回报已安装，而不是报“门控下不了”。
        带缓存：桥问一次、start 再问一次，大模型 sha256 别算两遍；
        文件大小/mtime 变了缓存自动失效。"""
        dest = os.path.join(self.models_dir, *(model.get("rel_path") or (model["module"] + "/" + model["file"])).split("/"))
        if model.get("dir"):
            # 目录型只要几次 stat，不做 SHA，不需要缓存（缓存键用目录的
            # st_size/mtime 判断不了目录里文件被换掉的情况）。
            return check_installed(model, dest)
        try:
            st = os.stat(dest)
            # 同一权重文件可被多个 catalog 条目引用（rvm_mobilenetv3 /
            # auto_rvm 同路径不同 size_mb 口径），缓存键必须带模型 id，
            # 否则先查的条目结论串给后查的。
            key = (model.get("id"), dest, st.st_size, st.st_mtime_ns)
        except OSError:
            return check_installed(model, dest)
        cached = self._installed_cache.get(key)
        if cached is not None:
            return cached
        result = check_installed(model, dest)
        # 缓存按文件累积，不要整表替换：以前每次只留最后一个
        # 模型，getModelStatus 轮询 19 个模型时每个带 SHA 的
        # 已装模型都把前一个冲掉、每轮重算一遍大文件 SHA256
        # （实测 getModelStatus 中位数 84ms）。同路径旧条目
        # （大小/mtime 变了）清掉，缓存不会无限长。
        self._installed_cache = {
            k: v for k, v in self._installed_cache.items()
            if not (k[0] == model.get("id") and k[1] == dest)}
        self._installed_cache[key] = result
        return result

    def pause(self, model_id):
        if not isinstance(model_id, str):
            return None
        task = self._tasks.get(model_id)
        if task:
            # 还在排队、线程还没起：先从队列里拿掉再暂停。
            # 以前只改状态不拿出队列，_task_finished 弹出它时见状态不是
            # queued 就直接丢掉——它既没进过下载、也不在队列里；
            # 再点继续时 resume() 只清标志位、没有线程在等它，
            # 状态永远卡在 downloading，还白占一个并行名额。
            with self._lock:
                if task.status == "queued" and task.model["id"] in self._queue:
                    self._queue.remove(task.model["id"])
            task.pause()
        return task

    def cancel(self, model_id):
        if not isinstance(model_id, str):
            return None
        task = self._tasks.get(model_id)
        if task:
            # 还在排队、线程还没起：直接从队列里拿掉，否则空位永远等不到它。
            with self._lock:
                if task.status == "queued" and task.model["id"] in self._queue:
                    self._queue.remove(task.model["id"])
            task.cancel()
        return task

    def status(self, model_id):
        task = self._tasks.get(model_id) if isinstance(model_id, str) else None
        if task is None:
            return {"status": "idle", "downloaded": 0, "total": 0,
                    "speed_bps": 0, "error": "", "message": "",
                    "already_installed": False}
        return {
            "status": task.status,
            "downloaded": task.downloaded,
            "total": task.total,
            "speed_bps": task.speed_bps,
            "error": task.error,
            "message": task.message,
            "already_installed": bool(task.already_installed),
            "sha256_verified": bool(task.sha256_verified),
            "sha256_available": bool(task.model.get("sha256")),
        }

    def all_status(self):
        return {mid: self.status(mid) for mid in self._tasks}

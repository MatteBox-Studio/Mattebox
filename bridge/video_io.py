# -*- coding: utf-8 -*-
"""视频输入与抠像流水线：导入、解帧、SAM2 跟踪、MatAnyone2 抠像、ViTMatte 精修。

只管“视频进来、帧出来、mask/alpha 出去”。
不管导出怎么写文件（exporters.py / export_validation.py）、
不管任务怎么停（task_control.py）、不管日志（error_log.py）。"""
from __future__ import annotations

import json
import os
import re
import subprocess

from common import (
    BridgeError, _as_float, _as_int, _check_str, _expand_pattern, log,
    module_dir, require_model, require_module,
)
from process_tools import _pid_alive, _remove_quiet
from task_control import _check_stop, _run_interruptible, _set_partial

_SEQ_SUFFIXES = (".png", ".jpg", ".jpeg")


def _acquire_frame_dir_lock(frame_dir):
    """帧文件夹锁：两个 MatteBox 同时导同一个素材会抢同一个
    frame_dir，一个删旧帧一个写新帧，跟踪拿到的帧是混的。
    锁里写 PID；进程死了留下的锁算陈旧锁，删掉接着导。
    返回锁文件路径，调用方 finally 里删掉。"""
    try:
        os.makedirs(frame_dir, exist_ok=True)
    except OSError as e:
        raise BridgeError(
            "IMPORT_FAILED",
            "帧文件夹建不出来：%s\n%s\n检查这个路径是不是指向了"
            "一个文件，或上级目录能不能写。" % (frame_dir, e))
    lock = os.path.join(frame_dir, ".lock")
    for _attempt in range(2):
        try:
            fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            break
        except FileExistsError:
            pid = 0
            try:
                with open(lock, "r") as lf:
                    pid = int(lf.read().strip() or 0)
            except (OSError, ValueError):
                pass
            if _pid_alive(pid):
                raise BridgeError(
                    "IMPORT_IN_PROGRESS",
                    "另一个 MatteBox（进程 %d）正在导入这个素材，等它导完"
                    "再试；如果那个进程已经没了，删掉 %s 再试。"
                    % (pid, lock))
            try:
                os.remove(lock)
            except OSError:
                pass
    else:
        raise BridgeError(
            "IMPORT_IN_PROGRESS",
            "另一个 MatteBox 正在导入这个素材，等它导完再试；"
            "如果那个进程已经没了，删掉 %s 再试。" % lock)
    try:
        os.write(fd, str(os.getpid()).encode())
    except OSError:
        pass
    os.close(fd)
    return lock


def _staging_dir(frame_dir):
    """导入暂存区（第三轮）：新帧先写到旁边暂存文件夹，全部成功
    才换进 frame_dir。以前先清旧帧再写，导入一半失败/被停，
    上次导好的帧也被删光了，工程还指着 frame_dir。
    拿到帧文件夹锁之后调用：顺手清掉上次被杀留下的暂存区。"""
    import glob
    import shutil
    for stale in glob.glob(glob.escape(frame_dir) + ".staging-*"):
        # 只清自己留下的 .staging-<pid数字>，且里面只有帧文件：
        # 用户的 clip_frames.staging-important 这种相邻目录以前
        # 会被递归删掉（第2轮实测，破坏性）。
        suffix = stale.rsplit(".staging-", 1)[-1]
        if not suffix.isdigit() or not os.path.isdir(stale):
            continue
        try:
            names = os.listdir(stale)
        except OSError:
            continue
        if all(re.fullmatch(r"frame_\d+\.png", n) for n in names):
            shutil.rmtree(stale, ignore_errors=True)
    staging = frame_dir + ".staging-%d" % os.getpid()
    try:
        os.makedirs(staging, exist_ok=True)
    except OSError as e:
        raise BridgeError(
            "IMPORT_FAILED",
            "导入暂存文件夹建不出来：%s\n%s\n检查目录能不能写。"
            % (staging, e))
    return staging


def _swap_staged_frames(staging, frame_dir):
    """暂存区帧全部就绪后换进 frame_dir：清旧帧、移新帧、删暂存区。
    只动纯数字帧号的 frame_*.png，用户放的备份文件不动。"""
    import shutil
    for old in _expand_pattern(os.path.join(frame_dir, "frame_%04d.png")):
        try:
            os.remove(old)
        except OSError as e:
            raise BridgeError(
                "IMPORT_FAILED",
                "清不掉帧文件夹里的旧帧：%s\n%s\n文件可能被别的"
                "程序占住了，关掉再导入；不清掉新旧帧会混在一起。"
                % (old, e))
    for staged in _expand_pattern(os.path.join(staging, "frame_%04d.png")):
        shutil.move(staged, os.path.join(frame_dir, os.path.basename(staged)))
    shutil.rmtree(staging, ignore_errors=True)


def _discard_staging(staging):
    import shutil
    if staging:
        shutil.rmtree(staging, ignore_errors=True)


def _copy_sequence_frame_proxy(src, dest, proxy):
    """图片序列帧按代理缩放后写成 PNG：优先 ffmpeg scale，
    没有 ffmpeg 用 Pillow；两个都没有就报清楚错，不静默按原尺寸拷
    （那等于代理没生效还不告诉用户）。"""
    scale = "iw/2:ih/2" if proxy == "half" else "iw/4:ih/4"
    try:
        # 第三轮：走可中断通道——以前 subprocess.run 跑着时点停止
        # 停不掉它，关窗口还会留孤儿 ffmpeg 继续写文件。
        proc = _run_interruptible(
            ["ffmpeg", "-y", "-v", "error", "-i", src,
             "-vf", "scale=%s" % scale, dest],
            timeout=120, label="代理缩放")
        if proc.returncode == 0 and os.path.isfile(dest):
            return
        ffmpeg_err = (proc.stderr or "").strip()[-300:]
    except BridgeError as e:
        if e.code == "TASK_STOPPED":
            raise
        ffmpeg_err = e.message
    except (OSError, subprocess.SubprocessError):
        ffmpeg_err = "没找到 ffmpeg"
    try:
        from PIL import Image
    except ImportError:
        raise BridgeError(
            "NO_EXTRACT_TOOL",
            "图片序列用代理模式要缩放帧，但没有 ffmpeg 也没有 Pillow：%s\n"
            "装 ffmpeg（加进 PATH）或 Pillow 再试；或者导入时选“原片”代理。"
            % ffmpeg_err)
    factor = 2 if proxy == "half" else 4
    try:
        with Image.open(src) as img:
            # 带 Alpha 的帧代理后保留 Alpha，别 convert("RGB") 丢掉。
            img = img.convert("RGBA" if "A" in img.getbands() else "RGB")
            img.resize((max(1, img.width // factor),
                        max(1, img.height // factor)),
                       Image.LANCZOS).save(dest, compress_level=1)
    except Exception as e:
        raise BridgeError(
            "SEQUENCE_PROXY_FAILED",
            "这帧按代理缩放失败：%s\n%s\n文件可能坏了，换一帧再试；"
            "EXR 帧 Pillow 读不了，要装 ffmpeg 才能用代理。" % (src, e))


def _natural_key(name):
    """自然排序键：frame_1 < frame_2 < frame_10。
    以前纯字典序，frame_10 排在 frame_2 前面，没补零的序列
    导进来帧序是乱的，抠出来全程跳帧还不报错（第二轮实测）。"""
    import re
    # 数字段用 (长度, 字符串) 比大小，不 int()：5000 位数字
    # 文件名会撞 Python int 转换上限报错。
    return [(1, len(part), part) if part.isdigit() else (0, 0, part)
            for part in re.split(r"(\d+)", name)]


def _validate_sequence_frames(chosen):
    """序列帧真验一遍再拷：坏 PNG（文本改名）以前直接拷进帧文件夹
    当导入成功，后面跟踪才炸；尺寸不一致的帧混进来也一样。
    Pillow 读得了的（PNG/JPG）逐帧验完整性 + 尺寸一致；
    EXR Pillow 读不了，靠后面 ffmpeg 转 PNG 时验。
    没装 Pillow 就跳过（拷 PNG 本身不需要它），不拦正常导入。"""
    try:
        from PIL import Image
    except ImportError:
        return
    size = None
    for src in chosen:
        if src.lower().endswith(".exr"):
            continue
        try:
            with Image.open(src) as img:
                img.verify()
            with Image.open(src) as img:
                cur = img.size
        except Exception:
            raise BridgeError(
                "SEQUENCE_FRAME_CORRUPT",
                "这帧图片读不出来，文件可能坏了：%s\n"
                "换一帧好文件再导入；PNG/JPG 改名冒充的也不行。" % src)
        if size is None:
            size = cur
        elif cur != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "序列帧尺寸不一致：%s 是 %dx%d，前面的是 %dx%d。\n"
                "一个序列所有帧必须同尺寸，先检查是不是混进了别的片子的帧。"
                % (src, cur[0], cur[1], size[0], size[1]))


def _identify_sequence_in_folder(files):
    """文件夹里认序列：按"文件名去掉帧号"分组，挑帧数最多的编号组。
    文件夹里常混着 logo/poster/另一条序列：以前全部图片都当帧，
    logo 静默变成最后一帧、poster 尺寸不同直接报错、两条序列
    报"重复帧号"看不懂（第2轮实测）。规则：
      - 有编号组：用最大组，其余图片忽略并在 warning 里说明；
      - 两组并列最大：分不清哪条是素材，中文报错让用户分开；
      - 没有编号（几张散图）：保持老行为，全按名字顺序导入。
    返回 (选中的文件列表, warning 文案)。"""
    import re as _re
    groups = {}
    for path in files:
        name = os.path.basename(path)
        match = _re.search(r"(\d+)(\.[^.]+)$", name)
        if match:
            key = name[:match.start(1)]
            groups.setdefault(key, []).append(path)
    if not groups:
        return files, ""
    ranked = sorted(groups.items(), key=lambda kv: -len(kv[1]))
    best_key, best = ranked[0]
    if len(ranked) > 1 and len(ranked[1][1]) == len(best):
        names = "、".join(
            "%s*（%d 帧）" % (key, len(group))
            for key, group in ranked if len(group) == len(best))
        raise BridgeError(
            "NOT_A_SEQUENCE",
            "这个文件夹里有几条帧数一样的序列：%s，分不清要导哪条。\n"
            "把要导的那条单独放一个文件夹，或在导入时直接选那串文件。"
            % names)
    ignored = len(files) - len(best)
    warning = ""
    if ignored:
        warning = ("文件夹里还有 %d 张不属于这条序列的图片"
                   "（logo/海报/别的序列），已忽略，只导了 "
                   "%s* 这 %d 帧。" % (ignored, best_key, len(best)))
    return best, warning


def _import_image_sequence(params, seq_files, path):
    """图片序列当素材导入：返回和视频导入一样的 info（frame_dir /
    frame_count / first_frame / fps / frames），界面不用分两路。
    files 为空时从 path 文件夹里按名字排序取 PNG/JPG；EXR 单独处理。"""
    import shutil
    import tempfile

    if seq_files:
        if not isinstance(seq_files, list) or not all(
                isinstance(f, str) for f in seq_files):
            raise BridgeError(
                "PARAM_INVALID",
                "sequence_files 必须是图片文件路径的列表，收到的是：%r。"
                % (seq_files,))
        if len(set(seq_files)) != len(seq_files):
            raise BridgeError(
                "PARAM_INVALID",
                "序列里有重复的文件：同一帧选了两次，帧数会多算，"
                "去掉重复的再导入。")
        # 不存在的文件/不是图片的文件要报出来，别静默丢弃或拷成
        # frame_*.png 假成功（核心实测 P1）。
        missing = [f for f in seq_files if not os.path.isfile(f)]
        if missing:
            raise BridgeError(
                "FILE_NOT_FOUND",
                "序列里有 %d 个文件找不到：%s" % (len(missing), missing[0]))
        bad = [f for f in seq_files
               if not f.lower().endswith(_SEQ_SUFFIXES + (".exr",))]
        if bad:
            raise BridgeError(
                "NOT_A_SEQUENCE",
                "序列里混了不是图片的文件：%s\n只认 PNG / JPG / EXR。" % bad[0])
        _identify_warning = ""
        files = sorted(seq_files, key=lambda f: _natural_key(os.path.basename(f)))
        base_dir = os.path.dirname(files[0]) if files else ""
        stem = os.path.basename(base_dir) if base_dir else "sequence"
    else:
        base_dir = path
        stem = os.path.basename(os.path.normpath(path)) or "sequence"
        files = []
        try:
            names = sorted(os.listdir(path), key=_natural_key)
        except OSError:
            raise BridgeError("FILE_NOT_FOUND", "打不开这个文件夹：%s" % path)
        for name in names:
            full = os.path.join(path, name)
            if os.path.isfile(full) and name.lower().endswith(_SEQ_SUFFIXES + (".exr",)):
                files.append(full)
        files, _identify_warning = _identify_sequence_in_folder(files)
    if not files:
        raise BridgeError(
            "NOT_A_SEQUENCE",
            "这里面没有图片序列帧：%s\n只认 PNG / JPG / EXR，文件名按顺序排"
            "（比如 frame_0001.png、frame_0002.png……）。" % (path or base_dir))
    # fps 给了就必须合法：以前 fps=0 被当成没给、静默按 25 算，
    # 时长和导出帧率全错位还不提示。
    fps = _as_float(params, "fps", 25.0, 0.1, 240.0, "帧率") \
        if params.get("fps") is not None else 25.0
    # 代理对图片序列同样生效（以前序列导入根本不看 proxy，选了 1/2
    # 还是原尺寸拷进来，界面不提示、显存照样爆）。先校验再动文件。
    proxy = params.get("proxy", "none")
    if proxy not in ("none", "half", "quarter"):
        raise BridgeError("PARAM_INVALID",
                          "代理模式只能是 none / half / quarter，收到的是：%s" % proxy)
    # 帧范围（界面上的开始/结束帧）对序列同样生效：只取这一段。
    start0 = _as_int(params, "start_frame", 0, 0, 10 ** 9, "起始帧")
    end0 = _as_int(params, "end_frame", -1, -1, 10 ** 9, "结束帧")
    if end0 >= 0 and end0 < start0:
        raise BridgeError(
            "PARAM_INVALID",
            "结束帧 %d 比起始帧 %d 还小：范围是空的，一帧都导不出来。"
            % (end0, start0))
    if start0 >= len(files):
        raise BridgeError(
            "PARAM_INVALID",
            "起始帧 %d 超出范围：这个序列总共只有 %d 帧（0 到 %d）。"
            % (start0, len(files), len(files) - 1))
    end_clamped = False
    if end0 >= len(files):
        end0 = len(files) - 1
        end_clamped = True
    chosen = files[start0:] if end0 < 0 else files[start0:end0 + 1]
    # 文件名带帧号时查重复/缺号：frame_0000.png 和 frame_0000.jpg
    # 混在一起是同一帧两份，导进来多一帧全程错位；缺号重编号
    # 也要提醒，别静默把后面的帧往前挪。
    import re as _re
    _nums = []
    for _f in chosen:
        _m = _re.search(r"(\d+)\.[^.]+$", os.path.basename(_f))
        _nums.append(int(_m.group(1)) if _m else None)
    _seq_warning = _identify_warning
    if all(n is not None for n in _nums) and _nums:
        if len(set(_nums)) != len(_nums):
            raise BridgeError(
                "NOT_A_SEQUENCE",
                "序列里有重复帧号（同一帧有两份文件，比如 PNG 和 "
                "JPG 各一份）：只留一份再导入，不然帧序会错位。")
        _missing = (_nums[-1] - _nums[0] + 1) - len(_nums) \
            if _nums == sorted(_nums) else 0
        if _missing > 0:
            _gap_warning = ("序列文件名中间缺了 %d 个号，导入时按"
                            "现有文件顺序重编号了，后面的帧会往前挪，"
                            "和原片时间对不上。缺帧先补齐再导。"
                            % _missing)
            # 两条警告都要留：以前缺号警告覆盖了忽略文件警告。
            _seq_warning = ((_seq_warning + " ") if _seq_warning else "") \
                + _gap_warning
    _validate_sequence_frames(chosen)
    frame_dir = os.path.join(os.path.dirname(base_dir) or ".", stem + "_frames")
    # 第三轮：序列导入也要锁 + 暂存区（以前只有视频解帧有锁）——
    # 两个 MatteBox 导同一序列会互删帧；导入一半失败/被停，
    # 上次导好的帧也被清光。先写暂存区，全成功才换进去。
    lock = _acquire_frame_dir_lock(frame_dir)
    staging = None
    try:
        staging = _staging_dir(frame_dir)
        _set_partial(video=path or base_dir, frame_dir=frame_dir)
        for idx, src in enumerate(chosen):
            _check_stop("导入序列帧")
            dest = os.path.join(staging, "frame_%04d.png" % idx)
            suffix = os.path.splitext(src)[1].lower()
            if proxy != "none":
                _copy_sequence_frame_proxy(src, dest, proxy)
            elif suffix in (".jpg", ".jpeg", ".exr"):
                # JPG/EXR 要转成真 PNG：以前直接改名拷贝，
                # frame_0000.png 里装的是 JPEG，后面按 PNG 解就炸。
                # 走可中断通道：点停止能停、关窗口不留孤儿 ffmpeg；
                # 没装 ffmpeg 以前冒泡英文 INTERNAL_ERROR，现在讲中文。
                try:
                    proc = _run_interruptible(
                        ["ffmpeg", "-y", "-v", "error", "-i", src, dest],
                        timeout=120, label="导入序列帧")
                except FileNotFoundError:
                    raise BridgeError(
                        "NO_EXTRACT_TOOL",
                        "这帧是 %s，要用 ffmpeg 转成 PNG，但没找到 ffmpeg：%s\n"
                        "装 ffmpeg（加进 PATH）再试，或先在外面转成 PNG 序列。"
                        % (suffix.upper().lstrip("."), src))
                if proc.returncode != 0 or not os.path.isfile(dest):
                    if suffix == ".exr":
                        raise BridgeError(
                            "SEQUENCE_EXR_FAILED",
                            "这帧 EXR 转不成 PNG：%s\n"
                            "先在外面把 EXR 序列转成 PNG 序列再导（或装 ffmpeg 再试）。"
                            % src)
                    raise BridgeError(
                        "SEQUENCE_JPG_FAILED",
                        "这帧 JPG 转不成 PNG：%s\n文件可能坏了，换一帧再试。" % src)
            else:
                shutil.copyfile(src, dest)
        _swap_staged_frames(staging, frame_dir)
        staging = None
    finally:
        _discard_staging(staging)
        try:
            os.remove(lock)
        except OSError:
            pass
    # 第一帧尺寸：ffprobe 读 frame_0000.png；读不到就只报帧数，
    # 尺寸留 0，界面按实际图算。
    width, height = 0, 0
    try:
        proc = _run_interruptible(
            ["ffprobe", "-v", "quiet", "-print_format", "json",
             "-show_streams", os.path.join(frame_dir, "frame_0000.png")],
            timeout=30, label="导入序列帧")
        if proc.returncode == 0:
            stream = next(s for s in json.loads(proc.stdout)["streams"]
                          if s["codec_type"] == "video")
            width, height = int(stream["width"]), int(stream["height"])
    except BridgeError as e:
        if e.code == "TASK_STOPPED":
            raise
        width, height = 0, 0
    except (OSError, ValueError, KeyError, StopIteration, subprocess.SubprocessError):
        width, height = 0, 0
    info = {
        "path": path or base_dir,
        "first_frame": os.path.join(frame_dir, "frame_0000.png"),
        "frame_dir": frame_dir,
        "frame_count": len(chosen),
        "frames": len(chosen),
        "fps": fps,
        "duration": len(chosen) / fps if fps else 0,
        "width": width, "height": height,
        "codec": "sequence",
        "proxy": proxy,
    }
    if _seq_warning:
        info["warning"] = _seq_warning
    if end_clamped:
        info["warning"] = ((info.get("warning") + " ")
                           if info.get("warning") else "") \
            + "结束帧超过总帧数，已按最后一帧处理。"
    if fps and len(chosen) / fps > 10:
        _warn = ("这段序列 %.1f 秒，超过 10 秒：建议先切成 5-10 秒一段跑，"
                 "显存和稳定性都好很多。" % (len(chosen) / fps))
        info["warning"] = (info["warning"] + " " + _warn
                           if info.get("warning") else _warn)
    return info


def _parse_frame_rate(text):
    """ffprobe 的 "30000/1001" → 29.97；"0/0"/缺失/坏值回 0.0。"""
    try:
        num, den = str(text).split("/")
        value = float(num) / float(den) if float(den) else 0.0
    except (TypeError, ValueError, ZeroDivisionError, OverflowError):
        return 0.0
    # "nan/1"、"inf/1" 这种坏值以前原样进回包，JSON 里写出 NaN
    # 字面量，C++ 解析整行失败。
    if value != value or abs(value) == float("inf") or value < 0:
        return 0.0
    return value


def _parse_duration(*values):
    for value in values:
        try:
            duration = float(value)
        except (TypeError, ValueError, OverflowError):
            continue
        if duration > 0 and duration == duration \
                and abs(duration) != float("inf"):
            return duration
    return 0.0


def _parse_nb_frames(nb_frames, duration, fps):
    """(帧数, 是不是估的)：nb_frames 是数字就用它；是 "N/A"/缺失
    （MKV 常见）就按时长×帧率估；估不出来回 (0, True)，
    解帧后用实际帧数回填。"""
    try:
        frames = int(nb_frames)
        if frames > 0:
            return frames, False
    except (TypeError, ValueError, OverflowError):
        pass
    if duration > 0 and fps > 0:
        return int(round(duration * fps)), True
    return 0, True


def do_import_video(params):
    path = params.get("path", "")
    if path is not None:
        _check_str(path, "视频路径", code="FILE_NOT_FOUND")
    # 帧范围/代理先验再探文件：以前探完、抽完预览才在解帧里验，
    # 参数写错也要白等一轮 ffprobe。
    _as_int(params, "start_frame", 0, 0, 10 ** 9, "起始帧")
    _as_int(params, "end_frame", -1, -1, 10 ** 9, "结束帧")
    if params.get("proxy", "none") not in ("none", "half", "quarter"):
        raise BridgeError("PARAM_INVALID",
                          "代理模式只能是 none / half / quarter，收到的是：%s"
                          % params.get("proxy"))
    # 图片序列（序列帧）导入：拖进来的是一个文件夹，或一串图片文件，
    # 不是视频。帧按文件名排序拷进帧文件夹（frame_%04d.png），
    # 时间轴按帧数走；帧率默认 25（界面没给就按 25 算，时长 = 帧数/帧率）。
    # EXR 帧先用 ffmpeg 转 PNG（流水线只认 frame_%04d.png）；
    # 没 ffmpeg 又碰上 EXR 就明说，别静默跳过那几帧。
    seq_files = params.get("sequence_files") or []
    if seq_files or (path and os.path.isdir(path)):
        return _import_image_sequence(params, seq_files, path)
    if not path:
        raise BridgeError("FILE_NOT_FOUND", "还没选视频文件：先在导入页选一个视频再导入。")
    if not os.path.isfile(path):
        raise BridgeError("FILE_NOT_FOUND", "找不到视频文件：%s" % path)
    # 优先用 ffprobe（快，不解码）；没有就用 OpenCV 兜底。
    info = None
    ffprobe_ran = False  # R14-1b：ffprobe 跑没跑过要记下来——跑过但读不
    # 出文件，和 ffprobe 根本不在，这是两回事，报错不能混成一句
    # “没有 ffprobe 也没有 OpenCV”。
    try:
        proc = _run_interruptible(
            ["ffprobe", "-v", "quiet", "-print_format", "json",
             "-show_streams", "-show_format", path],
            timeout=30, label="导入")
        ffprobe_ran = True
        if proc.returncode == 0:
            data = json.loads(proc.stdout)
            stream = next(s for s in data["streams"] if s["codec_type"] == "video")
            fps = _parse_frame_rate(stream.get("avg_frame_rate"))
            if not fps:
                # MKV 等容器 avg_frame_rate 常是 0/0，r_frame_rate 里有。
                fps = _parse_frame_rate(stream.get("r_frame_rate"))
            duration = _parse_duration(
                (data.get("format") or {}).get("duration"),
                stream.get("duration"))
            frames, frames_estimated = _parse_nb_frames(
                stream.get("nb_frames"), duration, fps)
            # 有些手机 VFR 视频 avg_frame_rate 是 0/0：fps 算出来是 0，
            # 后面不能拿它当“没有帧率”直接走 cv2（ffmpeg 明明在）。
            # fps 为 0 只表示“读不到帧率”，解帧时按帧号走，不走 -ss 秒数。
            info = {
                "path": path,
                "width": int(stream["width"]), "height": int(stream["height"]),
                "fps": fps,
                "duration": duration,
                # MKV 的 nb_frames 常是 "N/A"（以前 int() 直接炸，
                # 整段导入被误报打不开）；没有就按时长×帧率估，
                # 解帧后用实际帧数回填（见下面 frame_count 处）。
                "frames": frames,
                "frames_estimated": frames_estimated,
                "codec": stream.get("codec_name", ""),
            }
    except StopIteration:
        # R14-1：ffprobe 读到了文件，但里面没有视频流（只有音频的
        # 文件、或根本不是视频）。以前吞掉这个错去走 cv2 兜底：cv2
        # 在时打不开报 VIDEO_UNREADABLE 尚可，没装 cv2 时却报
        # NO_PROBE_TOOL——明明 ffmpeg 就在那儿，文件只是没画面。
        # 在这里直接讲清楚。
        raise BridgeError(
            "NO_VIDEO_STREAM",
            "这个文件里没有视频画面：%s\n只有音频、或者根本不是视频文件。"
            "换个 MP4/MOV 再试。" % path)
    except BridgeError as e:
        # 停止要原样抛；ffprobe 超时则当读不到，走 cv2 兜底。
        if e.code == "TASK_STOPPED":
            raise
        ffprobe_ran = True
        info = None
    except (ValueError, KeyError, OSError, subprocess.SubprocessError):
        # KeyError：ffprobe 的 JSON 里缺 streams / width / avg_frame_rate
        # 这种字段——以前没抓，冒泡成含糊的 INTERNAL_ERROR，用户看不懂。
        info = None
    if info is None:
        try:
            import cv2
            cap = cv2.VideoCapture(path)
            try:
                if not cap.isOpened():
                    raise BridgeError("VIDEO_UNREADABLE",
                                      "打不开这个视频：%s\n换个 MP4/MOV 再试。" % path)
                info = {
                    "path": path,
                    "width": int(cap.get(cv2.CAP_PROP_FRAME_WIDTH)),
                    "height": int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT)),
                    "fps": cap.get(cv2.CAP_PROP_FPS),
                    "duration": 0,
                    "frames": int(cap.get(cv2.CAP_PROP_FRAME_COUNT)),
                    "codec": "",
                }
            finally:
                cap.release()

        except ImportError:
            if ffprobe_ran:
                # ffprobe 明明在，跑了也读不出——是文件本身坏了，
                # 不是缺工具，别让用户白去装一遍 ffmpeg。
                raise BridgeError(
                    "VIDEO_UNREADABLE",
                    "打不开这个视频：%s\n文件可能坏了，换个 MP4/MOV 再试。"
                    % path)
            raise BridgeError(
                "NO_PROBE_TOOL",
                "没有 ffprobe 也没有 OpenCV，读不到视频信息。\n"
                "装 ffmpeg（加进 PATH）或装 OpenCV 再试。")
    # A-L11：结束帧超过总帧数就按最后一帧 clamp，别让 ffmpeg 拿着
    # 超范围的帧数去解（也别让界面以为真有那么多帧）；起始帧本身
    # 超过总帧数就是参数错，直接报。
    # 帧范围参数在校验之前先解析出来（后面预览和解帧都用同一份）。
    _start0 = _as_int(params, "start_frame", 0, 0, 10 ** 9, "起始帧")
    _total_frames = info.get("frames") or 0
    _end0 = _as_int(params, "end_frame", -1, -1, 10 ** 9, "结束帧")
    if _total_frames and _start0 >= _total_frames:
        raise BridgeError("PARAM_INVALID",
                          "起始帧 %d 超出范围：这段片子总共只有 %d 帧（0 到 %d）。"
                          % (_start0, _total_frames, _total_frames - 1))
    if _total_frames and _end0 >= _total_frames:
        _end0 = _total_frames - 1
        info["warning"] = ("结束帧超过总帧数，已按最后一帧（第 %d 帧）处理。"
                           % _end0)
    # 抽第一帧给导入页预览（粗选页打点也用它）。
    # A-M1：截了范围时首帧是截取段第 0 帧（原片第 start_frame 帧），
    # 不是原片第 0 帧——抽之前先 -ss 到 start_frame，fps 读不到时用
    # select 按帧号取。
    # A-L6：临时文件名加 PID 区分两个 MatteBox 同名文件互相盖；
    # 预览失败（ffmpeg 报错/没出图）就清掉旧预览文件，info 里不回
    # first_frame，别让界面显示上次那张陈旧图。
    import tempfile
    preview = os.path.join(
        tempfile.gettempdir(),
        "mattebox_first_frame_%d.png" % os.getpid())
    try:
        _pre_cmd = ["ffmpeg", "-y", "-v", "error"]
        _pre_vf = []
        if _start0 and info.get("fps"):
            _pre_cmd += ["-ss", str(_start0 / info["fps"])]
        elif _start0:
            _pre_vf.append("select='eq(n\\,%d)'" % _start0)
        _pre_cmd += ["-i", path]
        if _pre_vf:
            _pre_cmd += ["-vf", ",".join(_pre_vf)]
        _pre_cmd += ["-frames:v", "1", preview]
        proc = _run_interruptible(_pre_cmd, timeout=60, label="导入")
        if proc.returncode == 0 and os.path.isfile(preview):
            info["first_frame"] = preview
        else:
            _remove_quiet(preview)
    except BridgeError as e:
        _remove_quiet(preview)
        if e.code == "TASK_STOPPED":
            raise
        # 预览超时不拦导入：没预览图照样解帧，界面按帧文件夹显示。
    except (OSError, subprocess.SubprocessError):
        _remove_quiet(preview)
    # 解帧：SAM2 跟踪要的是帧文件夹，不是视频文件。
    # 以前这步根本没做，导入完直接去跟踪一定会报“没有帧文件夹”。
    # 帧范围和代理从界面传：start_frame / end_frame（-1 = 到结尾）、
    # proxy = none / half / quarter（4K 先降一半/四分之一跑，省显存）。
    frame_dir, frame_count = _extract_frames(
        path, info,
        start_frame=_start0,
        end_frame=_end0,
        proxy=params.get("proxy", "none"))
    info["frame_dir"] = frame_dir
    info["frame_count"] = frame_count
    # width/height 报实际帧尺寸（代理缩放后变小）：以前报原片
    # 尺寸，界面显示 191x107、帧其实是 95x53，数值对不上
    # （第2轮实测）。原片尺寸另放 source_width/height。
    info["source_width"] = info.get("width", 0)
    info["source_height"] = info.get("height", 0)
    try:
        from PIL import Image as _Image
        with _Image.open(os.path.join(frame_dir, "frame_0000.png")) as _im:
            info["width"], info["height"] = _im.size
    except Exception:
        pass
    # 帧数回填：MKV 等容器探不到 nb_frames 时 info["frames"] 只是
    # 按时长×帧率估的；整段导入时解出来多少帧就是总帧数，用真数
    # 回填。截了范围时 frames 保持总帧数口径（估算就仍标估算），
    # 截取段帧数看 frame_count，别把两个口径混成一个。
    if info.get("frames_estimated") and not _start0 and _end0 < 0:
        info["frames"] = frame_count
        info["frames_estimated"] = False
    # A-L4：超过 10 秒的提示按截取段算，不是按原片全长算——
    # 原片 1 分钟、只截 5 秒跑，根本不用提示先切段。
    if info.get("fps"):
        _seg_seconds = frame_count / info["fps"]
    else:
        _seg_seconds = info["duration"]
    if _seg_seconds > 10:
        _warn = ("这段片子 %.1f 秒，超过 10 秒：建议先切成 5-10 秒一段跑，"
                 "显存和稳定性都好很多。" % _seg_seconds)
        info["warning"] = (info.get("warning") + " " + _warn
                           if info.get("warning") else _warn)
    return info


def _extract_frames(path, info, start_frame=0, end_frame=-1, proxy="none"):
    """把视频解成 PNG 帧，返回 (帧文件夹, 帧数)。优先 ffmpeg，没有就用 cv2。
    帧文件夹放在视频旁边：<视频名>_frames，重复导入会覆盖重解。
    R14-7b：同时开两个 MatteBox 导同一个视频会抢同一个帧文件夹——
    一个在删旧帧、一个在写新帧，跟踪拿到的帧是混的。用锁文件互斥，
    锁里写 PID；进程死了留下的锁算陈旧锁，删掉接着导。"""
    stem = os.path.splitext(os.path.basename(path))[0]
    frame_dir = os.path.join(os.path.dirname(path) or ".", stem + "_frames")
    lock = _acquire_frame_dir_lock(frame_dir)
    staging = None
    try:
        staging = _staging_dir(frame_dir)
        _set_partial(video=path, frame_dir=frame_dir)
        result = _extract_frames_inner(path, info, frame_dir, staging,
                                       start_frame, end_frame, proxy)
        staging = None  # 已换进 frame_dir，暂存区没了
        return result
    finally:
        _discard_staging(staging)
        try:
            os.remove(lock)
        except OSError:
            pass


def _extract_frames_inner(path, info, frame_dir, staging, start_frame=0,
                          end_frame=-1, proxy="none"):
    # A-M5：参数校验必须在清旧帧之前——以前先清帧再校验，代理写错
    # 一个字母、结束帧比起始帧小，旧帧已经被删光了，等于白丢一次导入。
    if proxy not in ("none", "half", "quarter"):
        raise BridgeError("PARAM_INVALID",
                          "代理模式只能是 none / half / quarter，收到的是：%s" % proxy)
    if end_frame >= 0 and end_frame < start_frame:
        raise BridgeError("PARAM_INVALID",
                          "帧范围不对：结束帧 %d 比起始帧 %d 还小。"
                          % (end_frame, start_frame))
    # 第三轮：新帧先解到暂存区，全部成功才换进 frame_dir——
    # 以前先清旧帧再解，解一半失败/被停，上次导好的帧也删光了。
    # 换入时 _swap_staged_frames 会清旧帧（范围变短不多留尾巴），
    # 只删纯数字帧号文件，用户放的备份文件不动。
    pattern = os.path.join(staging, "frame_%04d.png")
    total = info.get("frames") or 0
    count = None
    if end_frame >= 0:
        count = end_frame - start_frame + 1
    # 没给结束帧就不给 ffmpeg 帧数上限：total 可能是按时长×帧率
    # 估的（MKV 探不到 nb_frames），估少了会把尾巴帧静默截掉，
    # 解出来少几帧还报成功。整段就让它解到结尾。
    # 优先 ffmpeg（快，还能直接做代理缩放）；帧率是 0（VFR 读不到）时
    # -ss 算不出秒数，就不加 -ss，从头解、靠 -frames:v 截断。
    # R14-2：以前 fps=0 且 start_frame>0 时直接走 cv2 兜底，没装 cv2
    # 就报 NO_EXTRACT_TOOL，尽管 ffmpeg 明明在。现在 ffmpeg 自己用
    # select 按帧号跳（-vsync 0 别补帧），cv2 只在 ffmpeg 不在时才用。
    use_ffmpeg = True
    if use_ffmpeg:
        try:
            cmd = ["ffmpeg", "-y", "-v", "error"]
            vf = []
            if start_frame and info.get("fps"):
                cmd += ["-ss", str(start_frame / info["fps"])]
            elif start_frame:
                vf.append("select='gte(n\\,%d)'" % start_frame)
            cmd += ["-i", path]
            if proxy == "half":
                vf.append("scale=iw/2:ih/2")
            elif proxy == "quarter":
                vf.append("scale=iw/4:ih/4")
            if vf:
                cmd += ["-vf", ",".join(vf)]
            if start_frame and not info.get("fps"):
                cmd += ["-vsync", "0"]
            if count:
                cmd += ["-frames:v", str(count)]
            # A-S1：ffmpeg 的 image2 输出默认从 frame_0001.png 开始
            # 编号，代码却按 frame_0000.png 是第 0 帧假设——解出来
            # 的帧号全错一位。加 -start_number 0，让第 0 帧就叫 0000。
            cmd += ["-start_number", "0", pattern]
            _check_stop("解帧")
            try:
                proc = _run_interruptible(cmd, timeout=3600, label="解帧")
            except BridgeError:
                raise
            except FileNotFoundError:
                use_ffmpeg = False
                proc = None
            if proc is not None and proc.returncode != 0:
                err = (proc.stderr or "").strip()[-500:]
                hint = ""
                if len(path) > 200:
                    hint = ("\n路径特别长（%d 个字符）也可能导致这个问题："
                            "Windows 路径上限 260 个字符，试试把视频挪到"
                            "磁盘根目录下短路径再导入。" % len(path))
                raise BridgeError(
                    "VIDEO_EXTRACT_FAILED",
                    "解帧失败了：%s\n%s%s" % (path, err, hint))
        except FileNotFoundError:
            use_ffmpeg = False
    if not use_ffmpeg:
        # 没有 ffmpeg：cv2 兜底，一帧一帧读出来写 PNG。
        try:
            import cv2
        except ImportError:
            raise BridgeError(
                "NO_EXTRACT_TOOL",
                "没有 ffmpeg 也没有 OpenCV，解不了帧。\n"
                "装 ffmpeg（加进 PATH）或装 OpenCV 再试。")
        cap = cv2.VideoCapture(path)
        try:
            if not cap.isOpened():
                raise BridgeError("VIDEO_UNREADABLE",
                                  "打不开这个视频：%s\n换个 MP4/MOV 再试。" % path)
            if start_frame:
                cap.set(cv2.CAP_PROP_POS_FRAMES, start_frame)
            idx = 0
            while count is None or idx < count:
                _check_stop("解帧")
                ok, frame = cap.read()
                if not ok:
                    break
                if proxy == "half":
                    frame = cv2.resize(frame, None, fx=0.5, fy=0.5,
                                       interpolation=cv2.INTER_AREA)
                elif proxy == "quarter":
                    frame = cv2.resize(frame, None, fx=0.25, fy=0.25,
                                       interpolation=cv2.INTER_AREA)
                cv2.imwrite(os.path.join(staging, "frame_%04d.png" % idx),
                            frame)
                idx += 1
        finally:
            cap.release()
    # R22：别用裸 glob 数帧——帧文件夹里混进 frame_0005_backup.png
    # 也会被 "frame_*.png" 数进去，导入页报的帧数就比实际多，
    # 和 R20 修 _expand_pattern 是同一个坑，这里漏了。
    # 走 _expand_pattern，只认纯数字帧号。
    files = _expand_pattern(os.path.join(staging, "frame_%04d.png"))
    if not files:
        raise BridgeError("VIDEO_EXTRACT_FAILED",
                          "解帧后一帧都没出来：%s\n换个 MP4/MOV 再试。" % path)
    _swap_staged_frames(staging, frame_dir)
    return frame_dir, len(files)


# 跟踪/抠像/精修三个方法已搬到 bridge/matte_tasks.py（第 27 轮拆分：
# video_io.py 只管视频进来、帧出来；跑模型是另一件事）。
# 老测试/老代码从 mattebox_bridge import 它们，桥里重新导出了，
# 不用改调用方。

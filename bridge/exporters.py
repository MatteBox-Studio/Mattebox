# -*- coding: utf-8 -*-
"""导出：PNG 序列 / EXR 序列 / ProRes 4444 MOV / MP4 预览。

EXR 压缩格式（OpenEXR 标准，全部 10 种都支持，默认值 ZIP）：
  ZIP    无损，16 行一组，最常用，存档默认，兼容最好
  ZIPS   无损，1 行一组，随机读快一点，压缩比略低
  PIZ    无损，小波，噪点/胶片颗粒图压得最小，CPU 慢一点
  RLE    无损，跑长编码，纯色/alpha 大面积平坦时很好
  PXR24  半浮点无损，32-bit 浮点只留 24 位（微损），文件比 ZIP 小
  DWAA   有损，DCT，32 行一组，文件最小，质量可调（默认 45，越小越好），
         只压 RGB、alpha 不损，适合看片/代理
  DWAB   有损，同 DWAA，256 行一组，文件更小一点
  B44    有损，固定 2.28:1，实时回放用，不推荐一般导出
  B44A   有损，同 B44，平坦区再压一点
  None   不压缩，文件最大，读最快，只做中间临时
  DWAA/DWAB 要多一个质量参数 dwa_quality（0-100，默认 45）。

实现说明：
  - PNG 用 Pillow（没有就报错，不静默写坏文件）。
  - EXR 用 OpenEXR（pip install OpenEXR）；没装时只支持 PNG，
    并报清楚“没装 OpenEXR，EXR 导出不可用”。
    OpenCV 的 EXR 写出只支持 ZIP，写全套压缩格式必须用 OpenEXR，
    这点在 docs/EXPORT.md 里写明了。
  - ProRes 4444 用 ffmpeg alphamerge（复用 matting-pipeline 的
    scripts/export_prores.py 的命令，参数一模一样）。
"""
from __future__ import annotations

import os
import subprocess
import threading

from process_tools import _remove_quiet


class ExportStopped(Exception):
    """导出被用户点了停止：written 是停下来之前已写出的帧数。
    桥把它转成 TASK_STOPPED 回包，写清“不完整，不能当正式结果用”；
    调用方不要把已写出的半截序列当成导出完成。"""

    def __init__(self, written=0):
        super().__init__("导出已被用户停止，已写出 %d 帧（不完整）" % written)
        self.written = written


def _fps_str(fps):
    """帧率写给 ffmpeg 的字符串：23.976 / 29.97 原样保留，
    25.0 写成 25（别写 25.0 让日志看着别扭）。"""
    value = float(fps)
    if value == int(value):
        return str(int(value))
    return ("%.6f" % value).rstrip("0").rstrip(".")


def _check_stop_event(stop_event, written=0, pause_check=None):
    # 暂停时逐帧在这里等（桥内写帧的真暂停）；等的时候继续看停止，
    # 暂停中点停止要能立刻停，不能等用户先点继续。
    import time
    while pause_check is not None and pause_check():
        if stop_event is not None and stop_event.is_set():
            raise ExportStopped(written)
        time.sleep(0.1)
    if stop_event is not None and stop_event.is_set():
        raise ExportStopped(written)


def _suspend_pid(pid, suspend):
    """冻/解冻 ffmpeg 子进程（导出暂停用）：Windows 走 win_process
    冻整棵树，Linux 发 SIGSTOP/SIGCONT。失败不抛——暂停检查循环
    还在，解冻失败时上层停止逻辑会杀掉它。"""
    import os as _os
    try:
        if _os.name == "nt":
            from win_process import resume_process_tree, suspend_process_tree
            (suspend_process_tree if suspend else resume_process_tree)(pid)
        else:
            import signal as _signal
            _os.kill(pid, _signal.SIGSTOP if suspend else _signal.SIGCONT)
    except Exception:
        pass


def _run_ffmpeg(cmd, stop_event=None, label="导出", pause_check=None):
    """跑 ffmpeg，能被停止打断：轮询等它，停了就杀掉、删掉半截输出。
    没人能停它时（stop_event 是 None，比如测试）就走原来的
    subprocess.run，行为和以前一模一样。"""
    if stop_event is None and pause_check is None:
        return subprocess.run(cmd, capture_output=True, text=True,
                              encoding="utf-8", errors="replace")
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True,
                            encoding="utf-8", errors="replace")
    frozen = False
    try:
        import time
        while True:
            try:
                out, err = proc.communicate(timeout=0.2)
                return subprocess.CompletedProcess(cmd, proc.returncode, out, err)
            except subprocess.TimeoutExpired:
                # 导出暂停：ffmpeg 子进程也要冻住，不然界面说暂停了、
                # 后台还在全速编码；继续时解冻。停止优先于暂停。
                if pause_check is not None:
                    if pause_check() and not frozen and not (
                            stop_event is not None and stop_event.is_set()):
                        _suspend_pid(proc.pid, True)
                        frozen = True
                    elif not pause_check() and frozen:
                        _suspend_pid(proc.pid, False)
                        frozen = False
                if stop_event is not None and stop_event.is_set():
                    if frozen:
                        _suspend_pid(proc.pid, False)
                        frozen = False
                    try:
                        proc.terminate()
                        proc.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait(timeout=3)
                    except Exception:
                        pass
                    raise ExportStopped(0)
    finally:
        if proc.poll() is None:
            try:
                proc.kill()
            except Exception:
                pass

# OpenEXR 压缩名 → OpenEXR 库的常量名
EXR_COMPRESSIONS = {
    "ZIP": "ZIP_COMPRESSION",
    "ZIPS": "ZIPS_COMPRESSION",
    "PIZ": "PIZ_COMPRESSION",
    "RLE": "RLE_COMPRESSION",
    "PXR24": "PXR24_COMPRESSION",
    "DWAA": "DWAA_COMPRESSION",
    "DWAB": "DWAB_COMPRESSION",
    "B44": "B44_COMPRESSION",
    "B44A": "B44A_COMPRESSION",
    "None": "NO_COMPRESSION",
}
EXR_LOSSY = {"DWAA", "DWAB", "B44", "B44A", "PXR24"}
DEFAULT_EXR_COMPRESSION = "ZIP"
DEFAULT_DWA_QUALITY = 45


def list_exr_compressions():
    """界面下拉用：每项带一句话备注（专业用户看名字就懂，备注只补一句）。"""
    return [
        {"id": "ZIP", "remark": "无损，最常用，存档默认"},
        {"id": "ZIPS", "remark": "无损，1 行一组，随机读快"},
        {"id": "PIZ", "remark": "无损，噪点/颗粒图压得最小"},
        {"id": "RLE", "remark": "无损，纯色/alpha 平坦区好"},
        {"id": "PXR24", "remark": "半浮点无损，32-bit 只留 24 位"},
        {"id": "DWAA", "remark": "有损，文件最小，质量可调，alpha 不损"},
        {"id": "DWAB", "remark": "有损，同 DWAA，文件更小"},
        {"id": "B44", "remark": "有损，固定 2.28:1，实时回放用"},
        {"id": "B44A", "remark": "有损，同 B44，平坦区再压"},
        {"id": "None", "remark": "不压缩，文件最大，读最快"},
    ]


def _clear_old_outputs(out_dir, prefix, which):
    """C-S4：同前缀、同目录重导出，旧的长片多余帧要先清掉——
    以前只写新帧，旧片子多出来的尾巴帧还留在目录里，导出按
    pattern 展开会把它们也算进去，帧数就对不上了。
    只清这个前缀的纯数字帧号文件，别的东西不动。"""
    pats = []
    if which in ("both", "fg"):
        pats.append(os.path.join(out_dir, "%s_fg_%%04d.png" % prefix))
    if which in ("both", "alpha"):
        pats.append(os.path.join(out_dir, "%s_alpha_%%04d.png" % prefix))
    if which == "exr":
        pats.append(os.path.join(out_dir, "%s_%%04d.exr" % prefix))
    for pat in pats:
        for old in _pattern_files(pat):
            try:
                os.remove(old)
            except OSError as e:
                # 清不掉旧尾巴还继续写，旧帧会混进这次导出假成功。
                raise RuntimeError(
                    "清不掉输出目录里的旧帧：%s\n%s\n"
                    "文件可能被别的程序占住了，关掉再导出。" % (old, e))


def _check_no_output_overlap(input_files, out_dir, out_names,
                             clear_patterns=()):
    """第三轮：导出目录/前缀和输入序列撞上时先拦——_clear_old_outputs
    会先清同前缀旧帧，如果输入正好就是那些文件（拿上次导出的序列
    再导一遍、输出还选回同一个目录），清完输入就没了，导出失败
    还把源文件删了。输出名和任一输入同路径就报错，换目录/前缀。"""
    inputs = {os.path.normcase(os.path.realpath(p)) for p in input_files if p}
    # 清旧帧的范围比这次要写的还大（旧长片尾巴也清）：输入只要落在
    # 清理范围内就拦，不只看这次的输出名。
    for pat in clear_patterns:
        for old in _pattern_files(pat):
            if os.path.normcase(os.path.realpath(old)) in inputs:
                raise ValueError(
                    "导出会覆盖输入文件：%s\n输出目录和前缀与输入序列撞上了，"
                    "换一个输出目录，或改一下文件名前缀再导出。" % old)
    for name in out_names:
        out = os.path.normcase(os.path.realpath(os.path.join(out_dir, name)))
        if out in inputs:
            raise ValueError(
                "导出会覆盖输入文件：%s\n输出目录和前缀与输入序列撞上了，"
                "换一个输出目录，或改一下文件名前缀再导出。"
                % os.path.join(out_dir, name))


def _check_pair_sizes(fg_files, alpha_files):
    """写之前先把所有帧的尺寸对一遍（只读文件头，不解像素）：
    尺寸不一致要报错就该在动笔之前报——以前是边写边校验，第 5 帧
    才发现尺寸不对时，前面 4 帧已经写出去了，剩半截文件（R15-2）。
    写的时候 _load_pair 还会再验一遍，以防中途文件被换掉。"""
    from PIL import Image
    for fg_path, al_path in zip(fg_files, alpha_files):
        try:
            with Image.open(fg_path) as fg_img:
                fg_size = fg_img.size
                fg_img.verify()  # 头对、身子截断的坏帧也要在这里拦
            with Image.open(al_path) as al_img:
                al_size = al_img.size
                al_img.verify()
        except Exception:
            raise ValueError(
                "有一帧读不出来，文件可能坏了：%s / %s\n"
                "先检查抠像输出，坏帧重跑那一段再导出。" % (fg_path, al_path))
        if fg_size != al_size:
            raise ValueError(
                "前景和 alpha 尺寸不一致：%s 是 %s，%s 是 %s，"
                "先检查抠像输出，别硬转。"
                % (fg_path, fg_size, al_path, al_size))


def _check_one_side_frames(files, label):
    """单导一边时写之前逐帧验：读得出来、尺寸一致。"""
    from PIL import Image
    size = None
    for path in files:
        try:
            with Image.open(path) as img:
                cur = img.size
                img.verify()
        except Exception:
            raise ValueError(
                "有一帧读不出来，文件可能坏了：%s\n"
                "先检查抠像输出，坏帧重跑那一段再导出。" % path)
        if size is None:
            size = cur
        elif cur != size:
            raise ValueError(
                "%s序列帧尺寸不一致：%s 是 %s，前面的是 %s，"
                "先检查抠像输出，别硬转。" % (label, path, cur, size))


def _read_rgb8(path):
    """读前景 → uint8 HxWx3。16 位灰度按 /257 缩放
    （convert("RGB") 会把 >255 截成纯白，半灰变全白）。"""
    from PIL import Image
    import numpy as np
    with Image.open(path) as img:
        img.load()
        if img.mode.startswith("I;16") or img.mode == "I":
            grey = np.clip(np.round(
                np.asarray(img, dtype=np.float64) / 257.0),
                0, 255).astype(np.uint8)
            return np.dstack([grey, grey, grey])
        return np.asarray(img.convert("RGB"))


def _read_alpha8(path):
    """读 alpha → uint8 HxW。RGBA/LA 优先用 alpha 通道；
    纯灰度/RGB 三通道相同没有 alpha 时用亮度（老灰度 alpha
    序列口径不变）；16 位按 /257 缩放不截白。"""
    from PIL import Image
    import numpy as np
    with Image.open(path) as img:
        img.load()
        if img.mode.startswith("I;16") or img.mode == "I":
            return np.clip(np.round(
                np.asarray(img, dtype=np.float64) / 257.0),
                0, 255).astype(np.uint8)
        if img.mode in ("RGBA", "LA", "PA") or (
                img.mode == "P" and "transparency" in img.info):
            return np.asarray(img.convert("RGBA"))[..., 3]
        # 彩色 alpha 图按亮度系数 0.2126/0.7152/0.0722 取（与节点
        # 口径一致；Pillow convert("L") 是 BT.601 0.299/0.587/0.114，
        # 同一张彩色图在导出和节点里会算出两个 alpha）。
        rgb = np.asarray(img.convert("RGB"), dtype=np.float64)
        return np.clip(np.round(
            rgb @ np.array([0.2126, 0.7152, 0.0722])), 0, 255).astype(np.uint8)


def _load_pair(fg_path, al_path):
    """读一对前景/alpha 图。尺寸不一致直接报错，不写半截文件。"""
    try:
        fg = _read_rgb8(fg_path)
        al = _read_alpha8(al_path)
    except Exception:
        raise ValueError(
            "有一帧读不出来，文件可能坏了：%s / %s\n"
            "先检查抠像输出，坏帧重跑那一段再导出。" % (fg_path, al_path))
    if fg.shape[:2] != al.shape[:2]:
        raise ValueError("前景和 alpha 尺寸不一致：%s 是 %s，%s 是 %s，"
                         "先检查抠像输出，别硬转。"
                         % (fg_path, fg.shape[:2], al_path, al.shape[:2]))
    return fg, al


def write_png_sequence(fg_files, alpha_files, out_dir, prefix, start=0,
                       which="both", stop_event=None, pause_check=None):
    """fg_files / alpha_files：排好序的 PNG 文件路径列表。
    一帧一帧读、写、释放，不把整段片子全读进内存
    （10 秒 1080p 全读进来要 1.4 GB 以上，4K 更会爆内存）。
    写出 <prefix>_fg_%04d.png 和 <prefix>_alpha_%04d.png。
    which = both / fg / alpha：只导一边时另一边不写（导出页的勾选）。"""
    try:
        from PIL import Image
    except ImportError as e:
        raise RuntimeError("没装 Pillow，PNG 导出不可用：pip install Pillow") from e
    if which not in ("both", "fg", "alpha"):
        raise ValueError("which 只能是 both / fg / alpha，收到的是：%s" % which)
    os.makedirs(out_dir, exist_ok=True)
    # R15-2：两路都导时先把尺寸对一遍再动笔，别写一半才发现不对。
    if which == "both":
        _check_pair_sizes(fg_files, alpha_files)
    else:
        # 单导一边以前不清旧帧前验：坏帧在第 2 帧时旧的好导出已
        # 被清掉、只剩半截新帧。先逐帧验完整性+同尺寸再动笔。
        _check_one_side_frames(fg_files if which == "fg" else alpha_files,
                               "前景" if which == "fg" else "alpha")
    _count = len(fg_files) if which != "alpha" else len(alpha_files)
    _out_names = []
    for _i in range(_count):
        if which in ("both", "fg"):
            _out_names.append("%s_fg_%04d.png" % (prefix, start + _i))
        if which in ("both", "alpha"):
            _out_names.append("%s_alpha_%04d.png" % (prefix, start + _i))
    _clear_pats = []
    if which in ("both", "fg"):
        _clear_pats.append(os.path.join(out_dir, "%s_fg_%%04d.png" % prefix))
    if which in ("both", "alpha"):
        _clear_pats.append(os.path.join(out_dir, "%s_alpha_%%04d.png" % prefix))
    _check_no_output_overlap(list(fg_files) + list(alpha_files),
                             out_dir, _out_names, _clear_pats)
    # C-S4：先清同前缀旧文件，再写新帧（见 _clear_old_outputs）。
    _clear_old_outputs(out_dir, prefix, which)
    written = []
    # B20：只导一边时别读另一边——以前每帧都 _load_pair 两边都读，
    # alpha 损坏/尺寸不对也会让“只导前景”失败。
    # zip 以短的为准：两路帧数在桥里已校验过（both 时），单导时只用
    # 自己那路的长度。
    pairs = (zip(fg_files, alpha_files) if which == "both"
             else [(p, None) for p in fg_files] if which == "fg"
             else [(None, p) for p in alpha_files])
    for i, (fg_path, al_path) in enumerate(pairs):
        _check_stop_event(stop_event, len(written), pause_check)
        from PIL import Image as _Image
        import numpy as _np
        idx = start + i
        fg_out = al_out = None
        if which == "both":
            # 两路都导才校验尺寸一致（单导时不读另一边，见上）。
            fg, al = _load_pair(fg_path, al_path)
            fg_out = os.path.join(out_dir, "%s_fg_%04d.png" % (prefix, idx))
            _Image.fromarray(fg).save(fg_out)
            al_out = os.path.join(out_dir, "%s_alpha_%04d.png" % (prefix, idx))
            _Image.fromarray(al).save(al_out)
        elif which == "fg":
            try:
                fg = _read_rgb8(fg_path)
            except Exception:
                raise ValueError("有一帧读不出来，文件可能坏了：%s" % fg_path)
            fg_out = os.path.join(out_dir, "%s_fg_%04d.png" % (prefix, idx))
            _Image.fromarray(fg).save(fg_out)
        else:  # alpha
            try:
                al = _read_alpha8(al_path)
            except Exception:
                raise ValueError("有一帧读不出来，文件可能坏了：%s" % al_path)
            al_out = os.path.join(out_dir, "%s_alpha_%04d.png" % (prefix, idx))
            _Image.fromarray(al).save(al_out)
        written.append((fg_out, al_out))
    return written


def write_exr_sequence(fg_files, alpha_files, out_dir, prefix,
                       bit_depth="16f", compression="ZIP", dwa_quality=45,
                       start=0, stop_event=None, pause_check=None):
    """写 EXR 序列（RGBA 半浮点/全浮点）。需要 OpenEXR，没装就报清楚错。
    一帧一帧读、写、释放，不把整段片子全读进内存。
    bit_depth 只能是 16f 或 32f，别的直接报错，不静默当成 32f。"""
    if bit_depth not in ("16f", "32f"):
        raise ValueError("EXR 位深只能是 16f 或 32f，收到的是：%s" % bit_depth)
    if compression not in EXR_COMPRESSIONS:
        raise ValueError("不支持的 EXR 压缩：%s" % compression)
    if (isinstance(dwa_quality, bool)
            or not isinstance(dwa_quality, (int, float))
            or dwa_quality != dwa_quality
            or abs(dwa_quality) == float("inf")
            or int(dwa_quality) != dwa_quality
            or not 0 <= dwa_quality <= 100):
        raise ValueError(
            "DWAA 质量只能是 0 到 100 之间的整数，收到的是：%r"
            % (dwa_quality,))
    try:
        import OpenEXR
        import Imath
    except ImportError as e:
        raise RuntimeError(
            "没装 OpenEXR，EXR 导出不可用：pip install OpenEXR\n"
            "（OpenCV 写 EXR 只有 ZIP 一种压缩，要全套压缩格式必须装 OpenEXR）"
        ) from e
    import numpy as np
    os.makedirs(out_dir, exist_ok=True)
    # R15-2：同 write_png_sequence，先对尺寸再动笔。
    _check_pair_sizes(fg_files, alpha_files)
    _check_no_output_overlap(
        list(fg_files) + list(alpha_files), out_dir,
        ["%s_%04d.exr" % (prefix, start + i) for i in range(len(fg_files))],
        [os.path.join(out_dir, "%s_%%04d.exr" % prefix)])
    # C-S4：先清同前缀旧文件，再写新帧。
    _clear_old_outputs(out_dir, prefix, "exr")
    dtype = np.float16 if bit_depth == "16f" else np.float32
    # OpenEXR 3.x 里 Imath.PixelType.HALF 只是 int 常量，
    # Channel 要求传 PixelType 实例，要包一层 Imath.PixelType(...)。
    pixel_type = (Imath.PixelType(Imath.PixelType.HALF) if bit_depth == "16f"
                  else Imath.PixelType(Imath.PixelType.FLOAT))
    written = []
    for i, (fg_path, al_path) in enumerate(zip(fg_files, alpha_files)):
        _check_stop_event(stop_event, len(written), pause_check)
        fg, al = _load_pair(fg_path, al_path)
        fg = np.asarray(fg, dtype=np.float32) / 255.0
        al = np.asarray(al, dtype=np.float32) / 255.0
        h, w = al.shape[:2]
        # OpenEXR 3.x 的 Header 必须传宽高：Header(w, h)，
        # 不能像老版本那样 Header() 空着再补。
        header = OpenEXR.Header(w, h)
        header["compression"] = Imath.Compression(
            getattr(Imath.Compression, EXR_COMPRESSIONS[compression]))
        if compression in ("DWAA", "DWAB"):
            header["dwaCompressionLevel"] = float(dwa_quality)
        header["dataWindow"] = Imath.Box2i(Imath.V2i(0, 0), Imath.V2i(w - 1, h - 1))
        header["displayWindow"] = header["dataWindow"]
        header["channels"] = {
            c: Imath.Channel(pixel_type) for c in ("R", "G", "B", "A")
        }
        channels = {
            "R": fg[:, :, 0].astype(dtype).tobytes(),
            "G": fg[:, :, 1].astype(dtype).tobytes(),
            "B": fg[:, :, 2].astype(dtype).tobytes(),
            "A": al.astype(dtype).tobytes(),
        }
        path = os.path.join(out_dir, "%s_%04d.exr" % (prefix, start + i))
        out = OpenEXR.OutputFile(path, header)
        try:
            out.writePixels(channels)
        except Exception:
            # C-m6：写一半出错（比如磁盘满了）不能留半截 EXR 在
            # 输出目录里——下次按 pattern 展开会把它当成一帧。
            # 关掉文件再删掉，错本身继续往上抛，桥会报失败。
            try:
                out.close()
            except Exception:
                pass
            try:
                os.remove(path)
            except OSError:
                pass
            raise
        finally:
            # 写一半出错（比如磁盘满了）也要把文件关掉，不留一个
            # 占着句柄的半截文件；出错本身继续往上抛，桥会报失败。
            try:
                out.close()
            except Exception:
                pass
        written.append(path)
    return written


def _pattern_files(pattern):
    """按 %04d 这种 pattern 展开成文件列表，只认纯数字帧号。
    R22：裸 glob "fg_*.png" 会把 fg_0001_backup.png 也算进去，
    存在性检查就过了，ffmpeg 再按 %04d 读却找不到对应帧，
    报错跑到后面去了。这里和 bridge/common._expand_pattern
    是同一条规矩（exporters 不 import common，保持独立）。"""
    import glob
    import re
    if "%" not in pattern:
        return [pattern] if os.path.isfile(pattern) else []
    d, f = os.path.split(pattern)
    # 同 common._expand_pattern：只有最后一个 %04d 是帧号占位，
    # 前缀里的 %/[ ] 按字面 escape。
    head, sep, tail = f.rpartition("%")
    if sep and re.fullmatch(r"\d*d.*", tail, re.S):
        m = re.match(r"(\d*d)(.*)", tail, re.S)
        glob_name = glob.escape(head) + "*" + glob.escape(m.group(2))
        name_re = re.compile(
            "^" + re.escape(head) + r"(\d+)" + re.escape(m.group(2)) + "$")
    else:
        glob_name = glob.escape(f)
        name_re = re.compile("^" + re.escape(f) + "$")
    files = glob.glob(os.path.join(glob.escape(d), glob_name))
    files = [p for p in files if name_re.match(os.path.basename(p))]
    # 第三轮：按帧号数值排，不按字典序——过 9999 帧后 frame_10000
    # 字典序排在 frame_9999 前面，首帧号判断和帧序都会错。
    def _frame_key(p):
        m = name_re.match(os.path.basename(p))
        return (int(m.group(1)) if m and m.groups() else 0, p)
    files.sort(key=_frame_key)
    return files


def _first_frame_number(pattern, files):
    """序列首帧的实际帧号（编号不从 0 开始时 -start_number 要用它
    加段内入点，以前只用入点，0010 开头的序列导不出）。"""
    import re
    if not files:
        return 0
    stem = os.path.splitext(os.path.basename(pattern))[0]
    name = os.path.splitext(os.path.basename(files[0]))[0]
    # pattern 形如 fg_%04d，取 % 前缀后剩下的数字
    prefix = stem.split("%")[0]
    digits = name[len(prefix):] if name.startswith(prefix) else ""
    m = re.match(r"\d+", digits)
    return int(m.group()) if m else 0


def _pattern_frame_numbers(pattern, files):
    import re
    stem = os.path.splitext(os.path.basename(pattern))[0]
    prefix = stem.split("%")[0]
    numbers = []
    for path in files:
        name = os.path.splitext(os.path.basename(path))[0]
        digits = name[len(prefix):] if name.startswith(prefix) else ""
        match = re.match(r"\d+", digits)
        numbers.append(int(match.group()) if match else None)
    return numbers


def _segment_files(files, in_frame, out_frame):
    """导出段内的文件（段内帧号切片，out_frame=-1 到段尾）。"""
    if in_frame >= len(files):
        return []
    end = len(files) if out_frame < 0 else min(out_frame + 1, len(files))
    return files[in_frame:end]


def _check_segment_pair_sizes(fg_files, alpha_files, label):
    """ffmpeg 前先用 PIL 对尺寸（B18）：fg/alpha 尺寸不一致
    以前直接喂 ffmpeg，报英文错还看不懂哪路错。"""
    try:
        _check_pair_sizes(fg_files, alpha_files)
    except ValueError as e:
        raise RuntimeError("%s失败：%s" % (label, e))


def _check_export_sequences(fg_pattern, fg_files, alpha_pattern,
                            alpha_files, label,
                            in_frame=0, out_frame=-1):
    """两路帧号必须连续且一致：中间缺一帧 ffmpeg 会在缺口处停，
    成品悄悄少帧；两路起始帧号不同则整体错位。先拦下说清缺哪帧。
    只查导出段内：段外缺帧不该拦这次导出。"""
    fg_files = _segment_files(fg_files, in_frame, out_frame)
    alpha_files = _segment_files(alpha_files, in_frame, out_frame)
    all_numbers = []
    for name, pattern, files in (("前景", fg_pattern, fg_files),
                                 ("alpha", alpha_pattern, alpha_files)):
        numbers = _pattern_frame_numbers(pattern, files)
        if any(n is None for n in numbers):
            all_numbers.append(None)
            continue
        seen = set(numbers)
        ordered = sorted(seen)
        missing_total = (ordered[-1] - ordered[0] + 1) - len(ordered)
        missing = []
        for prev, cur in zip(ordered, ordered[1:]):
            for n in range(prev + 1, min(cur, prev + 11)):
                missing.append(n)
                if len(missing) >= 10:
                    break
            if len(missing) >= 10:
                break
        if missing_total > 0:
            raise RuntimeError(
                "%s失败：%s序列缺帧：缺第 %s 帧（共缺 %d 帧），"
                "导出来会少帧/错位。补齐缺帧或重新跑上游再导出。"
                % (label, name,
                   "、".join("%04d" % n for n in missing[:10]),
                   missing_total))
        all_numbers.append(numbers)
    if all_numbers[0] is not None and all_numbers[1] is not None \
            and all_numbers[0] != all_numbers[1]:
        raise RuntimeError(
            "%s失败：前景和 alpha 帧号对不上：前景是第 %04d–%04d 帧，"
            "alpha 是第 %04d–%04d 帧，逐帧配对会错位。"
            % (label, all_numbers[0][0], all_numbers[0][-1],
               all_numbers[1][0], all_numbers[1][-1]))


def _check_fps(fps, label):
    if isinstance(fps, bool):
        raise RuntimeError("%s失败：帧率不能是布尔值：%r" % (label, fps))
    try:
        value = float(fps)
    except (TypeError, ValueError, OverflowError):
        raise RuntimeError("%s失败：帧率不是数字：%r" % (label, fps))
    if value != value or abs(value) == float("inf") or value <= 0:
        raise RuntimeError("%s失败：帧率必须是正的有限数字，收到的是：%r"
                           % (label, fps))
    return value


def _verify_video_output(out_path, expected_frames, label):
    """ffmpeg 退出码 0 不等于产物对：验文件存在/非空/可解码/帧数。

    假 ffmpeg（exit 0 不写文件、写垃圾、少帧）以前都报导出成功。
    有 ffprobe 用它数帧（-count_frames 真解码计数）；没 ffprobe
    退到容器魔数 + ffmpeg 整段解码到 null（解码失败/帧数对不上
    都报错）。验不过抛中文 RuntimeError，半截产物删掉不留假成功。
    """
    def _bad(why):
        try:
            if os.path.isfile(out_path):
                os.remove(out_path)
        except OSError:
            pass
        raise RuntimeError(
            "%s失败：ffmpeg 说跑完了，但产物不对（%s）：%s\n"
            "这不算导出成功。检查 ffmpeg 是不是装对了、输出目录"
            "能不能写，再重新导出。" % (label, why, out_path))
    if not os.path.isfile(out_path):
        _bad("输出文件不存在")
    if os.path.getsize(out_path) == 0:
        _bad("输出文件是空的")
    import shutil as _shutil
    if _shutil.which("ffprobe"):
        try:
            probe = subprocess.run(
                ["ffprobe", "-v", "error", "-count_frames",
                 "-select_streams", "v:0",
                 "-show_entries", "stream=nb_read_frames,codec_name",
                 "-of", "csv=p=0", out_path],
                capture_output=True, text=True, encoding="utf-8",
                errors="replace", timeout=600)
        except (OSError, subprocess.SubprocessError) as e:
            _bad("ffprobe 验不了产物：%s" % e)
        fields = [f.strip() for f in (probe.stdout or "").strip().split(",")]
        frames = None
        for f in fields:
            if f.isdigit():
                frames = int(f)
        if probe.returncode != 0 or frames is None:
            _bad("产物解码不了或没有视频流")
        if frames != expected_frames:
            _bad("产物只有 %d 帧，应有 %d 帧" % (frames, expected_frames))
        return
    # 没 ffprobe：先看容器魔数（mp4/mov 的 ftyp），再整段解码计数。
    try:
        with open(out_path, "rb") as fh:
            head = fh.read(16)
    except OSError as e:
        _bad("产物读不出来：%s" % e)
    if len(head) < 8 or head[4:8] not in (b"ftyp", b"moov", b"mdat",
                                          b"free", b"skip", b"wide"):
        _bad("产物不是 mp4/mov 容器")
    try:
        dec = subprocess.run(
            ["ffmpeg", "-v", "info", "-i", out_path,
             "-f", "null", "-"],
            capture_output=True, text=True, encoding="utf-8",
                errors="replace", timeout=600)
    except (OSError, subprocess.SubprocessError) as e:
        _bad("解码验证跑不起来：%s" % e)
    import re as _re
    counts = _re.findall(r"frame=\s*(\d+)", dec.stderr or "")
    if dec.returncode != 0 or not counts:
        _bad("产物解码不了")
    if int(counts[-1]) != expected_frames:
        _bad("产物只有 %s 帧，应有 %d 帧" % (counts[-1], expected_frames))

def export_mp4_preview(fg_pattern, alpha_pattern, out_path, fps=25,
                       stop_event=None, pause_check=None,
                       in_frame=0, out_frame=-1):
    """前景 + alpha 序列 → MP4 合成预览（只看效果，不当正式输出）。
    黑底上合成，方便一眼看边缘和漏抠；不走 ProRes 那条重编码。
    R14-3：以前黑底是 `color=black` 不写尺寸——ffmpeg 的 color 源
    默认 320x240，overlay 按背景尺寸出图，1080p 的片子预览出来
    永远是左上角 320x240 的一小块。现在按第一帧前景的实际尺寸
    生成黑底；再补 pad 到偶数边——libx264 + yuv420p 遇上 1919x1079
    这种奇数边会直接报错（ProRes 是 444 不受影响，不用补）。"""
    from PIL import Image
    # R14-4：目录部分先 escape，视频名带 [ ] 时 glob 不会错配。
    # R22：存在性检查走 _pattern_files，只认纯数字帧号，别让
    # 备份文件把检查骗过去。
    first_files = _pattern_files(fg_pattern)
    if not first_files:
        raise RuntimeError("MP4 预览失败：没找到前景序列文件：%s" % fg_pattern)
    # C-M4：MP4 预览也要校验两路帧数——以前不校验，前景 50 帧、
    # alpha 48 帧也能直接喂 ffmpeg，预览出来尾巴是错的还不报错。
    alpha_files = _pattern_files(alpha_pattern)
    if not alpha_files:
        raise RuntimeError("MP4 预览失败：没找到 alpha 序列文件：%s" % alpha_pattern)
    fg_segment = _segment_files(first_files, in_frame, out_frame)
    al_segment = _segment_files(alpha_files, in_frame, out_frame)
    if not fg_segment or len(fg_segment) != len(al_segment):
        raise RuntimeError(
            "MP4 预览失败：导出段内前景和 alpha 帧数不一样："
            "前景 %d 帧，alpha %d 帧，先检查抠像输出和导出范围。"
            % (len(fg_segment), len(al_segment)))
    fps = _check_fps(fps, "MP4 预览")
    _check_export_sequences(fg_pattern, first_files, alpha_pattern,
                            alpha_files, "MP4 预览",
                            in_frame=in_frame, out_frame=out_frame)
    _check_segment_pair_sizes(fg_segment, al_segment, "MP4 预览")
    try:
        with Image.open(fg_segment[0]) as _first:
            w, h = _first.size
    except Exception as e:
        raise RuntimeError("MP4 预览失败：读不出第一帧前景的尺寸：%s" % e)
    _fg_nums = _pattern_frame_numbers(fg_pattern, fg_segment)
    _al_nums = _pattern_frame_numbers(alpha_pattern, al_segment)
    start = _fg_nums[0] if _fg_nums and _fg_nums[0] is not None else \
        _first_frame_number(fg_pattern, first_files) + in_frame
    alpha_start = _al_nums[0] if _al_nums and _al_nums[0] is not None \
        else _first_frame_number(alpha_pattern, alpha_files) + in_frame
    cmd = ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
           "-start_number", str(start),
           "-framerate", _fps_str(fps), "-i", fg_pattern,
           "-start_number", str(alpha_start),
           "-framerate", _fps_str(fps), "-i", alpha_pattern,
            "-filter_complex",
            # color 源默认 25fps：不写 r= 时 overlay 按 25fps 时间基
            # 采样，29.97 的输入会被抽帧成 25fps 还少帧。黑底帧率和
            # 成品帧率（下面的 -r）都钉死成参数 fps。注意别加 fps
            # 滤镜：它按时间戳取整会把最后一帧吞掉（实测 12→11）。
            "[0:v][1:v]alphamerge[fg];"
            "color=black:s=%dx%d:r=%s[bg];"
            "[bg][fg]overlay=shortest=1,"
            "pad=ceil(iw/2)*2:ceil(ih/2)*2[out]"
            % (w, h, _fps_str(fps)),
            "-map", "[out]"]
    expected = len(fg_segment)
    if expected <= 0:
        raise RuntimeError(
            "MP4 预览失败：入点第 %d 帧超出序列（共 %d 帧）。"
            % (in_frame, len(first_files)))
    cmd += ["-frames:v", str(expected), "-r", _fps_str(fps)]
    cmd += ["-c:v", "libx264", "-pix_fmt", "yuv420p",
            out_path,
            ]
    try:
        result = _run_ffmpeg(cmd, stop_event=stop_event, pause_check=pause_check, label="MP4 预览")
    except ExportStopped:
        # 停了：半截 MP4 不能留着当“预览完成”，删掉它。
        try:
            if os.path.isfile(out_path):
                os.remove(out_path)
        except OSError:
            pass
        raise
    except FileNotFoundError as e:
        # ffmpeg 不在 PATH 里：不抓的话桥会报含糊的 INTERNAL_ERROR，
        # 用户看不懂“[Errno 2] No such file or directory: 'ffmpeg'”。
        raise RuntimeError(
            "没找到 ffmpeg：导出 MP4 预览要用它，runtime/common 里应该"
            "自带；如果是在源码模式跑，先装好 ffmpeg 再放进 PATH。"
        ) from e
    if result.returncode != 0:
        _remove_quiet(out_path)  # 半截产物别留着冒充成品
        raise RuntimeError(
            "ffmpeg 导出 MP4 预览失败了，检查一下：1）ffmpeg 装了没 "
            "2）前景/alpha 路径对不对 3）两路帧数一样吗\n" + (result.stderr or "")[-500:]
        )
    _verify_video_output(out_path, expected, "MP4 预览")
    return out_path


def export_prores4444(fg_pattern, alpha_pattern, out_path, fps=25,
                      stop_event=None, pause_check=None,
                      in_frame=0, out_frame=-1):
    """前景 + alpha 序列 → ProRes 4444 MOV（带 alpha）。
    命令与 matting-pipeline/scripts/export_prores.py 一致。
    先检查两路序列确实存在且帧数一致，ffmpeg 报错才说得清。
    in_frame/out_frame：只导时间轴入/出点那段（段内帧号，-1 = 到段尾）；
    用 ffmpeg 的 -start_number / -frames:v 截，不用先拷一份序列。"""
    seq_files = {}
    for pattern, name in ((fg_pattern, "前景"), (alpha_pattern, "alpha")):
        # R14-4：目录部分先 escape，视频名带 [ ] 时 glob 不会错配。
        # R22：走 _pattern_files，只认纯数字帧号。
        files = _pattern_files(pattern)
        if not files:
            raise RuntimeError("ProRes 导出失败：没找到%s序列文件：%s" % (name, pattern))
        seq_files[name] = files
    fps = _check_fps(fps, "ProRes 导出")
    fg_segment = _segment_files(seq_files["前景"], in_frame, out_frame)
    al_segment = _segment_files(seq_files["alpha"], in_frame, out_frame)
    if not fg_segment or len(fg_segment) != len(al_segment):
        raise RuntimeError(
            "ProRes 导出失败：导出段内前景和 alpha 帧数不一样："
            "前景 %d 帧，alpha %d 帧，先检查抠像输出和导出范围。"
            % (len(fg_segment), len(al_segment)))
    _check_export_sequences(fg_pattern, seq_files["前景"], alpha_pattern,
                            seq_files["alpha"], "ProRes 导出",
                            in_frame=in_frame, out_frame=out_frame)
    _check_segment_pair_sizes(fg_segment, al_segment, "ProRes 导出")
    _fg_nums = _pattern_frame_numbers(fg_pattern, fg_segment)
    _al_nums = _pattern_frame_numbers(alpha_pattern, al_segment)
    fg_start = _fg_nums[0] if _fg_nums and _fg_nums[0] is not None else \
        _first_frame_number(fg_pattern, seq_files["前景"]) + in_frame
    al_start = _al_nums[0] if _al_nums and _al_nums[0] is not None else \
        _first_frame_number(alpha_pattern, seq_files["alpha"]) + in_frame
    cmd = [
        "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
        "-start_number", str(fg_start),
        "-framerate", _fps_str(fps), "-i", fg_pattern,
        "-start_number", str(al_start),
        "-framerate", _fps_str(fps), "-i", alpha_pattern,
            "-filter_complex", "[0:v][1:v]alphamerge[out]",
            "-map", "[out]"]
    expected = len(fg_segment)
    if expected <= 0:
        raise RuntimeError(
            "ProRes 导出失败：入点第 %d 帧超出序列（共 %d 帧）。"
            % (in_frame, len(seq_files["前景"])))
    cmd += ["-frames:v", str(expected), "-r", _fps_str(fps)]
    # 色彩标记写死 bt709：不写的话 Resolve/Nuke 按未标记猜，
    # 颜色会偏。输入是 sRGB/Rec.709 口径的 PNG 序列。
    cmd += ["-c:v", "prores_ks", "-profile:v", "4444",
            "-pix_fmt", "yuva444p10le",
            "-color_primaries", "bt709", "-color_trc", "bt709",
            "-colorspace", "bt709",
            out_path,
    ]
    try:
        result = _run_ffmpeg(cmd, stop_event=stop_event, pause_check=pause_check, label="ProRes 导出")
    except ExportStopped:
        # 停了：半截 MOV 不能留着当“导出完成”，删掉它。
        try:
            if os.path.isfile(out_path):
                os.remove(out_path)
        except OSError:
            pass
        raise
    except FileNotFoundError as e:
        # 同 export_mp4_preview：ffmpeg 缺失别报 INTERNAL_ERROR。
        raise RuntimeError(
            "没找到 ffmpeg：导出 ProRes 4444 要用它，runtime/common 里"
            "应该自带；如果是在源码模式跑，先装好 ffmpeg 再放进 PATH。"
        ) from e
    if result.returncode != 0:
        _remove_quiet(out_path)  # 半截产物别留着冒充成品
        raise RuntimeError(
            "ffmpeg 导出 ProRes 失败了，检查一下：1）ffmpeg 装了没 "
            "2）前景/alpha 路径对不对 3）两路帧数一样吗\n" + (result.stderr or "")[-500:]
        )
    _verify_video_output(out_path, expected, "ProRes 导出")
    return out_path

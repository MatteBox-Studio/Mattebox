# -*- coding: utf-8 -*-
"""导出：参数校验 + 导出编排（PNG / EXR / ProRes / MP4 预览）。

只管“导出参数对不对、两路帧数对不对、按什么格式写”。
真正写文件的是 exporters.py（一帧一帧读、写、释放）；
任务怎么停是 task_control.py；日志是 error_log.py。"""
from __future__ import annotations

import os

import exporters
from common import (
    BridgeError, _as_bool, _check_str, _expand_pattern,
    _frame_number_of,
)
from process_tools import _pid_alive  # noqa: F401  (_pid_alive 供测试/兼容保留)
from task_control import _set_partial, _task_paused, current_stop_event
# do_apply_refined 已搬到 bridge/apply_refined.py（第 27 轮拆分：
# export_validation.py 只管导出参数校验 + 导出编排；精修合并是精修的事）。
# 老测试/老代码从这里 import 它，下面重新导出一行，不用改调用方。
from apply_refined import do_apply_refined  # noqa: F401,E402

_PREFIX_BAD = set('/\\:*?"<>|%[]')
_WIN_RESERVED = {"CON", "PRN", "AUX", "NUL"} | \
    {"COM%d" % i for i in range(1, 10)} | {"LPT%d" % i for i in range(1, 10)}


def _validate_export_params(params):
    """导出参数校验：不在这里拦，错误会变成含糊的 INTERNAL_ERROR，
    或者更糟——静默写出错误的结果。"""
    fmt = params.get("format", "png_sequence")
    if fmt not in ("png_sequence", "exr_sequence", "prores4444",
                  "mp4_preview"):
        raise BridgeError("EXPORT_UNKNOWN_FORMAT",
                          "不支持的导出格式：%s，只能是 PNG 序列 / EXR 序列 / "
                          "ProRes 4444 / MP4 预览。" % (fmt,))
    out_dir = params.get("out_dir", "")
    if not isinstance(out_dir, str):
        raise BridgeError("EXPORT_NO_OUT_DIR",
                          "导出目录不是文件夹路径：%r，重新选一个文件夹。" % (out_dir,))
    if not out_dir:
        raise BridgeError("EXPORT_NO_OUT_DIR",
                          "没给导出目录：先在导出页选一个输出文件夹。")
    if os.path.isfile(out_dir):
        # R20：导出目录填成了一个已有的文件（比如误选了视频文件），
        # 以前要等写文件时才炸成含糊的错，现在直接讲清楚。
        raise BridgeError("EXPORT_NO_OUT_DIR",
                          "导出目录不是文件夹，是一个文件：%s\n"
                          "重新选一个文件夹当输出目录。" % out_dir)
    # C-M3：导出目录路径太长（Windows 上限 260 个字符）先拦下来，
    # 别等写文件时炸成 ENAMETOOLONG 再报含糊的 INTERNAL_ERROR。
    if len(out_dir) > 240:
        raise BridgeError(
            "EXPORT_NO_OUT_DIR",
            "导出目录路径太长了（%d 个字符）：%s\n"
            "Windows 路径上限是 260 个字符，换个短一点的目录再导出。"
            % (len(out_dir), out_dir))
    prefix = params.get("prefix", "clip")
    if not isinstance(prefix, str):
        raise BridgeError("EXPORT_BAD_PREFIX",
                          "文件名前缀不是文字：%r，前缀只能用字母、数字、中文、"
                          "下划线、横杠、空格。" % (prefix,))
    if (not prefix or prefix in (".", "..") or ".." in prefix.split(os.sep)
            or any(c in _PREFIX_BAD for c in prefix)
            or any(ord(c) < 32 or ord(c) == 127 for c in prefix)
            or prefix != prefix.strip() or prefix.endswith(".")
            or len(prefix.encode("utf-8")) > 100
            or prefix.split(".")[0].upper() in _WIN_RESERVED):
        # 控制字符/换行、首尾空格、结尾的点在 Windows 上会被系统
        # 改名或直接拒绝；前缀太长写文件时才炸 ENAMETOOLONG。
        raise BridgeError("EXPORT_BAD_PREFIX",
                          "文件名前缀不能用：%r\n前缀只能用字母、数字、中文、"
                          "下划线、横杠、空格，不能带 / \\ : * ? \" < > |，"
                          "也不能是 ..、不能带换行/控制字符、不能以空格或点结尾，"
                          "长度别超过 100 字节。" % prefix)
    raw_fps = params.get("fps", 25)
    # 帧率支持小数（23.976 / 29.97 这种广播帧率）：以前只认整数，
    # 23.976 直接被拦、或被 int() 截成 23，导出来音画就对不上了。
    # 现在全链路按 float 走（校验 → exporters 的 -framerate）。
    # bool、NaN、无穷、极大整数都报中文 PARAM_INVALID，不静默改值。
    if isinstance(raw_fps, bool):
        raise BridgeError("PARAM_INVALID",
                          "参数 帧率 不是数字：收到的是布尔值 %r，"
                          "请改成 0.1 到 240 之间的数字（可以带小数，如 23.976）。"
                          % (raw_fps,))
    try:
        fps = float(raw_fps)
    except (TypeError, ValueError, OverflowError):
        raise BridgeError("PARAM_INVALID",
                          "参数 帧率 不是数字：%r，请改成 0.1 到 240 之间的"
                          "数字（可以带小数，如 23.976）。" % (raw_fps,))
    if fps != fps or abs(fps) == float("inf"):
        raise BridgeError("PARAM_INVALID",
                          "参数 帧率 不是有限数字：%r，请改成 0.1 到 240 之间的"
                          "数字（可以带小数，如 23.976）。" % (raw_fps,))
    # C-M2：帧率上限 240——240fps 慢动作以前直接被拦。
    # 下限和界面一致 0.1：0.5fps 是合法帧率（延时/慢速预览），
    # 以前桥要求 >=1，界面能填、导出被拦。
    if fps < 0.1 or fps > 240:
        raise BridgeError("PARAM_INVALID",
                          "参数 帧率 超出范围：%s，只能在 0.1 到 240 之间"
                          "（可以带小数，如 23.976）。" % (fps,))
    dwa = params.get("dwa_quality", 45)
    # C-M1：dwa_quality 和 fps 一个规矩——小数静默截断、bool 当 1，
    # 都是悄悄改用户参数，报 PARAM_INVALID。
    if isinstance(dwa, bool) or (
            isinstance(dwa, float)
            and (dwa != dwa or abs(dwa) == float("inf")
                 or dwa != int(dwa))):
        raise BridgeError("PARAM_INVALID",
                          "参数 DWAA 质量 必须是 0 到 100 之间的整数，收到的是：%s。" % (dwa,))
    try:
        dwa = int(dwa)
    except (TypeError, ValueError, OverflowError):
        raise BridgeError("PARAM_INVALID",
                          "参数 DWAA 质量 不是数字：%r。" % (dwa,))
    if dwa < 0 or dwa > 100:
        raise BridgeError("PARAM_INVALID",
                          "参数 DWAA 质量 超出范围：%d，只能在 0 到 100 之间。"
                          % dwa)
    bit_depth = params.get("exr_bit_depth", "16f")
    if fmt == "exr_sequence" and bit_depth not in ("16f", "32f"):
        raise BridgeError("PARAM_INVALID",
                          "EXR 位深只能是 16f 或 32f，收到的是：%s" % bit_depth)
    compression = params.get("exr_compression", "ZIP")
    if fmt == "exr_sequence" and compression not in exporters.EXR_COMPRESSIONS:
        raise BridgeError("PARAM_INVALID",
                          "不支持的 EXR 压缩：%s" % compression)
    return fmt, out_dir, prefix, fps, dwa, bit_depth, compression


def do_export(params):
    fg_pattern = params.get("fg_pattern", "")
    alpha_pattern = params.get("alpha_pattern", "")
    if fg_pattern is not None:
        _check_str(fg_pattern, "前景序列路径", code="EXPORT_NO_INPUT")
    if alpha_pattern is not None:
        _check_str(alpha_pattern, "alpha 序列路径", code="EXPORT_NO_INPUT")
    # 两路输入都空先报没输入，别让导出目录为空的错把它盖住
    # （单导一边时另一边为空是合法的，下面按勾选再判）。
    if not fg_pattern and not alpha_pattern:
        raise BridgeError("EXPORT_NO_INPUT",
                          "导出没有输入：先在抠像页跑出前景 + alpha 序列再导出。")
    fmt, out_dir, prefix, fps, dwa, bit_depth, compression = \
        _validate_export_params(params)
    _set_partial(out_dir=out_dir, format=fmt, prefix=prefix)
    # 前景/alpha 勾选：只对 PNG 序列有意义（能单导一边）；
    # EXR 是前景+alpha 合成的一个文件、ProRes 必须两路都有，缺一边就报错。
    export_fg = _as_bool(params, "export_fg", True, "导出前景开关")
    export_alpha = _as_bool(params, "export_alpha", True, "导出 alpha 开关")
    if not export_fg and not export_alpha:
        raise BridgeError("EXPORT_NOTHING_SELECTED",
                          "前景和 alpha 都没勾：至少勾一个再导出。")
    # 只要求真正要导的那边有输入：单导前景时 alpha_pattern
    # 为空不该报没输入（以前两路都必填，单导承诺落空）。
    need_fg = export_fg or fmt != "png_sequence"
    need_alpha = export_alpha or fmt != "png_sequence"
    if (need_fg and not fg_pattern) or (need_alpha and not alpha_pattern):
        raise BridgeError("EXPORT_NO_INPUT",
                          "导出没有输入：先在抠像页跑出前景 + alpha 序列再导出。")
    if fmt in ("exr_sequence", "prores4444") and not (export_fg and export_alpha):
        raise BridgeError(
            "EXPORT_NEEDS_BOTH",
            "%s 必须同时有前景和 alpha 才能导：%s 是合成文件，缺一边"
            "写不出来；只想导一边请换 PNG 序列。"
            % ("EXR" if fmt == "exr_sequence" else "ProRes 4444",
               "EXR" if fmt == "exr_sequence" else "ProRes 4444"))
    # preview_mp4 开关先验：以前正式导出全写完才验这个开关，
    # 写错时回 PARAM_INVALID，用户以为导出失败了，其实文件已在。
    preview_mp4 = _as_bool(params, "preview_mp4", False, "MP4 预览开关")
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as e:
        raise BridgeError(
            "EXPORT_NO_OUT_DIR",
            "导出目录建不出来：%s\n%s\n换个能写的文件夹再导出。"
            % (out_dir, e))
    # 导出范围：只导时间轴入/出点那段（段内帧号，默认整段）。
    # in_frame/out_frame 是导出页时间轴的范围，记在工程 rangeIn/rangeOut。
    in_frame = params.get("in_frame", 0)
    out_frame = params.get("out_frame", -1)
    if isinstance(in_frame, bool) or isinstance(out_frame, bool) or (
            isinstance(in_frame, float) and not in_frame.is_integer()) or (
            isinstance(out_frame, float) and not out_frame.is_integer()):
        raise BridgeError("PARAM_INVALID",
                          "导出范围 in_frame/out_frame 必须是整数帧号，"
                          "收到的是 in_frame=%r out_frame=%r。"
                          % (in_frame, out_frame))
    try:
        in_frame = int(in_frame)
        out_frame = int(out_frame)
    except (TypeError, ValueError, OverflowError):
        raise BridgeError("PARAM_INVALID",
                          "导出范围 in_frame/out_frame 不是数字："
                          "in_frame=%r out_frame=%r。" % (in_frame, out_frame))
    if in_frame < 0 or out_frame < -1 or (out_frame >= 0 and out_frame < in_frame):
        raise BridgeError("PARAM_INVALID",
                          "导出范围不对：in_frame=%d out_frame=%d（out_frame=-1 表示到段尾）。"
                          % (in_frame, out_frame))
    # 停止标志：导出在工作线程里跑，stopTask 置位后各写出函数逐帧查它。
    stop_event = current_stop_event()
    try:
        result = _do_export_inner(params, fmt, out_dir, prefix, fps, dwa,
                                bit_depth, compression, export_fg,
                                export_alpha, stop_event,
                                in_frame=in_frame, out_frame=out_frame,
                                preview_mp4=preview_mp4)
        if out_frame >= 0:
            _total = len(_expand_pattern(fg_pattern))
            if _total and out_frame >= _total:
                _w = ("导出出点第 %d 帧超过序列总帧数，已按最后一帧"
                      "（第 %d 帧）处理。" % (out_frame, _total - 1))
                result["warning"] = (
                    result.get("warning", "") + " " + _w).strip()
        return result
    except exporters.ExportStopped as e:
        # 半截序列留在原地，但回 TASK_STOPPED，别当完成。
        raise BridgeError(
            "TASK_STOPPED",
            "已停止：导出被用户停掉了，已写出 %d 帧（不完整），"
            "在 %s 里，不能当正式结果用；想继续就重新点导出。"
            % (e.written, out_dir))
    except (RuntimeError, ValueError) as e:
        # exporters 抛的是 RuntimeError/ValueError（没装 Pillow/OpenEXR、
        # 没找到 ffmpeg、尺寸不一致、ffmpeg 失败）：以前冒泡到桥变成
        # INTERNAL_ERROR，界面只看到“内部错误”，不知道缺什么。
        # 按原因映射成对的错误码，中文消息原样透传。
        msg = str(e)
        if "没装" in msg or "没找到 ffmpeg" in msg:
            code = "EXPORT_TOOL_MISSING"
        elif "尺寸不一致" in msg:
            code = "EXPORT_FRAME_MISMATCH"
        elif "读不出来" in msg or "文件可能坏了" in msg:
            code = "EXPORT_FRAME_CORRUPT"
        elif "没找到" in msg and "序列" in msg:
            code = "EXPORT_NO_FRAMES"
        else:
            code = "EXPORT_FAILED"
        raise BridgeError(code, msg)


def _do_export_inner(params, fmt, out_dir, prefix, fps, dwa,
                     bit_depth, compression, export_fg, export_alpha,
                     stop_event, in_frame=0, out_frame=-1,
                     preview_mp4=False):
    fg_pattern = params.get("fg_pattern", "")
    alpha_pattern = params.get("alpha_pattern", "")
    # 范围切片：文件列表按段内帧号切 [in_frame, out_frame]（-1 = 到段尾）；
    # ProRes/MP4 是 ffmpeg 直接读 pattern，用 -start_number / -frames:v 截。
    def _slice(files):
        if not files:
            return files
        if in_frame >= len(files):
            # 文件明明在、只是入点超出段尾：以前报“没找到序列文件
            # （0 帧）”，用户会去查抠像输出，白查。
            raise BridgeError(
                "PARAM_INVALID",
                "导出入点第 %d 帧超出范围：这段只有 %d 帧（0 到 %d），"
                "把入点往前挪。" % (in_frame, len(files), len(files) - 1))
        end = len(files) if out_frame < 0 else min(out_frame + 1, len(files))
        return files[in_frame:end]

    if fmt == "mp4_preview":
        # MP4 预览当独立格式：只出预览视频，不当正式输出。
        out_path = os.path.join(out_dir, prefix + "_preview.mp4")
        fg_files = _slice(_expand_pattern(fg_pattern))
        al_files = _slice(_expand_pattern(alpha_pattern))
        _check_sequences(fg_files, al_files, fg_pattern, alpha_pattern)
        exporters.export_mp4_preview(
            fg_pattern, alpha_pattern, out_path, fps=fps,
            stop_event=stop_event, pause_check=_task_paused,
            in_frame=in_frame, out_frame=out_frame)
        return {"files": [out_path], "frames": len(fg_files), "fps": fps,
                "out_path": out_path, "preview_mp4": out_path}
    if fmt == "prores4444":
        out_path = os.path.join(out_dir, prefix + "_prores4444.mov")
        fg_files = _slice(_expand_pattern(fg_pattern))
        al_files = _slice(_expand_pattern(alpha_pattern))
        # 以前 ProRes 只查“文件存在”，不查两路帧数一样：帧数不一样时
        # ffmpeg 的 alphamerge 会静默按短的那路截断/错位，出坏片。
        _check_sequences(fg_files, al_files, fg_pattern, alpha_pattern)
        exporters.export_prores4444(fg_pattern, alpha_pattern, out_path,
                                    fps=fps, stop_event=stop_event,
                                    pause_check=_task_paused,
                                    in_frame=in_frame, out_frame=out_frame)
        result = {"files": [out_path], "frames": len(fg_files), "fps": fps,
                  "out_path": out_path}
    elif fmt == "png_sequence":
        # 单导一边时另一边连展开/切片都不做：alpha 只有 1 帧、
        # 入点在第 2 帧时只导前景不该被 alpha 的范围卡住。
        fg_files = _slice(_expand_pattern(fg_pattern)) if export_fg else []
        al_files = _slice(_expand_pattern(alpha_pattern)) \
            if export_alpha else []
        # B20：只导一边时别查另一边——以前 _check_sequences 要求两路
        # 都在，alpha 损坏/尺寸不对也会让“只导前景”失败，违背单导承诺。
        if export_fg:
            _check_one_side(fg_files, fg_pattern, "前景")
        if export_alpha:
            _check_one_side(al_files, alpha_pattern, "alpha")
        # C-S3：两路都导时走 _check_sequences——个数一样、帧号错开一位
        # （前景 0-4、alpha 1-5）也算错位，以前这里只数个数，放过去了。
        if export_fg and export_alpha:
            _check_sequences(fg_files, al_files, fg_pattern, alpha_pattern)
        which = ("both" if export_fg and export_alpha
                 else "fg" if export_fg else "alpha")
        # 单导一边时另一边输入也要防覆盖：输出目录/前缀撞上
        # alpha 输入名时以前直接把 alpha 源文件写掉（第2轮实测）。
        _other = []
        if which == "fg" and alpha_pattern:
            _other = _expand_pattern(alpha_pattern)
        elif which == "alpha" and fg_pattern:
            _other = _expand_pattern(fg_pattern)
        if _other:
            _names = ["%s_%s_%04d.png" % (prefix, which, i)
                      for i in range(len(fg_files or al_files))]
            try:
                exporters._check_no_output_overlap(_other, out_dir, _names)
            except ValueError as e:
                raise BridgeError("EXPORT_OVERLAP", str(e))
        written = exporters.write_png_sequence(
            fg_files, al_files, out_dir, prefix, which=which,
            stop_event=stop_event, pause_check=_task_paused)
        files = []
        for pair in written:
            files.extend([p for p in pair if p])
        result = {"files": files, "frames": len(written), "fps": fps, "out_path": out_dir}
    else:  # exr_sequence
        fg_files = _slice(_expand_pattern(fg_pattern))
        al_files = _slice(_expand_pattern(alpha_pattern))
        _check_sequences(fg_files, al_files, fg_pattern, alpha_pattern)
        written = exporters.write_exr_sequence(
            fg_files, al_files, out_dir, prefix,
            bit_depth=bit_depth, compression=compression, dwa_quality=dwa,
            stop_event=stop_event, pause_check=_task_paused)
        result = {"files": written, "frames": len(written), "fps": fps, "out_path": out_dir}
    # MP4 预览（导出页勾选时才出）：黑底合成，只看效果，不当正式输出。
    # 格式本身就是 MP4 预览时不再重复出一份。
    if fmt == "mp4_preview":
        return result
    if preview_mp4:
        # B-M4/C-S5：MP4 预览只是“看效果”，它失败不能把已经导好的
        # PNG/EXR/ProRes 也算失败——以前预览一炸整个导出回包都是错，
        # 用户以为正式结果也没了。预览失败只记 warning，主导出照常算成功。
        # 用户点了停止除外：ExportStopped 要原样抛上去，别当 warning 吞掉。
        preview_path = os.path.join(out_dir, prefix + "_preview.mp4")
        try:
            exporters.export_mp4_preview(
                fg_pattern, alpha_pattern, preview_path, fps=fps,
                stop_event=stop_event, pause_check=_task_paused,
                in_frame=in_frame, out_frame=out_frame)
        except exporters.ExportStopped:
            raise
        except Exception as e:  # noqa: BLE001 - 预览失败只记 warning
            result["preview_warning"] = "MP4 预览没导出来：%s（正式导出不受影响）。" % e
        else:
            result["preview_mp4"] = preview_path
            result["files"] = result["files"] + [preview_path]
    return result


def _frame_numbers(files, pattern=None):
    """C-S3：只数个数不够——缺帧/错位（比如少了第 5 帧、两路帧号
    错开一位）个数可能还对得上，导出来是坏片。返回排序后的帧号列表。
    按 pattern 的 %04d 捕获组取帧号：以前只认小写 .png/.exr，
    frame_0000.PNG / .jpg 序列缺帧查不出来，静默重编号错位。"""
    nums = []
    for p in files:
        n = _frame_number_of(p, pattern)
        if n is not None:
            nums.append(n)
    return sorted(nums)


def _check_continuous(files, pattern, name):
    nums = _frame_numbers(files, pattern)
    if not nums:
        return
    if len(set(nums)) != len(nums):
        raise BridgeError(
            "EXPORT_FRAME_MISMATCH",
            "%s序列有重复帧号，没法确定帧序，先检查抠像输出。"
            % name)
    if nums != list(range(nums[0], nums[0] + len(nums))):
        # 第三轮：只收集前 10 个缺帧号，别把整个缺口展开成列表——
        # 帧号差极大时（比如混进 frame_99999999.png）以前会造一个
        # 上亿元素的列表，桥直接卡死/爆内存。
        missing = []
        for prev, cur in zip(nums, nums[1:]):
            for n in range(prev + 1, min(cur, prev + 11)):
                missing.append(n)
                if len(missing) >= 10:
                    break
            if len(missing) >= 10:
                break
        raise BridgeError(
            "EXPORT_FRAME_MISMATCH",
            "%s序列帧号不连续：共 %d 帧，从 %d 到 %d，中间缺了 %s，"
            "先检查抠像输出，别硬转。" % (name, len(nums), nums[0], nums[-1],
                                        missing[:10]))


def _check_one_side(files, pattern, name):
    if not files:
        raise BridgeError(
            "EXPORT_NO_FRAMES",
            "没找到%s序列文件：%s（0 帧）" % (name, pattern))
    _check_continuous(files, pattern, name)


def _check_sequences(fg_files, al_files, fg_pattern, alpha_pattern):
    if not fg_files or not al_files:
        raise BridgeError(
            "EXPORT_NO_FRAMES",
            "没找到前景/alpha 序列文件：\n前景：%s（%d 帧）\n"
            "alpha：%s（%d 帧）" % (fg_pattern, len(fg_files),
                                   alpha_pattern, len(al_files)))
    if len(fg_files) != len(al_files):
        raise BridgeError(
            "EXPORT_FRAME_MISMATCH",
            "前景和 alpha 帧数不一样：前景 %d 帧，alpha %d 帧，"
            "先检查抠像输出，别硬转。" % (len(fg_files), len(al_files)))
    # C-S3：两路帧号集合必须一致——个数一样、帧号错开一位
    # （前景 0-99、alpha 1-100）个数也一样，导出来全程错位。
    _check_continuous(fg_files, fg_pattern, "前景")
    _check_continuous(al_files, alpha_pattern, "alpha")
    if (_frame_numbers(fg_files, fg_pattern)
            != _frame_numbers(al_files, alpha_pattern)):
        raise BridgeError(
            "EXPORT_FRAME_MISMATCH",
            "前景和 alpha 帧号对不上：前景是 %s…%s，alpha 是 %s…%s，"
            "先检查抠像输出，别硬转。"
            % (_frame_numbers(fg_files)[:1], _frame_numbers(fg_files)[-1:],
               _frame_numbers(al_files)[:1], _frame_numbers(al_files)[-1:]))




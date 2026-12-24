# -*- coding: utf-8 -*-
"""导入节点（Fusion Loader 式）的帧映射与后处理。

两条入口：
  - loaderNode 桥方法：输入可以是视频/图片序列文件夹（先走现有
    importVideo 解帧）、已有帧文件夹或帧通配符，输出到节点自己的
    out_dir，Trim/Hold/Loop/Reverse/Global/Missing Frames/Alpha
    处理/Remove Curve 全部真生效；
  - importVideo 带 Loader 参数时（mattebox_bridge 包装层调用
    apply_loader_params），对刚解出的帧文件夹原地应用同一套映射。

帧映射语义（写死在这里，设计文档同口径）：
  1. Trim In/Out 从源序列截一段（-1 = 到结尾；start_frame/end_frame
     是老导入页的别名，trim 给了以 trim 为准）；
  2. Reverse 把截出的段倒放；
  3. Hold First/Last 是帧数：段头/段尾各定格重复多少帧；
  4. Global In/Out 给出时间线总长（out-in+1）：段比总长短时，
     Loop 开了就循环填满，没开就按 Missing Frames 补
     （hold_previous 定格最后一帧 / output_black 黑帧 /
     fail 报错 / wait 报错说明批处理等不了）；
     段比总长长就截断到总长；
  5. 源序列本身缺号（frame_0003.png 不在）同样按 Missing Frames 处理。
Alpha：make_alpha_solid（纯色 alpha=1）/ invert_alpha / post_multiply
（RGB 乘 alpha）。Remove Curve：按 source_curve/source_space 去曲线
转线性（8 位 PNG 写出会限幅，回包 clipped_ratio 说明）。
pixel_aspect != 1 时按比例横向缩放；depth 只校验并在回包说明
（PNG 序列固定 8 位，depth=16 不会假装写出 16 位）。
"""
from __future__ import annotations

import os
import re
import shutil

import numpy as np

import color_math
from common import (
    BridgeError, _as_bool, _as_float, _as_int, _check_str,
    _merged_node_params, unknown_node_params_warning)
from node_outputs import build_outputs, prepare_frame_out_dir, require_out_dir
from task_control import _check_stop, _set_partial, emit_progress

MISSING_MODES = ("fail", "sparse", "hold_previous", "output_black", "wait")
# 总帧数上限：100 万帧约 11 小时@25fps，正常素材远用不到。
# 没有上限时 Global 填 1e8 会拼 1 亿长的列表卡死、停止也打不断
# （映射阶段没有停止检查点）。超了当场中文报错，不硬拼。
MAX_TOTAL_FRAMES = 1000000
LOADER_KEYS = ("trim_in", "trim_out", "global_in", "global_out",
               "hold_first", "hold_last", "loop", "reverse",
               "missing_frames", "make_alpha_solid", "invert_alpha",
               "post_multiply", "remove_curve", "source_space",
               "source_gamma", "pixel_aspect", "depth",
               "input_color_space")


def has_loader_params(params):
    """params 里有没有非默认的 Loader 参数（importVideo 包装层判断
    要不要后处理；全默认就完全走老路，零行为变化）。"""
    defaults = {"trim_in": 0, "trim_out": -1, "global_in": -1,
                "global_out": -1, "hold_first": 0, "hold_last": 0,
                "loop": False, "reverse": False,
                "missing_frames": "fail", "make_alpha_solid": False,
                "invert_alpha": False, "post_multiply": False,
                "remove_curve": False, "pixel_aspect": 1.0, "depth": 8,
                "input_color_space": "auto"}
    nested = params.get("node_params")
    if nested is not None and not isinstance(nested, dict):
        raise BridgeError(
            "PARAM_INVALID",
            "node_params 必须是参数对象，收到的是：%r。"
            "检查工程文件/调用方传参。" % (nested,))
    nested = nested or {}
    for key, default in defaults.items():
        value = params.get(key, nested.get(key, default))
        if value != default:
            return True
    return False


def _merged(params):
    return _merged_node_params(params)


def parse_loader_params(params):
    """校验并归一化 Loader 参数，写错中文报错。"""
    p = _merged(params)
    out = {
        "trim_in": _as_int(p, "trim_in", p.get("start_frame", 0) or 0,
                           0, 10 ** 9, "Trim 起始帧"),
        "trim_out": _as_int(p, "trim_out",
                            p.get("end_frame", -1)
                            if p.get("end_frame") is not None else -1,
                            -1, 10 ** 9, "Trim 结束帧"),
        "global_in": _as_int(p, "global_in", -1, -1, 10 ** 9, "Global 起始帧"),
        "global_out": _as_int(p, "global_out", -1, -1, 10 ** 9, "Global 结束帧"),
        "hold_first": _as_int(p, "hold_first", 0, 0, 10 ** 6, "定格首帧数"),
        "hold_last": _as_int(p, "hold_last", 0, 0, 10 ** 6, "定格尾帧数"),
        "loop": _as_bool(p, "loop", False, "循环开关"),
        "reverse": _as_bool(p, "reverse", False, "倒放开关"),
        "make_alpha_solid": _as_bool(p, "make_alpha_solid", False,
                                     "纯色 Alpha 开关"),
        "invert_alpha": _as_bool(p, "invert_alpha", False, "反转 Alpha 开关"),
        "post_multiply": _as_bool(p, "post_multiply", False, "后乘开关"),
        "remove_curve": _as_bool(p, "remove_curve", False, "去曲线开关"),
        "pixel_aspect": _as_float(p, "pixel_aspect", 1.0, 0.1, 10.0,
                                  "像素宽高比"),
        "depth": _as_int(p, "depth", 8, 8, 32, "位深"),
        "missing_frames": p.get("missing_frames", "fail"),
        "source_space": p.get("source_space", "srgb"),
        "source_gamma": p.get("source_gamma", ""),
        "input_color_space": str(
            p.get("input_color_space", "auto") or "auto").lower(),
    }
    if out["missing_frames"] not in MISSING_MODES:
        raise BridgeError("PARAM_INVALID",
                          "缺帧处理只能是 %s，收到的是：%s" % (
                              " / ".join(MISSING_MODES), out["missing_frames"]))
    if out["trim_out"] >= 0 and out["trim_out"] < out["trim_in"]:
        raise BridgeError("PARAM_INVALID",
                          "Trim 结束帧 %d 比起始帧 %d 还小，范围是空的。"
                          % (out["trim_out"], out["trim_in"]))
    if out['global_out'] >= 0 and out['global_in'] < 0:
        out['global_in'] = 0
    if out["global_out"] >= 0 and out["global_out"] < out["global_in"]:
        raise BridgeError("PARAM_INVALID",
                          "Global 结束帧 %d 比起始帧 %d 还小。"
                          % (out["global_out"], out["global_in"]))
    if out["global_out"] >= 0 and (
            out["global_out"] - out["global_in"] + 1 > MAX_TOTAL_FRAMES):
        raise BridgeError(
            "PARAM_INVALID",
            "Global 范围太长：要 %d 帧，超过上限 %d 帧"
            "（约 11 小时@25fps）。检查 Global 起始/结束帧是不是填错了，"
            "缩短范围再跑。"
            % (out["global_out"] - out["global_in"] + 1,
               MAX_TOTAL_FRAMES))
    if out["hold_first"] + out["hold_last"] > MAX_TOTAL_FRAMES:
        raise BridgeError(
            "PARAM_INVALID",
            "定格首尾帧太多：首 %d + 尾 %d，超过总帧数上限 %d 帧。"
            "检查 Hold First/Last 是不是填错了。"
            % (out["hold_first"], out["hold_last"], MAX_TOTAL_FRAMES))
    if out["input_color_space"] not in ("auto", "linear", "srgb"):
        raise BridgeError(
            "PARAM_INVALID",
            "输入色彩空间只能是 auto（自动）/ linear（线性）/ "
            "srgb，收到的是：%s" % out["input_color_space"])
    if out["depth"] not in (8, 16, 32):
        raise BridgeError("PARAM_INVALID",
                          "位深只能是 8 / 16 / 32，收到的是：%d" % out["depth"])
    # source_gamma 无条件校验（给了就必须是真曲线）：以前只在
    # remove_curve 开时查，写错英文名一路带到变换阶段才炸，
    # 那时旧输出已经被清了。
    if out["source_gamma"] is None:
        out["source_gamma"] = ""
    if out["source_gamma"] != "" \
            and out["source_gamma"] not in color_math.CURVES:
        raise BridgeError(
            "PARAM_INVALID",
            "source_gamma（源曲线）不认识：%r。可选：%s；"
            "不确定就留空，用 source_space 的曲线。"
            % (out["source_gamma"], " / ".join(color_math.CURVES)))
    if out["remove_curve"]:
        space = color_math.canonical_space(out["source_space"])
        gamma = out["source_gamma"]
        if space is None and gamma not in color_math.CURVES:
            raise BridgeError(
                "PARAM_INVALID",
                "去曲线要知道源曲线：source_space「%s」认不出，"
                "source_gamma 也没给对（可选：%s）。" % (
                    out["source_space"], " / ".join(color_math.CURVES)))
    return out


def map_frame_indices(source_count, lp, *, timeline=False):
    """纯映射：源帧数 + Loader 参数 → 输出每帧对应的源帧号列表，
    None 表示黑帧（output_black 补的）。缺帧 fail/wait 在这里抛错
    （段不够长时）；源文件缺号由调用方按同一策略处理。"""
    if source_count <= 0:
        raise BridgeError("NO_FRAME_DIR", "源序列一帧都没有，没法导入。")
    if source_count > MAX_TOTAL_FRAMES:
        raise BridgeError(
            "PARAM_INVALID",
            "源序列有 %d 帧，超过上限 %d 帧。检查素材/帧号范围"
            "是不是选错了（比如帧号从 0 跳到一亿）。"
            % (source_count, MAX_TOTAL_FRAMES))
    trim_in = lp["trim_in"]
    if trim_in >= source_count:
        raise BridgeError("PARAM_INVALID",
                          "Trim 起始帧 %d 超出范围：源序列只有 %d 帧。"
                          % (trim_in, source_count))
    trim_out = lp["trim_out"]
    if trim_out < 0 or trim_out >= source_count:
        trim_out = source_count - 1
    segment_len = trim_out - trim_in + 1
    total_wanted = (lp["global_out"] - lp["global_in"] + 1
                    if lp["global_out"] >= 0 else None)
    if timeline and total_wanted is None and lp['loop']:
        # 当前工程标尺至少 1000 帧，长素材不截短。
        total_wanted = max(1000 - max(0, lp['global_in']),
                           segment_len + lp['hold_first'] + lp['hold_last'])
    # 先算总量再拼列表：段+定格（或 Global 总长）超上限当场拦，
    # 别拼到一半卡死。Global 截断时实际输出以 Global 为准。
    planned = total_wanted if total_wanted is not None else (
        segment_len + lp["hold_first"] + lp["hold_last"])
    if planned > MAX_TOTAL_FRAMES:
        raise BridgeError(
            "PARAM_INVALID",
            "导入总帧数太多：要输出 %d 帧，超过上限 %d 帧"
            "（约 11 小时@25fps）。检查 Trim/Global/Hold "
            "是不是填错了，缩短范围再跑。"
            % (planned, MAX_TOTAL_FRAMES))
    _check_stop("导入素材")
    segment = list(range(trim_in, trim_out + 1))
    if lp["reverse"]:
        segment.reverse()
    # Global 截断时只拼需要的头：Hold 填一亿、Global 只要 10 帧，
    # 也不能先拼一亿长的定格列表再截。
    limit = total_wanted if total_wanted is not None else planned
    sequence = [segment[0]] * min(lp["hold_first"], limit)
    if len(sequence) < limit:
        sequence += segment[:limit - len(sequence)]
    if len(sequence) < limit:
        sequence += [segment[-1]] * min(
            lp["hold_last"], limit - len(sequence))
    if total_wanted is not None:
        total = total_wanted
        if len(sequence) > total:
            sequence = sequence[:total]
        elif len(sequence) < total:
            if lp["loop"]:
                repeats = (total + len(sequence) - 1) // len(sequence)
                sequence = (sequence * repeats)[:total]
            elif lp["missing_frames"] == "sparse":
                # 稀疏序列：Global 尾巴之外同样是「无样本」，
                # 映射留 None，绝不拿黑帧/定格冒充。
                sequence += [None] * (total - len(sequence))
            elif timeline or lp["missing_frames"] == "hold_previous":
                sequence += [sequence[-1]] * (total - len(sequence))
            elif lp["missing_frames"] == "output_black":
                sequence += [None] * (total - len(sequence))
            elif lp["missing_frames"] == "wait":
                raise BridgeError(
                    "MISSING_FRAME_WAIT",
                    "素材段只有 %d 帧，Global 范围要 %d 帧，缺帧处理选的是"
                    " Wait（等文件）：批处理没法一直等。\n把素材补齐，"
                    "或改成定格上一帧 / 输出黑帧 / 开 Loop 循环。"
                    % (len(sequence), total))
            else:
                raise BridgeError(
                    "MISSING_FRAMES",
                    "素材段只有 %d 帧，Global 范围要 %d 帧，差 %d 帧。\n"
                    "开 Loop 循环填满，或把缺帧处理改成定格上一帧 / "
                    "输出黑帧，或缩短 Global 范围。"
                    % (len(sequence), total, total - len(sequence)))
    return sequence


def _source_files(params):
    """源帧文件列表（按帧号，缺号保留为 None 占位）+ 帧号起点。"""
    files = params.get("frames") or params.get("input_files")
    if files:
        if not isinstance(files, list) or not all(
                isinstance(f, str) for f in files):
            raise BridgeError("PARAM_INVALID", "frames 必须是路径列表。")
        seen = {}
        for path in files:
            match = re.search(r"(\d+)\.[^.]+$",
                              os.path.basename(path))
            if not match:
                continue
            number = int(match.group(1))
            stem = os.path.basename(path)[:match.start(1)]
            key = (stem, number)
            if key in seen and seen[key] != path:
                raise BridgeError(
                    "PARAM_INVALID",
                    "源序列有重复帧号：第 %d 帧有两份文件（%s 和 %s），"
                    "没法确定用哪份。只留一份再导入。"
                    % (number, seen[key], path))
            seen[key] = path
        # 列表路径也要保留缺号占位，和 pattern 路径一致：以前
        # [frame_0000, frame_0002] 直接返回两帧静默重编号，
        # missing_frames 策略根本没机会生效，下游帧号全错位。
        numbered = []
        stems = set()
        for path in files:
            match = re.search(r"(\d+)\.[^.]+$",
                              os.path.basename(path))
            if not match or len(match.group(1)) > 9:
                numbered = None
                break
            stems.add(os.path.basename(path)[:match.start(1)])
            numbered.append((int(match.group(1)), path))
        if numbered and len(numbered) > 1 and len(stems) == 1:
            numbered.sort()
            span = numbered[-1][0] - numbered[0][0] + 1
            if span > 1000000:
                raise BridgeError(
                    "PARAM_INVALID",
                    "源序列帧号跨度太大（%d 帧）：文件名帧号可能写错了，"
                    "检查素材命名再导入。" % span)
            by_number = dict(numbered)
            return [by_number.get(n) for n in range(
                numbered[0][0], numbered[-1][0] + 1)]
        return list(files)
    pattern = params.get("input_pattern") or ""
    if not pattern and params.get("frame_dir"):
        _check_str(params["frame_dir"], "帧文件夹")
        pattern = os.path.join(params["frame_dir"], "frame_%04d.png")
    _check_str(pattern, "输入序列")
    if not pattern:
        raise BridgeError("PARAM_INVALID",
                          "没给素材：path（视频/序列文件夹）、frame_dir "
                          "或 input_pattern 至少给一个。")
    return _expand_with_gaps(pattern)


def _expand_with_gaps(pattern):
    """展开通配符并保留缺号占位（None）：frame_0000,0001,0003 →
    [f0, f1, None, f3]，缺帧策略才有机会生效。"""
    import glob as glob_mod
    directory, name = os.path.split(pattern)
    if "%" not in name:
        return [pattern] if os.path.isfile(pattern) else []
    glob_pattern = os.path.join(
        glob_mod.escape(directory), re.sub(r"%\d*d", "*", name))
    name_re = re.compile(
        "^" + re.sub(r"%\d*d", lambda m: r"(\d+)", re.escape(name)) + "$")
    by_number = {}
    for path in glob_mod.glob(glob_pattern):
        match = name_re.match(os.path.basename(path))
        if match:
            number = int(match.group(1))
            if number in by_number and by_number[number] != path:
                # 同号两文件以前后写的静默盖掉先写的，丢一帧还不报。
                raise BridgeError(
                    "PARAM_INVALID",
                    "源序列有重复帧号：第 %d 帧有两份文件（%s 和 %s），"
                    "没法确定用哪份。只留一份再导入。"
                    % (number, by_number[number], path))
            by_number[number] = path
    if not by_number:
        return []
    lo, hi = min(by_number), max(by_number)
    if hi - lo + 1 > MAX_TOTAL_FRAMES:
        raise BridgeError(
            "PARAM_INVALID",
            "输入序列帧号跨度太大：第 %d 帧到第 %d 帧共 %d 帧，"
            "超过上限 %d 帧。中间大段缺号没法补，检查素材文件夹"
            "是不是混进了帧号离谱的文件。"
            % (lo, hi, hi - lo + 1, MAX_TOTAL_FRAMES))
    return [by_number.get(n) for n in range(lo, hi + 1)]


def _resolve_missing(sequence, source_files, lp):
    """把映射结果落到具体文件：源缺号按 Missing Frames 策略处理，
    返回 [(源文件或 None=黑帧), ...]。"""
    resolved = []
    last_good = None
    for pos, src_index in enumerate(sequence):
        if pos % 4096 == 0:
            _check_stop("导入素材")
        if src_index is None:
            resolved.append(None)
            continue
        path = source_files[src_index] \
            if src_index < len(source_files) else None
        if path is not None and os.path.isfile(path):
            resolved.append(path)
            last_good = path
            continue
        mode = lp["missing_frames"]
        if mode in ("sparse", "fail"):
            # 源序列内部缺号 = 稀疏样本（CopyCat 的 6 帧 alpha
            # 就是这样）：缺帧位置明确无样本，resolved 留 None，
            # 下游只读实际存在的帧。fail 只拦 Global 范围超出
            # 素材尾巴（map_frame_indices 里），不再拦内部缺号，
            # 否则稀疏样本根本导不进来。
            resolved.append(None)
        elif mode == "hold_previous" and last_good is not None:
            resolved.append(last_good)
        elif mode == "output_black":
            resolved.append(None)
        elif mode == "wait":
            raise BridgeError(
                "MISSING_FRAME_WAIT",
                "第 %d 帧文件不在（缺帧处理是 Wait 等文件）：批处理没法"
                "一直等。\n把文件补齐再跑，或改成定格上一帧 / 输出黑帧。"
                % src_index)
        else:
            raise BridgeError(
                "MISSING_FRAMES",
                "第 %d 帧文件找不到（序列缺号）。\n补齐文件，或把缺帧"
                "处理改成定格上一帧 / 输出黑帧。" % src_index)
    return resolved


def _verify_frame(path):
    """验一帧完整性（真解码一遍）：坏帧不能无变换直接 copyfile
    直通假成功，下游才炸。返回尺寸。"""
    if str(path).lower().endswith(".exr"):
        from exr_io import read_exr_rgba
        try:
            rgba = read_exr_rgba(path)
        except ValueError as e:
            raise BridgeError(
                "SEQUENCE_FRAME_CORRUPT",
                "这帧 EXR 读不出来：%s\n%s" % (path, e))
        return rgba.shape[1], rgba.shape[0]
    try:
        from PIL import Image
        with Image.open(path) as img:
            img.load()
            return img.size
    except Exception as e:
        raise BridgeError(
            "SEQUENCE_FRAME_CORRUPT",
            "这帧图片读不出来，文件可能坏了：%s\n%s\n"
            "重新导入素材，或把坏帧补齐再跑。" % (path, e))


def _transform_frame(src, dest, lp, black_size, verified=False):
    """拷/变换一帧到 dest。无变换时直接拷文件（快、无损）；
    有 Alpha/曲线/像素比变换时走 PIL+numpy。返回 clipped 比例。"""
    needs_pixels = (lp["make_alpha_solid"] or lp["invert_alpha"]
                    or lp["post_multiply"] or lp["remove_curve"]
                    or lp["pixel_aspect"] != 1.0)
    if src is None:
        from PIL import Image
        width, height = black_size or (1920, 1080)
        if lp["pixel_aspect"] != 1.0:
            # 黑帧也要按 pixel_aspect 缩放后的尺寸，和真帧一致，
            # 不然一串帧里黑帧尺寸对不上。
            width = max(1, int(round(width * lp["pixel_aspect"])))
        # 黑帧 Alpha 跟开关走：纯色 Alpha 开时黑帧也要不透明，
        # 反转时全透明变全不透明，别写死 0。
        _alpha = 255 if (lp["make_alpha_solid"] or lp["invert_alpha"]) else 0
        Image.new("RGBA", (width, height), (0, 0, 0, _alpha)).save(dest, compress_level=1)
        return 0.0
    if str(src).lower().endswith(".exr"):
        # EXR 走 cv2 浮点读入 + 色彩处理写 PNG；PIL 读不了 EXR。
        from exr_io import detect_color_space, parse_exr_header, read_exr_rgba
        try:
            rgba = read_exr_rgba(src).astype(np.float64)
        except ValueError as e:
            raise BridgeError(
                "SEQUENCE_FRAME_CORRUPT",
                "这帧 EXR 读不出来：%s\n%s" % (src, e))
        resolved = lp["input_color_space"]
        if resolved == "auto":
            resolved = detect_color_space(parse_exr_header(src))[0]
        image, clipped = transform_rgba(rgba, lp, input_space=resolved)
        image.save(dest, compress_level=1)
        return clipped
    if not needs_pixels:
        if not verified:
            _verify_frame(src)
        # 源不是 PNG（JPG 等）不能原样拷成 .png：扩展名是 PNG、
        # 内容是 JPEG，下游按 PNG 解就炸。真 PNG 才直拷。
        from PIL import Image
        try:
            with Image.open(src) as img:
                img.load()
                if img.format == "PNG":
                    shutil.copyfile(src, dest)
                else:
                    img.save(dest, format="PNG", compress_level=1)
        except BridgeError:
            raise
        except Exception as e:
            raise BridgeError(
                "SEQUENCE_FRAME_CORRUPT",
                "这帧图片读不出来，文件可能坏了：%s\n%s" % (src, e))
        return 0.0
    from PIL import Image
    try:
        with Image.open(src) as img:
            img.load()
            if img.mode.startswith("I;16") or img.mode == "I":
                # 16 位灰度按 /65535 缩放，convert("RGBA") 会截成纯白。
                grey = np.clip(np.asarray(img, dtype=np.float64)
                               / 65535.0, 0.0, 1.0)
                rgba = np.dstack([grey, grey, grey,
                                  np.ones_like(grey)])
            else:
                rgba = np.asarray(img.convert("RGBA"),
                                  dtype=np.float64) / 255.0
    except Exception as e:
        raise BridgeError("SEQUENCE_FRAME_CORRUPT",
                          "这帧图片读不出来：%s\n%s" % (src, e))
    image, clipped = transform_rgba(rgba, lp)
    image.save(dest, compress_level=1)
    return clipped


def process_channels(rgba, lp, mask=None, input_space=None):
    rgb, alpha = rgba[..., :3], rgba[..., 3]
    # 输入色彩：linear 素材转 sRGB 显示/喂模型；sRGB 原样，
    # 不重复转曲线。auto 没解析出结果时按 sRGB（无标记默认）。
    resolved = input_space or lp.get("input_color_space", "auto")
    if resolved == "auto":
        resolved = "srgb"
    if lp["remove_curve"]:
        if resolved == "linear" and not lp["source_gamma"]:
            curve = "linear"
        else:
            curve = lp["source_gamma"] or color_math.SPACES[
                color_math.canonical_space(lp["source_space"])]["curve"]
        rgb = color_math.curve_to_linear(rgb, curve)
    elif resolved == "linear":
        rgb = color_math.linear_to_curve(rgb, "srgb")
    if lp["invert_alpha"]:
        alpha = 1.0 - alpha
    if lp["make_alpha_solid"]:
        # 纯色最后生效：以前先置 1 再反转，两开关同开出 alpha=0
        # 整幅透明，和"纯色 Alpha=1"的字面意思正好相反。
        alpha = np.ones_like(alpha)
    if mask is not None:
        alpha = alpha * mask
    if lp['post_multiply']:
        rgb = rgb * alpha[..., None]
    return rgb, alpha


def transform_rgba(rgba, lp, input_space=None):
    from PIL import Image
    rgb, alpha = process_channels(rgba, lp, input_space=input_space)
    clipped = float(np.mean((rgb > 1.0) | (rgb < 0.0))) if rgb.size else 0.0
    data = np.clip(np.round(rgb * 255.0), 0, 255).astype(np.uint8)
    a = np.clip(np.round(alpha * 255.0), 0, 255).astype(np.uint8)
    image = Image.fromarray(np.dstack([data, a]), "RGBA")
    if lp["pixel_aspect"] != 1.0:
        new_width = max(1, int(round(image.width * lp["pixel_aspect"])))
        image = image.resize((new_width, image.height), Image.LANCZOS)
    return image, clipped


def apply_loader(params, source_files, out_dir, node_id=""):
    """把 Loader 映射应用到 source_files，写到 out_dir/frame_%04d.png。
    out_dir 里旧的 frame_*.png 先清（只清纯数字帧号的，不动别的）。"""
    lp = parse_loader_params(params)
    if not source_files:
        raise BridgeError("FILE_NOT_FOUND",
                          "源序列一帧都找不到，检查素材路径。")
    sequence = map_frame_indices(len(source_files), lp)
    resolved = _resolve_missing(sequence, source_files, lp)
    # 写之前把要用到的源帧逐个验完整性（去重，Loop/Hold 重复帧
    # 只验一次）：中间坏帧以前无变换直接拷过去假成功；先验完
    # 再清旧输出/动笔，坏帧时不留半截、也不毁旧结果。
    black_size = None
    for path in dict.fromkeys(p for p in resolved if p is not None):
        _check_stop("导入素材")
        size = _verify_frame(path)
        if black_size is None:
            black_size = size
        elif size != black_size:
            # 以前只记第一帧尺寸，后面混进不同尺寸的帧也照写，
            # 下游按第一帧尺寸处理全程错位/广播报错。
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "源序列帧尺寸不一致：%s 是 %dx%d，前面的是 %dx%d。"
                "检查素材文件夹，别把不同尺寸的帧混在一个序列里。"
                % (path, size[0], size[1], black_size[0], black_size[1]))
    if black_size is None:
        # 全是缺帧补黑：连一帧真素材都没有，尺寸无从知道，
        # 以前写 1920x1080 黑帧还报 width=0 假成功。
        raise BridgeError(
            "MISSING_FRAMES",
            "源序列一帧真文件都没有（全是缺号），补黑帧也不知道"
            "该多大。检查素材路径，先把素材导进来再跑。")
    _check_str(node_id, "节点编号")
    _set_partial(out_dir=out_dir, node_id=node_id,
                 written=0, total=len(resolved))
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as e:
        raise BridgeError(
            "PARAM_INVALID",
            "节点输出目录建不出来：%s\n%s\n检查这个路径是不是"
            "指向了一个文件，换一个文件夹再跑。" % (out_dir, e))
    # 清旧尾巴 + 防 out_dir==源目录把源帧删光（以前同目录直接
    # 清掉全部源帧再 copyfile 报错，素材没了）。
    prepare_frame_out_dir(
        out_dir, [p for p in resolved if p is not None], len(resolved))
    sparse = any(src is None for src in resolved) and \
        lp["missing_frames"] in ("sparse", "fail")
    written = []
    present_frames = []
    clipped_total = 0.0
    for index, src in enumerate(resolved):
        _check_stop("导入素材")
        if src is None and sparse:
            # 稀疏缺帧不写文件：写黑帧就是假样本，下游会把
            # 黑 alpha 当正确答案学。文件名保留原帧号下标。
            continue
        dest = os.path.join(out_dir, "frame_%04d.png" % index)
        clipped_total += _transform_frame(src, dest, lp, black_size,
                                          verified=True)
        written.append(dest)
        present_frames.append(index)
        _set_partial(out_dir=out_dir, node_id=node_id,
                     written=len(written), total=len(resolved))
        emit_progress("导入素材", index + 1, len(resolved), node_id)
    warnings = []
    if lp["trim_out"] >= len(source_files):
        warnings.append(
            "Trim 结束帧 %d 超过源序列总帧数，已按最后一帧"
            "（第 %d 帧）处理。" % (lp["trim_out"],
                                    len(source_files) - 1))
    _unknown = unknown_node_params_warning(_merged(params))
    if _unknown:
        warnings.append(_unknown)
    if lp["loop"] and lp["global_in"] < 0:
        warnings.append("Loop 开了但没给 Global 范围：没有目标长度，"
                        "这次没有循环。给 Global 起始/结束帧才会填满。")
    if lp["make_alpha_solid"] and lp["invert_alpha"]:
        warnings.append("纯色 Alpha 和反转 Alpha 同时开了：按纯色"
                        "生效（Alpha=1），反转没有作用。只留一个开关。")
    if lp["depth"] != 8:
        warnings.append("位深选了 %d，但 PNG 帧序列固定 8 位，写出的还是"
                        "8 位；要保浮点请用 EXR 素材走导出节点。" % lp["depth"])
    if sparse:
        warnings.append(
            "稀疏序列：实际 %d 帧（第 %s 帧），中间缺帧是无样本，"
            "没有用黑帧/定格补。接到样本训练的 Ground Truth "
            "会自动按这些帧号标记样本。" % (
                len(written),
                "、".join(map(str, present_frames[:12]))))
    result = {
        "node_id": node_id, "out_dir": out_dir, "frame_dir": out_dir,
        "frame_count": len(resolved) if sparse else len(written),
        "frames": len(written),
        "sparse": sparse, "present_frames": present_frames,
        "first_frame": written[0] if written else "",
        # width 报 pixel_aspect 缩放后的实际输出宽，和写出的帧一致。
        "width": (max(1, int(round(black_size[0]
                                   * lp["pixel_aspect"])))
                  if black_size else 0),
        "height": black_size[1] if black_size else 0,
        "clipped_ratio": round(clipped_total / max(len(written), 1), 6),
        "loader": {k: lp[k] for k in LOADER_KEYS if k in lp},
        "outputs": build_outputs(node_id, out_dir, {"image": written}),
    }
    if sparse:
        entry = result["outputs"].get("image")
        if entry is not None:
            entry["frame_count"] = len(resolved)
            entry["sparse"] = True
            entry["present_frames"] = present_frames
        result["outputs"]["frame_count"] = len(resolved)
    if warnings:
        result["warning"] = " ".join(warnings)
    return result


def do_loader_node(params):
    """loaderNode 桥方法：视频/序列先解帧（复用 importVideo），
    已有帧序列直接映射；统一输出到节点 out_dir。"""
    params = _merged(params)
    parse_loader_params(params)  # 参数先验，别解完帧才报坏参数
    out_dir = require_out_dir(params)
    node_id = params.get("node_id", "")
    if params.get("path") or params.get("sequence_files"):
        if params.get('direct_source') and not params.get('sequence_files'):
            from source_video import open_source
            return open_source(params, allow_wait=True)
        from video_io import do_import_video
        import_params = {k: params[k] for k in
                         ("path", "sequence_files", "proxy", "fps", "window")
                         if params.get(k) is not None}
        # Trim 由本节点的映射做，解帧时不截（截了再 trim 就双重截）。
        info = do_import_video(import_params)
        source = _expand_with_gaps(
            os.path.join(info["frame_dir"], "frame_%04d.png"))
        result = apply_loader(params, source, out_dir, node_id)
        for key in ("path", "fps", "duration", "codec"):
            if info.get(key) is not None:
                result[key] = info[key]
        return result
    source = _source_files(params)
    return apply_loader(params, source, out_dir, node_id)

# -*- coding: utf-8 -*-
"""合成节点（Fusion Merge 式）：前景 over 背景。

三输入口：背景（橙，background_pattern）、前景（绿，
foreground_pattern，带 alpha）、效果蒙版（蓝，effect_mask_pattern，
可选，按亮度限制合成区域）。输出 image 序列到节点 out_dir。
operator 支持 over / in / atop / xor / plus / screen / multiply，
gain 是前景 alpha 增益，offset_x/y 是前景偏移（像素）。
帧数：背景/前景必须一致（不一致中文报错，不静默截断）；
尺寸不一致时前景按 offset 贴到背景画布上，超出部分裁掉、
不够部分透明——这是合成的正常语义，不是错误。
"""
from __future__ import annotations

import os

import numpy as np

from color_nodes import _merged_params, _read_frame, _write_frame
from common import (
    BridgeError, _as_bool, _as_float, _as_int,
    _check_frame_numbers_match, _check_sequence_contiguous, _check_str,
    _expand_pattern, route_window, unknown_node_params_warning)
from node_outputs import build_outputs, prepare_frame_out_dir, require_out_dir
from task_control import _check_stop, _set_partial, emit_progress

OPERATORS = ("over", "in", "atop", "xor", "plus", "screen", "multiply")


def _pattern_files(params, key, label):
    pattern = params.get(key) or ""
    _check_str(pattern, label)
    if not pattern:
        raise BridgeError(
            "PARAM_INVALID",
            "没给%s：这个口还没接线，或上游节点还没跑。先接上并跑上游。"
            % label)
    files = _expand_pattern(pattern)
    if not files:
        raise BridgeError("FILE_NOT_FOUND",
                          "%s一帧都找不到：%s\n上游结果可能被删了，"
                          "重新跑上游节点。" % (label, pattern))
    return files


def _place(fg_rgb, fg_alpha, shape, offset_x, offset_y):
    """把前景贴到背景尺寸画布上（偏移+裁剪），返回同尺寸 rgb/alpha。"""
    height, width = shape
    rgb = np.zeros((height, width, 3), dtype=np.float64)
    alpha = np.zeros((height, width), dtype=np.float64)
    fh, fw = fg_rgb.shape[:2]
    x0, y0 = max(0, offset_x), max(0, offset_y)
    x1, y1 = min(width, offset_x + fw), min(height, offset_y + fh)
    if x1 <= x0 or y1 <= y0:
        return rgb, alpha
    sx0, sy0 = x0 - offset_x, y0 - offset_y
    rgb[y0:y1, x0:x1] = fg_rgb[sy0:sy0 + (y1 - y0), sx0:sx0 + (x1 - x0)]
    if fg_alpha is not None:
        alpha[y0:y1, x0:x1] = fg_alpha[sy0:sy0 + (y1 - y0),
                                        sx0:sx0 + (x1 - x0)]
    else:
        alpha[y0:y1, x0:x1] = 1.0
    return rgb, alpha


def composite(bg_rgb, bg_alpha, fg_rgb, fg_alpha, operator, gain):
    """单帧合成（预乘数学）：返回 (rgb, alpha)，rgb 是直通色。"""
    bg_a = np.ones(bg_rgb.shape[:2]) if bg_alpha is None else \
        np.clip(bg_alpha, 0.0, 1.0)
    fg_a = np.clip(fg_alpha * gain, 0.0, 1.0)
    bg_pre = bg_rgb * bg_a[..., None]
    fg_pre = fg_rgb * fg_a[..., None]
    if operator == "over":
        out_a = fg_a + bg_a * (1.0 - fg_a)
        out_pre = fg_pre + bg_pre * (1.0 - fg_a[..., None])
    elif operator == "in":
        out_a = fg_a * bg_a
        out_pre = fg_pre * bg_a[..., None]
    elif operator == "atop":
        out_a = bg_a
        out_pre = fg_pre * bg_a[..., None] \
            + bg_pre * (1.0 - fg_a[..., None])
    elif operator == "xor":
        out_a = fg_a * (1.0 - bg_a) + bg_a * (1.0 - fg_a)
        out_pre = fg_pre * (1.0 - bg_a[..., None]) \
            + bg_pre * (1.0 - fg_a[..., None])
    elif operator == "plus":
        out_a = np.clip(fg_a + bg_a, 0.0, 1.0)
        out_pre = fg_pre + bg_pre
    elif operator == "screen":
        out_a = fg_a + bg_a * (1.0 - fg_a)
        out_pre = 1.0 - (1.0 - fg_pre) * (1.0 - bg_pre)
    elif operator == "multiply":
        out_a = fg_a + bg_a * (1.0 - fg_a)
        # 预乘口径：透明背景的直通色是垃圾值，不能参与相乘泄漏
        # 进结果。bg 不透明时与旧公式等价，bg 透明时结果=前景。
        out_pre = (fg_pre * (1.0 - bg_a[..., None])
                   + fg_pre * bg_pre
                   + bg_pre * (1.0 - fg_a[..., None]))
    else:
        raise BridgeError("PARAM_INVALID",
                          "合成方式不认识：%s。可选：%s"
                          % (operator, " / ".join(OPERATORS)))
    safe = np.maximum(out_a, 1e-6)[..., None]
    out_rgb = np.where(out_a[..., None] > 1e-6, out_pre / safe, 0.0)
    return out_rgb, np.clip(out_a, 0.0, 1.0)


def _preflight_merge_sizes(bg_files, mask_files):
    """写之前对尺寸：背景中途变尺寸、效果蒙版尺寸不符，都要在
    动笔前中文报错（以前边写边炸英文广播错、留半截输出）。
    前景尺寸可以和背景不同（按 offset 贴画布是合成语义）。"""
    from PIL import Image
    size = None
    for index, src in enumerate(bg_files):
        try:
            with Image.open(src) as img:
                wh = img.size
                img.verify()
        except Exception as e:
            raise BridgeError(
                "SEQUENCE_FRAME_CORRUPT",
                "背景第 %d 帧图片读不出来，文件可能坏了：%s\n%s"
                % (index, src, e))
        if size is None:
            size = (wh[1], wh[0])
        elif (wh[1], wh[0]) != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "背景序列帧尺寸不一致：第 %d 帧是 %dx%d，前面的是 "
                "%dx%d。检查背景口接的素材，别混不同尺寸的帧。"
                % (index, wh[0], wh[1], size[1], size[0]))
        if mask_files is not None:
            try:
                with Image.open(mask_files[index]) as img:
                    mask_wh = img.size
                    img.verify()
            except Exception as e:
                raise BridgeError(
                    "SEQUENCE_FRAME_CORRUPT",
                    "效果蒙版第 %d 帧图片读不出来，文件可能坏了：%s\n%s"
                    % (index, mask_files[index], e))
            if mask_wh != (size[1], size[0]):
                raise BridgeError(
                    "SEQUENCE_FRAME_MISMATCH",
                    "效果蒙版尺寸和背景对不上：第 %d 帧蒙版是 %dx%d，"
                    "背景是 %dx%d，没法逐帧限制合成区域。检查蓝口接的"
                    "是不是同一段素材、尺寸是不是一致。"
                    % (index, mask_wh[0], mask_wh[1], size[1], size[0]))
    return size


def do_merge(params):
    params = _merged_params(params)
    operator = params.get("operator", "over")
    if operator not in OPERATORS:
        raise BridgeError("PARAM_INVALID",
                          "合成方式只能是 %s，收到的是：%s"
                          % (" / ".join(OPERATORS), operator))
    gain = _as_float(params, "gain", 1.0, 0.0, 4.0, "前景增益")
    offset_x = _as_int(params, "offset_x", 0, -100000, 100000, "前景横向偏移")
    offset_y = _as_int(params, "offset_y", 0, -100000, 100000, "前景纵向偏移")
    invert_mask = _as_bool(params, "invert_effect_mask", False,
                           "反转效果蒙版开关")
    bg_files = _pattern_files(params, "background_pattern", "背景序列")
    fg_files = _pattern_files(params, "foreground_pattern", "前景序列")
    mask_files = None
    if params.get("effect_mask_pattern"):
        mask_files = _pattern_files(params, "effect_mask_pattern",
                                    "效果蒙版序列")
    legacy_window = params.get("timeline_in") is None \
        and params.get("timeline_out") is None
    if legacy_window:
        # 老调用没有全局范围：先按原口径查三路帧数、帧号完全一致
        # （帧号错位 0000-0002 / 0001-0003 会逐帧配错）。
        if len(bg_files) != len(fg_files):
            raise BridgeError(
                "PARAM_INVALID",
                "背景有 %d 帧、前景有 %d 帧，帧数对不上没法逐帧合成。\n"
                "检查两个口接的是不是同一段素材（Trim/Global 范围对齐）。"
                % (len(bg_files), len(fg_files)))
        if mask_files is not None and len(mask_files) != len(bg_files):
            raise BridgeError(
                "PARAM_INVALID",
                "效果蒙版有 %d 帧，背景有 %d 帧，帧数对不上。"
                % (len(mask_files), len(bg_files)))
        pairs = [("背景序列", bg_files, params.get("background_pattern")),
                 ("前景序列", fg_files, params.get("foreground_pattern"))]
        if mask_files is not None:
            pairs.append(("效果蒙版序列", mask_files,
                          params.get("effect_mask_pattern")))
        _check_frame_numbers_match(pairs)
    # 时间线入/出点：三路各按自己的 origin 切到同一段全局范围，
    # 输出从 0 重新编号（帧号起点由界面记在节点结果的 origin 里）。
    b_start, b_end = route_window(params, bg_files, "background",
                                  "背景序列")
    bg_files = bg_files[b_start:b_end + 1]
    f_start, f_end = route_window(params, fg_files, "foreground",
                                  "前景序列")
    fg_files = fg_files[f_start:f_end + 1]
    if mask_files is not None:
        m_start, m_end = route_window(params, mask_files, "effect_mask",
                                      "效果蒙版序列")
        mask_files = mask_files[m_start:m_end + 1]
    if len(bg_files) != len(fg_files):
        raise BridgeError(
            "PARAM_INVALID",
            "切到时间线范围后，背景 %d 帧、前景 %d 帧，帧数对不上。\n"
            "检查两个口接的是不是同一段素材（Trim/Global 范围对齐）。"
            % (len(bg_files), len(fg_files)))
    if mask_files is not None and len(mask_files) != len(bg_files):
        raise BridgeError(
            "PARAM_INVALID",
            "切到时间线范围后，效果蒙版 %d 帧、背景 %d 帧，帧数对不上。"
            % (len(mask_files), len(bg_files)))
    _check_sequence_contiguous(bg_files, "背景序列",
                               params.get("background_pattern"))
    _check_sequence_contiguous(fg_files, "前景序列",
                               params.get("foreground_pattern"))
    if mask_files is not None:
        _check_sequence_contiguous(mask_files, "效果蒙版序列",
                                   params.get("effect_mask_pattern"))
    out_dir = require_out_dir(params)
    node_id = params.get("node_id", "")
    _check_str(node_id, "节点编号")
    size = _preflight_merge_sizes(bg_files, mask_files)
    prepare_frame_out_dir(
        out_dir, list(bg_files) + list(fg_files) + list(mask_files or []),
        len(bg_files))
    written = []
    _set_partial(out_dir=out_dir, node_id=node_id,
                 written=0, total=len(bg_files))
    try:
        return _merge_frames(params, bg_files, fg_files, mask_files,
                             out_dir, node_id, size, written,
                             operator, gain, offset_x, offset_y,
                             invert_mask)
    except BridgeError as e:
        if e.code == "SEQUENCE_FRAME_MISMATCH":
            for path in written:
                try:
                    os.remove(path)
                except OSError:
                    pass
        raise


def _merge_frames(params, bg_files, fg_files, mask_files, out_dir,
                  node_id, size, written, operator, gain, offset_x,
                  offset_y, invert_mask):
    clipped_total = 0.0
    fg_size = None
    for index in range(len(bg_files)):
        _check_stop("合成")
        bg_rgb, bg_alpha = _read_frame(bg_files[index])
        fg_rgb, fg_alpha = _read_frame(fg_files[index])
        if bg_rgb.shape[:2] != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "背景序列帧尺寸不一致：第 %d 帧是 %dx%d，前面的是 "
                "%dx%d。检查背景口接的素材。"
                % (index, bg_rgb.shape[1], bg_rgb.shape[0],
                   size[1], size[0]))
        # 前景和背景尺寸不同是合成语义（贴画布），但前景自己
        # 中途变尺寸是混入错帧，以前静默接受（第2轮实测）。
        if fg_size is None:
            fg_size = fg_rgb.shape[:2]
        elif fg_rgb.shape[:2] != fg_size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "前景序列帧尺寸不一致：第 %d 帧是 %dx%d，前面的是 "
                "%dx%d。检查前景口接的素材。"
                % (index, fg_rgb.shape[1], fg_rgb.shape[0],
                   fg_size[1], fg_size[0]))
        placed_rgb, placed_alpha = _place(fg_rgb, fg_alpha, size,
                                          offset_x, offset_y)
        out_rgb, out_alpha = composite(bg_rgb, bg_alpha, placed_rgb,
                                       placed_alpha, operator, gain)
        if mask_files is not None:
            mask_rgb, mask_alpha = _read_frame(mask_files[index])
            if mask_rgb.shape[:2] != size:
                raise BridgeError(
                    "SEQUENCE_FRAME_MISMATCH",
                    "效果蒙版尺寸和背景对不上：第 %d 帧蒙版是 %dx%d，"
                    "背景是 %dx%d，没法逐帧限制合成区域。"
                    % (index, mask_rgb.shape[1], mask_rgb.shape[0],
                       size[1], size[0]))
            # RGBA 蒙版用 alpha，纯灰度才用亮度（同色彩节点）。
            weight = mask_alpha if mask_alpha is not None else \
                (mask_rgb @ np.array([0.2126, 0.7152, 0.0722]))
            if invert_mask:
                weight = 1.0 - weight
            weight = np.clip(weight, 0.0, 1.0)[..., None]
            base_alpha = np.ones_like(out_alpha) if bg_alpha is None \
                else np.clip(bg_alpha, 0.0, 1.0)
            # 预乘口径混合：透明区的直通色是垃圾值，不能按直通色
            # 混进来（bg 透明蓝 + fg 不透明红 + 蒙版 0.5 应得
            # (255,0,0,128)，直通混会得紫色半透明）。
            w = weight[..., 0]
            blended_a = base_alpha + (out_alpha - base_alpha) * w
            blended_pre = (bg_rgb * base_alpha[..., None]
                           + (out_rgb * out_alpha[..., None]
                              - bg_rgb * base_alpha[..., None]) * weight)
            safe = np.maximum(blended_a, 1e-6)[..., None]
            merged_rgb = out_rgb
            out_rgb = np.where(blended_a[..., None] > 1e-6,
                               blended_pre / safe, 0.0)
            # 端点精确：蒙版 0 = 纯背景、1 = 纯合成结果。
            out_rgb = np.where(weight <= 0.0, bg_rgb, out_rgb)
            out_rgb = np.where(weight >= 1.0, merged_rgb, out_rgb)
            out_alpha = blended_a
        dest = os.path.join(out_dir, "frame_%04d.png" % index)
        clipped_total += _write_frame(dest, out_rgb, out_alpha)
        written.append(dest)
        _set_partial(out_dir=out_dir, node_id=node_id,
                     written=len(written), total=len(bg_files))
        emit_progress("合成", index + 1, len(bg_files), node_id)
    result = {
        "node_id": node_id, "out_dir": out_dir,
        "frame_count": len(written), "frames": len(written),
        "first_frame": written[0] if written else "",
        "width": size[1] if size else 0, "height": size[0] if size else 0,
        "operator": operator,
        "clipped_ratio": round(
            clipped_total / max(len(written), 1), 6),
        "outputs": build_outputs(node_id, out_dir, {"image": written}),
    }
    _warns = []
    if result["clipped_ratio"] > 0:
        # plus 相加最容易溢出：限幅了必须明说，不能静默截断。
        _warns.append(
            "合成结果有像素超过 1 被限幅（plus 相加溢出最常见），"
            "8 位 PNG 存不下超出的部分；降低 gain 或换合成方式。")
    _unknown = unknown_node_params_warning(params)
    if _unknown:
        _warns.append(_unknown)
    if _warns:
        result["warning"] = " ".join(_warns)
    return result

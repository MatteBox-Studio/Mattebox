# -*- coding: utf-8 -*-
"""边缘收缩/扩张节点（Fusion Erode Dilate 式，fg/alpha 分路）。

输入口：前景 fg（橙，可选）、alpha（绿，可选）、强度图
（黄，可选）、效果蒙版（蓝，可选）。fg 与 alpha 是两条独立
路径：接了哪条出哪条，没接的口不产出、不报错、不造假数据；
两条都没接才报错。
RGB 开关只管 fg 路径，fg 只跟 Amount(Both) 走；A 开关与三个
Amount 管 alpha 路径，顺序叠加：实边 → 虚边 → Both。
强度图接黑白/灰度图，逐像素缩放三个 Amount 各自的位移量
（白=全量、黑=不动、灰=按比例），顺序与钳制不变；fg 只跟
Both，强度对 fg 的 Both 同样生效。不接强度图等价全白，行为与原来一致。效果蒙版管范围
混合，与强度图是两回事，可以同时接。
Amount 单位是图宽分数（同 Fusion），正=扩张、负=收缩。
输出到节点 out_dir：fg_%04d.png / alpha_%04d.png，
只写接了的那条路径，旧的另一条路径残留会被清掉防下游误用。
"""
from __future__ import annotations

import os
import re

import numpy as np

from color_nodes import _merged_params, _read_frame, _write_frame
from common import (
    BridgeError, _as_bool, _as_float, _check_frame_numbers_match,
    _check_sequence_contiguous, _check_str, _expand_pattern, route_window,
    unknown_node_params_warning)
from erode_dilate_math import (
    morph_channel, morph_channel_strength, process_alpha)
from node_outputs import build_outputs, prepare_frame_out_dir, require_out_dir
from task_control import _check_stop, _set_partial, emit_progress

FILTERS = ("box", "linear", "gaussian", "circle")
_LUMA = np.array([0.2126, 0.7152, 0.0722])
_STALE_RE = re.compile(r"^(fg|alpha)_\d+\.png$")


def _optional_files(params, key, label):
    pattern = params.get(key) or ""
    _check_str(pattern, label)
    if not pattern:
        return None
    files = _expand_pattern(pattern)
    if not files:
        raise BridgeError(
            "FILE_NOT_FOUND",
            "%s一帧都找不到：%s\n上游结果可能被删了，重新跑上游节点。"
            % (label, pattern))
    return files


def _amount_pair(params, base, lock_xy, label):
    """读一组 Amount（图宽分数），锁定用 base，解锁用 base_x/base_y。"""
    if lock_xy:
        value = _as_float(params, base, 0.0, -1.0, 1.0, label)
        return value, value
    return (_as_float(params, base + "_x", 0.0, -1.0, 1.0, label + " X"),
            _as_float(params, base + "_y", 0.0, -1.0, 1.0, label + " Y"))


def _clean_stale_outputs(out_dir, input_files):
    """清掉旧 fg_/alpha_ 输出（含上次另一条路径的残留）。

    prepare_frame_out_dir 已用标记文件确认这是节点自己的输出目录；
    这里再逐个核对不覆盖输入文件。
    """
    input_set = {os.path.abspath(p) for p in input_files}
    for name in os.listdir(out_dir):
        if not _STALE_RE.match(name):
            continue
        path = os.path.join(out_dir, name)
        if os.path.abspath(path) in input_set:
            raise BridgeError(
                "PARAM_INVALID",
                "输出目录里有和输入同名的文件（%s），覆盖会毁掉上游"
                "结果。把节点输出目录换个地方再跑。" % name)
        os.remove(path)


def _alpha_of(rgb, alpha):
    """从一帧里取 alpha 值：有 alpha 通道用它，纯图用亮度。"""
    if alpha is not None:
        return np.clip(alpha, 0.0, 1.0)
    return np.clip(rgb @ _LUMA, 0.0, 1.0)


def do_erode_dilate(params):
    params = _merged_params(params)
    shape = params.get("filter", "circle")
    if shape not in FILTERS:
        raise BridgeError(
            "PARAM_INVALID",
            "Filter 形状只能是 %s，收到的是：%s"
            % (" / ".join(FILTERS), shape))
    lock_xy = _as_bool(params, "lock_xy", True, "Lock X/Y 开关")
    channels = [_as_bool(params, "channel_" + name, name == "a",
                         "通道开关 " + name.upper())
                for name in ("r", "g", "b", "a")]
    solid = _amount_pair(params, "amount_solid", lock_xy, "Amount（实边）")
    soft = _amount_pair(params, "amount_soft", lock_xy, "Amount（虚边）")
    both = _amount_pair(params, "amount_both", lock_xy, "Amount（Both）")
    blend = _as_float(params, "blend", 1.0, 0.0, 1.0, "Blend 混合")
    fg_files = _optional_files(params, "fg_pattern", "前景 fg 序列")
    alpha_files = _optional_files(params, "alpha_pattern", "alpha 序列")
    mask_files = _optional_files(params, "effect_mask_pattern",
                                 "效果蒙版序列")
    strength_files = _optional_files(params, "strength_pattern",
                                     "强度图序列")
    if fg_files is None and alpha_files is None:
        raise BridgeError(
            "PARAM_INVALID",
            "fg 和 alpha 两个口都没接：至少接一条路径（只接 alpha "
            "就只出 alpha，只接 fg 就只出 fg），接上并跑上游再来。")
    present = [(label, files, key, port)
               for label, files, key, port in
               (("前景 fg 序列", fg_files, "fg_pattern", "fg"),
                ("alpha 序列", alpha_files, "alpha_pattern", "alpha"),
                ("效果蒙版序列", mask_files, "effect_mask_pattern",
                 "effect_mask"),
                ("强度图序列", strength_files, "strength_pattern",
                 "strength"))
               if files is not None]
    if params.get("timeline_in") is None \
            and params.get("timeline_out") is None:
        # 老调用没有全局范围：先按原口径查各路帧数、帧号完全一致。
        counts = {len(files) for _label, files, _key, _port in present}
        if len(counts) != 1:
            raise BridgeError(
                "PARAM_INVALID",
                "各口帧数对不上：%s。检查接的是不是同一段素材"
                "（Trim/Global 范围对齐）。"
                % "、".join("%s %d 帧" % (label, len(files))
                            for label, files, _key, _port in present))
        _check_frame_numbers_match(
            [(label, files, params.get(key))
             for label, files, key, _port in present])
    # 时间线入/出点：各路按自己的 origin 切到同一段全局范围，
    # 输出从 0 重新编号（帧号起点由界面记在节点结果的 origin 里）。
    sliced = []
    for label, files, key, port in present:
        start, end = route_window(params, files, port, label)
        files = files[start:end + 1]
        _check_sequence_contiguous(files, label, params.get(key))
        sliced.append((label, files, key, port))
    present = sliced
    counts = {len(files) for _label, files, _key, _port in present}
    if len(counts) != 1:
        raise BridgeError(
            "PARAM_INVALID",
            "切到时间线范围后各口帧数对不上：%s。检查接的是不是"
            "同一段素材（Trim/Global 范围对齐）。"
            % "、".join("%s %d 帧" % (label, len(files))
                        for label, files, _key, _port in present))
    by_key = {key: files for _label, files, key, _port in present}
    fg_files = by_key.get("fg_pattern")
    alpha_files = by_key.get("alpha_pattern")
    mask_files = by_key.get("effect_mask_pattern")
    strength_files = by_key.get("strength_pattern")
    frame_count = len(present[0][1])
    out_dir = require_out_dir(params)
    node_id = params.get("node_id", "")
    _check_str(node_id, "节点编号")
    all_inputs = [path for _l, files, _k, _p in present
                  for path in files]
    prepare_frame_out_dir(out_dir, all_inputs, frame_count)
    _clean_stale_outputs(out_dir, all_inputs)
    written = {"fg": [], "alpha": []}
    _set_partial(out_dir=out_dir, node_id=node_id, written=0,
                 total=frame_count)
    size = None
    for index in range(frame_count):
        _check_stop("边缘收缩/扩张")
        frames = {}
        for label, files, key, _port in present:
            rgb, alpha = _read_frame(files[index])
            if size is None:
                size = rgb.shape[:2]
            elif rgb.shape[:2] != size:
                raise BridgeError(
                    "SEQUENCE_FRAME_MISMATCH",
                    "%s第 %d 帧是 %dx%d，和前面定的 %dx%d 对不上。"
                    "fg、alpha、强度图、效果蒙版必须同尺寸，检查接线和素材。"
                    % (label, index, rgb.shape[1], rgb.shape[0],
                       size[1], size[0]))
            frames[key] = (rgb, alpha)
        width = size[1]
        strength = None
        if strength_files is not None:
            # 强度图按亮度取：黑白图通常带不透明 alpha 通道，
            # 按 alpha 取会全白；alpha 口的灰图亮度即 alpha 值。
            strength_rgb, _strength_alpha = frames["strength_pattern"]
            strength = np.clip(strength_rgb @ _LUMA, 0.0, 1.0)
        weight = blend
        if mask_files is not None:
            mask_rgb, mask_alpha = frames["effect_mask_pattern"]
            weight = blend * _alpha_of(mask_rgb, mask_alpha)
        if fg_files is not None:
            fg_rgb, fg_alpha = frames["fg_pattern"]
            out_rgb = fg_rgb.copy()
            both_px = (both[0] * width, both[1] * width)
            for channel in range(3):
                if channels[channel] and both_px != (0.0, 0.0):
                    if strength is None:
                        out_rgb[..., channel] = morph_channel(
                            fg_rgb[..., channel], both_px[0],
                            both_px[1], shape)
                    else:
                        out_rgb[..., channel] = morph_channel_strength(
                            fg_rgb[..., channel], both_px[0],
                            both_px[1], shape, strength)
            if isinstance(weight, np.ndarray):
                out_rgb = fg_rgb + weight[..., None] * (out_rgb - fg_rgb)
            elif weight != 1.0:
                out_rgb = fg_rgb + weight * (out_rgb - fg_rgb)
            dest = os.path.join(out_dir, "fg_%04d.png" % index)
            _write_frame(dest, np.clip(out_rgb, 0.0, 1.0), fg_alpha)
            written["fg"].append(dest)
        if alpha_files is not None:
            alpha_rgb, alpha_chan = frames["alpha_pattern"]
            alpha_in = _alpha_of(alpha_rgb, alpha_chan)
            if channels[3]:
                alpha_out = process_alpha(
                    alpha_in,
                    (solid[0] * width, solid[1] * width),
                    (soft[0] * width, soft[1] * width),
                    (both[0] * width, both[1] * width), shape,
                    strength=strength)
            else:
                alpha_out = alpha_in
            if isinstance(weight, np.ndarray):
                alpha_out = alpha_in + weight * (alpha_out - alpha_in)
            elif weight != 1.0:
                alpha_out = alpha_in + weight * (alpha_out - alpha_in)
            dest = os.path.join(out_dir, "alpha_%04d.png" % index)
            gray = np.repeat(np.clip(alpha_out, 0.0, 1.0)[..., None],
                             3, axis=2)
            _write_frame(dest, gray, None)
            written["alpha"].append(dest)
        _set_partial(out_dir=out_dir, node_id=node_id,
                     written=index + 1, total=frame_count)
        emit_progress("边缘收缩/扩张", index + 1, frame_count, node_id)
    routes = {name: files for name, files in written.items() if files}
    result = {
        "node_id": node_id, "out_dir": out_dir,
        "frame_count": frame_count, "frames": frame_count,
        "first_frame": (written["alpha"] or written["fg"])[0],
        "width": size[1], "height": size[0],
        "outputs": build_outputs(node_id, out_dir, routes),
    }
    warning = unknown_node_params_warning(params)
    if warning:
        result["warnings"] = [warning]
    return result

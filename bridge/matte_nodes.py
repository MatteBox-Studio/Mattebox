# -*- coding: utf-8 -*-
"""Primitive Fusion-style masks and clean-plate generation."""
from __future__ import annotations

import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageChops
import cv2

from common import (
    BridgeError, _as_bool, _as_float, _as_int, _check_str,
    _expand_pattern, route_window)
from node_outputs import build_outputs, prepare_frame_out_dir, require_out_dir
from task_control import _check_stop, _set_partial, emit_progress

SHAPES = {"polygon", "ellipse", "rectangle"}


def _points(params, width, height):
    raw = params.get("points", [])
    if not isinstance(raw, list) or len(raw) < 3:
        raise BridgeError("PARAM_INVALID", "Polygon 至少需要 3 个顶点。")
    result = []
    for item in raw:
        if not isinstance(item, (list, tuple)) or len(item) != 2:
            raise BridgeError("PARAM_INVALID", "Polygon 顶点必须是 [x, y] 坐标。")
        try:
            x, y = float(item[0]), float(item[1])
        except (TypeError, ValueError):
            raise BridgeError("PARAM_INVALID", "Polygon 顶点坐标必须是数字。")
        if not np.isfinite(x) or not np.isfinite(y):
            raise BridgeError("PARAM_INVALID", "Polygon 顶点坐标不能是无穷或 NaN。")
        # 点位以图像像素为单位，便于与 Viewer 绘制坐标一致。
        result.append((x, y))
    return result


def _polygon_nonzero(points, width, height):
    """Fill Method = Non Zero Winding：按绕数非零判定内部。

    PIL 的 ImageDraw.polygon 只做奇偶规则（同向重叠的两圈会在重叠区
    挖空），所以自交/重叠的路径改用像素中心求绕数，再按行填区间。
    """
    mask = np.zeros((height, width), dtype=np.uint8)
    if len(points) < 3:
        return Image.fromarray(mask)
    centers = np.arange(height, dtype=np.float64) + 0.5
    rows, columns, directions = [], [], []
    for index, (x0, y0) in enumerate(points):
        x1, y1 = points[(index + 1) % len(points)]
        if y0 == y1:
            continue
        low, high = (y0, y1) if y0 < y1 else (y1, y0)
        # 半开区间 [low, high)：顶点正好落在像素中心上也只算一次
        hit = np.nonzero((centers >= low) & (centers < high))[0]
        if hit.size == 0:
            continue
        y = centers[hit]
        rows.append(hit)
        columns.append(x0 + (y - y0) * (x1 - x0) / (y1 - y0))
        directions.append(np.full(hit.size, 1 if y1 > y0 else -1,
                                  dtype=np.int32))
    if not rows:
        return Image.fromarray(mask)
    row = np.concatenate(rows)
    x = np.concatenate(columns)
    direction = np.concatenate(directions)
    order = np.lexsort((x, row))
    row, x, direction = row[order], x[order], direction[order]
    prefix = np.cumsum(direction)
    first = np.flatnonzero(np.r_[True, row[1:] != row[:-1]])
    counts = np.diff(np.r_[first, row.size])
    offset = np.repeat(prefix[first] - direction[first], counts)
    before = prefix - direction - offset
    after = before + direction
    enters = (before == 0) & (after != 0)
    leaves = (before != 0) & (after == 0)
    if not np.array_equal(row[enters], row[leaves]):
        # 退化路径理论上不会走到这里；退回奇偶规则，至少不产出坏蒙版
        fallback = Image.new("L", (width, height), 0)
        ImageDraw.Draw(fallback).polygon(points, fill=255)
        return fallback
    delta = np.zeros((height, width + 1), dtype=np.int32)
    start_x = np.clip(np.ceil(x[enters] - 0.5).astype(np.int64), 0, width)
    end_x = np.clip(np.ceil(x[leaves] - 0.5).astype(np.int64), 0, width)
    np.add.at(delta, (row[enters], start_x), 1)
    np.add.at(delta, (row[leaves], end_x), -1)
    mask[np.cumsum(delta[:, :width], axis=1) > 0] = 255
    return Image.fromarray(mask)


def _mask_frame(kind, params, width, height):
    image = Image.new("L", (width, height), 0)
    draw = ImageDraw.Draw(image)
    cx = _as_float(params, "center_x", 0.5, 0.0, 1.0, "中心 X") * width
    cy = _as_float(params, "center_y", 0.5, 0.0, 1.0, "中心 Y") * height
    w = _as_float(params, "width", 0.5, 0.0, 2.0, "宽度") * width
    h = _as_float(params, "height", 0.5, 0.0, 2.0, "高度") * height
    angle = _as_float(params, "angle", 0.0, -360.0, 360.0, "旋转角度")
    if kind == "polygon":
        points = _points(params, width, height)
        fill_method = params.get("fill_method", "alternate")
        if fill_method == "non_zero":
            image = _polygon_nonzero(points, width, height)
        elif fill_method == "alternate":
            draw.polygon(points, fill=255)
        else:
            raise BridgeError(
                "PARAM_INVALID",
                "未知的 Polygon 填充规则：%s（可选 alternate / non_zero）"
                % fill_method)
    else:
        box = (cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2)
        if kind == "ellipse":
            draw.ellipse(box, fill=255)
        else:
            radius = _as_float(params, "corner_radius", 0.0, 0.0, 1.0,
                               "圆角半径") * min(w, h) / 2
            draw.rounded_rectangle(box, radius=radius, fill=255)
        if angle:
            image = image.rotate(angle, resample=Image.BICUBIC,
                                 center=(cx, cy), fillcolor=0)
    solid = _as_bool(params, "solid", True, "实心")
    if not solid:
        border = _as_float(params, "border_width", 2.0, 0.0, 4096.0,
                           "边框宽度")
        if border <= 0:
            image = Image.new("L", (width, height), 0)
        else:
            inner = image.filter(ImageFilter.MinFilter(
                max(3, int(border // 2) * 2 + 1)))
            image = ImageChops.subtract(image, inner)
    softness = _as_float(params, "soft_edge", 0.0, 0.0, 512.0, "柔化边缘")
    if softness:
        filter_kind = params.get("filter", "gaussian")
        if filter_kind == "box":
            image = image.filter(ImageFilter.BoxBlur(softness))
        elif filter_kind == "bartlett":
            image = image.filter(ImageFilter.BoxBlur(softness / 2))
            image = image.filter(ImageFilter.BoxBlur(softness / 2))
        elif filter_kind == "multi_box":
            passes = _as_int(params, "num_passes", 3, 1, 16, "滤镜遍数")
            for _ in range(passes):
                image = image.filter(ImageFilter.BoxBlur(softness / passes))
        elif filter_kind == "gaussian":
            image = image.filter(ImageFilter.GaussianBlur(softness))
        else:
            raise BridgeError("PARAM_INVALID", "未知的遮罩滤镜类型：%s" % filter_kind)
    level = _as_float(params, "level", 1.0, 0.0, 1.0, "蒙版强度")
    if level != 1:
        image = image.point(lambda value: round(value * level))
    if _as_bool(params, "invert", False, "反转蒙版"):
        image = ImageChops.invert(image)
    return image


def _mask_node(kind, params):
    if kind not in SHAPES:
        raise BridgeError("METHOD_UNKNOWN", "蒙版节点类型不认识：%s" % kind)
    width = _as_int(params, "width_px", 1920, 1, 16384, "画布宽度")
    height = _as_int(params, "height_px", 1080, 1, 16384, "画布高度")
    frame_count = _as_int(params, "frame_count", 1, 1, 200000, "输出帧数")
    effect_files = _sequence({"input_pattern": params["effect_mask_pattern"]},
                             "input_pattern", "效果蒙版序列") \
        if params.get("effect_mask_pattern") else []
    if effect_files and len(effect_files) not in (1, frame_count):
        raise BridgeError("PARAM_INVALID", "效果蒙版帧数须为 1 或与输出帧数一致。")
    out_dir = require_out_dir(params)
    prepare_frame_out_dir(out_dir, effect_files, frame_count)
    # 形状参数不随帧变化：算一次底图，逐帧只叠效果蒙版再存盘。
    # 以前每帧重算一遍多边形/柔化，长片输出会白白多花 N 倍时间。
    base_mask = _mask_frame(kind, params, width, height)
    files = []
    for index in range(frame_count):
        _check_stop("蒙版生成")
        path = os.path.join(out_dir, "frame_%04d.png" % index)
        mask = base_mask
        if effect_files:
            effect = Image.open(effect_files[0 if len(effect_files) == 1 else index]).convert("L")
            if effect.size != (width, height):
                raise BridgeError("SEQUENCE_FRAME_MISMATCH", "效果蒙版尺寸与形状画布不一致。")
            mode = params.get("paint_mode", "multiply")
            operations = {
                "merge": lambda a, b: Image.fromarray(np.uint8(np.clip(
                    np.asarray(a, dtype=np.float32)
                    + np.asarray(b, dtype=np.float32)
                    * (255.0 - np.asarray(a, dtype=np.float32)) / 255.0,
                    0, 255))),
                "add": ImageChops.add,
                "subtract": ImageChops.subtract,
                "minimum": ImageChops.darker,
                "maximum": ImageChops.lighter,
                "average": ImageChops.blend,
                "multiply": ImageChops.multiply,
                "replace": lambda _a, b: b.copy(),
                "invert": lambda a, b: ImageChops.invert(a),
                "copy": lambda _a, b: b.copy(),
                "ignore": lambda a, _b: a.copy(),
            }
            op = operations.get(mode)
            if op is None:
                raise BridgeError("PARAM_INVALID", "未知的遮罩组合方式：%s" % mode)
            mask = op(mask, effect, 0.5) if mode == "average" else op(mask, effect)
        mask.save(path)
        files.append(path)
        _set_partial(out_dir=out_dir, frames_written=index + 1)
        emit_progress("蒙版生成", index + 1, frame_count,
                      node_id=params.get("node_id", ""))
    return {"mask": files, "outputs": build_outputs(
        params.get("node_id", ""), out_dir, {"mask": files})}


def do_polygon_mask(params):
    return _mask_node("polygon", params)


def do_ellipse_mask(params):
    return _mask_node("ellipse", params)


def do_rectangle_mask(params):
    return _mask_node("rectangle", params)


def _sequence(params, key, label):
    pattern = params.get(key, "")
    _check_str(pattern, label)
    files = _expand_pattern(pattern) if pattern else []
    if not files:
        raise BridgeError("FILE_NOT_FOUND", "%s没有可用帧，先连接并运行上游节点。" % label)
    return files


def _grow(mask, radius):
    radius = int(round(radius))
    if radius <= 0:
        return mask
    size = radius * 2 + 1
    return mask.filter(ImageFilter.MaxFilter(size))


def _shrink(mask, radius):
    radius = int(round(radius))
    if radius <= 0:
        return mask
    return mask.filter(ImageFilter.MinFilter(radius * 2 + 1))


def do_clean_plate(params):
    """Build a screen-color reference plate with transparent subject regions.

    This follows Fusion's Color/Ranges workflow but uses an explicit sampled RGB
    color and distance threshold so the operation remains reproducible offline.
    """
    image_pattern = params.get("image_pattern") or ""
    image_files = _sequence({"input_pattern": image_pattern}, "input_pattern", "素材序列")
    files = image_files
    mask_files = []
    if params.get("garbage_pattern"):
        mask_files = _sequence({"input_pattern": params["garbage_pattern"]},
                               "input_pattern", "垃圾蒙版序列")
    effect_files = []
    if params.get("effect_mask_pattern"):
        effect_files = _sequence({"input_pattern": params["effect_mask_pattern"]},
                                 "input_pattern", "效果蒙版序列")
    start, end = route_window(params, files, "image", "素材序列")
    files = files[start:end + 1]
    if len(mask_files) > 1:
        mask_start, mask_end = route_window(
            params, mask_files, "garbage_mask", "垃圾蒙版序列")
        mask_files = mask_files[mask_start:mask_end + 1]
    if len(effect_files) > 1:
        effect_start, effect_end = route_window(
            params, effect_files, "effect_mask", "效果蒙版序列")
        effect_files = effect_files[effect_start:effect_end + 1]
    if not files:
        raise BridgeError("PARAM_INVALID", "时间线范围内没有素材帧。")
    if mask_files and len(mask_files) not in (1, len(files)):
        raise BridgeError("PARAM_INVALID", "垃圾蒙版帧数须为 1 或与素材帧数一致。")
    if effect_files and len(effect_files) not in (1, len(files)):
        raise BridgeError("PARAM_INVALID", "效果蒙版帧数须为 1 或与素材帧数一致。")
    samples = params.get("sample_colors", [[0, 255, 0]])
    if not isinstance(samples, list) or not samples:
        raise BridgeError("PARAM_INVALID", "请在 sample_colors 里提供至少一个幕布取样颜色。")
    try:
        colors = np.asarray(samples, dtype=np.float32)
    except (TypeError, ValueError):
        raise BridgeError("PARAM_INVALID", "幕布取样颜色须为 RGB 数组。")
    if colors.ndim != 2 or colors.shape[1] != 3 or not np.isfinite(colors).all():
        raise BridgeError("PARAM_INVALID", "幕布取样颜色格式应为 [[R,G,B], ...]。")
    colors = np.clip(colors, 0, 255)
    method = params.get("method", "color")
    if method not in ("color", "ranges"):
        raise BridgeError("PARAM_INVALID", "Clean Plate 方法只能是 Color 或 Ranges。")
    threshold = _as_float(params, "threshold", 42.0, 0.0, 441.7, "幕色阈值")
    erode = _as_float(params, "erode", 1.0, 0.0, 128.0, "腐蚀")
    grow = _as_float(params, "grow_edges", 32.0, 0.0, 512.0, "扩边")
    crop = _as_int(params, "crop", 0, 0, 8192, "边缘裁切")
    fill = _as_bool(params, "fill", True, "填补孔洞")
    invert = _as_bool(params, "garbage_invert", False, "反转垃圾蒙版")
    time_mode = params.get("time_mode", "sequence")
    if time_mode not in ("sequence", "hold_frame"):
        raise BridgeError("PARAM_INVALID", "时间模式只能是 Sequence 或 Hold Frame。")
    out_dir = require_out_dir(params)
    input_files = list(files) + mask_files + effect_files
    prepare_frame_out_dir(out_dir, input_files, len(files))
    outputs = []
    held = None
    for index, path in enumerate(files):
        _check_stop("Clean Plate 生成")
        frame = np.asarray(Image.open(path).convert("RGB"), dtype=np.uint8)
        dist = np.min(np.sqrt(np.sum((frame[..., None, :] - colors[None, None, ...]) ** 2,
                                     axis=3)), axis=2)
        screen = np.clip(1.0 - dist / max(threshold, 1e-6), 0.0, 1.0)
        if method == "ranges":
            # Ranges mode retains a wider chroma transition for uneven screens.
            screen = np.clip((screen - 0.12) / 0.76, 0.0, 1.0)
        # Pixels unlike the sampled screen are the foreground to remove from
        # the reference plate. Threshold transitions stay antialiased.
        subject = Image.fromarray(np.uint8((1.0 - screen) * 255), "L")
        if mask_files:
            m = Image.open(mask_files[0 if len(mask_files) == 1 else index]).convert("L")
            if m.size != (frame.shape[1], frame.shape[0]):
                raise BridgeError("SEQUENCE_FRAME_MISMATCH", "垃圾蒙版尺寸与素材不一致。")
            # Garbage matte excludes those pixels from plate reconstruction.
            garbage = ImageChops.invert(m) if invert else m
            subject = ImageChops.multiply(subject, ImageChops.invert(garbage))
        if effect_files:
            m = Image.open(effect_files[0 if len(effect_files) == 1 else index]).convert("L")
            if m.size != (frame.shape[1], frame.shape[0]):
                raise BridgeError("SEQUENCE_FRAME_MISMATCH", "效果蒙版尺寸与素材不一致。")
            subject = ImageChops.multiply(subject, m)
        subject = _shrink(subject, erode)
        if crop:
            mask_arr = np.asarray(subject).copy()
            mask_arr[:crop, :] = 0; mask_arr[-crop:, :] = 0
            mask_arr[:, :crop] = 0; mask_arr[:, -crop:] = 0
            subject = Image.fromarray(mask_arr)
        subject = _grow(subject, grow)
        subject_mask = np.asarray(subject, dtype=np.uint8)
        subject_mask = np.where(subject_mask >= 16, 255, 0).astype(np.uint8)
        if fill and time_mode == "hold_frame":
            if held is None:
                held = cv2.inpaint(frame, subject_mask, max(1.0, grow),
                                   cv2.INPAINT_TELEA)
            plate_array = held.copy()
        elif fill:
            plate_array = cv2.inpaint(frame, subject_mask, max(1.0, grow),
                                      cv2.INPAINT_TELEA)
        else:
            plate_array = frame.copy()
        if effect_files:
            effect = Image.open(effect_files[0 if len(effect_files) == 1 else index]).convert("L")
            if effect.size != (frame.shape[1], frame.shape[0]):
                raise BridgeError("SEQUENCE_FRAME_MISMATCH", "效果蒙版尺寸与素材不一致。")
            alpha = np.asarray(effect, dtype=np.float32)[..., None] / 255.0
            plate_array = np.uint8(np.clip(
                frame.astype(np.float32) * (1.0 - alpha)
                + plate_array.astype(np.float32) * alpha, 0, 255))
        plate = Image.fromarray(plate_array, "RGB")
        dest = os.path.join(out_dir, "frame_%04d.png" % index)
        plate.save(dest)
        outputs.append(dest)
        _set_partial(out_dir=out_dir, frames_written=index + 1)
        emit_progress("Clean Plate", index + 1, len(files),
                      node_id=params.get("node_id", ""))
    return {"files": outputs, "image": outputs,
            "outputs": build_outputs(params.get("node_id", ""), out_dir,
                                      {"image": outputs})}

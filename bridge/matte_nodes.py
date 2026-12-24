# -*- coding: utf-8 -*-
"""Primitive Fusion-style masks and clean-plate generation."""
from __future__ import annotations

import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageChops
import cv2

from common import (
    BridgeError, _as_bool, _as_float, _as_int, _check_str,
    _expand_pattern, _merged_node_params, input_origin, route_window,
    unknown_node_params_warning)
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


# ---- Clean Plate / Delta Keyer 共用小工具（delta_keyer.py 也用） ----

# RGB 立方体对角线长：颜色距离归一化分母（255*sqrt(3)）。
_RGB_DIAGONAL = 441.6729559300637


def _optional_sequence(params, key, label):
    """可选输入口：没接（空 pattern）回 []，接了但找不到帧中文报错。"""
    pattern = params.get(key) or ""
    _check_str(pattern, label)
    if not pattern:
        return []
    return _sequence({"input_pattern": pattern}, "input_pattern", label)


def _windowed(params, files, port, label):
    """按时间线窗口切一路序列；单帧（广播口）不切。"""
    if len(files) <= 1:
        return files
    start, end = route_window(params, files, port, label)
    return files[start:end + 1]


def _check_broadcast_count(files, frame_count, label):
    if files and len(files) not in (1, frame_count):
        raise BridgeError(
            "PARAM_INVALID",
            "%s帧数须为 1 或与素材帧数一致（%s %d 帧，素材 %d 帧）。"
            "检查接的是不是同一段素材。" % (label, label, len(files),
                                            frame_count))


def _pick(files, index):
    """广播口取帧：1 帧全段复用，多帧逐帧对应。"""
    return files[0 if len(files) == 1 else index]


def _bg_color(params):
    """背景色（幕布色）0..255 三通道。

    新参数 bg_r/bg_g/bg_b（吸管写入）；一个都没给时退回旧
    sample_colors 的第一个取样色；都没有默认纯绿 (0,255,0)。
    """
    if not any(key in params for key in ("bg_r", "bg_g", "bg_b")) \
            and params.get("sample_colors") is not None:
        samples = params.get("sample_colors")
        if not isinstance(samples, list) or not samples:
            raise BridgeError(
                "PARAM_INVALID",
                "请在 sample_colors 里提供至少一个幕布取样颜色，"
                "或改用 bg_r/bg_g/bg_b 给背景色。")
        try:
            colors = np.asarray(samples, dtype=np.float64)
        except (TypeError, ValueError):
            raise BridgeError("PARAM_INVALID", "幕布取样颜色须为 RGB 数组。")
        if colors.ndim != 2 or colors.shape[1] != 3 \
                or not np.isfinite(colors).all():
            raise BridgeError(
                "PARAM_INVALID", "幕布取样颜色格式应为 [[R,G,B], ...]。")
        return np.clip(colors[0], 0.0, 255.0)
    return np.array([
        _as_float(params, "bg_r", 0.0, 0.0, 255.0, "背景色 R"),
        _as_float(params, "bg_g", 255.0, 0.0, 255.0, "背景色 G"),
        _as_float(params, "bg_b", 0.0, 0.0, 255.0, "背景色 B"),
    ], dtype=np.float64)


def _threshold_pair(params, low_key, high_key, low_default, high_default,
                    label):
    """Matte Threshold 低/高对：低必须不大于高，相等=硬边。"""
    low = _as_float(params, low_key, low_default, 0.0, 1.0, label + "低")
    high = _as_float(params, high_key, high_default, 0.0, 1.0, label + "高")
    if low > high:
        raise BridgeError(
            "PARAM_INVALID",
            "%s低（%s）不能大于高（%s）：低=非幕布界、高=幕布界，"
            "把两个值调顺再跑。" % (label, low, high))
    return low, high


# 第二轮（2026-12-20）判据换差分尺后阈值重标定：score 是
# 差分比开方×色度相似（见 _screen_score），纯幕布=1、主体≈0，
# 默认低/高 0.25/0.55。第一轮默认 0.55/0.85 是欧氏距离口径，
# 旧工程里存着这对值时界面层迁移会换成新默认（graph_model）。
SCREEN_THRESHOLD_LOW = 0.25
SCREEN_THRESHOLD_HIGH = 0.55


def _clean_plate_thresholds(params):
    """清洁板阈值：新 threshold_low/high 优先；都没给时用旧
    threshold（颜色距离）粗换算到差分口径，high=1。"""
    if "threshold_low" not in params and "threshold_high" not in params \
            and "threshold" in params:
        threshold = _as_float(params, "threshold", 42.0, 0.0,
                              _RGB_DIAGONAL, "幕色阈值")
        return max(0.0, 1.0 - threshold / _RGB_DIAGONAL), 1.0
    return _threshold_pair(params, "threshold_low", "threshold_high",
                           SCREEN_THRESHOLD_LOW, SCREEN_THRESHOLD_HIGH,
                           "Matte Threshold（幕布阈值）")


def _range_box(params):
    """累积色度范围（Ranges/Pre-Matte 框选累积，M7）。

    range_sampled 开且六个 min/max 齐全才生效，回
    (lo, hi) 两个长度 3 的色度数组（rgb 按总和归一的比例）；
    没取样回 None，判据退回单点背景色（旧工程等价行为）。"""
    if not _as_bool(params, "range_sampled", False, "已累积范围取样"):
        return None
    keys = ("range_min_r", "range_min_g", "range_min_b",
            "range_max_r", "range_max_g", "range_max_b")
    if not all(key in params for key in keys):
        return None
    values = [_as_float(params, key, 0.0, 0.0, 1.0, "色度范围")
              for key in keys]
    lo = np.array(values[:3], dtype=np.float64)
    hi = np.array(values[3:], dtype=np.float64)
    if np.any(hi < lo):
        raise BridgeError(
            "PARAM_INVALID",
            "色度范围 max 小于 min，范围数据坏了。点「重置范围」"
            "清空后重新框选幕布取样。")
    return lo, hi


def _smoothstep(low, high, value):
    """score → matte：低于 low=0、高于 high=1、中间平滑渐变。"""
    if high <= low:
        return (value >= low).astype(np.float64)
    t = np.clip((value - low) / (high - low), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def _screen_score(frame, bg, method, range_width, range_box=None):
    """幕布相似度 score 0..1（1=就是幕布）。

    frame/bg 都是 0..255。第二轮换差分尺（M1）：第一轮 Color
    用 RGB 欧氏距离，默认阈值下离取样色 132/441 内的木板/
    肤色/裤子全算幕布留在底板上，暗幕布反而挖洞——判据本身
    错。Fusion Color 是差分法，和 DK 同一把尺：主通道优势量
    e=主通道-另两通道均值，score 主项 = sqrt(e(像素)/e(bg))
    （开方让暗幕布不至于掉到阈值下），再乘色度相似因子
    exp(-(色度距离/0.45)^2) 挡青色这类 e 大但色相不对的。
    木板/肤色/灰衣 e≤0 直接 0，暗绿幕布 e 比例对仍认。
    ranges 方法按色度范围：有累积范围（range_box）时算色度
    到范围盒的距离，盒内=1、盒外按 range_width 衰减；没有
    累积时退回单点色度距离（旧工程行为）。
    """
    frame = frame.astype(np.float64)
    chroma = frame / np.maximum(frame.sum(axis=2, keepdims=True), 1e-6)
    if method == "ranges":
        tolerance = max(range_width, 1e-6) * np.sqrt(2.0)
        if range_box is not None:
            lo, hi = range_box
            outside = np.maximum(np.maximum(lo - chroma, chroma - hi), 0.0)
            dist = np.sqrt(np.sum(outside ** 2, axis=2))
        else:
            bg_chroma = bg / max(float(bg.sum()), 1e-6)
            dist = np.sqrt(np.sum((chroma - bg_chroma) ** 2, axis=2))
        return np.clip(1.0 - dist / tolerance, 0.0, 1.0)
    screen = int(np.argmax(bg))
    others = [c for c in range(3) if c != screen]
    excess = frame[..., screen] \
        - 0.5 * (frame[..., others[0]] + frame[..., others[1]])
    bg_excess = float(bg[screen]
                      - 0.5 * (bg[others[0]] + bg[others[1]]))
    if bg_excess <= 1.0:
        # 背景色太灰：差分尺没标尺，score 全 0 让上层报错/警告，
        # 不假装认得出幕布。
        return np.zeros(frame.shape[:2], dtype=np.float64)
    ratio = np.clip(excess / bg_excess, 0.0, 1.0)
    bg_chroma = bg / max(float(bg.sum()), 1e-6)
    chroma_dist = np.sqrt(np.sum((chroma - bg_chroma) ** 2, axis=2))
    hue_factor = np.exp(-((chroma_dist / 0.45) ** 2))
    return np.clip(np.sqrt(ratio) * hue_factor, 0.0, 1.0)


def _load_mask(path, size, label):
    """读一张蒙版 → float64 0..1（白=1）。size=(宽,高)，对不上中文报错。"""
    with Image.open(path) as image:
        if image.size != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "%s尺寸是 %dx%d，和素材 %dx%d 对不上。"
                "蒙版必须和素材同尺寸，检查接线和素材。"
                % (label, image.size[0], image.size[1], size[0], size[1]))
        return np.asarray(image.convert("L"), dtype=np.float64) / 255.0


def _expand_binary(mask, radius):
    """二值区按欧氏半径扩张（等价圆盘 dilate，距离变换算，
    大半径也不慢）。mask: bool 数组。"""
    radius = int(round(radius))
    if radius <= 0 or not mask.any():
        return mask
    # distanceTransform 算每个像素到最近 0 像素的距离：
    # 把主体设成 0，距离 <= 半径的像素就是扩张后的主体。
    src = np.where(mask, 0, 255).astype(np.uint8)
    dist = cv2.distanceTransform(src, cv2.DIST_L2, 5)
    return dist <= radius


def _inpaint_plate(frame, subject_mask, grow):
    """inpaint 填补主体孔洞，半径=grow 封顶 64px。

    全分辨率大半径 inpaint 极慢（1080p 半径 32 实测 23 秒，
    单帧预览没法用）。长边超过 960 的大图改在降采样图上算
    （等效半径不变、只合成孔洞区，孔洞外原图一像素不动）：
    底板本来就是平滑幕布，降采样填补和全分辨率结果差几个
    灰阶，速度快几十倍。小图仍全分辨率算。
    """
    radius = max(1.0, min(float(grow), 64.0))
    mask = np.where(subject_mask, 255, 0).astype(np.uint8)
    if not subject_mask.any():
        return frame.copy()
    long_edge = max(frame.shape[:2])
    scale = 1.0
    if long_edge > 960:
        scale = min(1.0, 1920.0 / long_edge)
        if radius > 12.0:
            scale = min(scale, 12.0 / radius)
    if scale >= 0.99:
        return cv2.inpaint(frame, mask, radius, cv2.INPAINT_TELEA)
    small = cv2.resize(frame, None, fx=scale, fy=scale,
                       interpolation=cv2.INTER_AREA)
    small_mask = cv2.resize(mask, None, fx=scale, fy=scale,
                            interpolation=cv2.INTER_NEAREST)
    # 降采样会把主体边缘色混进孔洞外一圈小像素，不盖住的话
    # inpaint 会把主体色传播进填补区（实测中心偏红 30 灰阶）。
    small_mask = cv2.dilate(
        small_mask, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (5, 5)))
    filled = cv2.inpaint(small, small_mask,
                         max(1.0, radius * scale), cv2.INPAINT_TELEA)
    up = cv2.resize(filled, (frame.shape[1], frame.shape[0]),
                    interpolation=cv2.INTER_LINEAR)
    plate = frame.copy()
    plate[subject_mask] = up[subject_mask]
    return plate


def _grow_fill_plate(frame, subject_mask, grow, fill):
    """Grow/Fill 按手册分工填洞（M4），回 (plate_rgb, valid)。

    Grow=幕布色向洞内传播的距离（像素）：离幕布 ≤grow 的主体
    像素被周围幕布色填上；Fill 开=剩下的洞也兜底填满，关=
    剩余洞留透明（valid=0），DK 接板时该处回退全局标尺，
    不再拿假颜色当参考。valid 是底板有效性（输出 alpha）：
    幕布区与已填区=1，未填洞=0。第一轮 Grow 只是 inpaint
    半径且 Fill 开时全洞无条件填满，滑杆 64 以上没反应。
    """
    valid = ~subject_mask
    if not subject_mask.any():
        return frame.copy(), valid
    if fill:
        fill_mask = subject_mask
    elif grow > 0:
        # 主体像素到最近幕布像素的距离 ≤ grow 才传播得到。
        src = np.where(subject_mask, 255, 0).astype(np.uint8)
        dist = cv2.distanceTransform(src, cv2.DIST_L2, 5)
        fill_mask = subject_mask & (dist <= float(grow))
    else:
        fill_mask = np.zeros_like(subject_mask)
    plate = frame.copy()
    if fill_mask.any():
        # inpaint 半径只决定取样邻域，传播距离已由 fill_mask 定；
        # 洞全填时半径按 grow 走（封顶在 _inpaint_plate 里）。
        radius = grow if fill else min(max(grow, 1.0), 32.0)
        plate = _inpaint_plate(frame, fill_mask, radius)
        valid = valid | fill_mask
    return plate, valid


def do_clean_plate(params):
    """Clean Plate（清洁板）：把主体从素材里去掉，生成幕布底板。

    按 Fusion Clean Plate 的 Color/Ranges 工作流反着抠：识别
    幕布（Color=差分法、Ranges=色度范围，可框选累积），非
    幕布区=要填的洞；Erode 收缩幕布区吃边缘残影；Grow 按
    距离传播幕布色、Fill 兜底填满剩余洞（关 Fill 时剩余洞
    输出透明）。输出 RGBA：alpha=底板有效性（1=真幕布/已填，
    0=未填洞/裁切排除区/效果蒙版黑区），DK 用它做安全网。
    garbage 白=排除区强制填补；effect 白=用底板、黑=保留
    原图（该处 alpha=0 明说无效，DK 不会拿主体色当标尺）；
    crop 区排除（alpha=0，界线羽化），不再平填纯色造台阶。
    view_mode=pre_matte 输出识别灰度（含 garbage/crop 口径，
    与最终底板一致；effect 门控不进识别图）。
    time_mode=hold_frame 时 hold_frame 是时间线全局帧号，
    预览切到哪帧底板都定格那一帧（M3）；越界中文报错。
    """
    params = _merged_node_params(params)
    # 界面专用开关（锁定取样），桥不读它，但要认这个键不报错。
    _as_bool(params, "lock_picking", False, "Lock Picking（锁定取样）")
    method = params.get("method", "color")
    if method not in ("color", "ranges"):
        raise BridgeError(
            "PARAM_INVALID",
            "Clean Plate 方法只能是 Color 或 Ranges，收到的是：%s" % method)
    view_mode = params.get("view_mode", "plate")
    if view_mode not in ("plate", "pre_matte"):
        raise BridgeError(
            "PARAM_INVALID",
            "Clean Plate 视图只能是 plate（底板）或 pre_matte"
            "（预蒙版），收到的是：%s" % view_mode)
    time_mode = params.get("time_mode", "sequence")
    if time_mode not in ("sequence", "hold_frame"):
        raise BridgeError(
            "PARAM_INVALID",
            "时间模式只能是 Sequence 或 Hold Frame，收到的是：%s"
            % time_mode)
    bg = _bg_color(params)
    threshold_low, threshold_high = _clean_plate_thresholds(params)
    range_width = _as_float(params, "range_width", 0.12, 0.0, 1.0,
                            "Ranges 色度范围宽窄")
    if method == "ranges" and range_width <= 0:
        raise BridgeError(
            "PARAM_INVALID",
            "Ranges 范围宽度是 0：色度范围收成一条线，全图都会"
            "被判主体。把范围宽度调大（默认 0.12）再跑。")
    range_box = _range_box(params)
    erode = _as_float(params, "erode", 1.0, 0.0, 128.0,
                      "Erode（收缩幕布识别区）")
    grow = _as_float(params, "grow_edges", 32.0, 0.0, 512.0,
                     "Grow Edges（填补传播距离）")
    fill = _as_bool(params, "fill", True, "Fill（填补孔洞）")
    garbage_invert = _as_bool(params, "garbage_invert", False,
                              "反转垃圾蒙版")
    # 四边裁切：旧 crop 单值作四边兜底，新 crop_* 单独给就覆盖对应边。
    crop_all = _as_int(params, "crop", 0, 0, 8192, "边缘裁切")
    crop_left = _as_int(params, "crop_left", crop_all, 0, 8192, "左裁切")
    crop_bottom = _as_int(params, "crop_bottom", crop_all, 0, 8192, "下裁切")
    crop_right = _as_int(params, "crop_right", crop_all, 0, 8192, "右裁切")
    crop_top = _as_int(params, "crop_top", crop_all, 0, 8192, "上裁切")
    hold_frame = _as_int(params, "hold_frame", 0, 0, 200000,
                         "Hold Frame（定格帧）")

    image_pattern = params.get("image_pattern") or ""
    _check_str(image_pattern, "素材序列")
    # 全段文件留着：Hold 要取窗口外的定格帧（预览窗口只有
    # 当前一帧时也不能把定格帧切掉，M3）。输出窗口另算。
    all_files = _sequence({"input_pattern": image_pattern},
                          "input_pattern", "素材序列")
    garbage_all = _optional_sequence(params, "garbage_pattern",
                                     "垃圾蒙版序列")
    effect_all = _optional_sequence(params, "effect_mask_pattern",
                                    "效果蒙版序列")
    origin = input_origin(params, "image")
    if len(all_files) <= 1:
        win_start, win_end = 0, len(all_files) - 1
    else:
        win_start, win_end = route_window(params, all_files, "image",
                                          "素材序列")
    frame_count = win_end - win_start + 1
    if frame_count <= 0:
        raise BridgeError("PARAM_INVALID", "时间线范围内没有素材帧。")
    for label, seq in (("垃圾蒙版", garbage_all),
                       ("效果蒙版", effect_all)):
        if seq and len(seq) not in (1, len(all_files)) \
                and len(seq) not in (1, frame_count):
            raise BridgeError(
                "PARAM_INVALID",
                "%s帧数须为 1 或与素材帧数一致（%s %d 帧，素材 "
                "%d 帧）。检查接的是不是同一段素材。"
                % (label, label, len(seq), len(all_files)))

    def mask_at(seq, port, global_frame, size, label):
        """按全局帧号取一路蒙版；1 帧广播，全段长按 origin 对齐，
        窗口长按窗口下标对齐。"""
        if not seq:
            return None
        if len(seq) == 1:
            path = seq[0]
        elif len(seq) == len(all_files):
            index = global_frame - input_origin(params, port)
            if index < 0 or index >= len(seq):
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s在第 %d 帧没有对应的蒙版帧（蒙版范围第 "
                    "%d–%d 帧）。检查蒙版接的是不是同一段素材。"
                    % (label, global_frame,
                       input_origin(params, port),
                       input_origin(params, port) + len(seq) - 1))
            path = seq[index]
        else:
            path = seq[min(global_frame - origin - win_start,
                           len(seq) - 1)]
        return _load_mask(path, size, label)

    warnings = []
    screen = int(np.argmax(bg))
    others = [c for c in range(3) if c != screen]
    dominance = float(bg[screen] - 0.5 * (bg[others[0]] + bg[others[1]]))
    if method == "color" and dominance < 8.0:
        warnings.append(
            "注意：背景色太灰（主导通道只高 %.0f/255），Color "
            "差分识别没标尺，底板多半认不出幕布。重新用吸管在"
            "幕布上取色。" % dominance)
    if view_mode != "plate":
        warnings.append(
            "注意：清洁板当前是幕布识别（Pre-Matte）视图，输出"
            "是灰度识别图不是底板；接 DK/导出前切回 Plate。")
    unknown = unknown_node_params_warning(params)
    if unknown:
        warnings.append(unknown)

    out_dir = require_out_dir(params)
    prepare_frame_out_dir(
        out_dir, all_files + garbage_all + effect_all, frame_count)
    node_id = params.get("node_id", "")
    _check_str(node_id, "节点编号")

    def build_plate(global_frame, frame_override=None):
        """算全局第 global_frame 帧的底板，回 (frame, plate_rgba)。
        frame_override：单帧预览时定格帧不在预览窗口里，runner
        传 hold_source 桥按原片源取那一帧（M3 GUI 实测补）。"""
        if frame_override is not None:
            frame = frame_override
        else:
            index = global_frame - origin
            with Image.open(all_files[index]) as image:
                frame = np.asarray(image.convert("RGB"), dtype=np.uint8)
        height, width = frame.shape[:2]
        if crop_left + crop_right >= width \
                or crop_top + crop_bottom >= height:
            raise BridgeError(
                "PARAM_INVALID",
                "裁切四边把画面裁没了（左+右 %d ≥ 宽 %d，或"
                "上+下 %d ≥ 高 %d）。把裁切调小再跑。"
                % (crop_left + crop_right, width,
                   crop_top + crop_bottom, height))
        score = _screen_score(frame, bg, method, range_width, range_box)
        matte = _smoothstep(threshold_low, threshold_high, score)
        garbage = mask_at(garbage_all, "garbage_mask", global_frame,
                          (width, height), "垃圾蒙版")
        if garbage is not None:
            if garbage_invert:
                garbage = 1.0 - garbage
            # garbage 白=排除区：强制当主体填补，不留在底板上。
            matte = np.minimum(matte, 1.0 - garbage)
        # crop 排除区在识别图里就是黑（无效），口径与底板一致。
        keep = np.ones((height, width), dtype=bool)
        if crop_left or crop_bottom or crop_right or crop_top:
            keep[:crop_top, :] = False
            keep[height - crop_bottom:, :] = False
            keep[:, :crop_left] = False
            keep[:, width - crop_right:] = False
        if view_mode == "pre_matte":
            gray = np.uint8(np.clip(np.round(
                matte * keep * 255.0), 0, 255))
            rgba = np.dstack([gray, gray, gray,
                              np.full_like(gray, 255)])
            return frame, rgba
        subject = 1.0 - matte
        # erode 收缩幕布识别区 = 扩张主体，吃掉边缘半透明/溢色带。
        subject_mask = _expand_binary(subject >= 0.5, erode)
        subject_mask |= ~keep
        plate, valid = _grow_fill_plate(frame, subject_mask, grow, fill)
        # crop 界线羽化：排除区边缘 valid 渐变，DK 标尺不跳变出缝。
        alpha = valid.astype(np.float64)
        if crop_left or crop_bottom or crop_right or crop_top:
            feather = cv2.GaussianBlur(
                keep.astype(np.float32), (0, 0), sigmaX=1.2)
            alpha = np.minimum(alpha, feather.astype(np.float64))
            # 排除区 RGB 仍填背景色方便看，但 alpha=0 明说无效。
            plate[~keep] = np.uint8(np.clip(np.round(bg), 0, 255))
        rgba = np.dstack([
            plate,
            np.uint8(np.clip(np.round(alpha * 255.0), 0, 255))])
        return frame, rgba

    held_rgba = None
    if time_mode == "hold_frame" and view_mode == "plate":
        if origin <= hold_frame < origin + len(all_files):
            _held_frame, held_rgba = build_plate(hold_frame)
        elif isinstance(params.get("hold_source"), dict) \
                and params["hold_source"]:
            # 单帧预览窗口只有当前帧：按原片源取定格帧。
            from source_video import Reader
            source = params["hold_source"]
            source_origin = int(source.get("origin", 0))
            total = int(source.get("frame_count", 0))
            if hold_frame < source_origin or \
                    (total and hold_frame >= source_origin + total):
                raise BridgeError(
                    "PARAM_INVALID",
                    "Hold Frame 定格帧是第 %d 帧，不在素材范围第 "
                    "%d–%d 帧内。把定格帧号改到素材范围内（全局"
                    "帧号，从 0 数）再跑。"
                    % (hold_frame, source_origin,
                       source_origin + max(total, 1) - 1))
            reader = Reader(source)
            try:
                held = reader.image(hold_frame - source_origin)
            finally:
                reader.close()
            held_frame = np.asarray(
                held.convert("RGB"), dtype=np.uint8)
            _held_frame, held_rgba = build_plate(
                hold_frame, frame_override=held_frame)
        else:
            raise BridgeError(
                "PARAM_INVALID",
                "Hold Frame 定格帧是第 %d 帧，不在素材范围第 "
                "%d–%d 帧内。把定格帧号改到素材范围内（全局帧号，"
                "从 0 数）再跑。"
                % (hold_frame, origin, origin + len(all_files) - 1))

    outputs = []
    size = None
    hole_ratios = []
    for out_index in range(frame_count):
        _check_stop("Clean Plate 生成")
        global_frame = origin + win_start + out_index
        if held_rgba is not None:
            with Image.open(all_files[win_start + out_index]) as image:
                frame = np.asarray(image.convert("RGB"), dtype=np.uint8)
            if frame.shape[:2] != held_rgba.shape[:2]:
                raise BridgeError(
                    "SEQUENCE_FRAME_MISMATCH",
                    "素材第 %d 帧是 %dx%d，和定格帧的 %dx%d 对不上。"
                    "同一段素材必须同尺寸，检查素材。"
                    % (global_frame, frame.shape[1], frame.shape[0],
                       held_rgba.shape[1], held_rgba.shape[0]))
            rgba = held_rgba.copy()
        else:
            frame, rgba = build_plate(global_frame)
        height, width = frame.shape[:2]
        if size is None:
            size = (width, height)
        elif (width, height) != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "素材第 %d 帧是 %dx%d，和第一帧 %dx%d 对不上。"
                "同一段素材必须同尺寸，检查素材。"
                % (global_frame, width, height, size[0], size[1]))
        if effect_all and view_mode != "pre_matte":
            effect = mask_at(effect_all, "effect_mask", global_frame,
                             (width, height), "效果蒙版")
            # effect 黑=保留原图且底板无效（alpha 乘 effect）：
            # 主体留在板上时 DK 能看出这块不能当标尺。
            rgb = frame.astype(np.float64) * (1.0 - effect[..., None]) \
                + rgba[..., :3].astype(np.float64) * effect[..., None]
            alpha = rgba[..., 3].astype(np.float64) / 255.0 * effect
            rgba = np.dstack([
                np.uint8(np.clip(np.round(rgb), 0, 255)),
                np.uint8(np.clip(np.round(alpha * 255.0), 0, 255))])
        if view_mode == "plate":
            hole_ratios.append(
                float((rgba[..., 3] < 128).mean()))
        dest = os.path.join(out_dir, "frame_%04d.png" % out_index)
        Image.fromarray(rgba, "RGBA").save(dest)
        outputs.append(dest)
        _set_partial(out_dir=out_dir, frames_written=out_index + 1)
        emit_progress("Clean Plate", out_index + 1, frame_count,
                      node_id=node_id)
    if hole_ratios and max(hole_ratios) > 0.02:
        warnings.append(
            "注意：底板有 %.0f%% 区域没填满/被排除（透明洞），"
            "DK 在这些区域回退全局背景色标尺。想填满就开 Fill"
            "或加大 Grow Edges；洞太大先检查幕布识别阈值。"
            % (max(hole_ratios) * 100.0))
    result = {"files": outputs, "image": outputs,
              "node_id": node_id, "out_dir": out_dir,
              "frame_count": len(outputs), "frames": len(outputs),
              "first_frame": outputs[0],
              "width": size[0], "height": size[1],
              "outputs": build_outputs(node_id, out_dir,
                                       {"image": outputs})}
    if warnings:
        result["warnings"] = warnings
    return result

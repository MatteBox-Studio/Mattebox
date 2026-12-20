# -*- coding: utf-8 -*-
"""Roto 画笔笔触：校验、提示点采样、分段所有权、精修笔遮罩与指纹。

笔触是纯数据（存进工程参数 strokes）：
  {"id":"s1","frame":37,"kind":"fg|bg|refine","radius":24,
   "points":[[x,y],...]}
本文件只管“笔触 → 每帧提示/遮罩/缓存指纹”，不调用任何模型、不读写输出帧。
"""
from __future__ import annotations

import hashlib
import json
import math
import os

from common import BridgeError

KINDS = ("fg", "bg", "refine", "refine_erase")
MODEL_ALIASES = {
    "sam2.1": "sam2.1_hiera_base_plus",
    "sam2": "sam2.1_hiera_base_plus",
    "sam2.1_hiera_base_plus": "sam2.1_hiera_base_plus",
    "sam3.1": "sam3.1",
    "sam3": "sam3.1",
    "matanyone": "matanyone2",
    "matanyone2": "matanyone2",
}
ROTO_MODELS = ("sam2.1_hiera_base_plus", "sam3.1", "matanyone2")
PREVIEW_MODEL_FOR = {
    "sam2.1_hiera_base_plus": "sam2.1_hiera_base_plus",
    "sam3.1": "sam3.1",
    "matanyone2": "sam2.1_hiera_base_plus",
}


def normalize_model(value):
    """主模型名归一：界面/老工程/简称都落到三档映射之一。"""
    if not isinstance(value, str) or not value.strip():
        return "sam2.1_hiera_base_plus"
    key = value.strip()
    if key not in MODEL_ALIASES:
        raise BridgeError(
            "PARAM_INVALID",
            "Roto 画笔模型只能是 SAM2.1（sam2.1_hiera_base_plus）、"
            "SAM3.1（sam3.1）或 MatAnyone（matanyone2），收到的是：%r。"
            % (value,))
    return MODEL_ALIASES[key]


def parse_strokes(raw):
    """strokes 参数（JSON 数组或 JSON 字符串）→ 规范化笔触列表。"""
    if raw is None or raw == "":
        return []
    if isinstance(raw, str):
        try:
            raw = json.loads(raw)
        except ValueError as exc:
            raise BridgeError(
                "PARAM_INVALID", "笔触数据 strokes 不是合法 JSON：%s" % exc) from exc
    if not isinstance(raw, list):
        raise BridgeError(
            "PARAM_INVALID",
            "笔触数据 strokes 必须是列表，收到的是：%s。"
            % type(raw).__name__)
    if len(raw) > 5000:
        raise BridgeError("PARAM_INVALID", "笔触太多了（%d 笔），上限 5000 笔。" % len(raw))
    result = []
    seen = set()
    for index, item in enumerate(raw):
        where = "第 %d 笔笔触" % (index + 1)
        if not isinstance(item, dict):
            raise BridgeError("PARAM_INVALID", "%s必须是对象。" % where)
        frame = item.get("frame")
        if isinstance(frame, bool) or not isinstance(frame, int):
            if isinstance(frame, float) and frame.is_integer():
                frame = int(frame)
            else:
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s的 frame 必须是整数帧号，收到的是：%r。" % (where, frame))
        if frame < 0:
            raise BridgeError("PARAM_INVALID", "%s的帧号不能是负数：%d。" % (where, frame))
        kind = item.get("kind")
        if kind not in KINDS:
            raise BridgeError(
                "PARAM_INVALID",
                "%s的 kind 只能是 fg（前景）、bg（背景）、refine（精修）"
                "或 refine_erase（精修擦除），收到的是：%r。" % (where, kind))
        radius = item.get("radius", 24)
        if isinstance(radius, bool) or not isinstance(radius, (int, float)):
            raise BridgeError("PARAM_INVALID", "%s的半径必须是数字。" % where)
        if not math.isfinite(float(radius)) or not 1 <= float(radius) <= 500:
            raise BridgeError(
                "PARAM_INVALID",
                "%s的半径超出范围：%r（只能是 1 到 500 像素）。" % (where, radius))
        radius = int(round(float(radius)))
        raw_points = item.get("points")
        if not isinstance(raw_points, list) or not raw_points:
            raise BridgeError("PARAM_INVALID", "%s没有轨迹点 points。" % where)
        if len(raw_points) > 5000:
            raise BridgeError("PARAM_INVALID", "%s的轨迹点太多（上限 5000）。" % where)
        points = []
        for p_index, pt in enumerate(raw_points):
            if (not isinstance(pt, (list, tuple)) or len(pt) != 2
                    or isinstance(pt[0], bool) or isinstance(pt[1], bool)):
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s第 %d 个点不是 [x, y]：%r。" % (where, p_index + 1, pt))
            try:
                x, y = float(pt[0]), float(pt[1])
            except (TypeError, ValueError, OverflowError):
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s第 %d 个点不是数字：%r。" % (where, p_index + 1, pt))
            if not (math.isfinite(x) and math.isfinite(y)):
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s第 %d 个点不是有限数字：%r。" % (where, p_index + 1, pt))
            points.append([round(x, 2), round(y, 2)])
        stroke_id = item.get("id")
        if not isinstance(stroke_id, str) or not stroke_id.strip():
            stroke_id = "s%d" % (index + 1)
        stroke_id = stroke_id.strip()[:64]
        while stroke_id in seen:
            stroke_id += "_"
        seen.add(stroke_id)
        result.append({"id": stroke_id, "frame": frame, "kind": kind,
                       "radius": radius, "points": points})
    return result


def strokes_at(strokes, frame, kinds=None):
    return [s for s in strokes
            if s["frame"] == frame and (kinds is None or s["kind"] in kinds)]


def _sample_polyline(points, step):
    """沿轨迹按步长采样，保留首尾点；圆点笔触返回单点。"""
    pts = [(float(p[0]), float(p[1])) for p in points]
    if len(pts) == 1:
        return pts
    out = [pts[0]]
    step = max(1.0, float(step))
    carry = 0.0
    for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
        dist = math.hypot(x1 - x0, y1 - y0)
        if dist <= 1e-6:
            continue
        pos = step - carry
        while pos <= dist:
            t = pos / dist
            out.append((x0 + (x1 - x0) * t, y0 + (y1 - y0) * t))
            pos += step
        carry = (carry + dist) % step
    if math.hypot(out[-1][0] - pts[-1][0], out[-1][1] - pts[-1][1]) > 0.5:
        out.append(pts[-1])
    return out


def sample_prompt(stroke, width, height, max_points=None):
    """一笔 → 采样后的正/负提示点（每个点 [x, y]，标签 1/0）。

    SAM 点提示不是越多越好：fat_mis 第 25 帧实测，前景 7 点 coverage
    0.192，加 2 个背景点 0.190，加 3 个背景点就掉到 0.124 并斑驳多洞，
    15 个背景点掉到 0.099。所以每笔限点：前景最多 8 个、背景最多
    2 个，沿轨迹均匀抽。
    """
    if max_points is None:
        max_points = 8 if stroke["kind"] == "fg" else 2
    step = max(4.0, float(stroke["radius"]) * 1.0)
    raw = _sample_polyline(stroke["points"], step)
    if len(raw) > max_points:
        stride = (len(raw) - 1) / float(max_points - 1)
        raw = [raw[min(len(raw) - 1, int(round(i * stride)))]
               for i in range(max_points)]
    label = 1 if stroke["kind"] == "fg" else 0
    out, labels = [], []
    w = max(1, int(width))
    h = max(1, int(height))
    last = None
    for x, y in raw:
        x = min(max(0.0, x), w - 1.0)
        y = min(max(0.0, y), h - 1.0)
        if last is not None and math.hypot(x - last[0], y - last[1]) < 0.5:
            continue
        last = (x, y)
        out.append([round(x, 2), round(y, 2)])
        labels.append(label)
    if not out:
        x = min(max(0.0, float(stroke["points"][0][0])), w - 1.0)
        y = min(max(0.0, float(stroke["points"][0][1])), h - 1.0)
        out, labels = [[round(x, 2), round(y, 2)]], [label]
    return out, labels


# 同帧提示点全局上限（多笔累加也封顶）。fat_mis 实测：前景 7-8 点
# 稳定，背景点从 2 个加到 3 个未限额时 coverage 0.192→0.124 斑驳
# 多洞——问题不在单笔限点（每笔 bg≤2），在多笔累加无上限且点位
# 重复/远离主体边缘。全局限额后多画背景笔只会换掉更差的点，
# 不会把主体打烂。
FG_PROMPT_CAP = 8
BG_PROMPT_CAP = 3


def _dedupe_points(points):
    """同标签近重复点只留最后一个（后画的笔是最新意图）。"""
    kept = []
    for pt in reversed(points):
        if any(math.hypot(pt[0] - q[0], pt[1] - q[1]) < 8.0 for q in kept):
            continue
        kept.append(pt)
    kept.reverse()
    return kept


def _farthest_pick(candidates, cap, score=None):
    """贪心最远点采样：先取 score 最高（或离质心最近），再逐个取
    离已选点最远的，保证点位摊开不扎堆。"""
    if len(candidates) <= cap:
        return list(candidates)
    if score is not None:
        first = max(range(len(candidates)), key=lambda i: score[i])
    else:
        cx = sum(c[0] for c in candidates) / len(candidates)
        cy = sum(c[1] for c in candidates) / len(candidates)
        first = min(range(len(candidates)),
                    key=lambda i: math.hypot(candidates[i][0] - cx,
                                             candidates[i][1] - cy))
    selected = [candidates[first]]
    rest = [c for i, c in enumerate(candidates) if i != first]
    while len(selected) < cap and rest:
        def key(pt):
            return min(math.hypot(pt[0] - s[0], pt[1] - s[1])
                       for s in selected)
        nxt = max(rest, key=key)
        selected.append(nxt)
        rest.remove(nxt)
    return selected


def cap_prompt_points(points, labels):
    """同帧全部提示点 → 全局限额后的 (points, labels)。

    前景最多 8 个（摊开覆盖主体）；背景最多 3 个，优先保留离前景
    点远且彼此摊开的：fat_mis 实测（2026-12-18）贴近主体的负点
    会在肩/颈打洞，远而摊开的负点主体实心；若背景点全画在贴着
    主体的 unwanted 物体上，其中最远的几个仍落在该物体上。
    """
    fg = _dedupe_points([p for p, l in zip(points, labels) if l == 1])
    bg = _dedupe_points([p for p, l in zip(points, labels) if l == 0])
    fg = _farthest_pick(fg, FG_PROMPT_CAP)
    if fg and len(bg) > BG_PROMPT_CAP:
        # 离前景越远分越高；贪心时再叠加彼此距离，避免三点扎一处。
        def far_score(pt):
            return min(math.hypot(pt[0] - f[0], pt[1] - f[1]) for f in fg)
        first = max(bg, key=far_score)
        selected = [first]
        rest = [c for c in bg if c is not first]
        while len(selected) < BG_PROMPT_CAP and rest:
            def key(pt):
                spread = min(math.hypot(pt[0] - s[0], pt[1] - s[1])
                             for s in selected)
                return spread + 0.5 * far_score(pt)
            nxt = max(rest, key=key)
            selected.append(nxt)
            rest.remove(nxt)
        bg = selected
    else:
        bg = _farthest_pick(bg, BG_PROMPT_CAP)
    return fg + bg, [1] * len(fg) + [0] * len(bg)


def bg_candidate_points(strokes, frame, width, height, fg_points):
    """背景笔 → 贪心试加的候选负点（后画的笔优先）。

    每笔只取一个代表点：采样点里离前景点最近的那个（最贴近
    用户想剔除的区域）。候选按后画优先排序，逐个试加验收，
    验收不过的点直接不用——多画背景笔不会再把主体打斑驳。
    """
    candidates = []
    for stroke in reversed(strokes_at(strokes, frame, ("bg",))):
        pts, _labs = sample_prompt(stroke, width, height)
        if not pts:
            continue
        if fg_points:
            cand = min(pts, key=lambda p: min(
                (p[0] - f[0]) ** 2 + (p[1] - f[1]) ** 2 for f in fg_points))
        else:
            cand = pts[len(pts) // 2]
        if any(math.hypot(cand[0] - q[0], cand[1] - q[1]) < 8.0
               for q in candidates):
            continue
        candidates.append(cand)
    return candidates


def bg_trial_accepted(prev_mask, new_mask, candidate, baseline_area, width):
    """试加一个背景点后是否接受（防斑驳验收）。

    fat_mis 第 31 帧实测：6 笔背景笔按旧策略选 3 点，主体
    coverage 19.3%→17.7%、肩臂脸边粉色斑点洞；逐个试加时
    毒点一次删掉主体面积 2.5% 以上，好点只删 1.2% 以内。
    判据：增量删除 ≤ 基准主体面积 1.2% 直接接受；删除量大
    但集中在候选点附近（局部纠错，如压掉多选物体）也接受，
    前提是远处删除 ≤ 0.8%。远处大面积删除 = 打洞，拒绝。
    """
    import numpy as np
    prev = np.asarray(prev_mask, dtype=bool)
    new = np.asarray(new_mask, dtype=bool)
    if prev.shape != new.shape or baseline_area <= 0:
        return False
    removed = prev & ~new
    removed_count = int(removed.sum())
    if removed_count <= 0.012 * baseline_area:
        return True
    ys, xs = np.where(removed)
    radius = max(160.0, 0.135 * float(width or 1920))
    dist = np.hypot(xs - float(candidate[0]), ys - float(candidate[1]))
    far = int((dist > radius).sum())
    local_frac = 1.0 - far / max(1, removed_count)
    return local_frac >= 0.7 and far <= 0.008 * baseline_area


def prompt_points_for_frame(strokes, frame, width, height):
    """某一帧所有前景/背景笔触 → 全局限额后的 (points, labels)。"""
    points, labels = [], []
    for stroke in strokes_at(strokes, frame, ("fg", "bg")):
        pts, labs = sample_prompt(stroke, width, height)
        points.extend(pts)
        labels.extend(labs)
    return cap_prompt_points(points, labels)


def raw_prompt_count(strokes, frame, width, height):
    """限额前的原始提示点数（状态栏警告/日志用）。"""
    total = 0
    for stroke in strokes_at(strokes, frame, ("fg", "bg")):
        pts, _labs = sample_prompt(stroke, width, height)
        total += len(pts)
    return total


def seed_prompt_points(mask_bool, avoid_points=(), max_points=8):
    """已有传播 mask → 内部前景提示点（bg-only 修正锚点的种子）。

    在 mask 深内部（距轮廓远）取摊开的点，并避开背景笔点附近——
    这样 SAM 以「旧主体内部 + 新负点」重新分割，等于在旧结果上
    做 AE 式 Alt 修正，而不是从零猜主体。
    """
    import cv2
    import numpy as np
    mask = np.asarray(mask_bool, dtype=bool)
    if not mask.any():
        return []
    dist = cv2.distanceTransform(mask.astype(np.uint8), cv2.DIST_L2, 5)
    h, w = mask.shape
    step = max(8, int(min(w, h) / 48))
    candidates = []
    for y in range(step // 2, h, step):
        for x in range(step // 2, w, step):
            if dist[y, x] < 10.0:
                continue
            if any(math.hypot(x - ax, y - ay) < 48.0
                   for ax, ay in avoid_points):
                continue
            candidates.append(([float(x), float(y)], float(dist[y, x])))
    if not candidates:
        y, x = np.unravel_index(int(np.argmax(dist)), dist.shape)
        return [[float(x), float(y)]]
    # 先取最深的点，再最远点采样摊开（深度作小权重，避免全贴边）。
    first = max(candidates, key=lambda c: c[1])
    selected = [first]
    rest = [c for c in candidates if c is not first]
    while len(selected) < max_points and rest:
        def key(c):
            spread = min(math.hypot(c[0][0] - s[0][0], c[0][1] - s[0][1])
                         for s in selected)
            return spread + 0.25 * c[1]
        nxt = max(rest, key=key)
        selected.append(nxt)
        rest.remove(nxt)
    return [c[0] for c in selected]


def has_positive(points, labels):
    return any(lab == 1 for lab in labels)


def anchor_frames(strokes, start, end):
    """范围内带前景/背景笔触的锚点帧（升序去重）。"""
    return sorted({s["frame"] for s in strokes
                   if s["kind"] in ("fg", "bg") and start <= s["frame"] <= end})


def plan_segments(strokes, start, end, direction="both", base_frame=None):
    """按锚点切传播段。

    每个锚点独立缓存一次传播（不受后续修正笔影响），返回：
      base_frame, segments=[{anchor, lo, hi, cache_lo, cache_hi, range}],
      owner=[(lo,hi,anchor)]（按顺序覆盖，未覆盖帧不属于任何段）。
    语义：
      - both：锚点 k 拥有 [anchor_k, anchor_{k+1}-1]，第一个锚点向前
        补齐 [start, anchor_0-1]；缓存每次从锚点在 [start,end] 双向传播。
      - forward：只从基准帧向片尾传播，基准帧之前的帧输出空 alpha。
      - backward：只从基准帧向片头传播，基准帧之后的帧输出空 alpha；
        每笔修正只拥有 [上一个锚点+1, 本锚点]（更靠近片头的段）。
    """
    if direction not in ("both", "forward", "backward"):
        raise BridgeError(
            "PARAM_INVALID",
            "传播方向只能是双向（both）/ 向前（forward）/ 向后（backward），"
            "收到的是：%r。" % (direction,))
    anchors = anchor_frames(strokes, start, end)
    if not anchors:
        raise BridgeError(
            "PARAM_INVALID",
            "时间线范围（第 %d–%d 帧）里没有前景/背景笔触：先在画面主体上"
            "画一笔前景笔再运行。" % (start, end))
    fg_frames = {s["frame"] for s in strokes
                 if s["kind"] == "fg" and start <= s["frame"] <= end}
    if not fg_frames:
        raise BridgeError(
            "PARAM_INVALID",
            "只有背景笔、没有前景笔：先在主体上画一笔前景笔定基准帧，"
            "传播之后才能在问题帧只画背景笔修正。")
    # 只背景笔帧可以作修正锚点（AE 标准纠错动作）：以最近前景锚点
    # 段传播到该帧的 mask 为种子，背景点作负提示重新分割。
    ordered_by_draw = []
    for stroke in strokes:
        if stroke["kind"] == "fg" and start <= stroke["frame"] <= end:
            if stroke["frame"] not in ordered_by_draw:
                ordered_by_draw.append(stroke["frame"])
    base = ordered_by_draw[0]
    if isinstance(base_frame, int) and not isinstance(base_frame, bool) \
            and base_frame in fg_frames:
        base = base_frame
    segments = []
    owner = []
    if direction == "forward":
        used = [a for a in anchors if a >= base]
        for index, anchor in enumerate(used):
            hi = (used[index + 1] - 1) if index + 1 < len(used) else end
            lo = anchor
            if lo > hi:
                continue
            segments.append({"anchor": anchor, "lo": lo, "hi": hi,
                             "cache_lo": lo, "cache_hi": hi,
                             "range": [lo, hi]})
            owner.append((lo, hi, anchor))
    elif direction == "backward":
        used = [a for a in anchors if a <= base]
        for index, anchor in enumerate(used):
            lo = start if index == 0 else used[index - 1] + 1
            hi = anchor
            if lo > hi:
                continue
            segments.append({"anchor": anchor, "lo": lo, "hi": hi,
                             "cache_lo": lo, "cache_hi": hi,
                             "range": [lo, hi]})
            owner.append((lo, hi, anchor))
    else:
        used = anchors
        for index, anchor in enumerate(used):
            lo = start if index == 0 else anchor
            hi = (used[index + 1] - 1) if index + 1 < len(used) else end
            if lo > hi:
                continue
            segments.append({"anchor": anchor, "lo": lo, "hi": hi,
                             "cache_lo": lo, "cache_hi": hi,
                             "range": [lo, hi]})
            owner.append((lo, hi, anchor))
    if not segments:
        raise BridgeError("PARAM_INVALID", "没有可传播的段，检查笔触帧号与时间线范围。")
    # 标注只背景笔段与其种子段；种子段缓存范围扩到修正帧，
    # 这样种子 mask 一定算得出来（所有权 lo/hi 不变）。
    by_anchor = {s["anchor"]: s for s in segments}
    for seg in segments:
        seg["bg_only"] = seg["anchor"] not in fg_frames
        seg["seed_anchor"] = None
        if not seg["bg_only"]:
            continue
        fg_used = [a for a in by_anchor if a in fg_frames]
        if not fg_used:
            raise BridgeError(
                "PARAM_INVALID",
                "第 %d 帧只有背景笔，但传播范围内没有可作种子的前景锚点："
                "先画一笔前景笔并传播，再来修正。" % seg["anchor"])
        seed = min(fg_used,
                   key=lambda a: (abs(a - seg["anchor"]),
                                  0 if a < seg["anchor"] else 1))
        seg["seed_anchor"] = seed
        seed_seg = by_anchor[seed]
        seed_seg["cache_lo"] = min(seed_seg["cache_lo"], seg["anchor"])
        seed_seg["cache_hi"] = max(seed_seg["cache_hi"], seg["anchor"])
    return {"base_frame": base, "anchors": anchors, "segments": segments,
            "owner": owner}


def owner_for(plan, frame):
    for lo, hi, anchor in plan["owner"]:
        if lo <= frame <= hi:
            return anchor
    return None


def segment_range_for(plan, anchor):
    for seg in plan["segments"]:
        if seg["anchor"] == anchor:
            return seg["lo"], seg["hi"]
    return None, None


def canonical(obj):
    return json.dumps(obj, ensure_ascii=False, sort_keys=True,
                      separators=(",", ":"))


def strokes_fingerprint(strokes, kinds=("fg", "bg")):
    items = []
    for s in strokes:
        if s["kind"] not in kinds:
            continue
        items.append({"frame": s["frame"], "kind": s["kind"],
                      "radius": s["radius"], "points": s["points"]})
    return hashlib.sha1(canonical(items).encode("utf-8")).hexdigest()[:16]


def sha1_of(value):
    if isinstance(value, bytes):
        data = value
    elif isinstance(value, str):
        data = value.encode("utf-8")
    else:
        data = canonical(value).encode("utf-8")
    return hashlib.sha1(data).hexdigest()


def refine_strokes_for_range(strokes, lo, hi):
    return [s for s in strokes
            if s["kind"] in ("refine", "refine_erase")
            and lo <= s["frame"] <= hi]


def _draw_stroke_alpha(points, radius, width, height):
    """一笔轨迹 → 二值 uint8 覆盖图（0/255）。"""
    import cv2
    import numpy as np
    mask = np.zeros((height, width), dtype=np.uint8)
    pts = [(int(round(p[0])), int(round(p[1]))) for p in points]
    r = max(1, int(radius))
    if len(pts) == 1:
        cv2.circle(mask, pts[0], r, 255, -1, lineType=cv2.LINE_AA)
    else:
        for p0, p1 in zip(pts, pts[1:]):
            cv2.line(mask, p0, p1, 255, thickness=r * 2 + 1,
                     lineType=cv2.LINE_AA)
        for p in (pts[0], pts[-1]):
            cv2.circle(mask, p, r, 255, -1, lineType=cv2.LINE_AA)
    return mask


def make_refine_overlay(strokes, width, height):
    """精修笔触 → RGBA uint8 覆盖层：透明底、灰 128（强制 trimap 未知带）。

    refine_erase（精修工具 Alt 擦除）从精修区域里扣除，与落笔顺序
    无关：先并全部精修笔、再减全部擦除笔。擦掉的区域不再进灰带，
    窄带合并也不再作用，等于那块没画过精修。
    """
    import numpy as np
    region = np.zeros((height, width), dtype=np.uint8)
    erase = np.zeros((height, width), dtype=np.uint8)
    for stroke in strokes:
        part = _draw_stroke_alpha(stroke["points"], stroke["radius"],
                                  width, height)
        if stroke["kind"] == "refine_erase":
            erase = np.maximum(erase, part)
        else:
            region = np.maximum(region, part)
    region = np.where(erase > 40, 0, region).astype(np.uint8)
    rgba = np.zeros((height, width, 4), dtype=np.uint8)
    painted = region > 40
    rgba[painted, 0] = 128
    rgba[painted, 1] = 128
    rgba[painted, 2] = 128
    rgba[painted, 3] = 255
    return rgba


def _edge_band(mask_bool, width_px):
    """每帧轮廓边缘带：以轮廓为中心、半径 width_px 的环带（uint8 0/255）。"""
    import cv2
    import numpy as np
    m = (mask_bool.astype(np.uint8) * 255)
    if not m.any():
        return np.zeros_like(m)
    r = max(2, int(width_px))
    k = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (r * 2 + 1, r * 2 + 1))
    outer = cv2.dilate(m, k)
    inner = cv2.erode(m, k)
    return np.where((outer > 0) & (inner == 0), 255, 0).astype(np.uint8)


def warp_refine_region(overlay_rgba, source_rgb, target_rgb,
                       target_mask, radius):
    """把精修笔在绘制帧的区域带到目标帧，并按目标帧轮廓边缘生成灰带。

    先用稠密光流（Farneback，目标→源）把区域随主体运动搬过去，再与
    目标帧 mask 的轮廓边缘带取交集；光流失败或区域落空时，用目标帧
    轮廓边缘带在搬移区域附近兜底。返回 (overlay_rgba, region_bool)。
    """
    import cv2
    import numpy as np
    h, w = target_mask.shape[:2]
    src_alpha = overlay_rgba[..., 3]
    source_bin = (src_alpha > 40).astype(np.uint8) * 255
    warped = None
    if source_rgb is not None and target_rgb is not None:
        try:
            g0 = cv2.cvtColor(source_rgb, cv2.COLOR_RGB2GRAY)
            g1 = cv2.cvtColor(target_rgb, cv2.COLOR_RGB2GRAY)
            if g0.shape[:2] == (h, w) and g1.shape[:2] == (h, w):
                flow = cv2.calcOpticalFlowFarneback(
                    g1, g0, None, 0.5, 3, 15, 3, 5, 1.2, 0)
                grid_x, grid_y = np.meshgrid(
                    np.arange(w, dtype=np.float32),
                    np.arange(h, dtype=np.float32))
                map_x = grid_x + flow[..., 0]
                map_y = grid_y + flow[..., 1]
                warped = cv2.remap(source_bin, map_x, map_y,
                                   cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT,
                                   borderValue=0)
                warped = (warped > 40).astype(np.uint8) * 255
        except Exception:  # noqa: BLE001 - 光流失败走轮廓兜底，不拦主流程
            warped = None
    if warped is None:
        warped = source_bin
    band = _edge_band(target_mask.astype(bool), max(6, int(radius) + 6))
    region = (warped > 40) & (band > 0)
    if not region.any():
        # 主体大位移/光流不准：把搬移后的区域向外扩到最近的轮廓带。
        grow = max(3, int(radius) * 2 + 4)
        k = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (grow * 2 + 1, grow * 2 + 1))
        near = cv2.dilate(warped, k) > 0
        region = near & (band > 0)
    if not region.any():
        # 实在找不到（目标帧空 mask）：保留搬移后的区域，交 ViTMatte 判断。
        region = warped > 40
    rgba = np.zeros((h, w, 4), dtype=np.uint8)
    rgba[region, 0] = 128
    rgba[region, 1] = 128
    rgba[region, 2] = 128
    rgba[region, 3] = 255
    return rgba, region


def deterministic_refine_overlay(strokes, frame, width, height):
    """把所有落在 frame 的精修笔（按落笔在当前帧）合成一张 RGBA。"""
    return make_refine_overlay(
        [s for s in strokes if s["frame"] == frame], width, height)


def overlay_to_bool(rgba):
    return rgba[..., 3] > 40


def save_rgba(path, rgba):
    from PIL import Image
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    Image.fromarray(rgba, "RGBA").save(path, compress_level=1)

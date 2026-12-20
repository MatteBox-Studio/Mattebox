# -*- coding: utf-8 -*-
"""Roto 画笔后处理与冻结缓存：边缘偏移/羽化/对比/减抖/去溢色/写帧。

只处理已经算好的每帧 alpha 与源图 RGB（float 0..1），不管分割和传播。
最终输出：alpha_####.png（8 位灰度）、fg_####.png（straight RGBA）。
冻结：只锁基础 alpha（传播+精修，存 frozen/base/），后处理
（Feather/Contrast/Shift/Chatter/去溢色）不进冻结指纹，改了就从
基础 alpha 实时重新套用写回 frozen/，不重传播。manifest v2 记
分割指纹+后处理参数；旧版 v1 冻结没有基础 alpha，只能原样读，
改后处理会明说要重跑+重新冻结，绝不悄悄变样。
解冻：删掉 frozen/，缓存标记失效。
"""
from __future__ import annotations

import json
import os
import shutil

from common import BridgeError

_MANIFEST = "manifest.json"


def shift_alpha(alpha, amount):
    """边缘偏移：正数扩张前景，负数收缩。"""
    import cv2
    import numpy as np
    amount = int(round(float(amount)))
    if amount == 0:
        return alpha
    a = np.clip(alpha, 0.0, 1.0).astype(np.float32)
    k = abs(amount) * 2 + 1
    kernel = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (k, k))
    if amount > 0:
        return cv2.dilate(a, kernel, borderType=cv2.BORDER_REPLICATE)
    return cv2.erode(a, kernel, borderType=cv2.BORDER_REPLICATE)


def feather_alpha(alpha, radius):
    """羽化：只柔化边缘带，实心前景深处和远处背景不动。"""
    import cv2
    import numpy as np
    radius = int(round(float(radius)))
    if radius <= 0:
        return alpha
    a = np.clip(alpha, 0.0, 1.0).astype(np.float32)
    k = radius * 2 + 1
    blurred = cv2.GaussianBlur(a, (k, k), 0, borderType=cv2.BORDER_REPLICATE)
    binary = (a > 0.5).astype(np.uint8)
    kernel = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (k, k))
    outer = cv2.dilate(binary, kernel, borderType=cv2.BORDER_REPLICATE)
    inner = cv2.erode(binary, kernel, borderType=cv2.BORDER_REPLICATE)
    band = (outer > 0) & (inner == 0)
    return np.where(band, blurred, a).astype(np.float32)


def contrast_alpha(alpha, contrast):
    """对比：以 0.5 为中心拉伸（1 = 不变，>1 边缘更硬，<1 更软）。"""
    import numpy as np
    c = float(contrast)
    if abs(c - 1.0) < 1e-6:
        return alpha
    # 端点保持曲线：0 仍是 0、1 仍是 1，<1 不会把纯背景抬成灰 alpha。
    a = np.clip(alpha, 0.0, 1.0)
    c = max(c, 1e-3)
    num = np.power(a, c)
    den = num + np.power(1.0 - a, c)
    return np.where(den > 0, num / np.maximum(den, 1e-12), a).astype(np.float32)


def reduce_chatter(alphas, groups, strength):
    """减抖：相邻帧 alpha 加权平滑，不跨修正段/精修边界混合。

    alphas: {frame: float HxW}；groups: {frame: 分组键}；只有同组
    的相邻帧（frame±1）才参与平均，用原始值算，避免逐帧漂移。
    """
    import numpy as np
    s = float(np.clip(strength, 0.0, 1.0))
    if s <= 1e-6 or len(alphas) < 2:
        return alphas
    frames = sorted(alphas)
    out = {}
    for f in frames:
        cur = alphas[f]
        key = groups.get(f)
        neighbours = []
        if f - 1 in alphas and groups.get(f - 1) == key:
            neighbours.append(alphas[f - 1])
        if f + 1 in alphas and groups.get(f + 1) == key:
            neighbours.append(alphas[f + 1])
        if not neighbours:
            out[f] = cur
            continue
        avg = sum(neighbours) / float(len(neighbours))
        out[f] = np.clip((1.0 - s) * cur + s * avg, 0.0, 1.0).astype(np.float32)
    return out


def narrow_band_merge(base, vit, region, band_px):
    """精修窄带合并：只在基础轮廓边缘带与轮廓外采用 ViTMatte alpha。

    旧合并是精修笔区域整片替换，区域内本该实心的部分（马尾）也被
    换成 ViTMatte 的软值而发灰。新合并按到基础轮廓的距离加权：
    轮廓外（飞发丝所在）与边缘带内全用 ViTMatte，深内部
    （距轮廓 > band_px）保留基础 alpha（SAM 实心 / MatAnyone 软值
    都原样），带边界 4px 羽化防接缝；精修区域边缘同样羽化。
    band_px 越大，ViTMatte 作用越深；0 = 只补轮廓外。
    """
    import cv2
    import numpy as np
    base = np.clip(base.astype(np.float32), 0.0, 1.0)
    vit = np.clip(vit.astype(np.float32), 0.0, 1.0)
    region = np.asarray(region, dtype=bool)
    if not region.any():
        return base
    band = max(0.0, float(band_px))
    binary = (base >= 0.5).astype(np.uint8)
    # 前景像素到背景的距离；轮廓外为 0（全用 ViTMatte，保飞发）。
    dist_in = cv2.distanceTransform(binary, cv2.DIST_L2, 5)
    weight_vit = np.where(binary > 0,
                          np.clip((band + 2.0 - dist_in) / 4.0, 0.0, 1.0),
                          1.0)
    # 精修笔区域边缘羽化：区域内 4px 渐入，避免区域边界硬接缝。
    dist_region = cv2.distanceTransform(region.astype(np.uint8),
                                        cv2.DIST_L2, 5)
    weight = (weight_vit * np.clip(dist_region / 4.0, 0.0, 1.0)
              ).astype(np.float32)
    return np.clip(base * (1.0 - weight) + vit * weight,
                   0.0, 1.0).astype(np.float32)


def despill_rgb(rgb, alpha, enabled, strength, radius=12):
    """去溢色：按到透明边界的距离压绿溢，不改 alpha。

    旧公式权重 strength*4a(1-a) 在 alpha 接近 1 时为 0，高 alpha
    边缘的绿边压不到。新权重：距透明边界 radius 像素内都压
    （最外 3px 全力、向内线性衰减），另加半透明像素本身的权重
    （alpha<0.98 的软区即使离边界远也压，如发丝/面纱）；深内部
    实心像素（alpha=1 且距边界 > radius）权重为 0，绿色衣服
    内部不受影响。压绿后把边缘色向邻近实心前景色延伸混合，
    避免只压 G 通道压出灰边。
    """
    import cv2
    import numpy as np
    if not enabled:
        return rgb
    strength = float(np.clip(float(strength) / 100.0, 0.0, 1.0))
    if strength <= 0:
        return rgb
    a = np.clip(alpha.astype(np.float32), 0.0, 1.0)
    fg = a > 0.01
    if not fg.any():
        return rgb
    radius = max(1.0, float(radius))
    dist = cv2.distanceTransform(fg.astype(np.uint8), cv2.DIST_L2, 5)
    weight_edge = np.clip((radius + 1.0 - dist) / max(1.0, radius - 2.0),
                          0.0, 1.0)
    weight_soft = np.clip((0.98 - a) / 0.5, 0.0, 1.0)
    weight = strength * np.maximum(weight_edge, weight_soft) * fg
    if not weight.any():
        return rgb
    out = rgb.astype(np.float32).copy()
    r, g, b = out[..., 0], out[..., 1], out[..., 2]
    spill = np.maximum(0.0, g - np.maximum(r, b))
    out[..., 1] = np.clip(g - spill * weight, 0.0, 1.0)
    # 颜色延伸：实心内部色（距边界 > radius 且 alpha>0.95）模糊外扩，
    # 只在确有绿溢的边缘像素上按溢量混合，补回被压掉的色度。
    # 只拿本身不带绿溢的实心像素当延伸色源，免得把绿边又糊回来。
    interior = ((a > 0.95) & (dist > radius)
                & (spill < 0.05)).astype(np.float32)
    if interior.any():
        k = int(radius) * 2 + 1
        denom = cv2.GaussianBlur(interior, (k, k), 0,
                                 borderType=cv2.BORDER_REPLICATE)
        numer = cv2.GaussianBlur(out * interior[..., None], (k, k), 0,
                                 borderType=cv2.BORDER_REPLICATE)
        extended = numer / np.maximum(denom[..., None], 1e-6)
        ext_weight = (weight * np.clip(spill * 4.0, 0.0, 1.0) * 0.35
                      )[..., None]
        out = out * (1.0 - ext_weight) + extended * ext_weight
    return np.clip(out, 0.0, 1.0).astype(np.float32)


def apply_post(alphas, rgb_by_frame, groups, params):
    """整套后处理（顺序：Shift Edge → Feather → Contrast → Reduce Chatter）。"""
    import numpy as np
    shift = int(round(float(params.get("shift_edge", 0))))
    feather = int(round(float(params.get("feather", 0))))
    contrast = float(params.get("contrast", 1.0))
    chatter = float(params.get("reduce_chatter", 0.0))
    processed = {}
    for frame, alpha in alphas.items():
        a = np.clip(alpha.astype(np.float32), 0.0, 1.0)
        a = shift_alpha(a, shift)
        a = feather_alpha(a, feather)
        a = contrast_alpha(a, contrast)
        processed[frame] = a
    processed = reduce_chatter(processed, groups, chatter)
    return processed


def finish_frame(source_rgb, alpha, params):
    """单帧收尾：去溢色 + 量化成 (fg RGBA uint8, alpha 灰度 uint8)。"""
    import numpy as np
    a = np.clip(alpha.astype(np.float32), 0.0, 1.0)
    rgb = source_rgb.astype(np.float32)
    rgb = despill_rgb(rgb, a, bool(params.get("despill", True)),
                      float(params.get("despill_strength", 85)),
                      float(params.get("despill_radius", 12)))
    alpha_u8 = np.clip(np.round(a * 255.0), 0, 255).astype(np.uint8)
    rgb_u8 = np.clip(np.round(rgb * 255.0), 0, 255).astype(np.uint8)
    fg = np.dstack((rgb_u8, alpha_u8))
    if not bool(params.get("despill", True)):
        # 没开去溢色时前景就是原片 RGB（straight）。
        fg = np.dstack((np.clip(np.round(source_rgb * 255.0), 0, 255).astype(np.uint8),
                        alpha_u8))
    return fg, alpha_u8


def _atomic_write_png(path, array, mode):
    from PIL import Image
    tmp = path + ".part"
    Image.fromarray(array, mode).save(tmp, format="PNG", compress_level=1)
    os.replace(tmp, path)


def write_sequence(out_dir, frames, source_rgb_by_frame, processed_alphas, params,
                   prefix_fg="fg", prefix_alpha="alpha"):
    """写出最终 fg/alpha 序列（从 0 连续编号），返回两个文件列表。"""
    os.makedirs(out_dir, exist_ok=True)
    fg_files, alpha_files = [], []
    for index, frame in enumerate(frames):
        fg, alpha = finish_frame(source_rgb_by_frame[frame],
                                 processed_alphas[frame], params)
        fg_path = os.path.join(out_dir, "%s_%04d.png" % (prefix_fg, index))
        alpha_path = os.path.join(out_dir, "%s_%04d.png" % (prefix_alpha, index))
        _atomic_write_png(fg_path, fg, "RGBA")
        _atomic_write_png(alpha_path, alpha, "L")
        fg_files.append(fg_path)
        alpha_files.append(alpha_path)
    return fg_files, alpha_files


def cleanup_old_frames(out_dir, count, prefixes=("fg", "alpha")):
    """删掉输出目录里超出本次帧数的旧 fg_/alpha_ 帧。"""
    import re
    try:
        names = os.listdir(out_dir)
    except OSError:
        return
    for name in names:
        for prefix in prefixes:
            m = re.fullmatch(prefix + r"_(\d+)\.png", name)
            if m and int(m.group(1)) >= count:
                try:
                    os.remove(os.path.join(out_dir, name))
                except OSError:
                    pass


def _frozen_dir(out_dir):
    return os.path.join(out_dir, "frozen")


POST_KEYS = ("feather", "contrast", "shift_edge", "reduce_chatter",
             "despill", "despill_strength", "despill_radius")


def post_params(params):
    """后处理参数归一（与节点参数默认值一致），供指纹/比对用。"""
    def num(key, default):
        try:
            return float(params.get(key, default))
        except (TypeError, ValueError):
            return float(default)
    return {
        "feather": int(round(num("feather", 0))),
        "contrast": num("contrast", 1.0),
        "shift_edge": int(round(num("shift_edge", 0))),
        "reduce_chatter": num("reduce_chatter", 0.0),
        "despill": bool(params.get("despill", True)),
        "despill_strength": int(round(num("despill_strength", 85))),
        "despill_radius": int(round(num("despill_radius", 12))),
    }


def _base_dir(out_dir):
    return os.path.join(out_dir, "roto", "base")


def write_base_sequence(out_dir, frames, source_rgb_by_frame, base_alphas):
    """写基础序列（后处理之前）：alpha + 原片 RGB，供冻结/实时后处理。

    基础 alpha 存 8 位：后处理从它重套与整段跑的浮点结果差至多
    1/255，冻结当下仍复制整段跑的成品，不悄悄变样。
    """
    import numpy as np
    base = _base_dir(out_dir)
    os.makedirs(base, exist_ok=True)
    for index, frame in enumerate(frames):
        a = np.clip(base_alphas[frame].astype(np.float32), 0.0, 1.0)
        alpha_u8 = np.clip(np.round(a * 255.0), 0, 255).astype(np.uint8)
        rgb_u8 = np.clip(
            np.round(source_rgb_by_frame[frame].astype(np.float32) * 255.0),
            0, 255).astype(np.uint8)
        _atomic_write_png(os.path.join(base, "alpha_%04d.png" % index),
                          alpha_u8, "L")
        _atomic_write_png(os.path.join(base, "fg_%04d.png" % index),
                          np.dstack((rgb_u8, alpha_u8)), "RGBA")
    cleanup_old_frames(base, len(frames))
    return base


def _base_complete(base, count):
    return count > 0 and all(
        os.path.isfile(os.path.join(base, "%s_%04d.png" % (prefix, i)))
        for i in range(count) for prefix in ("alpha", "fg"))


def materialize_post(base, target, count, params, groups=None):
    """从基础序列套当前后处理写到 target（fg/alpha），不碰分割。

    groups: 每帧减抖分组键列表（同段才互相平均），缺省全同组。
    返回 (fg_files, alpha_files, ms)。逐帧收尾用线程池并行
    （cv2/PIL 释放 GIL），51 帧 1080p 目标几秒内套完。
    """
    import time
    from concurrent.futures import ThreadPoolExecutor
    import numpy as np
    from PIL import Image
    started = time.perf_counter()
    alphas, rgbs = {}, {}
    for i in range(count):
        with Image.open(os.path.join(base, "alpha_%04d.png" % i)) as img:
            alphas[i] = np.asarray(img.convert("L"),
                                   dtype=np.float32) / 255.0
        with Image.open(os.path.join(base, "fg_%04d.png" % i)) as img:
            rgbs[i] = (np.asarray(img.convert("RGB"), dtype=np.float32)
                       / 255.0)
    group_of = {}
    for i in range(count):
        key = groups[i] if groups and i < len(groups) else None
        group_of[i] = tuple(key) if isinstance(key, list) else key
    processed = apply_post(alphas, None, group_of, params)
    os.makedirs(target, exist_ok=True)
    fg_files = [os.path.join(target, "fg_%04d.png" % i)
                for i in range(count)]
    alpha_files = [os.path.join(target, "alpha_%04d.png" % i)
                   for i in range(count)]

    def finish(i):
        fg, alpha = finish_frame(rgbs[i], processed[i], params)
        _atomic_write_png(fg_files[i], fg, "RGBA")
        _atomic_write_png(alpha_files[i], alpha, "L")

    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(finish, range(count)))
    cleanup_old_frames(target, count)
    return fg_files, alpha_files, round(
        (time.perf_counter() - started) * 1000.0, 1)



def freeze_sequence(params, fingerprint, seg_fingerprint="", groups=None,
                    root_post_matches=True):
    """冻结：基础 alpha 进 frozen/base/，成品 fg/alpha 进 frozen/。

    有基础序列（新版整段跑写下的）时 manifest v2：只锁分割，
    后处理参数单独记，之后改后处理走 apply_frozen_post 实时重套。
    root_post_matches=False 表示当前后处理与整段跑时不同，成品
    直接从基础序列按当前参数套，不复制旧成品冒充。
    没有基础序列（旧版结果）时退回 v1 整段复制，行为与旧版一致。
    """
    out_dir = params.get("out_dir", "")
    count = int(params.get("frame_count", 0) or 0)
    if not out_dir or not os.path.isdir(out_dir):
        raise BridgeError("PARAM_INVALID", "冻结失败：节点输出目录不存在：%s" % out_dir)
    if count <= 0:
        raise BridgeError("PARAM_INVALID", "冻结失败：没有可冻结的帧（先运行 Roto 画笔节点）。")
    root_alpha = [os.path.join(out_dir, "alpha_%04d.png" % i) for i in range(count)]
    root_fg = [os.path.join(out_dir, "fg_%04d.png" % i) for i in range(count)]
    missing = [p for p in root_alpha + root_fg if not os.path.isfile(p)]
    if missing:
        raise BridgeError(
            "FILE_NOT_FOUND",
            "冻结失败：还有 %d 个结果帧不在输出目录里（例如 %s）。\n"
            "先重新运行 Roto 画笔节点补齐结果，再点冻结。"
            % (len(missing), os.path.basename(missing[0])))
    frozen = _frozen_dir(out_dir)
    os.makedirs(frozen, exist_ok=True)
    base_src = _base_dir(out_dir)
    has_base = _base_complete(base_src, count)
    post = post_params(params)
    if has_base and not root_post_matches:
        frozen_fg, frozen_alpha, _ms = materialize_post(
            base_src, frozen, count, post, groups)
    else:
        frozen_alpha, frozen_fg = [], []
        for index in range(count):
            for prefix, src_list, dst_list in (
                    ("alpha", root_alpha, frozen_alpha),
                    ("fg", root_fg, frozen_fg)):
                dst = os.path.join(frozen, "%s_%04d.png" % (prefix, index))
                tmp = dst + ".part"
                shutil.copyfile(src_list[index], tmp)
                os.replace(tmp, dst)
                dst_list.append(dst)
        cleanup_old_frames(frozen, count)
    if has_base:
        frozen_base = os.path.join(frozen, "base")
        os.makedirs(frozen_base, exist_ok=True)
        for i in range(count):
            for prefix in ("alpha", "fg"):
                dst = os.path.join(frozen_base, "%s_%04d.png" % (prefix, i))
                tmp = dst + ".part"
                shutil.copyfile(
                    os.path.join(base_src, "%s_%04d.png" % (prefix, i)), tmp)
                os.replace(tmp, dst)
        cleanup_old_frames(frozen_base, count)
    manifest = {
        "format": "mattebox-roto-frozen",
        "version": 2 if has_base else 1,
        "frame_count": count,
        "fingerprint": fingerprint,
        "seg_fingerprint": seg_fingerprint if has_base else "",
        "post": post if has_base else None,
        "groups": groups if has_base else None,
        "alpha": [os.path.basename(p) for p in frozen_alpha],
        "fg": [os.path.basename(p) for p in frozen_fg],
        "params": {k: params.get(k) for k in (
            "model", "track_direction", "feather", "contrast", "shift_edge",
            "reduce_chatter", "refine_enable", "refine_model", "trimap_erode",
            "trimap_dilate", "refine_band", "despill", "despill_strength",
            "despill_radius", "base_frame")},
    }
    manifest_path = os.path.join(frozen, _MANIFEST)
    tmp_manifest = manifest_path + ".part"
    with open(tmp_manifest, "w", encoding="utf-8") as handle:
        json.dump(manifest, handle, ensure_ascii=False, indent=2)
    os.replace(tmp_manifest, manifest_path)
    return {"frozen": True, "dir": frozen, "frame_count": count,
            "alpha_files": frozen_alpha, "fg_files": frozen_fg,
            "fingerprint": fingerprint, "version": manifest["version"],
            "post": post}


def _write_manifest(frozen, manifest):
    path = os.path.join(frozen, _MANIFEST)
    tmp = path + ".part"
    with open(tmp, "w", encoding="utf-8") as handle:
        json.dump(manifest, handle, ensure_ascii=False, indent=2)
    os.replace(tmp, path)


def apply_frozen_post(params, seg_fingerprint):
    """冻结后改后处理：从 frozen/base 实时重套，不重传播。

    分割类改动（笔触/模型/精修参数）指纹对不上直接拒绝，防旧
    基础 alpha 冒充新分割；旧版 v1 冻结没有基础 alpha，明说
    需要重跑+重新冻结，成品保持原样不悄悄变。
    """
    out_dir = params.get("out_dir", "")
    frozen = _frozen_dir(out_dir)
    manifest = read_frozen_manifest(out_dir)
    if not manifest:
        raise BridgeError("PARAM_INVALID",
                          "还没有冻结缓存：先运行并冻结，再调后处理。")
    if int(manifest.get("version", 1)) < 2:
        raise BridgeError(
            "PARAM_INVALID",
            "这是旧版冻结（没有存基础 alpha），后处理改动没有套用，"
            "冻结结果保持原样。先运行 Roto 画笔节点重算、重新冻结，"
            "之后 Feather/去溢色等就能冻结后直接调。")
    if seg_fingerprint and manifest.get("seg_fingerprint") != seg_fingerprint:
        raise BridgeError(
            "PARAM_INVALID",
            "笔触或分割参数已改动，冻结的基础 alpha 已失效："
            "先运行 Roto 画笔节点重算，再重新冻结。")
    count = int(manifest.get("frame_count", 0) or 0)
    base = os.path.join(frozen, "base")
    if not _base_complete(base, count):
        raise BridgeError(
            "FILE_NOT_FOUND",
            "冻结的基础 alpha 不完整：解冻后重新运行并冻结。")
    post = post_params(params)
    if manifest.get("post") == post:
        return {"applied": False, "unchanged": True, "frozen": True,
                "frame_count": count, "ms": 0.0,
                "alpha_files": [os.path.join(frozen, "alpha_%04d.png" % i)
                                for i in range(count)],
                "fg_files": [os.path.join(frozen, "fg_%04d.png" % i)
                             for i in range(count)]}
    fg_files, alpha_files, ms = materialize_post(
        base, frozen, count, post, manifest.get("groups"))
    manifest["post"] = post
    _write_manifest(frozen, manifest)
    return {"applied": True, "frozen": True, "frame_count": count,
            "ms": ms, "alpha_files": alpha_files, "fg_files": fg_files,
            "post": post, "propagated": False}


def clear_frozen(out_dir):
    """解冻/重算前清掉冻结目录（不存在不算错）。"""
    if not out_dir:
        return False
    frozen = _frozen_dir(out_dir)
    if os.path.isdir(frozen):
        shutil.rmtree(frozen)
        return True
    return False


def read_frozen_manifest(out_dir):
    path = os.path.join(_frozen_dir(out_dir), _MANIFEST)
    if not os.path.isfile(path):
        return None
    try:
        with open(path, "r", encoding="utf-8") as handle:
            return json.load(handle)
    except (OSError, ValueError):
        return None

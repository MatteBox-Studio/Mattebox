# -*- coding: utf-8 -*-
"""trimap 生成：粗 mask → 白（一定前景）/ 黑（一定背景）/ 灰（不确定带）。

原理（ViTMatte 只算灰带，所以灰带的宽窄就是精修的范围）：
  白 = mask 腐蚀 core_erode 之后剩下的部分；
  黑 = mask 膨胀 outer_dilate 之后以外的部分；
  灰 = 中间那条带。
默认值按 SPEC：threshold 0.5，core_erode 10，outer_dilate 10；
头发松时 outer_dilate 调到 32。

只依赖 numpy + OpenCV（没有 OpenCV 时先用 Pillow 的 Min/Max 滤波兜底，
再没有才用 numpy 逐像素兜底，速度很慢但不报错）。输入输出都是 uint8 数组：0/128/255。
core_erode / outer_dilate 为 0 表示“不做这一步”，不再强制改成 1。
"""
from __future__ import annotations

import numpy as np


def _pillow_morph_filter(img, size, erode):
    """Pillow Min/Max 滤波（size 已是奇数）：核每边收/扩 (size-1)//2 像素。
    size <= 7 直接一次滤波；大核拆成多次 7 滤波近似（老版本 Pillow
    的 Min/MaxFilter 只支持小核，直接传大核会报错）。
    注意：以前这里是“先滤一次大核、再拿同一个大核滤波器多滤几遍”，
    核 10 的腐蚀实际做了 10px/边而不是 5px/边，trimap 灰带宽了一倍。"""
    from PIL import ImageFilter
    if size <= 1:
        # Min/MaxFilter(1) 在部分 Pillow 版本上直接浮点异常崩进程
        # （第2轮实测 core_erode=1 整桥崩掉）；核 1 本来就是不做。
        return img
    if size <= 7:
        filt = ImageFilter.MinFilter(size) if erode else ImageFilter.MaxFilter(size)
        return img.filter(filt)
    # 第 27 轮（B-L6）：以前按 ceil(half/3) 次 7 核硬凑，每边会多收/扩
    # 1-2px（k=11 时要 5px 实际做了 6px，k=21 时要 10px 实际做了 12px）。
    # 现在精确拆分：7 核一次 3px，5 核一次 2px，3 核一次 1px，
    # 3 的倍数次 7 核 + 余数（1→3 核，2→5 核），加起来恰好是 half。
    half = size // 2  # 每边要收/扩的像素数
    filt7 = ImageFilter.MinFilter(7) if erode else ImageFilter.MaxFilter(7)
    filt5 = ImageFilter.MinFilter(5) if erode else ImageFilter.MaxFilter(5)
    filt3 = ImageFilter.MinFilter(3) if erode else ImageFilter.MaxFilter(3)
    out = img
    for _ in range(half // 3):
        out = out.filter(filt7)
    if half % 3 == 1:
        out = out.filter(filt3)
    elif half % 3 == 2:
        out = out.filter(filt5)
    return out


def _morph(mask, kernel, erode):
    """腐蚀/膨胀。优先用 cv2，没有就用 Pillow 的 Min/Max 滤波（C 实现，
    比逐像素循环快得多），再没有才用 numpy 逐像素兜底。"""
    if kernel <= 1:
        # 核 1 = 不腐蚀/不膨胀；也不能传给 Pillow Min/MaxFilter(1)
        # （会浮点异常崩进程，见 _pillow_morph_filter）。
        return mask
    # 统一奇数核口径：偶数核 cv2 锚点偏一格、Pillow 补成奇数，
    # 两路径差 1px。两边都用 kernel（偶数时 +1）的奇数核，
    # 边界都按边缘复制（cv2 BORDER_REPLICATE 与 Pillow 一致）。
    odd = kernel if kernel % 2 == 1 else kernel + 1
    try:
        import cv2
        k = np.ones((odd, odd), np.uint8)
        op = cv2.erode if erode else cv2.dilate
        return op(mask, k, borderType=cv2.BORDER_REPLICATE)
    except ImportError:
        pass
    try:
        from PIL import Image
        img = Image.fromarray(mask)
        return np.asarray(_pillow_morph_filter(img, odd, erode))
    except ImportError:
        pass
    # 最后兜底：numpy 逐像素（1080p/4K 上非常慢，只保证不断）。
    k = odd
    pad = k // 2
    padded = np.pad(mask, pad, mode="edge")
    out = np.empty_like(mask)
    h, w = mask.shape
    for y in range(h):
        for x in range(w):
            window = padded[y:y + k, x:x + k]
            out[y, x] = window.min() if erode else window.max()
    return out


def mask_mode(mask):
    """输入蒙版是硬边还是软边：灰度像素占比 + 灰阶数判定。

    硬边 mask 只有 0/255（至多抗锯齿一两档灰）；软 alpha 有
    成片中间灰。返回 (mode, grey_ratio)，mode 为 hard/soft。"""
    arr = np.asarray(mask)
    if arr.dtype != np.uint8:
        a = np.clip(arr.astype(np.float64), 0.0, 1.0) * 255.0
    else:
        a = arr.astype(np.float64)
    grey = (a > 5) & (a < 250)
    ratio = float(grey.mean()) if a.size else 0.0
    levels = len(np.unique(a[grey].astype(np.int32))) if grey.any() else 0
    return ("soft" if ratio > 0.0005 and levels > 8 else "hard", ratio)


def screen_pockets(binary, rgb, max_half_width=10):
    """被蒙版填实的幕布色窄缝（胳膊夹缝那条绿）。

    判据：原图绿幕色连通域同时伸到蒙版外（真背景）和蒙版内
    （被填实的一截），且蒙版内那截是窄条（半宽 <= max_half_width）。
    绿衣服整块在蒙版内、不与外绿幕连通，不误伤。
    返回 bool 数组。没有 cv2 时回全 False（不假装检出）。"""
    try:
        import cv2
    except ImportError:
        cv2 = None
    out = np.zeros(binary.shape, dtype=bool)
    if rgb is None:
        return out
    img = np.asarray(rgb).astype(np.int32)
    if img.ndim != 3 or img.shape[:2] != binary.shape:
        return out
    green = ((img[:, :, 1] > img[:, :, 0] + 20)
             & (img[:, :, 1] > img[:, :, 2] + 20)).astype(np.uint8)
    if cv2 is not None:
        count, labels = cv2.connectedComponents(green, connectivity=8)
    else:
        try:
            from scipy import ndimage
        except ImportError:
            return out
        labels, count = ndimage.label(
            green, structure=np.ones((3, 3), dtype=int))
        count += 1
    inside_mask = binary > 0
    for label in range(1, count):
        comp = labels == label
        inside = comp & inside_mask
        if not inside.any():
            continue
        if int((comp & ~inside_mask).sum()) == 0:
            continue  # 整块在蒙版内：绿衣服之类，不动
        # 窄条判据：蒙版内那截的最大内接半径小，长条也算窄缝；
        # 大片绿幕被误选进来时半径大，不在这里处理（那是粗选错了）。
        if cv2 is not None:
            dist = cv2.distanceTransform(
                inside.astype(np.uint8), cv2.DIST_L2, 5)
            half_width = float(dist.max())
        else:
            from scipy import ndimage
            half_width = float(
                ndimage.distance_transform_edt(inside).max())
        if half_width > max_half_width:
            continue
        out |= inside
    return out


def make_trimap(mask, threshold=0.5, core_erode=10, outer_dilate=10,
                soft_fg=0.95, soft_bg=0.05, rgb=None):
    trimap, _info = make_trimap_info(
        mask, threshold, core_erode, outer_dilate, soft_fg, soft_bg, rgb)
    return trimap


def make_trimap_info(mask, threshold=0.5, core_erode=10, outer_dilate=10,
                     soft_fg=0.95, soft_bg=0.05, rgb=None):
    """mask：0-1 浮点或 0-255 uint8 的粗 mask。返回 uint8 trimap。
    参数先验：NaN 阈值以前炸英文 ValueError、负数腐蚀被静默当
    不做、10^6 的核在 Pillow 兜底里循环十几万次把界面卡死、
    三维 mask 返回三维 trimap 悄悄错下去（第二轮实测）。"""
    mask = np.asarray(mask)
    if mask.ndim != 2:
        raise ValueError("mask 必须是二维灰度图，收到的是 %d 维。" % mask.ndim)
    try:
        threshold = float(threshold)
    except (TypeError, ValueError, OverflowError):
        raise ValueError("trimap 阈值不是数字：%r" % (threshold,))
    if threshold != threshold or abs(threshold) == float("inf") \
            or not 0.0 <= threshold <= 1.0:
        raise ValueError("trimap 阈值只能在 0 到 1 之间，收到的是：%s" % threshold)
    for _name, _v in (("core_erode", core_erode), ("outer_dilate", outer_dilate)):
        # NaN/None/字符串以前 int() 炸英文 TypeError/ValueError。
        if (isinstance(_v, bool) or not isinstance(_v, (int, float))
                or _v != _v or abs(_v) == float("inf")
                or int(_v) != _v or not 0 <= int(_v) <= 512):
            raise ValueError("%s 只能是 0 到 512 之间的整数，收到的是：%r"
                             % (_name, _v))
    for _name, _v in (("soft_fg", soft_fg), ("soft_bg", soft_bg)):
        if isinstance(_v, bool) or not isinstance(_v, (int, float)) \
                or _v != _v or not 0.0 <= float(_v) <= 1.0:
            raise ValueError("%s 只能在 0 到 1 之间，收到的是：%r"
                             % (_name, _v))
    if float(soft_bg) >= float(soft_fg):
        raise ValueError("软边背景阈值 soft_bg 必须小于前景阈值 soft_fg。")
    alpha = (mask.astype(np.float64) / 255.0 if mask.dtype == np.uint8
             else np.clip(mask.astype(np.float64), 0.0, 1.0))
    mode, grey_ratio = mask_mode(mask)
    if mode == "soft":
        # 软边：灰度本身就是虚边信息，按阈值分三区，不再二值化
        # 猜未知带。确定前景再轻腐蚀 2px 断窄桥（夹缝填实处
        # alpha 往往偏低，落进未知带交给模型按颜色判）。
        binary = (alpha >= threshold).astype(np.uint8) * 255
        core = (alpha >= float(soft_fg)).astype(np.uint8) * 255
        core = _morph(core, min(int(core_erode), 2), erode=True)
        dilated = (alpha > float(soft_bg)).astype(np.uint8) * 255
    else:
        # 硬边原路：二值化 + 腐蚀/膨胀出未知带，旧工程不回归。
        binary = (alpha >= threshold).astype(np.uint8) * 255
        core = _morph(binary, int(core_erode), erode=True)
        dilated = _morph(binary, int(outer_dilate), erode=False)
    trimap = np.full(binary.shape, 128, dtype=np.uint8)
    trimap[core > 0] = 255
    trimap[dilated == 0] = 0
    pockets = screen_pockets(binary, rgb)
    pocket_px = int(pockets.sum())
    if pocket_px:
        # 幕布色口袋强制确定背景，绿楔子不进确定前景。
        trimap[pockets] = 0
    info = {"mode": mode, "grey_ratio": grey_ratio,
            "pocket_px": pocket_px}
    return trimap, info


def apply_overlay(trimap, overlay):
    """把画笔遮罩叠到 trimap 上（C++ 画布画完一笔、存盘后调）。

    overlay：和 trimap 同尺寸的 uint8 数组或 ARGB32 图像数组
    （白 = 一定前景，黑 = 一定背景，灰 = 未知带，透明 = 没画过，
    保持 trimap 原值）。返回新 trimap，不改输入。
    透明像素按 alpha 通道判断；没有 alpha 通道时全当不透明。
    """
    out = trimap.copy()
    if overlay is None:
        return out
    arr = np.asarray(overlay)
    if arr.ndim == 3 and arr.shape[2] == 4:
        # ARGB32（Pillow 读 PNG 的常见格式）：alpha=0 的像素没画过。
        alpha = arr[:, :, 3]
        grey = arr[:, :, 0].astype(np.int32)  # 白/黑/灰只看亮度
        painted = alpha > 0
    elif arr.ndim == 3:
        grey = arr[:, :, 0].astype(np.int32)
        painted = np.ones(arr.shape[:2], dtype=bool)
    else:
        grey = arr.astype(np.int32)
        painted = np.ones(arr.shape, dtype=bool)
    if painted.shape != out.shape:
        # 尺寸对不上（帧尺寸变了）：以前静默返回原 trimap，
        # 用户画的笔触全丢了还以为生效了。明确报错。
        raise ValueError(
            "画笔遮罩尺寸 %s 和 trimap 尺寸 %s 对不上，画笔没法"
            "叠上去。帧尺寸可能变了，重新画这一帧。"
            % (painted.shape, out.shape))
    # 白（>=200）= 前景，黑（<55）= 背景，中间 = 未知带。
    fg = painted & (grey >= 200)
    bg = painted & (grey < 55)
    unknown = painted & (grey >= 55) & (grey < 200)
    out[fg] = 255
    out[bg] = 0
    out[unknown] = 128
    return out


def trimap_band_width(core_erode, outer_dilate):
    """未知带宽度（像素），界面提示用。
    B17：以前直接返回 core_erode + outer_dilate，夸大近 2 倍——
    k×k 的腐蚀/膨胀核每边实际只收/扩约 k//2 像素（k=10 时约 5px/边，
    Pillow 拆分近似实测 6px/边），灰带总宽 ≈ 两边之和的一半。
    默认 10+10 时实际灰带约 10px，不是 20px。"""
    return int(core_erode) // 2 + int(outer_dilate) // 2

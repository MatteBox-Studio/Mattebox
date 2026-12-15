# -*- coding: utf-8 -*-
"""CorridorKey 后处理：去溢色（despill）+ 去小岛（despeckle）。

按 CorridorKey 官方 color_utils 的算法适配（署名与许可证见
LICENSE-CorridorKey.md）：

- despill 是亮度保持式：幕色通道超出另外两通道平均的部分
  削掉，削掉的能量一半一半分给另外两通道，总亮度不变。
  官方只把 despill 作用在 processed 输出上；MatteBox 的 fg
  直接写去溢色后的 straight 前景，让参数真实生效。
- despeckle 是连通域去小岛：alpha 二值化后面积小于阈值的
  连通块（跟踪标记、噪点岛）清掉，再膨胀+模糊出安全区乘回
  原 alpha。官方同理只作用在 processed；MatteBox 的 alpha
  直接写清理后的。

这里只用 numpy（连通域用行程编码并查集，膨胀/模糊用可分离
快速实现），不依赖 OpenCV/Pillow，有无 cv2 结果一致。
"""
from __future__ import annotations

import numpy as np


def linear_to_srgb(x):
    """线性光 → sRGB 曲线（官方分段公式），numpy 数组。"""
    x = np.clip(x, 0.0, None)
    return np.where(x <= 0.0031308, x * 12.92,
                    1.055 * np.power(x, 1.0 / 2.4) - 0.055)


def despill(image, strength=0.5, screen_channel=1):
    """亮度保持式去溢色。image: HxWx3 float 0-1（sRGB），
    screen_channel: 1=绿幕，2=蓝幕。strength 0=不动，1=全去。"""
    if screen_channel not in (1, 2):
        raise ValueError("screen_channel 只能是 1（绿）或 2（蓝）")
    if strength <= 0.0:
        return image
    others = [i for i in (0, 1, 2) if i != screen_channel]
    screen = image[..., screen_channel]
    a = image[..., others[0]]
    b = image[..., others[1]]
    spill = np.maximum(screen - (a + b) / 2.0, 0.0)
    out = np.empty_like(image)
    out[..., screen_channel] = screen - spill
    out[..., others[0]] = a + spill * 0.5
    out[..., others[1]] = b + spill * 0.5
    if strength < 1.0:
        out = image * (1.0 - strength) + out * strength
    return out


def _component_areas(binary):
    """8 连通域面积表：返回 (labels, areas)，labels 0=背景。

    行程编码 + 并查集：逐行找连续段，相邻行重叠（±1，8 连通）
    的段合并。纯 numpy/python，大图也快，不用 OpenCV/scipy。
    """
    height, width = binary.shape
    labels = np.zeros((height, width), dtype=np.int32)
    parent = [0]  # 并查集，0 号是背景占位

    def find(x):
        root = x
        while parent[root] != root:
            root = parent[root]
        while parent[x] != root:
            parent[x], x = root, parent[x]
        return root

    def union(x, y):
        rx, ry = find(x), find(y)
        if rx != ry:
            parent[max(rx, ry)] = min(rx, ry)

    prev_runs = []  # [(start, end, label)]，end 不含
    for row in range(height):
        line = binary[row]
        runs = []
        col = 0
        while col < width:
            if not line[col]:
                col += 1
                continue
            start = col
            while col < width and line[col]:
                col += 1
            label = len(parent)
            parent.append(label)
            labels[row, start:col] = label
            runs.append((start, col, label))
        # 与上一行重叠（左右各放宽 1 列 = 8 连通）的段合并。
        for start, end, label in runs:
            for p_start, p_end, p_label in prev_runs:
                if p_start > end:
                    break
                # 区间各放宽 1 列还重叠 = 8 连通。
                if start <= p_end:
                    union(label, p_label)
        prev_runs = runs
    if len(parent) == 1:
        return labels, {}
    roots = np.array([find(i) for i in range(len(parent))],
                     dtype=np.int32)
    labels = roots[labels]
    uniq, counts = np.unique(labels[labels > 0], return_counts=True)
    return labels, dict(zip(uniq.tolist(), counts.tolist()))


def _separable_max(mask, radius):
    """方形核膨胀（奇数核 2*radius+1）的可分离快速实现。

    先横后竖做一维滑动最大值（移位取 max，numpy 向量化）：
    1920x1080、radius=25 是秒级。以前无 cv2 时走 Pillow
    MaxFilter(51)，实测 37 秒/帧近乎挂死；cv2 椭圆核与
    Pillow 方形核形状又不一致。现在统一方形奇数核口径，
    有没有 cv2 结果都一样，也不依赖 cv2。
    边界按边缘复制（与 trimap 的 Pillow/cv2 口径一致）。
    """
    if radius <= 0:
        return mask
    out = mask.astype(np.float32)
    for axis in (1, 0):
        padded = np.pad(out, [(radius, radius) if axis == 0 else (0, 0),
                              (radius, radius) if axis == 1 else (0, 0)],
                        mode="edge")
        acc = None
        for shift in range(2 * radius + 1):
            window = (padded[shift:shift + out.shape[0], :]
                      if axis == 0 else
                      padded[:, shift:shift + out.shape[1]])
            acc = window if acc is None else np.maximum(acc, window)
        out = acc
    return out


def _separable_gaussian(values, radius):
    """可分离高斯模糊（奇数核 2*radius+1，sigma=radius/2 量级，
    与官方 GaussianBlur k=2*blur+1 的过渡带宽一致）。移位加权
    求和，numpy 向量化，1080p 秒级；不依赖 cv2/Pillow。"""
    if radius <= 0:
        return values
    sigma = max(radius / 2.0, 0.5)
    taps = np.arange(-radius, radius + 1, dtype=np.float64)
    kernel = np.exp(-(taps ** 2) / (2.0 * sigma ** 2))
    kernel /= kernel.sum()
    out = values.astype(np.float64)
    for axis in (1, 0):
        padded = np.pad(out, [(radius, radius) if axis == 0 else (0, 0),
                              (radius, radius) if axis == 1 else (0, 0)],
                        mode="edge")
        acc = np.zeros_like(out)
        for i, weight in enumerate(kernel):
            window = (padded[i:i + out.shape[0], :]
                      if axis == 0 else
                      padded[:, i:i + out.shape[1]])
            acc += window * weight
        out = acc
    return out.astype(np.float32)


def _dilate_blur_safe_zone(keep_mask, dilation=25, blur_size=5):
    """保留区膨胀+模糊成 0-1 安全区（官方 dilation=25/blur=5）。

    统一走 numpy 可分离实现（方形奇数核）：有无 cv2 结果一致，
    无 cv2 也不再走 Pillow MaxFilter(51) 的 37 秒/帧慢路。
    """
    zone = _separable_max(keep_mask.astype(np.float32), dilation)
    zone = _separable_gaussian(zone, blur_size)
    return np.clip(zone, 0.0, 1.0)


def clean_matte_with_warning(alpha, area_threshold=400, dilation=25,
                             blur_size=5):
    """连通域去小岛，返回 (清理后 alpha, 警告文字或空串)。

    主体全部连通块都小于阈值时整幅会被清掉：以前无警告，
    用户只看到全透明还以为模型没抠出来。现在回 warning，
    runner 汇总进结果、界面可见，提示调小去小岛面积。
    """
    if area_threshold <= 1:
        return alpha, ""
    binary = alpha > 0.5
    if not binary.any():
        return alpha, ""
    labels, areas = _component_areas(binary)
    keep_labels = [lab for lab, area in areas.items()
                   if area >= area_threshold]
    if len(keep_labels) == len(areas):
        return alpha, ""  # 没有小岛，不动原图
    if not keep_labels:
        biggest = max(areas.values()) if areas else 0
        warning = ("去小岛把整幅主体都清掉了：这帧最大的连通块只有 "
                   "%d 像素，小于去小岛面积阈值 %d，alpha 已全透明。"
                   "把去小岛面积调小（或关掉自动去小岛）再跑；"
                   "主体离镜头远/分辨率低时更容易这样。"
                   % (biggest, area_threshold))
        return np.zeros_like(alpha), warning
    keep_mask = np.isin(labels, keep_labels)
    safe_zone = _dilate_blur_safe_zone(keep_mask, dilation, blur_size)
    return alpha * safe_zone, ""


def clean_matte(alpha, area_threshold=400, dilation=25, blur_size=5):
    """连通域去小岛。alpha: HxW float 0-1（线性）。

    alpha>0.5 二值化，面积 < area_threshold 的连通块清掉；
    保留区膨胀+模糊成安全区乘回原 alpha（边缘软过渡保留）。
    area_threshold<=1 时不删任何块（原样返回）。
    整幅被清的警告走 clean_matte_with_warning（runner 用那个）。
    """
    cleaned, _warning = clean_matte_with_warning(
        alpha, area_threshold, dilation, blur_size)
    return cleaned

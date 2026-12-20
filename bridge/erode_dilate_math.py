# -*- coding: utf-8 -*-
"""边缘收缩/扩张（Erode/Dilate）数学核心。

算法与 Fusion Erode Dilate 同族：灰度形态学等值线位移，绝不二值化。
- Amount(Both)：标准灰度形态学 min/max，结构元由 Filter 形状决定，
  与 Fusion 的单 Amount 效果一致（整数半径时严格相等）。
- Amount(实边)/Amount(虚边)：等值线位移量按 alpha 层级加权——
  实边位移在 alpha=0.99 处为满量、在 0.01 处为 0；虚边相反。
  实现用逐层级符号距离变换（distance transform）求位移后的
  alpha = sup{t : s_t(x) <= D(t)}，其中 s_t 是到 {alpha>=t}
  等值线的符号距离（带亚像素边界修正），D(t) 是该层级的位移量。
- Linear/Gaussian：加权软形态学，核权重随距离线性/高斯衰减；
  Fusion 内部确切核权重未公开，这里用等值线惩罚函数实现同族效果，
  并校准为硬边 0.5 等值线位移量等于 Amount。
- 强度图（管三个 Amount）：逐像素缩放实边/虚边/Both 三步各自的
  位移量，白=全量、黑=不动、灰=按比例，顺序与钳制不变。是真
  位移量缩放，不是结果混合（混合会双边）。
  Box/Circle 用整数半径形态学栈按强度插值（与亚像素混合同一定义，
  强度梯度处边缘平滑过渡）；Linear/Gaussian 用逐像素位移的
  等值线惩罚。强度为常数 c 时严格等价 Amount×c 的均匀结果。
- 无实心区域（发丝/烟雾峰值 <1）的实边扩张按方案 B 做峰值抬升，
  离实心越远抬升越满，峰值可重新长回 1。

距离变换后端：优先 OpenCV（MatteBox 运行时已包含），其次 SciPy
（仅开发环境），两者都没有时抛 BridgeError 明确报错，不假装成功。
"""
import numpy as np

from common import BridgeError

SOLID_LEVEL = 0.99   # alpha >= 此值认定实心（固定容差，不暴露参数）
SOFT_LEVEL = 0.01    # alpha <= 此值认定透明（固定容差，不暴露参数）
_LEVELS = np.concatenate(
    [[SOFT_LEVEL], np.arange(0.05, 1.0, 0.05), [SOLID_LEVEL]])


def _load_cv2():
    try:
        import cv2
        return cv2
    except Exception:
        return None


def _load_scipy_ndimage():
    try:
        from scipy import ndimage
        return ndimage
    except Exception:
        return None


def _signed_distance(channel, level, shape, scale_y, scale_x):
    """到 {channel>=level} 等值线的符号距离（亚像素修正）。

    scale_y/scale_x 是距离的缩放（各向异性时为 1/|amount_y|、
    1/|amount_x|，距离单位随之变成 Amount 的倍数）；Box 形状用
    棋盘（Chebyshev）度量，其余用欧氏度量。
    返回正值在等值线外侧、负值在内侧。
    """
    mask = channel >= level
    if mask.all():
        return np.full(channel.shape, -1e6, dtype=np.float64)
    if not mask.any():
        return np.full(channel.shape, 1e6, dtype=np.float64)
    dist_out, near_out = _distance_to_zero(~mask, shape, scale_y, scale_x)
    dist_in, near_in = _distance_to_zero(mask, shape, scale_y, scale_x)
    # 亚像素修正：等值线在最近异侧像素与本像素之间按 alpha 线性插值定位。
    val_out = channel[near_out]
    val_in = channel[near_in]
    frac_out = np.clip((val_out - level) /
                       np.maximum(val_out - channel, 1e-9), 0.0, 1.0)
    frac_in = np.clip((level - val_in) /
                      np.maximum(channel - val_in, 1e-9), 0.0, 1.0)
    # frac 以像素为单位；各向同性 scale=1 时直接减。各向异性时
    # 距离已缩放，修正量按平均缩放近似。
    unit = 0.5 * (scale_x + scale_y)
    return np.where(mask, -(dist_in - frac_in * unit),
                    dist_out - frac_out * unit)


def _distance_to_zero(binary, shape, scale_y, scale_x):
    """binary 中非零像素到最近零像素的距离与该零像素坐标。

    返回 (dist, (rows, cols))，dist 已乘缩放。
    """
    cv2 = _load_cv2()
    anisotropic = abs(scale_x - scale_y) > 1e-9
    if cv2 is not None and not anisotropic:
        src = binary.astype(np.uint8)
        dist_type = cv2.DIST_C if shape == "box" else cv2.DIST_L2
        dist, labels = cv2.distanceTransformWithLabels(
            src, dist_type, 5, labelType=cv2.DIST_LABEL_PIXEL)
        zero_rows, zero_cols = np.nonzero(binary == 0)
        # DIST_LABEL_PIXEL：每个零像素一个唯一标签，标签值是其
        # 线性下标+1（OpenCV 文档约定）。
        label_index = np.clip(labels.astype(np.int64) - 1, 0,
                              len(zero_rows) - 1)
        near = (zero_rows[label_index], zero_cols[label_index])
        return dist.astype(np.float64) * scale_x, near
    ndimage = _load_scipy_ndimage()
    if ndimage is not None:
        if shape == "box" and not anisotropic:
            dist, indices = ndimage.distance_transform_cdt(
                binary, metric="chessboard", return_indices=True)
            return dist.astype(np.float64) * scale_x, tuple(indices)
        dist, indices = ndimage.distance_transform_edt(
            binary, sampling=(scale_y, scale_x), return_indices=True)
        return dist, tuple(indices)
    if cv2 is not None:
        # 各向异性且无 SciPy：把掩码按缩放比例重采样后做距离变换，
        # 精度略降但方向/量级正确。
        height, width = binary.shape
        factor = max(scale_x, scale_y)
        new_w = max(2, int(round(width * scale_x / factor)))
        new_h = max(2, int(round(height * scale_y / factor)))
        small = cv2.resize(binary.astype(np.uint8), (new_w, new_h),
                           interpolation=cv2.INTER_NEAREST)
        if (small == 0).all() or (small != 0).all():
            small[0, 0] = 0 if (small != 0).all() else 1
        dist_type = cv2.DIST_C if shape == "box" else cv2.DIST_L2
        dist_small, labels = cv2.distanceTransformWithLabels(
            small, dist_type, 5, labelType=cv2.DIST_LABEL_PIXEL)
        zero_rows, zero_cols = np.nonzero(small == 0)
        label_index = np.clip(labels.astype(np.int64) - 1, 0,
                              len(zero_rows) - 1)
        near_rows = cv2.resize(
            zero_rows[label_index].astype(np.float32), (width, height),
            interpolation=cv2.INTER_NEAREST)
        near_cols = cv2.resize(
            zero_cols[label_index].astype(np.float32), (width, height),
            interpolation=cv2.INTER_NEAREST)
        near = (np.clip(np.round(near_rows * height / new_h).astype(int),
                        0, height - 1),
                np.clip(np.round(near_cols * width / new_w).astype(int),
                        0, width - 1))
        dist = cv2.resize(dist_small, (width, height),
                          interpolation=cv2.INTER_LINEAR)
        return dist.astype(np.float64) * factor, near
    raise BridgeError(
        "MODULE_NOT_INSTALLED",
        "边缘收缩/扩张节点需要 OpenCV（opencv-python）做距离变换，"
        "当前 Python 环境没有装。请在 MatteBox 运行时环境里运行，"
        "或先安装 opencv-python。")


def _penalty(z, shape):
    """Linear/Gaussian 软形态学惩罚：z=0 处 0，z=1 处 0.5，z>=2 处 1。"""
    z = np.clip(z, 0.0, None)
    if shape == "linear":
        return np.clip(0.5 * z, 0.0, 1.0)
    return np.clip(0.5 * z * z, 0.0, 1.0)  # gaussian 形衰减


def _level_displace(channel, displacements, shape, scale_y, scale_x,
                    soft_width):
    """逐层级等值线位移。

    displacements 与 _LEVELS 等长，是每个 alpha 层级的位移量
    （已按 scale 缩放的距离单位，正=外扩）；也可以是与 channel
    同形的二维数组，表示所有层级共用同一张逐像素位移图
    （强度图逐像素位移用）。soft_width>0 时 Linear/Gaussian 用惩罚
    函数做软位移（soft_width 也可以是逐像素数组）；=0 时
    Box/Circle 硬位移。
    返回 (result, solid_distance)：solid_distance 是到实心
    （alpha>=0.99）等值线的符号距离，供无实心峰值抬升用。
    """
    if isinstance(displacements, np.ndarray) and displacements.ndim == 2:
        disp_list = [displacements] * len(_LEVELS)
    else:
        disp_list = list(displacements)
    result = np.zeros_like(channel)
    solid_distance = None
    if np.any(np.asarray(soft_width) > 0):
        expand = min(float(np.min(d)) for d in disp_list) >= 0
        if expand:
            for level, disp in zip(_LEVELS, disp_list):
                dist = _signed_distance(channel, level, shape,
                                        scale_y, scale_x)
                if level == SOLID_LEVEL:
                    solid_distance = dist
                result = np.maximum(
                    result, level - _penalty((dist - disp) / soft_width,
                                             shape))
        else:
            result = np.ones_like(channel)
            for level, disp in zip(_LEVELS, disp_list):
                dist = _signed_distance(channel, level, shape,
                                        scale_y, scale_x)
                if level == SOLID_LEVEL:
                    solid_distance = dist
                result = np.minimum(
                    result, level + _penalty((disp - dist) / soft_width,
                                             shape))
        return np.clip(result, 0.0, 1.0), solid_distance
    prev_g = None
    prev_level = None
    for level, disp in zip(_LEVELS, disp_list):
        dist = _signed_distance(channel, level, shape, scale_y, scale_x)
        if level == SOLID_LEVEL:
            solid_distance = dist
        g = dist - disp
        if prev_g is not None:
            cross = (prev_g <= 0) & (g > 0)
            if cross.any():
                denom = np.where(g != prev_g, g - prev_g, 1.0)
                frac = np.where(g != prev_g, -prev_g / denom, 0.0)
                result = np.where(
                    cross, prev_level + frac * (level - prev_level), result)
        prev_g, prev_level = g, level
    result = np.where(prev_g <= 0, 1.0, result)
    return np.clip(result, 0.0, 1.0), solid_distance


def _metric(amount_x, amount_y):
    """把像素位移量换成 (scale_y, scale_x, 单位位移符号)。

    各向同性时 scale=1、位移用像素；各向异性时距离按
    1/|amount| 缩放，满量位移在缩放单位里是 1。
    """
    if abs(abs(amount_x) - abs(amount_y)) < 1e-9:
        return 1.0, 1.0, amount_x
    scale_x = 1.0 / max(abs(amount_x), 1e-6)
    scale_y = 1.0 / max(abs(amount_y), 1e-6)
    sign = 1.0 if amount_x >= 0 else -1.0
    return scale_y, scale_x, sign


def _amount_metric(amount_x, amount_y):
    """像素位移量 -> (scale_y, scale_x, 满量位移 unit)。

    单轴位移时另一轴 scale 取极大值，距离只沿位移轴量；
    各向同性 unit 是像素数，各向异性 unit 是 ±1（缩放单位）。
    """
    if amount_x == 0 or amount_y == 0:
        scale_y = 1.0 / abs(amount_y) if amount_y else 1e6
        scale_x = 1.0 / abs(amount_x) if amount_x else 1e6
        unit = 1.0 if (amount_x + amount_y) > 0 else -1.0
        return scale_y, scale_x, unit
    return _metric(amount_x, amount_y)


def _alpha_amount_step_full(alpha, amount_x, amount_y, shape, kind,
                            full_width=None, strength=None):
    """alpha 的一步 Amount 处理。kind: solid/soft/both。

    amount_x/amount_y 是像素位移（正=扩张）。X/Y 异号时按先 X 后 Y
    顺序拆两步（Fusion Circle 模式要求 X/Y 同号，异号无定义，
    这里给确定行为而不是乱算）。strength 是可选强度图，逐像素
    缩放这一步的位移量（实边/虚边/Both 三步都吃同一张图）；
    常数强度的等价捷径在 alpha_amount_step 里处理，这里收到
    的是非恒定强度图。
    """
    if amount_x == 0 and amount_y == 0:
        return alpha.copy()
    if (amount_x > 0) != (amount_y > 0) and amount_x != 0 and amount_y != 0:
        step = _alpha_amount_step_full(alpha, amount_x, 0.0, shape, kind,
                                       full_width, strength)
        return _alpha_amount_step_full(step, 0.0, amount_y, shape, kind,
                                       full_width, strength)
    scale_y, scale_x, unit = _amount_metric(amount_x, amount_y)
    if kind == "solid":
        weights = np.clip((_LEVELS - SOFT_LEVEL) /
                          (SOLID_LEVEL - SOFT_LEVEL), 0.0, 1.0)
    elif kind == "soft":
        weights = np.clip((SOLID_LEVEL - _LEVELS) /
                          (SOLID_LEVEL - SOFT_LEVEL), 0.0, 1.0)
    else:
        weights = np.ones_like(_LEVELS)
    if strength is None:
        displacements = unit * weights
    else:
        # 每层级一张逐像素位移图：满量 × 层级权重 × 强度。
        displacements = [unit * weight * strength for weight in weights]
    soft_width = 0.0
    if shape in ("linear", "gaussian"):
        base_width = max(abs(unit), 0.5) if scale_x == 1.0 else 1.0
        # 衰减宽度随强度同步缩放；强度 0 处最后钉回原样。
        soft_width = base_width if strength is None else np.maximum(
            base_width * strength, 1e-6)
    result, solid_distance = _level_displace(
        alpha, displacements, shape, scale_y, scale_x, soft_width)
    # 封顶/保底：实边扩张不越过当前虚边（透明区保持透明，半透明带
    # 压成硬边）；虚边收缩不吃实心（实心区保持实心）。
    if kind == "solid" and unit > 0:
        result = np.where(alpha <= SOFT_LEVEL, alpha, result)
        # 方案 B：无实心区域峰值抬升。离实心越远权重越满；
        # tau 随图宽缩放，Amount 约 0.0025 图宽时峰值明显抬升。
        tau = max(0.0025 * (full_width or alpha.shape[1]), 1.0)
        # 强度图下峰值抬升也按逐像素实际位移量算：reach 乘强度，
        # 黑区 reach=0、gamma=1，抬升自动消失。
        reach = abs(amount_x if amount_x else amount_y)
        if strength is not None:
            reach = reach * strength
        gamma = np.exp(-reach / tau)
        if solid_distance is not None:
            # solid_distance 是缩放单位；换回像素近似。
            dist_px = solid_distance / max(scale_x, 1e-9) \
                if scale_x == scale_y else solid_distance * \
                max(abs(amount_x), abs(amount_y))
            weight = np.clip((dist_px - 2.0 * reach) /
                             (4.0 * reach + 4.0), 0.0, 1.0)
        else:
            weight = np.ones_like(alpha)
        boosted = np.power(np.clip(result, 0.0, 1.0), gamma)
        result = result + weight * (boosted - result)
        result = np.where(alpha <= SOFT_LEVEL, alpha, result)
    if kind == "soft" and unit < 0:
        result = np.where(alpha >= SOLID_LEVEL, alpha, result)
    if strength is not None:
        # 黑区严格原样：零位移的等值线重建有层级量化误差，钉住。
        result = np.where(strength <= 0, alpha, result)
    return np.clip(result, 0.0, 1.0)


def _morph_offsets(channel, radius_x, radius_y, shape, expand):
    """无 OpenCV 时的偏移量形态学（小半径回退，正确但慢）。"""
    offsets = []
    for oy in range(-radius_y, radius_y + 1):
        for ox in range(-radius_x, radius_x + 1):
            nx = ox / radius_x if radius_x else 0.0
            ny = oy / radius_y if radius_y else 0.0
            inside = max(abs(nx), abs(ny)) <= 1.0 if shape == "box" \
                else nx * nx + ny * ny <= 1.0
            if inside:
                offsets.append((oy, ox))
    padded = np.pad(channel, ((radius_y, radius_y), (radius_x, radius_x)),
                    mode="edge")
    height, width = channel.shape
    result = None
    for oy, ox in offsets:
        view = padded[radius_y + oy:radius_y + oy + height,
                      radius_x + ox:radius_x + ox + width]
        if result is None:
            result = view.copy()
        elif expand:
            np.maximum(result, view, out=result)
        else:
            np.minimum(result, view, out=result)
    return result


def _morph_flat(channel, amount_x, amount_y, shape):
    """Box/Circle 灰度形态学（Both 与 fg 路径用），亚像素线性混合。"""
    expand = amount_x > 0 or amount_y > 0
    radius_x, radius_y = abs(amount_x), abs(amount_y)
    floor_x, floor_y = int(np.floor(radius_x)), int(np.floor(radius_y))
    ceil_x, ceil_y = int(np.ceil(radius_x)), int(np.ceil(radius_y))
    frac = max(radius_x - floor_x, radius_y - floor_y)

    def morph_int(rx, ry):
        if rx == 0 and ry == 0:
            return channel.copy()
        cv2 = _load_cv2()
        if cv2 is not None:
            kernel_shape = cv2.MORPH_RECT if shape == "box" \
                else cv2.MORPH_ELLIPSE
            kernel = cv2.getStructuringElement(
                kernel_shape, (2 * rx + 1, 2 * ry + 1))
            func = cv2.dilate if expand else cv2.erode
            return func(channel.astype(np.float32), kernel).astype(
                np.float64)
        return _morph_offsets(channel, rx, ry, shape, expand)

    low = morph_int(floor_x, floor_y)
    if frac < 1e-9:
        return low
    high = morph_int(ceil_x, ceil_y)
    return low + frac * (high - low)


def morph_channel(channel, amount_x, amount_y, shape):
    """单通道 Both 处理：Fusion 灰度形态学同族。

    Box/Circle 用结构元 min/max；Linear/Gaussian 用加权软形态学
    （等值线惩罚函数）。X/Y 异号拆顺序两步。
    """
    if amount_x == 0 and amount_y == 0:
        return channel.copy()
    if (amount_x > 0) != (amount_y > 0) and amount_x != 0 and amount_y != 0:
        step = morph_channel(channel, amount_x, 0.0, shape)
        return morph_channel(step, 0.0, amount_y, shape)
    if shape in ("linear", "gaussian"):
        return alpha_amount_step(channel, amount_x, amount_y, shape, "both")
    return np.clip(_morph_flat(channel, amount_x, amount_y, shape), 0.0, 1.0)


def _morph_strength_stack(channel, amount_x, amount_y, shape, strength):
    """Box/Circle 强度图 Both（fg 与 alpha 的 Both 步）：整数半径形态学栈按强度插值。

    每个像素的位移量 = Amount × 强度。把半径按 1px 步长做成
    形态学结果栈，像素按自己的位移量在相邻两档之间线性插值——
    与 morph_channel 亚像素混合是同一定义，所以强度梯度处边缘
    位置连续移动、只有一条边，不会像结果混合那样双边。
    只算强度>0 的包围盒（外扩位移余量取数），盒外原样。
    Amount 极大时档数封顶 64，步长随之变大、过渡略软。
    """
    rows = np.nonzero((strength > 0).any(axis=1))[0]
    cols = np.nonzero((strength > 0).any(axis=0))[0]
    y0, y1 = rows[0], rows[-1] + 1
    x0, x1 = cols[0], cols[-1] + 1
    margin = int(np.ceil(max(abs(amount_x), abs(amount_y)))) + 1
    cy0, cy1 = max(0, y0 - margin), min(channel.shape[0], y1 + margin)
    cx0, cx1 = max(0, x0 - margin), min(channel.shape[1], x1 + margin)
    crop = channel[cy0:cy1, cx0:cx1]
    crop_strength = strength[cy0:cy1, cx0:cx1]
    steps = int(np.clip(np.ceil(max(abs(amount_x), abs(amount_y))),
                        1, 64))
    pos = (crop_strength * steps).astype(np.float32)
    k_min = int(np.floor(strength[y0:y1, x0:x1].min() * steps))
    k_max = int(np.ceil(strength.max() * steps))
    accumulated = np.zeros(crop.shape, dtype=np.float32)
    for k in range(k_min, k_max + 1):
        weight = np.clip(1.0 - np.abs(pos - k), 0.0, 1.0)
        if not weight.any():
            continue
        scale = k / steps
        if scale == 0:
            level = crop
        else:
            level = _morph_flat(crop, amount_x * scale,
                                amount_y * scale, shape)
        accumulated += weight * level.astype(np.float32)
    result = channel.copy()
    result[y0:y1, x0:x1] = accumulated[y0 - cy0:y1 - cy0,
                                       x0 - cx0:x1 - cx0]
    return result


def _morph_strength_soft(channel, amount_x, amount_y, shape, strength):
    """Linear/Gaussian 强度图 Both（fg 与 alpha 的 Both 步）：逐像素位移的等值线惩罚。

    位移图 = unit × 强度，衰减宽度同步按强度缩放；强度为 0 的
    像素严格原样（软惩罚在零位移处会量化层级，必须钉住）。
    """
    scale_y, scale_x, unit = _amount_metric(amount_x, amount_y)
    displacements = unit * strength
    if scale_x == 1.0 and scale_y == 1.0:
        soft_width = np.maximum(np.abs(unit) * strength, 1e-6)
    else:
        soft_width = np.maximum(strength, 1e-6)
    result, _solid = _level_displace(channel, displacements, shape,
                                     scale_y, scale_x, soft_width)
    return np.where(strength <= 0, channel, result)


def morph_channel_strength(channel, amount_x, amount_y, shape, strength):
    """单通道 Both + 强度图：逐像素位移量 = Amount × 强度。

    strength 与 channel 同形、取值 0..1（白=全量、黑=不动）。
    强度为常数 c 时严格等价 morph_channel(Amount×c)；全黑等价
    不处理。X/Y 异号拆顺序两步，强度对每步同样生效。
    """
    strength = np.clip(np.asarray(strength, dtype=np.float64), 0.0, 1.0)
    if amount_x == 0 and amount_y == 0:
        return channel.copy()
    if strength.max() <= 0:
        return channel.copy()
    if strength.max() - strength.min() < 1e-6:
        c = float(strength.flat[0])
        return morph_channel(channel, amount_x * c, amount_y * c, shape)
    if (amount_x > 0) != (amount_y > 0) and amount_x != 0 and amount_y != 0:
        step = morph_channel_strength(channel, amount_x, 0.0, shape,
                                      strength)
        return morph_channel_strength(step, 0.0, amount_y, shape,
                                      strength)
    if shape in ("linear", "gaussian"):
        result = _morph_strength_soft(channel, amount_x, amount_y,
                                      shape, strength)
    else:
        result = _morph_strength_stack(channel, amount_x, amount_y,
                                       shape, strength)
    return np.clip(result, 0.0, 1.0)


def process_alpha(alpha, solid, soft, both, shape, strength=None):
    """alpha 路径：实边 → 虚边 → Both 按面板顺序顺序叠加。

    solid/soft/both 是 (amount_x_px, amount_y_px) 元组。
    strength 是可选强度图，逐像素缩放三步各自的位移量
    （实边步 c×实边量、虚边步 c×虚边量、Both 步 c×Both 量），
    顺序与钳制按缩放后的当前状态执行；强度为常数 c 时等价
    三个滑杆都乘 c；None 等价全白（原行为）。
    """
    result = alpha
    if solid != (0.0, 0.0):
        result = alpha_amount_step(result, solid[0], solid[1], shape,
                                   "solid", strength=strength)
    if soft != (0.0, 0.0):
        result = alpha_amount_step(result, soft[0], soft[1], shape,
                                   "soft", strength=strength)
    if both != (0.0, 0.0):
        if strength is None:
            result = morph_channel(result, both[0], both[1], shape)
        else:
            result = morph_channel_strength(result, both[0], both[1],
                                            shape, strength)
    return np.clip(result, 0.0, 1.0)


def alpha_amount_step(alpha, amount_x, amount_y, shape, kind,
                      strength=None):
    """alpha 一步 Amount 的 ROI 版：只算主体包围盒+位移余量。

    盒外 alpha<=0.01，收缩/实边扩张不改变它；虚边/Both 扩张
    伸进的范围在余量内。主体占满画面时退化为全幅计算。
    strength 是可选强度图：全黑这一步不动；常数 c 严格等价
    Amount×c 的均匀结果；非恒定才走逐像素位移。
    """
    if amount_x == 0 and amount_y == 0:
        return alpha.copy()
    if strength is not None:
        strength = np.clip(np.asarray(strength, dtype=np.float64),
                           0.0, 1.0)
        if strength.max() <= 0:
            return alpha.copy()
        if strength.max() - strength.min() < 1e-6:
            c = float(strength.flat[0])
            return alpha_amount_step(alpha, amount_x * c, amount_y * c,
                                     shape, kind)
    rows = np.nonzero((alpha > SOFT_LEVEL).any(axis=1))[0]
    cols = np.nonzero((alpha > SOFT_LEVEL).any(axis=0))[0]
    if len(rows) == 0:
        return alpha.copy()
    margin = int(np.ceil(max(abs(amount_x), abs(amount_y)))) + 2
    y0 = max(0, rows[0] - margin)
    y1 = min(alpha.shape[0], rows[-1] + margin + 1)
    x0 = max(0, cols[0] - margin)
    x1 = min(alpha.shape[1], cols[-1] + margin + 1)
    if y0 == 0 and x0 == 0 and y1 == alpha.shape[0] \
            and x1 == alpha.shape[1]:
        return _alpha_amount_step_full(alpha, amount_x, amount_y,
                                       shape, kind, strength=strength)
    result = alpha.copy()
    result[y0:y1, x0:x1] = _alpha_amount_step_full(
        alpha[y0:y1, x0:x1], amount_x, amount_y, shape, kind,
        full_width=alpha.shape[1],
        strength=None if strength is None else strength[y0:y1, x0:x1])
    return result

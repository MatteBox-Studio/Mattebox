# -*- coding: utf-8 -*-
"""色彩数学（纯函数，不碰文件）：曲线、原色矩阵、色域转换、通道模型、
调色、ACES 近似。color_nodes.py 拿它逐帧处理序列。

约定：所有函数吃 float32/float64 的 numpy 数组，最后一维是 RGB 三通道，
数值不预先限幅（线性光可以 >1），限幅只发生在写 8 位 PNG 时。
不认识的空间/曲线名抛 ValueError，调用方翻译成中文 BridgeError。
"""
from __future__ import annotations

import numpy as np

# 原色 (x, y) 与白点。sRGB 与 Rec.709 原色相同、曲线不同；
# ACEScg 是 AP1、ACES2065-1 是 AP0，白点都是 D60。
SPACES = {
    "srgb": {"primaries": ((0.64, 0.33), (0.30, 0.60), (0.15, 0.06)),
             "white": (0.3127, 0.3290), "curve": "srgb"},
    "rec709": {"primaries": ((0.64, 0.33), (0.30, 0.60), (0.15, 0.06)),
               "white": (0.3127, 0.3290), "curve": "rec709"},
    "rec2020": {"primaries": ((0.708, 0.292), (0.170, 0.797), (0.131, 0.046)),
                "white": (0.3127, 0.3290), "curve": "rec709"},
    "p3_d65": {"primaries": ((0.680, 0.320), (0.265, 0.690), (0.150, 0.060)),
               "white": (0.3127, 0.3290), "curve": "srgb"},
    "adobe_rgb": {"primaries": ((0.64, 0.33), (0.21, 0.71), (0.15, 0.06)),
                  "white": (0.3127, 0.3290), "curve": "gamma22"},
    "acescg": {"primaries": ((0.713, 0.293), (0.165, 0.830), (0.128, 0.044)),
               "white": (0.32168, 0.33767), "curve": "linear"},
    "aces2065": {"primaries": ((0.7347, 0.2653), (0.0, 1.0), (0.0001, -0.077)),
                 "white": (0.32168, 0.33767), "curve": "linear"},
    "linear_srgb": {"primaries": ((0.64, 0.33), (0.30, 0.60), (0.15, 0.06)),
                    "white": (0.3127, 0.3290), "curve": "linear"},
}
SPACE_ALIASES = {
    "sRGB": "srgb", "Rec.709": "rec709", "Rec709": "rec709",
    "Rec.2020": "rec2020", "Rec2020": "rec2020", "P3-D65": "p3_d65",
    "Display P3": "p3_d65", "AdobeRGB": "adobe_rgb",
    "Adobe RGB (1998)": "adobe_rgb", "ACEScg": "acescg",
    "ACES2065-1": "aces2065", "ACES 2065-1": "aces2065",
    "Linear sRGB": "linear_srgb", "linear": "linear_srgb",
    "scene_linear": "acescg",
}
CURVES = ("linear", "srgb", "rec709", "gamma18", "gamma22", "gamma24", "gamma26")


def canonical_space(name):
    """空间名归一化：认别名，认不出回 None（调用方报错，不猜）。"""
    if not isinstance(name, str):
        return None
    if name in SPACES:
        return name
    return SPACE_ALIASES.get(name) or SPACE_ALIASES.get(name.strip())


def _xy_to_xyz(x, y):
    return np.array([x / y, 1.0, (1.0 - x - y) / y], dtype=np.float64)


def rgb_to_xyz_matrix(space):
    """由原色+白点算 RGB→XYZ 矩阵（标准做法：原色 XYZ 列向量按白点定标）。"""
    spec = SPACES[space]
    cols = np.column_stack([_xy_to_xyz(x, y) for x, y in spec["primaries"]])
    white = _xy_to_xyz(*spec["white"])
    scale = np.linalg.solve(cols, white)
    return cols * scale  # 每列乘对应定标


_BRADFORD = np.array([[0.8951, 0.2664, -0.1614],
                      [-0.7502, 1.7135, 0.0367],
                      [0.0389, -0.0685, 1.0296]], dtype=np.float64)


def adaptation_matrix(src_white_xy, dst_white_xy):
    """Bradford 白点适应：源白点 → 目标白点（XYZ 空间里）。"""
    if src_white_xy == dst_white_xy:
        return np.eye(3)
    src = _BRADFORD @ _xy_to_xyz(*src_white_xy)
    dst = _BRADFORD @ _xy_to_xyz(*dst_white_xy)
    return np.linalg.inv(_BRADFORD) @ np.diag(dst / src) @ _BRADFORD


def conversion_matrix(src_space, dst_space, white_adaptation=True):
    """线性光下 src 原色 → dst 原色的 3x3 矩阵。"""
    m = np.linalg.inv(rgb_to_xyz_matrix(dst_space)) @ rgb_to_xyz_matrix(src_space)
    if white_adaptation:
        adapt = adaptation_matrix(SPACES[src_space]["white"],
                                  SPACES[dst_space]["white"])
        m = np.linalg.inv(rgb_to_xyz_matrix(dst_space)) @ adapt \
            @ rgb_to_xyz_matrix(src_space)
    return m


def apply_matrix(rgb, matrix):
    return rgb @ matrix.T


def curve_to_linear(values, curve):
    """去掉曲线（OETF 的逆）：显示编码值 → 线性光。负数按符号延拓，不出 NaN。"""
    v = np.asarray(values, dtype=np.float64)
    sign = np.sign(v)
    a = np.abs(v)
    if curve == "linear":
        return v.copy()
    if curve == "srgb":
        return sign * np.where(a <= 0.04045, a / 12.92,
                               ((a + 0.055) / 1.055) ** 2.4)
    if curve == "rec709":
        return sign * np.where(a < 0.081, a / 4.5,
                               ((a + 0.099) / 1.099) ** (1.0 / 0.45))
    if curve.startswith("gamma"):
        gamma = int(curve[5:]) / 10.0
        return sign * a ** gamma
    raise ValueError("不认识的曲线：%s" % curve)


def linear_to_curve(values, curve):
    """加曲线：线性光 → 显示编码值。"""
    v = np.asarray(values, dtype=np.float64)
    sign = np.sign(v)
    a = np.abs(v)
    if curve == "linear":
        return v.copy()
    if curve == "srgb":
        return sign * np.where(a <= 0.0031308, a * 12.92,
                               1.055 * a ** (1.0 / 2.4) - 0.055)
    if curve == "rec709":
        return sign * np.where(a < 0.018, a * 4.5,
                               1.099 * a ** 0.45 - 0.099)
    if curve.startswith("gamma"):
        gamma = int(curve[5:]) / 10.0
        return sign * a ** (1.0 / gamma)
    raise ValueError("不认识的曲线：%s" % curve)


def convert_space(rgb, src_space, dst_space, remove_curve=True,
                  add_curve=True, white_adaptation=True,
                  src_curve=None, dst_curve=None):
    """完整色域转换：去源曲线 → 原色矩阵（含白点适应）→ 加目标曲线。
    remove/add 关掉时只换原色（转线性工作流：去曲线、目标选 linear）。"""
    out = np.asarray(rgb, dtype=np.float64)
    if remove_curve:
        out = curve_to_linear(out, src_curve or SPACES[src_space]["curve"])
    if src_space != dst_space or white_adaptation:
        out = apply_matrix(out, conversion_matrix(
            src_space, dst_space, white_adaptation))
    if add_curve:
        out = linear_to_curve(out, dst_curve or SPACES[dst_space]["curve"])
    return out


# ---- ACES 色调映射（无 PyOpenColorIO 时的内置数学，诚实标注为近似）----
def aces_filmic(rgb):
    """Narkowicz ACES filmic 拟合：单调、0→0、大值→1。不是 OCIO 的
    ACES RRT+ODT 全链，只是形状接近的近似，回包里必须标注。"""
    x = np.maximum(np.asarray(rgb, dtype=np.float64), 0.0)
    return np.clip((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                   0.0, 1.0)


def aces_fitted(rgb):
    """Stephen Hill ACES fitted（含 AP1 饱和矩阵的简化版：只做 RRT/ODT 曲线
    部分，饱和矩阵省略并在文档注明）。"""
    x = np.maximum(np.asarray(rgb, dtype=np.float64), 0.0)
    a = x * (x + 0.0245786) - 0.000090537
    b = x * (0.983729 * x + 0.4329510) + 0.238081
    return np.clip(a / b, 0.0, 1.0)


# ---- 通道模型互转（Fusion ColorSpace 节点）----
def _rgb_to_hsv(rgb):
    v = np.asarray(rgb, dtype=np.float64)
    mx = v.max(axis=-1)
    mn = v.min(axis=-1)
    diff = mx - mn
    hue = np.zeros_like(mx)
    mask = diff > 1e-12
    r, g, b = v[..., 0], v[..., 1], v[..., 2]
    idx = mask & (mx == r)
    hue[idx] = (60.0 * ((g - b)[idx] / diff[idx]) + 360.0) % 360.0
    idx = mask & (mx == g)
    hue[idx] = 60.0 * ((b - r)[idx] / diff[idx]) + 120.0
    idx = mask & (mx == b)
    hue[idx] = 60.0 * ((r - g)[idx] / diff[idx]) + 240.0
    sat = np.where(mx > 1e-12, diff / np.maximum(mx, 1e-12), 0.0)
    return np.stack([hue / 360.0, sat, mx], axis=-1)


def _hsv_to_rgb(hsv):
    h = (np.asarray(hsv, dtype=np.float64)[..., 0] % 1.0) * 6.0
    s = hsv[..., 1]
    v = hsv[..., 2]
    i = np.floor(h).astype(int) % 6
    f = h - np.floor(h)
    p = v * (1.0 - s)
    q = v * (1.0 - f * s)
    t = v * (1.0 - (1.0 - f) * s)
    out = np.zeros(hsv.shape, dtype=np.float64)
    table = [(v, t, p), (q, v, p), (p, v, t), (p, q, v), (t, p, v), (v, p, q)]
    for k in range(6):
        sel = i == k
        for ch in range(3):
            out[..., ch] = np.where(sel, table[k][ch], out[..., ch])
    return out


def _rgb_to_hls(rgb):
    hsv = _rgb_to_hsv(rgb)
    mx = rgb.max(axis=-1)
    mn = rgb.min(axis=-1)
    lightness = (mx + mn) / 2.0
    diff = mx - mn
    sat = np.zeros_like(lightness)
    low = (lightness <= 0.5) & (diff > 1e-12)
    high = (lightness > 0.5) & (diff > 1e-12)
    sat[low] = diff[low] / np.maximum(mx[low] + mn[low], 1e-12)
    sat[high] = diff[high] / np.maximum(2.0 - mx[high] - mn[high], 1e-12)
    return np.stack([hsv[..., 0], lightness, sat], axis=-1)


def _hls_to_rgb(hls):
    h, lightness, s = hls[..., 0], hls[..., 1], hls[..., 2]
    m2 = np.where(lightness <= 0.5, lightness * (1.0 + s),
                  lightness + s - lightness * s)
    m1 = 2.0 * lightness - m2
    if np.all(s <= 1e-12):
        return np.stack([lightness] * 3, axis=-1)

    def hue_to_rgb(m1_, m2_, hue):
        hue = hue % 1.0
        return np.select(
            [hue < 1.0 / 6.0, hue < 0.5, hue < 2.0 / 3.0],
            [m1_ + (m2_ - m1_) * 6.0 * hue, m2_,
             m1_ + (m2_ - m1_) * (2.0 / 3.0 - hue) * 6.0],
            default=m1_)
    return np.stack([hue_to_rgb(m1, m2, h + 1.0 / 3.0),
                     hue_to_rgb(m1, m2, h),
                     hue_to_rgb(m1, m2, h - 1.0 / 3.0)], axis=-1)


_YUV = np.array([[0.299, 0.587, 0.114],
                 [-0.14713, -0.28886, 0.436],
                 [0.615, -0.51499, -0.10001]])
_YIQ = np.array([[0.299, 0.587, 0.114],
                 [0.596, -0.274, -0.322],
                 [0.211, -0.523, 0.312]])

COLOR_TYPES = ("hsv", "hls", "yuv", "yiq", "cmy", "xyz", "negative", "bw")


def rgb_to_color(rgb, color_type):
    """RGB → 目标通道模型（Fusion 的 To Color）。bw 是有损的（只留亮度）。"""
    v = np.asarray(rgb, dtype=np.float64)
    if color_type == "hsv":
        return _rgb_to_hsv(v)
    if color_type == "hls":
        return _rgb_to_hls(v)
    if color_type == "yuv":
        # U/V 是有符号色度（U ±0.44、V ±0.62），节点间走 8 位
        # PNG 时负数/超 1 会被限幅截掉、转回来颜色全错（纯红
        # 转回变蓝，第2轮实测）。色度通道按 0.5+0.5*色度 存
        # （居中+缩放，落在 0.19..0.81），to_rgb 时逆回去，
        # 链上往返才成立。
        out = v @ _YUV.T
        out[..., 1:] = 0.5 + 0.5 * out[..., 1:]
        return out
    if color_type == "yiq":
        out = v @ _YIQ.T
        out[..., 1:] = 0.5 + 0.5 * out[..., 1:]
        return out
    if color_type == "cmy":
        return 1.0 - v
    if color_type == "xyz":
        return apply_matrix(v, rgb_to_xyz_matrix("srgb"))
    if color_type == "negative":
        return 1.0 - v
    if color_type == "bw":
        lum = v @ np.array([0.2126, 0.7152, 0.0722])
        return np.stack([lum] * 3, axis=-1)
    raise ValueError("不认识的通道模型：%s" % color_type)


def color_to_rgb(values, color_type):
    """目标通道模型 → RGB（Fusion 的 To RGB），与 rgb_to_color 互逆
    （bw 除外：灰度原样返回，颜色信息已丢）。"""
    v = np.asarray(values, dtype=np.float64)
    if color_type == "hsv":
        return _hsv_to_rgb(v)
    if color_type == "hls":
        return _hls_to_rgb(v)
    if color_type == "yuv":
        work = v.copy()
        work[..., 1:] = (work[..., 1:] - 0.5) * 2.0
        return work @ np.linalg.inv(_YUV).T
    if color_type == "yiq":
        work = v.copy()
        work[..., 1:] = (work[..., 1:] - 0.5) * 2.0
        return work @ np.linalg.inv(_YIQ).T
    if color_type in ("cmy", "negative"):
        return 1.0 - v
    if color_type == "xyz":
        return apply_matrix(v, np.linalg.inv(rgb_to_xyz_matrix("srgb")))
    if color_type == "bw":
        return v.copy()
    raise ValueError("不认识的通道模型：%s" % color_type)


# ---- 调色（Fusion ColorCorrector 的可实现子集，参数名与 C++ schema 一致）----
RANGES = ("master", "shadows", "midtones", "highlights")
SUPPRESS_COLORS = ("red", "yellow", "green", "cyan", "blue", "magenta")


def _range_weight(lum, range_name, params):
    """阴影/中间调/高光的权重掩码（平滑过渡，Fusion Ranges 页的
    shadow/midtone/highlight 范围参数控制拐点）。"""
    if range_name == "master":
        return np.ones_like(lum)
    s_end = float(params.get("range_shadow_end", 0.25))
    h_start = float(params.get("range_highlight_start", 0.75))
    if range_name == "shadows":
        return np.clip(1.0 - lum / max(s_end, 1e-6), 0.0, 1.0) ** 2
    if range_name == "highlights":
        return np.clip((lum - h_start) / max(1.0 - h_start, 1e-6),
                       0.0, 1.0) ** 2
    return np.clip(1.0 - np.abs(lum - 0.5) * 2.0, 0.0, 1.0) ** 2


def _apply_range(rgb, range_name, params):
    """一段调色：色轮偏移(tint rgb)/色相/饱和/对比/增益/黑位/伽马/亮度。
    全部默认值时恒等。权重按进入本段时的亮度算，段间不串扰掩码。"""
    p = lambda key, default: float(params.get("%s_%s" % (range_name, key),
                                              default))
    tint = np.array([p("tint_r", 0.0), p("tint_g", 0.0), p("tint_b", 0.0)])
    hue_deg, sat = p("hue", 0.0), p("saturation", 1.0)
    contrast, gain = p("contrast", 1.0), p("gain", 1.0)
    lift, gamma, bright = p("lift", 0.0), p("gamma", 1.0), p("brightness", 0.0)
    if (not tint.any() and hue_deg == 0.0 and sat == 1.0 and contrast == 1.0
            and gain == 1.0 and lift == 0.0 and gamma == 1.0 and bright == 0.0):
        return rgb
    lum = rgb @ np.array([0.2126, 0.7152, 0.0722])
    weight = _range_weight(np.clip(lum, 0.0, 1.0), range_name, params)[..., None]
    out = rgb.copy()
    out = out + tint * weight
    if hue_deg != 0.0 or sat != 1.0:
        # 饱和度按亮度口径（0.2126/0.7152/0.0722，与 suppress/bw
        # 一致）：sat=0 得亮度灰（纯红≈54），不是 HSV 明度灰
        # （纯红会变白 255）。色相旋转仍走 HSV，旋完再按亮度缩放饱和。
        work = out
        if hue_deg != 0.0:
            hsv = _rgb_to_hsv(np.clip(work, 0.0, None))
            hsv[..., 0] = (hsv[..., 0] + hue_deg / 360.0) % 1.0
            work = _hsv_to_rgb(hsv)
        if sat != 1.0:
            lum_work = (work @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
            work = lum_work + (work - lum_work) * sat
        # 以 tint 后的 out 为基准混合：以前拿原 rgb 当基准，
        # shadows 等 weight<1 时 tint 被 weight 乘了两次、变淡。
        out = out + (work - out) * weight
    # lift/gain/gamma/contrast/brightness：标准 lift-gamma-gain 顺序，
    # contrast 绕 0.5 中灰，brightness 是整体偏移。恒等子运算
    # 跳过：gamma=1 以前也做全图 abs()**1.0+sign，1080p 每段
    # 白花几十毫秒，四段叠加更明显。
    if lift == 0.0 and gain == 1.0 and gamma == 1.0 \
            and contrast == 1.0 and bright == 0.0:
        return out
    graded = (out + lift * (1.0 - out)) * gain if (lift or gain != 1.0) else out
    if gamma != 1.0:
        graded = np.sign(graded) * np.abs(graded) ** (1.0 / max(gamma, 1e-6))
    if contrast != 1.0 or bright:
        graded = (graded - 0.5) * contrast + 0.5 + bright
    # 基准用 tint 后的 out，不用原 rgb：以前 tint 先乘 weight、
    # 末段混合又乘一次，阴影 tint 增量只有预期的 weight 倍
    # （weight=0.25 时只剩 1/16）。hue/sat 分支同理已修。
    return out + (graded - out) * weight


def _apply_levels(rgb, params):
    black = float(params.get("level_black", 0.0))
    white = float(params.get("level_white", 1.0))
    gamma = float(params.get("level_gamma", 1.0))
    low = float(params.get("level_out_low", 0.0))
    high = float(params.get("level_out_high", 1.0))
    if (black, white, gamma, low, high) == (0.0, 1.0, 1.0, 0.0, 1.0):
        return rgb
    span = max(white - black, 1e-6)
    out = np.clip((rgb - black) / span, 0.0, None)
    out = out ** (1.0 / max(gamma, 1e-6))
    return low + out * (high - low)


def _apply_suppress(rgb, params):
    """六色抑制：把主导色相扇区往灰度拉（去溢色类操作），强度 0..1。"""
    strengths = {c: float(params.get("suppress_%s" % c, 0.0))
                 for c in SUPPRESS_COLORS}
    if not any(strengths.values()):
        return rgb
    hsv = _rgb_to_hsv(np.clip(rgb, 0.0, None))
    hue = hsv[..., 0] * 360.0
    centers = {"red": 0.0, "yellow": 60.0, "green": 120.0,
               "cyan": 180.0, "blue": 240.0, "magenta": 300.0}
    factor = np.ones_like(hue)
    for color, strength in strengths.items():
        if strength <= 0:
            continue
        dist = np.abs((hue - centers[color] + 180.0) % 360.0 - 180.0)
        sector = np.clip(1.0 - dist / 60.0, 0.0, 1.0)
        factor = factor * (1.0 - strength * sector * hsv[..., 1])
    lum = (rgb @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
    return lum + (rgb - lum) * factor[..., None]


def histogram_equalize(rgb):
    """逐通道直方图均衡（8 位量化后 CDF 映射），Fusion Histogram Equalize。"""
    out = np.empty_like(rgb)
    flat = rgb.reshape(-1, 3)
    result = out.reshape(-1, 3)
    for ch in range(3):
        quantized = np.clip(np.round(flat[:, ch] * 255.0), 0, 255).astype(int)
        hist = np.bincount(quantized, minlength=256).astype(np.float64)
        cdf = np.cumsum(hist)
        # 常量通道（纯色帧）均衡后应保持原值：以前 cdf.min() 是
        # 0（低端空 bin），常量 0.5 被映射成 1.0 整幅变白。
        nonzero = cdf[hist > 0]
        cdf_min = nonzero.min() if nonzero.size else 0.0
        if cdf.max() <= cdf_min:
            result[:, ch] = quantized / 255.0
        else:
            result[:, ch] = ((cdf - cdf_min)
                             / (cdf.max() - cdf_min))[quantized]
    return out


def color_correct(rgb, params):
    """调色全链：Levels → 四段 Colors → Suppress → Histogram。
    pre-divide/post-multiply 由调用方按 alpha 处理（这里只碰 RGB）。"""
    out = np.asarray(rgb, dtype=np.float64)
    out = _apply_levels(out, params)
    for range_name in RANGES:
        out = _apply_range(out, range_name, params)
    out = _apply_suppress(out, params)
    mode = params.get("histogram_mode", "keep")
    if mode == "equalize":
        out = histogram_equalize(np.clip(out, 0.0, 1.0))
    elif mode not in ("keep", None, ""):
        # match 需要参考帧统计，color_nodes 层处理/报错，这里不假装。
        raise ValueError("histogram_mode=%s 不在纯函数层处理" % mode)
    # 极端参数叠加（gain8+gamma0.1+contrast4 多段）会溢出 inf，
    # 写帧量化时 astype 溢出出怪值。钳到有限大值，下游 clip 到
    # 0..1 写出就是纯白，不出 NaN/inf。
    return np.nan_to_num(out, nan=0.0, posinf=1e6, neginf=-1e6)

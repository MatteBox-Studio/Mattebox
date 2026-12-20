# -*- coding: utf-8 -*-
"""色彩类节点（调色 / OCIO / 色域转线性 / 通道模型）的序列帧处理。

四个桥方法共用一条管线：读输入序列（PNG/JPG，float 0..1）→ 逐帧
numpy 变换（color_math.py）→ 写 PNG 序列到节点自己的 out_dir。
alpha 原样保留（pre-divide/post-multiply 开了才动 RGB 与 alpha 的关系）；
effect mask（蓝口）给了就按蒙版亮度混合原图与结果（Fusion 语义）。
进度走 taskProgress（带 node_id），停止/暂停走 task_control 现有机制。

诚实边界：PNG 序列是 8 位，线性光 >1 的部分写出时会被限幅到 1，
回包里 clipped 字段会说明；要保浮点请走 EXR 导出节点。
OCIO：装了 PyOpenColorIO 且给了 config 就真用 config；没装/没 config
时用内置数学（原色矩阵+曲线+ACES 近似），回包 ocio_engine 明确标注，
选了内置认不出的空间且没 config 直接中文报错，绝不假装转了。
"""
from __future__ import annotations

import os

import numpy as np

import color_math
from common import (
    BridgeError, _as_bool, _check_frame_numbers_match,
    _check_sequence_contiguous, _check_str, _expand_pattern,
    _merged_node_params, route_window, unknown_node_params_warning)
from node_outputs import build_outputs, prepare_frame_out_dir, require_out_dir
from task_control import _check_stop, _set_partial, emit_progress

_BUILTIN_LOOKS = ("", "none", "aces_filmic", "aces_fitted")


def _merged_params(params):
    """节点参数可以平铺，也可以放在 node_params 里（工程文件原样透传）。
    node_params 不是对象就报错，不静默忽略（见 common）。"""
    return _merged_node_params(params)


def _input_files(params):
    files = params.get("frames") or params.get("input_files")
    if files:
        if not isinstance(files, list) or not all(
                isinstance(f, str) for f in files):
            raise BridgeError("PARAM_INVALID",
                              "frames 必须是图片文件路径的列表。")
        missing = [f for f in files if not os.path.isfile(f)]
        if missing:
            raise BridgeError("FILE_NOT_FOUND",
                              "输入序列里有文件找不到：%s" % missing[0])
        _check_sequence_contiguous(list(files), "输入序列")
        # 列表逆序/乱序按帧号排正：以前原样接受，输出整段
        # 倒序还报成功（第2轮实测）。无帧号的保持原序。
        import re as _re
        def _no(p):
            m = _re.search(r"(\d+)\.[^.]+$", os.path.basename(p))
            return int(m.group(1)) if m else None
        if all(_no(p) is not None for p in files):
            return sorted(files, key=_no)
        return list(files)
    pattern = params.get("input_pattern") or ""
    if not pattern and params.get("input_dir"):
        _check_str(params["input_dir"], "输入目录")
        input_name = params.get("input_name", "frame_%04d.png")
        _check_str(input_name, "输入帧文件名")
        if (os.path.isabs(input_name) or "/" in input_name
                or "\\" in input_name or input_name in (".", "..")):
            raise BridgeError(
                "PARAM_INVALID",
                "输入帧文件名只能是文件名（比如 frame_%04d.png），"
                "不能带目录：%s" % input_name)
        pattern = os.path.join(params["input_dir"], input_name)
    _check_str(pattern, "输入序列")
    if not pattern:
        raise BridgeError(
            "PARAM_INVALID",
            "没给输入序列：上游节点还没跑，或者没接线。"
            "先跑上游节点，再跑这个节点。")
    files = _expand_pattern(pattern)
    if not files:
        raise BridgeError(
            "FILE_NOT_FOUND",
            "输入序列一帧都找不到：%s\n上游节点的结果可能被删了，"
            "重新跑一遍上游节点。" % pattern)
    # 中间缺号不能静默重编号：缺 0002 后面全错位一帧还假成功。
    _check_sequence_contiguous(files, "输入序列", pattern)
    return files


def _effect_mask_files(params):
    """效果蒙版序列（可选）。配对/帧号检查在按时间线范围切完两路后做：
    两路各有自己的 origin，切出来的总帧数本来就可能不同。"""
    pattern = params.get("effect_mask_pattern") or ""
    if not pattern:
        return None
    _check_str(pattern, "效果蒙版序列")
    files = _expand_pattern(pattern)
    if not files:
        raise BridgeError(
            "FILE_NOT_FOUND",
            "效果蒙版序列一帧都找不到：%s\n先跑上游节点，或断开蓝口。"
            % pattern)
    return files


def _read_frame(path):
    """读一帧 → (rgb float64 HxWx3 0..1, alpha float64 HxW 或 None)。"""
    try:
        from PIL import Image
    except ImportError:
        raise BridgeError("NO_IMAGE_LIB",
                          "没装 Pillow，读不了图片帧。装 Pillow 再试。")
    try:
        with Image.open(path) as img:
            img.load()
            if img.mode.startswith("I;16") or img.mode == "I":
                # 16 位灰度按 /65535 缩放：convert("RGB") 会把
                # >255 的值截成纯白，半灰变全白。
                grey = np.clip(np.asarray(img, dtype=np.float64)
                               / 65535.0, 0.0, 1.0)
                return np.dstack([grey, grey, grey]), None
            if img.mode in ("RGBA", "LA", "PA") or (
                    img.mode == "P" and "transparency" in img.info):
                rgba = np.asarray(img.convert("RGBA"), dtype=np.float64)
                return rgba[..., :3] / 255.0, rgba[..., 3] / 255.0
            rgb = np.asarray(img.convert("RGB"), dtype=np.float64)
            return rgb / 255.0, None
    except BridgeError:
        raise
    except Exception as e:
        raise BridgeError("SEQUENCE_FRAME_CORRUPT",
                          "这帧图片读不出来，文件可能坏了：%s\n%s" % (path, e))


def _write_frame(path, rgb, alpha):
    """写一帧 PNG（8 位）。返回被限幅的像素比例（>1 或 <0 的通道占比）。"""
    from PIL import Image
    if not np.all(np.isfinite(rgb)) or (
            alpha is not None and not np.all(np.isfinite(alpha))):
        raise BridgeError(
            "PARAM_INVALID",
            "变换结果里有非有限数值（NaN/无穷大），写出来会是黑帧。"
            "检查自定义原色/调色参数是不是退化或过头了。")
    clipped = float(np.mean((rgb > 1.0) | (rgb < 0.0))) if rgb.size else 0.0
    data = np.clip(np.round(rgb * 255.0), 0, 255).astype(np.uint8)
    if alpha is not None:
        a = np.clip(np.round(alpha * 255.0), 0, 255).astype(np.uint8)
        Image.fromarray(np.dstack([data, a]), "RGBA").save(path, compress_level=1)
    else:
        Image.fromarray(data, "RGB").save(path, compress_level=1)
    return clipped


def _pre_post(rgb, alpha, params, transform):
    """pre-divide/post-multiply（Fusion 语义）：预乘图先除 alpha 再调色、
    调完乘回去，边缘不发黑。alpha 为 None 或开关没开时直接变换。"""
    pre = _as_bool(params, "pre_divide", False, "预除开关")
    post = _as_bool(params, "post_multiply", False, "后乘开关")
    work = rgb
    if pre and alpha is not None:
        safe = np.maximum(alpha, 1e-6)[..., None]
        work = np.where(alpha[..., None] > 1e-6, rgb / safe, rgb)
    out = transform(work)
    if post and alpha is not None:
        out = out * alpha[..., None]
    return out


def _preflight_sizes(files, masks, label):
    """写之前先把每帧尺寸对一遍（只读头+verify）：中途变尺寸/
    蒙版尺寸不符要在动笔前中文报错，不能写一半才炸英文广播错、
    留半截输出。返回输入尺寸 (h, w)。"""
    from PIL import Image
    size = None
    for index, src in enumerate(files):
        try:
            with Image.open(src) as img:
                wh = img.size
                img.verify()
        except Exception as e:
            raise BridgeError(
                "SEQUENCE_FRAME_CORRUPT",
                "%s的第 %d 帧图片读不出来，文件可能坏了：%s\n%s"
                % (label, index, src, e))
        if size is None:
            size = (wh[1], wh[0])
        elif (wh[1], wh[0]) != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "输入序列帧尺寸不一致：第 %d 帧是 %dx%d，前面的是 "
                "%dx%d。检查上游输出，别把不同尺寸的帧混在一个序列里。"
                % (index, wh[0], wh[1], size[1], size[0]))
        if masks is not None:
            try:
                with Image.open(masks[index]) as img:
                    mask_wh = img.size
                    img.verify()
            except Exception as e:
                raise BridgeError(
                    "SEQUENCE_FRAME_CORRUPT",
                    "效果蒙版第 %d 帧图片读不出来，文件可能坏了：%s\n%s"
                    % (index, masks[index], e))
            if mask_wh != (size[1], size[0]):
                raise BridgeError(
                    "SEQUENCE_FRAME_MISMATCH",
                    "效果蒙版尺寸和输入对不上：第 %d 帧蒙版是 %dx%d，"
                    "输入是 %dx%d，没法逐帧混合。检查蓝口接的是不是"
                    "同一段素材、尺寸是不是一致。"
                    % (index, mask_wh[0], mask_wh[1], size[1], size[0]))
    return size


def _run_sequence(params, label, transform, extra_result=None):
    """四节点共用管线。transform(rgb, params, index) → 新 rgb。"""
    params = _merged_params(params)
    # pre/post 开关先验：以前第一帧变换时才验，旧输出已被
    # prepare_frame_out_dir 清掉，坏参数毁掉上次好结果。
    _as_bool(params, "pre_divide", False, "预除开关")
    _as_bool(params, "post_multiply", False, "后乘开关")
    files = _input_files(params)
    masks = _effect_mask_files(params)
    # 时间线入/出点：只处理这一段，两路各按自己的 origin 切。输出按
    # 0 起重新编号，帧号起点由界面记在节点结果的 origin 里（和抠像/
    # CorridorKey 一套口径）。
    legacy_window = params.get("timeline_in") is None \
        and params.get("timeline_out") is None
    if masks is not None and legacy_window:
        # 老调用没有全局范围：先按原口径查两路帧号和帧数完全一致。
        if len(masks) != len(files):
            raise BridgeError(
                "PARAM_INVALID",
                "效果蒙版有 %d 帧，输入有 %d 帧，帧数对不上，"
                "没法逐帧混合。检查蓝口接的是不是同一段素材。"
                % (len(masks), len(files)))
        _check_frame_numbers_match(
            [("输入序列", files, None),
             ("效果蒙版序列", masks, params.get("effect_mask_pattern"))])
    start, end = route_window(params, files, "image", "时间线范围")
    files = files[start:end + 1]
    if masks is not None:
        m_start, m_end = route_window(params, masks, "effect_mask",
                                      "效果蒙版序列")
        masks = masks[m_start:m_end + 1]
        if len(masks) != len(files):
            raise BridgeError(
                "PARAM_INVALID",
                "切到时间线范围后，效果蒙版 %d 帧、输入 %d 帧，帧数对不上。"
                "检查蓝口接的是不是同一段素材（Trim/Global 范围对齐）。"
                % (len(masks), len(files)))
        _check_sequence_contiguous(
            masks, "效果蒙版序列", params.get("effect_mask_pattern"))
    out_dir = require_out_dir(params)
    node_id = params.get("node_id", "")
    _check_str(node_id, "节点编号")
    size = _preflight_sizes(files, masks, label)
    prepare_frame_out_dir(out_dir, list(files) + list(masks or []),
                          len(files))
    written = []
    _set_partial(out_dir=out_dir, node_id=node_id,
                 written=0, total=len(files))
    try:
        return _run_sequence_frames(
            params, label, transform, extra_result, files, masks,
            out_dir, node_id, size, written)
    except BridgeError as e:
        if e.code == "SEQUENCE_FRAME_MISMATCH":
            # 尺寸错不留半截输出（取消则保留并靠 partial 指位置）。
            for path in written:
                try:
                    os.remove(path)
                except OSError:
                    pass
        raise


def _run_sequence_frames(params, label, transform, extra_result, files,
                         masks, out_dir, node_id, size, written):
    clipped_total = 0.0
    for index, src in enumerate(files):
        _check_stop(label)
        rgb, alpha = _read_frame(src)
        if rgb.shape[:2] != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "输入序列帧尺寸不一致：第 %d 帧是 %dx%d，前面的是 %dx%d。"
                % (index, rgb.shape[1], rgb.shape[0], size[1], size[0]))
        out = _pre_post(rgb, alpha, params,
                        lambda work, i=index: transform(work, params, i))
        if masks is not None:
            mask_rgb, mask_alpha = _read_frame(masks[index])
            if mask_rgb.shape[:2] != size:
                raise BridgeError(
                    "SEQUENCE_FRAME_MISMATCH",
                    "效果蒙版尺寸和输入对不上：第 %d 帧蒙版是 %dx%d，"
                    "输入是 %dx%d，没法逐帧混合。"
                    % (index, mask_rgb.shape[1], mask_rgb.shape[0],
                       size[1], size[0]))
            # RGBA 蒙版优先用 alpha 通道；纯灰度/RGB 三通道相同
            # 没有 alpha 时才用亮度（老灰度 alpha 序列口径不变）。
            if mask_alpha is not None:
                weight = mask_alpha[..., None]
            else:
                weight = (mask_rgb
                          @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
            # 预乘口径混合（同合成节点）：透明区直通色是垃圾值，
            # 直通混合会把垃圾色混进半透明结果。alpha 两边相同，
            # 混合后 alpha 不变；alpha=0 处结果色归零不留垃圾色。
            wgt = np.clip(weight, 0.0, 1.0)
            if alpha is not None:
                a = np.clip(alpha, 0.0, 1.0)[..., None]
                blended_pre = rgb * a + (out * a - rgb * a) * wgt
                safe = np.maximum(a, 1e-6)
                out = np.where(a > 1e-6, blended_pre / safe, 0.0)
                # 蒙版 0 = 完全保留原图、1 = 完全效果图，端点精确
                # （预乘往返会把 alpha=0 处的原色清掉，蒙版全黑时
                # 不该动原图一像素）。
                out = np.where(wgt <= 0.0, rgb, out)
            else:
                out = rgb + (out - rgb) * wgt
        dest = os.path.join(out_dir, "frame_%04d.png" % index)
        clipped_total += _write_frame(dest, out, alpha)
        written.append(dest)
        _set_partial(out_dir=out_dir, node_id=node_id,
                     written=len(written), total=len(files))
        emit_progress(label, index + 1, len(files), node_id)
    result = {
        "node_id": node_id, "out_dir": out_dir,
        "frame_count": len(written), "frames": len(written),
        "first_frame": written[0] if written else "",
        "width": size[1] if size else 0, "height": size[0] if size else 0,
        "clipped_ratio": round(clipped_total / max(len(written), 1), 6),
        "outputs": build_outputs(node_id, out_dir, {"image": written}),
    }
    _warns = []
    if result["clipped_ratio"] > 0:
        _warns.append("有像素超出 0..1 被限幅（8 位 PNG 存不下"
                      "线性光的高光）；要保浮点请走 EXR 导出。")
    _unknown = unknown_node_params_warning(params)
    if _warns or _unknown:
        if _unknown:
            _warns.append(_unknown)
        result["warning"] = " ".join(_warns)
    if extra_result:
        result.update(extra_result)
    return result


def _validate_corrector_params(params):
    """调色参数范围校验：写错范围中文报错，不静默钳制。"""
    from common import _as_float
    for range_name in color_math.RANGES:
        for key, lo, hi in (("tint_r", -1, 1), ("tint_g", -1, 1),
                            ("tint_b", -1, 1), ("hue", -180, 180),
                            ("saturation", 0, 4), ("contrast", 0, 4),
                            ("gain", 0, 8), ("lift", -1, 1),
                            ("gamma", 0.1, 4), ("brightness", -1, 1)):
            full = "%s_%s" % (range_name, key)
            if params.get(full) is not None:
                _as_float(params, full, 0.0, lo, hi, "调色参数 %s" % full)
    for key, lo, hi in (("level_black", -0.5, 1), ("level_white", 0, 2),
                        ("level_gamma", 0.1, 4), ("level_out_low", -0.5, 1),
                        ("level_out_high", 0, 2),
                        ("range_shadow_end", 0.01, 1),
                        ("range_highlight_start", 0, 0.99)):
        if params.get(key) is not None:
            _as_float(params, key, 0.0, lo, hi, "调色参数 %s" % key)
    if (params.get("level_black") is not None
            or params.get("level_white") is not None):
        from common import _as_float as _af
        _black = _af(params, "level_black", 0.0, -0.5, 1, "调色参数 level_black")
        _white = _af(params, "level_white", 1.0, 0, 2, "调色参数 level_white")
        if _white <= _black:
            raise BridgeError(
                "PARAM_INVALID",
                "色阶白点（level_white=%s）必须大于黑点"
                "（level_black=%s），不然整幅图会被压成黑/白一片。"
                % (_white, _black))
    for color in color_math.SUPPRESS_COLORS:
        key = "suppress_%s" % color
        if params.get(key) is not None:
            _as_float(params, key, 0.0, 0.0, 1.0, "抑制强度 %s" % key)


def do_color_corrector(params):
    params = _merged_params(params)
    _validate_corrector_params(params)
    mode = params.get("histogram_mode", "keep")
    if mode not in ("keep", "equalize", "match"):
        raise BridgeError("PARAM_INVALID",
                          "直方图模式只能是 keep / equalize / match，"
                          "收到的是：%s" % mode)
    reference_stats = None
    if mode == "match":
        # Match 需要参考帧：拿 reference_pattern 的第一帧做目标直方图。
        ref_pattern = params.get("reference_pattern") or ""
        _check_str(ref_pattern, "参考序列路径")
        ref_files = _expand_pattern(ref_pattern) if ref_pattern else []
        if not ref_files:
            raise BridgeError(
                "PARAM_INVALID",
                "直方图 Match 需要参考帧：给 reference_pattern 指向"
                "参考序列（比如想匹配的那段素材），或把模式改回 keep。")
        ref_rgb, _ = _read_frame(ref_files[0])
        reference_stats = []
        for ch in range(3):
            quantized = np.clip(np.round(
                ref_rgb[..., ch].ravel() * 255.0), 0, 255).astype(int)
            hist = np.bincount(quantized, minlength=256).astype(np.float64)
            reference_stats.append(np.cumsum(hist) / max(hist.sum(), 1.0))

    def transform(rgb, p, _index):
        if mode == "match":
            work = dict(p)
            work["histogram_mode"] = "keep"
            out = color_math.color_correct(rgb, work)
            matched = np.empty_like(out)
            for ch in range(3):
                quantized = np.clip(np.round(
                    out[..., ch].ravel() * 255.0), 0, 255).astype(int)
                hist = np.bincount(quantized, minlength=256).astype(np.float64)
                cdf = np.cumsum(hist) / max(hist.sum(), 1.0)
                # 每个输入值映射到参考里第一个 CDF 达到它的值。
                # 以前 np.interp(cdf, ref_cdf, values)：参考 CDF 有
                # 平段（常数通道/缺值）时 interp 取平段末尾，
                # Match 自己都会把常数 128 映成 255（第2轮实测）。
                lut = np.searchsorted(
                    reference_stats[ch], cdf, side="left")
                lut = np.clip(lut, 0, 255) / 255.0
                matched[..., ch] = lut[quantized].reshape(out.shape[:2])
            return matched
        return color_math.color_correct(rgb, p)

    return _run_sequence(params, "调色", transform)


def do_gamut(params):
    """色域/转线性节点（Fusion Gamut）：源/目标空间、去/加曲线、
    白点适应、自定义原色（custom_primaries 给 6 个 xy + 白点）。"""
    params = _merged_params(params)
    src = color_math.canonical_space(params.get("source_space", "srgb"))
    dst = color_math.canonical_space(params.get("output_space", "linear_srgb"))
    for label, value, raw in (("源空间", src, params.get("source_space")),
                              ("目标空间", dst, params.get("output_space"))):
        if value is None and raw != "custom":
            raise BridgeError(
                "PARAM_INVALID",
                "%s不认识：%s。内置空间：%s；自定义原色选 custom 并给"
                " custom_primaries。" % (
                    label, raw, " / ".join(sorted(color_math.SPACES))))
    remove = _as_bool(params, "remove_curve", True, "去曲线开关")
    add = _as_bool(params, "add_curve", True, "加曲线开关")
    adapt = _as_bool(params, "white_adaptation", True, "白点适应开关")
    for key in ("source_curve", "output_curve"):
        curve = params.get(key)
        if curve and curve not in color_math.CURVES:
            raise BridgeError("PARAM_INVALID",
                              "%s不认识：%s。曲线可选：%s" % (
                                  key, curve, " / ".join(color_math.CURVES)))
    custom = params.get("custom_primaries")
    if "custom" in (params.get("source_space"), params.get("output_space")):
        _register_custom_space(custom)

    def transform(rgb, p, _index):
        return color_math.convert_space(
            rgb, src or "custom", dst or "custom",
            remove_curve=remove, add_curve=add, white_adaptation=adapt,
            src_curve=p.get("source_curve") or None,
            dst_curve=p.get("output_curve") or None)

    try:
        return _run_sequence(params, "色域转换", transform,
                             {"source_space": src or "custom",
                              "output_space": dst or "custom"})
    finally:
        # 自定义原色只对这一趟有效：以前注册后一直留在 SPACES 里，
        # 后面的 OCIO/Loader 节点选 source_space=custom（没给原色）
        # 会悄悄用上一次的原色转换，还以为是自己的参数。
        color_math.SPACES.pop("custom", None)


def _register_custom_space(custom):
    """自定义原色注册成临时空间（进程内）：[rx,ry,gx,gy,bx,by,wx,wy]。
    先验有限性/退化再注册：NaN/Inf 以前能注册进去，转换出黑帧还
    假成功；全 0 原色除零炸英文 INTERNAL_ERROR。坏空间不进 SPACES。"""
    # 两种形状都接受并归一成 8 数数组：面板可能存数组
    # [rx,ry,gx,gy,bx,by,wx,wy]，也可能存对象
    # {red:[x,y],green:..,blue:..,white:..} / {rx:..,ry:..,...} /
    # {primaries:[[x,y]x3],white:[x,y]}。
    if isinstance(custom, dict):
        def _pair(*keys):
            for key in keys:
                value = custom.get(key)
                if isinstance(value, (list, tuple)) and len(value) == 2:
                    return list(value)
                if isinstance(value, dict) and "x" in value \
                        and "y" in value:
                    return [value["x"], value["y"]]
            return None
        nested = custom.get("primaries")
        if isinstance(nested, dict):
            # {primaries:{red:[x,y],...}, white:[x,y]} 形状
            for key, value in nested.items():
                custom.setdefault(key, value)
        pairs_in = [_pair("red", "r"), _pair("green", "g"),
                    _pair("blue", "b"), _pair("white", "w")]
        if all(p is not None for p in pairs_in):
            custom = [v for pair in pairs_in for v in pair]
        elif all(k in custom for k in
                 ("rx", "ry", "gx", "gy", "bx", "by", "wx", "wy")):
            custom = [custom[k] for k in
                      ("rx", "ry", "gx", "gy", "bx", "by", "wx", "wy")]
        elif (isinstance(custom.get("primaries"), (list, tuple))
              and len(custom["primaries"]) == 3
              and _pair("white", "w") is not None):
            flat = []
            for pair in list(custom["primaries"]):
                if isinstance(pair, (list, tuple)) and len(pair) == 2:
                    flat.extend(pair)
                elif isinstance(pair, dict) and "x" in pair \
                        and "y" in pair:
                    flat.extend([pair["x"], pair["y"]])
            flat.extend(_pair("white", "w"))
            if len(flat) == 8:
                custom = flat
    if isinstance(custom, tuple):
        custom = list(custom)

    def fail(reason):
        color_math.SPACES.pop("custom", None)
        raise BridgeError(
            "PARAM_INVALID",
            "自定义原色 custom_primaries 不对：%s。\n"
            "必须是 8 个有限数字 [红x,红y,绿x,绿y,蓝x,蓝y,白x,白y]，"
            "三原色不能共线/重合，白点要在色域内，y 不能为 0。"
            "收到的是：%r" % (reason, custom))
    if (not isinstance(custom, list) or len(custom) != 8
            or not all(isinstance(v, (int, float))
                       and not isinstance(v, bool) for v in custom)):
        fail("不是 8 个数字")
    values = [float(v) for v in custom]
    if not all(np.isfinite(values)):
        fail("里面有 NaN 或无穷大")
    pairs = [(values[0], values[1]), (values[2], values[3]),
             (values[4], values[5]), (values[6], values[7])]
    labels = ("红原色", "绿原色", "蓝原色", "白点")
    for (x, y), name in zip(pairs, labels):
        if abs(y) < 1e-4:
            fail("%s的 y 太接近 0" % name)
        if not (-1.0 <= x <= 2.0 and -1.0 <= y <= 2.0):
            fail("%s的 xy 超出合理范围" % name)
    try:
        cols = np.column_stack(
            [color_math._xy_to_xyz(x, y) for x, y in pairs[:3]])
        white = color_math._xy_to_xyz(*pairs[3])
        if not np.all(np.isfinite(cols)) or not np.all(np.isfinite(white)):
            fail("换算出的 XYZ 不是有限数字")
        if abs(np.linalg.det(cols)) < 1e-9:
            fail("三原色共线或重合（退化色域）")
        scale = np.linalg.solve(cols, white)
        matrix = cols * scale
        if (not np.all(np.isfinite(scale))
                or np.any(np.abs(scale) < 1e-9)
                or np.any(np.abs(scale) > 1e4)
                or not np.all(np.isfinite(matrix))
                or np.linalg.cond(matrix) > 1e6):
            fail("原色/白点组合退化，算不出稳定的转换矩阵")
        np.linalg.inv(matrix)
    except BridgeError:
        raise
    except Exception:
        fail("原色/白点组合退化，算不出稳定的转换矩阵")
    color_math.SPACES["custom"] = {
        "primaries": tuple(pairs[:3]),
        "white": pairs[3], "curve": "linear"}

def do_color_space(params):
    """通道模型节点（Fusion ColorSpace）：none / to_color / to_rgb。"""
    params = _merged_params(params)
    conversion = params.get("conversion", "none")
    color_type = params.get("color_type", "hsv")
    if conversion not in ("none", "to_color", "to_rgb"):
        raise BridgeError("PARAM_INVALID",
                          "转换方向只能是 none / to_color / to_rgb，"
                          "收到的是：%s" % conversion)
    if color_type not in color_math.COLOR_TYPES:
        raise BridgeError("PARAM_INVALID",
                          "通道模型不认识：%s。可选：%s" % (
                              color_type, " / ".join(color_math.COLOR_TYPES)))

    def transform(rgb, _p, _index):
        if conversion == "none":
            return rgb.copy()
        if conversion == "to_color":
            return color_math.rgb_to_color(rgb, color_type)
        return color_math.color_to_rgb(rgb, color_type)

    return _run_sequence(params, "通道模型转换", transform,
                         {"conversion": conversion, "color_type": color_type})


def do_ocio_color_space(params):
    """OCIO 节点（Fusion OCIOColorSpace）：config + 源/目标空间 + Look。
    真 OCIO 可用就真用；否则内置数学并在回包标注 ocio_engine。"""
    params = _merged_params(params)
    config_path = params.get("config_path") or ""
    src_name = params.get("source_space", "srgb")
    dst_name = params.get("output_space", "acescg")
    look = params.get("look") or "none"
    _check_str(config_path, "OCIO config 路径")
    if config_path and not os.path.isfile(config_path):
        raise BridgeError(
            "OCIO_CONFIG_NOT_FOUND",
            "OCIO config 文件找不到：%s\n检查路径，或者把 config_path "
            "留空用内置空间（sRGB / Rec.709 / ACEScg 等）。" % config_path)
    try:
        import PyOpenColorIO as ocio
    except ImportError:
        ocio = None
    if config_path and ocio is None:
        raise BridgeError(
            "OCIO_NOT_INSTALLED",
            "给了 OCIO config（%s），但这个 Python 没装 PyOpenColorIO，"
            "读不了 config。\n装 PyOpenColorIO（pip install "
            "opencolorio）再试；或者把 config_path 留空，用内置"
            "空间转换（结果会标注是内置数学，不是真 OCIO）。" % config_path)
    if config_path and ocio is not None:
        return _run_ocio_real(params, ocio, config_path,
                              src_name, dst_name, look)
    # 内置数学路径：空间必须认得，Look 必须是内置的两个 ACES 近似。
    src = color_math.canonical_space(src_name)
    dst = color_math.canonical_space(dst_name)
    if src is None or dst is None:
        bad = src_name if src is None else dst_name
        raise BridgeError(
            "OCIO_CONFIG_REQUIRED",
            "空间「%s」内置数学认不出，需要 OCIO config 才能转。\n"
            "给 config_path 指向你的 .ocio 文件（并装 PyOpenColorIO），"
            "或者改用内置空间：%s。" % (
                bad, " / ".join(sorted(color_math.SPACES))))
    if look not in _BUILTIN_LOOKS:
        raise BridgeError(
            "OCIO_CONFIG_REQUIRED",
            "Look「%s」需要 OCIO config 才能用，内置只有 aces_filmic / "
            "aces_fitted 两个 ACES 近似。\n给 config_path 并装 "
            "PyOpenColorIO，或把 Look 改成内置的。" % look)

    def transform(rgb, _p, _index):
        out = color_math.convert_space(rgb, src, dst)
        if look == "aces_filmic":
            out = color_math.aces_filmic(np.maximum(out, 0.0))
        elif look == "aces_fitted":
            out = color_math.aces_fitted(np.maximum(out, 0.0))
        return out

    return _run_sequence(params, "OCIO 色彩转换", transform, {
        "ocio_engine": "builtin-math",
        "warning_ocio": ("没用真 OCIO：这是内置数学（原色矩阵+曲线"
                         "+ACES 近似），和 OCIO config 的结果会有差别。"
                         "要真 OCIO 请给 config_path 并装 PyOpenColorIO。"),
        "source_space": src, "output_space": dst, "look": look})


def _run_ocio_real(params, ocio, config_path, src_name, dst_name, look):
    """真 PyOpenColorIO 路径：config 里查空间/Look，查不到中文报错。"""
    try:
        config = ocio.Config.CreateFromFile(config_path)
    except Exception as e:
        raise BridgeError("OCIO_CONFIG_INVALID",
                          "OCIO config 读不出来：%s\n%s" % (config_path, e))
    for label, name in (("源空间", src_name), ("目标空间", dst_name)):
        if config.getColorSpace(name) is None:
            raise BridgeError(
                "OCIO_SPACE_UNKNOWN",
                "config 里没有%s「%s」。\n这个 config 的空间有：%s" % (
                    label, name,
                    "、".join(cs.getName() for cs in config.getColorSpaces())))
    if look not in ("", "none") and config.getLook(look) is None:
        raise BridgeError(
            "OCIO_LOOK_UNKNOWN",
            "config 里没有 Look「%s」。\n这个 config 的 Look 有：%s" % (
                look, "、".join(lk.getName() for lk in config.getLooks())
                or "（无）"))
    try:
        if look not in ("", "none"):
            processor = config.getProcessor(
                ocio.LookTransform(src=src_name, dst=dst_name, looks=look))
        else:
            processor = config.getProcessor(src_name, dst_name)
        cpu = processor.getDefaultCPUProcessor()
    except Exception as e:
        raise BridgeError("OCIO_PROCESSOR_FAILED",
                          "OCIO 转换建不起来（%s → %s）：%s"
                          % (src_name, dst_name, e))

    def transform(rgb, _p, _index):
        flat = np.ascontiguousarray(rgb, dtype=np.float32)
        cpu.applyRGB(flat)
        return flat.astype(np.float64)

    return _run_sequence(params, "OCIO 色彩转换", transform, {
        "ocio_engine": "PyOpenColorIO", "config_path": config_path,
        "source_space": src_name, "output_space": dst_name, "look": look})

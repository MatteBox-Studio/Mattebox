# -*- coding: utf-8 -*-
"""Delta Keyer（差分抠像）节点：颜色差分法抠幕布。

按 Fusion Delta Keyer 的思路：主导通道 s=背景色最大通道，
ref=另两通道按 Balance 在 min/max 间取的值，像素的
e=img_s-ref(img) 表示它带多少幕布色；背景基准
d=bg_s-ref(bg)（接了清洁板时逐像素用板子颜色算 d，
不均匀幕布也抠得干净），alpha=clip(1-Gain*e/d, 0, 1)。

第二轮（2026-12-20）按原理审查修：接板安全网（板 alpha
有效性权重 + base 下限 + 通道一致性警告，坏板不再吃主体
不报警）；Pre-Matte 改到 Key 之前把幕布拉匀（不再是 Key
后第二个距离阈值）；Matte 顺序按手册（Threshold→Restore
Fringe→Erode/Dilate→Blur→Clean FG/BG 非线性填充/清扫）；
形态学亚像素；Spill 只在边缘带、实心内部不动；Replace 改
手册四模式（None/Source/Hard Color/Soft Color+Replace
Color，Matte 改判后补色）；Matte 视图=合并前 alpha，另加
最终 alpha 视图；Garbage/Solid 重叠与 Solid 补色可配。
注：全程在 8 位 sRGB 值上算（Fusion 是浮点线性），半透明
alpha 与 Fusion 数值不完全等价，说明文档已标明。

输入口：素材 image（必填）、清洁板 clean_plate、垃圾蒙版
garbage_mask（白=alpha 强制 0）、实心蒙版 solid_mask
（白=alpha 强制 1）、效果蒙版 effect_mask（白=用算出结果、
黑=保留原图/原 alpha、灰=混合，处理后最后套用）。
输出 fg_%04d.png（RGBA）+ alpha_%04d.png（灰度，永远是
最终 alpha）。view_mode 只改 fg 图内容。
"""
from __future__ import annotations

import os
import re

import cv2
import numpy as np
from PIL import Image

from color_nodes import _read_frame
from common import (
    BridgeError, _as_bool, _as_float, _check_str,
    _merged_node_params, unknown_node_params_warning)
from matte_nodes import (
    SCREEN_THRESHOLD_HIGH, SCREEN_THRESHOLD_LOW, _bg_color,
    _check_broadcast_count, _load_mask, _optional_sequence,
    _pick, _range_box, _screen_score, _sequence, _smoothstep,
    _threshold_pair, _windowed)
from node_outputs import build_outputs, prepare_frame_out_dir, require_out_dir
from task_control import _check_stop, _set_partial, emit_progress

_STALE_RE = re.compile(r"^(fg|alpha)_\d+\.png$")
# 背景色主导通道优势小于这个值（0..1 口径，约 8/255）就认为
# 背景色太灰：差分基准 d 太小，alpha 会被噪声放大到没法用。
_MIN_DOMINANCE = 0.03
# 接板时逐像素 base 的下限 = 全局 dominance 的这个比例：
# 板上残留主体/木板处 base≤0 或极小，不钳住 alpha 会被除以
# ~0 压成 0 吃主体（M2）。钳住后该处退化为接近全局标尺。
_BASE_FLOOR_RATIO = 0.25


def _clean_stale_outputs(out_dir, input_files):
    """清掉旧 fg_/alpha_ 输出；和输入同名就中文报错不覆盖上游。"""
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


def _ref_channel(rgb, screen, balance):
    """另两通道的参考值：balance 0=取 min、1=取 max、0.5=平均。"""
    others = [c for c in range(3) if c != screen]
    low = np.minimum(rgb[..., others[0]], rgb[..., others[1]])
    high = np.maximum(rgb[..., others[0]], rgb[..., others[1]])
    return (1.0 - balance) * low + balance * high, others


def _morph_alpha(alpha, amount):
    """alpha 形态学：正=扩张、负=收缩，单位 px，支持亚像素（S2）。

    整数部分用圆盘核 dilate/erode，小数部分与下一档结果按
    比例混合，0.5 步进每档都有可见变化，不再有取整死区。"""
    if amount == 0:
        return alpha
    whole = int(np.floor(abs(amount)))
    frac = abs(amount) - whole

    def morph(radius):
        if radius <= 0:
            return alpha
        kernel = cv2.getStructuringElement(
            cv2.MORPH_ELLIPSE, (radius * 2 + 1, radius * 2 + 1))
        fn = cv2.dilate if amount > 0 else cv2.erode
        return fn(alpha.astype(np.float32), kernel).astype(np.float64)

    base = morph(whole)
    if frac <= 1e-6:
        return base
    return base * (1.0 - frac) + morph(whole + 1) * frac


def _blur(value, sigma):
    """高斯模糊（sigma 单位 px）；value 是 HxW 或 HxWx3 float。"""
    if sigma <= 0:
        return value
    return cv2.GaussianBlur(
        value.astype(np.float32), (0, 0), sigmaX=float(sigma)
    ).astype(np.float64)


def _remap(alpha, low, high):
    """阈值重映射：低于 low=0、高于 high=1、中间线性；low=high=硬边。"""
    if high <= low:
        return (alpha >= low).astype(np.float64)
    return np.clip((alpha - low) / (high - low), 0.0, 1.0)


def _clean_background(alpha, amount):
    """Clean Background 非线性清扫（S2）：只压低 alpha 区，
    alpha' = alpha * (1-amount*(1-alpha)^2)，amount=1 时
    alpha→alpha^2-(alpha^3)… 低值压得狠、高值几乎不动，
    不再等价于第二个 Threshold Low。"""
    if amount <= 0:
        return alpha
    return np.clip(alpha * (1.0 - amount * (1.0 - alpha) ** 2), 0.0, 1.0)


def _clean_foreground(alpha, amount):
    """Clean Foreground 非线性填充：只抬高 alpha 区，
    alpha' = alpha + amount*alpha^2*(1-alpha)，填浅灰半透
    内部，低 alpha 边缘不动，不再等价于 Threshold High。"""
    if amount <= 0:
        return alpha
    return np.clip(alpha + amount * alpha ** 2 * (1.0 - alpha), 0.0, 1.0)


def do_delta_keyer(params):
    params = _merged_node_params(params)
    # ---- 参数全集先验完再动输出目录，坏参数不毁上次好结果 ----
    _as_bool(params, "lock_picking", False, "Lock Picking（锁定取样）")
    bg = _bg_color(params) / 255.0
    gain = _as_float(params, "gain", 1.0, 0.0, 3.0, "Gain（增益）")
    balance = _as_float(params, "balance", 0.5, 0.0, 1.0,
                        "Balance（平衡）")
    pre_blur = _as_float(params, "pre_blur", 0.0, 0.0, 10.0,
                         "Pre Blur（预模糊）")
    pre_enable = _as_bool(params, "pre_matte_enable", False,
                          "Pre Matte（预蒙版）开关")
    pre_low, pre_high = _threshold_pair(
        params, "pre_threshold_low", "pre_threshold_high",
        SCREEN_THRESHOLD_LOW, SCREEN_THRESHOLD_HIGH,
        "Pre Matte Threshold（预蒙版阈值）")
    pre_soft = _as_float(params, "pre_soft_range", 0.1, 0.0, 1.0,
                         "Pre Matte Soft Range（预蒙版柔边范围）")
    pre_erode = _as_float(params, "pre_erode", 0.0, 0.0, 64.0,
                          "Pre Matte Erode（收缩预蒙版区）")
    pre_blur_matte = _as_float(params, "pre_matte_blur", 0.0, 0.0, 10.0,
                               "Pre Matte Blur（预蒙版模糊）")
    range_box = _range_box(params)
    range_width = _as_float(params, "range_width", 0.12, 0.0, 1.0,
                            "Ranges 色度范围宽窄")
    matte_low, matte_high = _threshold_pair(
        params, "matte_threshold_low", "matte_threshold_high", 0.0, 1.0,
        "Matte Threshold（蒙版阈值）")
    clean_bg = _as_float(params, "clean_background", 0.0, 0.0, 1.0,
                         "Clean Background（清背景）")
    clean_fg = _as_float(params, "clean_foreground", 0.0, 0.0, 1.0,
                         "Clean Foreground（清前景）")
    restore_fringe = _as_float(params, "restore_fringe", 0.0, 0.0, 1.0,
                               "Restore Fringe（恢复边缘）")
    erode_dilate = _as_float(params, "erode_dilate", 0.0, -32.0, 32.0,
                             "Erode/Dilate（收缩/扩张）")
    matte_blur = _as_float(params, "matte_blur", 0.0, 0.0, 10.0,
                           "Matte Blur（蒙版模糊）")
    spill_amount = _as_float(params, "spill_amount", 0.5, 0.0, 1.0,
                             "Spill Amount（去溢色强度）")
    spill_balance = _as_float(params, "spill_balance", 0.5, 0.0, 1.0,
                              "Spill Balance（溢色平衡）")
    # Replace 手册四模式（M5）；第一轮旧值 background_color/
    # clean_plate 迁移：background_color→hard_color（补色=背景
    # 色）、clean_plate→soft_color（补色=背景色近似），并警告
    # 语义已变，不再是半透明垫幕布色。
    replace_mode = params.get("replace_mode", "source")
    legacy_replace = replace_mode in ("background_color", "clean_plate")
    if replace_mode == "background_color":
        replace_mode = "hard_color"
    elif replace_mode == "clean_plate":
        replace_mode = "soft_color"
    if replace_mode not in ("none", "source", "hard_color", "soft_color"):
        raise BridgeError(
            "PARAM_INVALID",
            "Replace Mode 只能是 none（不补）/ source（原图）/ "
            "hard_color（硬补色）/ soft_color（软补色），"
            "收到的是：%s" % replace_mode)
    replace_color = np.array([
        _as_float(params, "replace_r", float(bg[0] * 255.0), 0.0, 255.0,
                  "Replace Color R"),
        _as_float(params, "replace_g", float(bg[1] * 255.0), 0.0, 255.0,
                  "Replace Color G"),
        _as_float(params, "replace_b", float(bg[2] * 255.0), 0.0, 255.0,
                  "Replace Color B"),
    ], dtype=np.float64) / 255.0
    view_mode = params.get("view_mode", "final")
    if view_mode not in ("final", "pre_matte", "matte", "final_alpha"):
        raise BridgeError(
            "PARAM_INVALID",
            "Delta Keyer 视图只能是 final（最终）/ pre_matte（预蒙版）"
            "/ matte（蒙版，合并前）/ final_alpha（最终 Alpha），"
            "收到的是：%s" % view_mode)
    garbage_invert = _as_bool(params, "garbage_invert", False,
                              "反转垃圾蒙版")
    solid_invert = _as_bool(params, "solid_invert", False, "反转实心蒙版")
    solid_priority = params.get("solid_priority", "solid_wins")
    if solid_priority not in ("solid_wins", "garbage_wins"):
        raise BridgeError(
            "PARAM_INVALID",
            "Solid/Garbage 重叠优先级只能是 solid_wins（实心优先）"
            "/ garbage_wins（垃圾优先），收到的是：%s" % solid_priority)
    solid_replace = _as_bool(params, "solid_replace_enable", False,
                             "Solid Replace（实心区补色）开关")
    solid_color = np.array([
        _as_float(params, "solid_replace_r", 128.0, 0.0, 255.0,
                  "Solid Replace Color R"),
        _as_float(params, "solid_replace_g", 128.0, 0.0, 255.0,
                  "Solid Replace Color G"),
        _as_float(params, "solid_replace_b", 128.0, 0.0, 255.0,
                  "Solid Replace Color B"),
    ], dtype=np.float64) / 255.0

    image_pattern = params.get("image_pattern") or ""
    _check_str(image_pattern, "素材序列")
    files = _sequence({"input_pattern": image_pattern},
                      "input_pattern", "素材序列")
    plate_files = _optional_sequence(params, "clean_plate_pattern",
                                     "清洁板序列")
    garbage_files = _optional_sequence(params, "garbage_pattern",
                                       "垃圾蒙版序列")
    solid_files = _optional_sequence(params, "solid_pattern",
                                     "实心蒙版序列")
    effect_files = _optional_sequence(params, "effect_mask_pattern",
                                      "效果蒙版序列")
    files = _windowed(params, files, "image", "素材序列")
    plate_files = _windowed(params, plate_files, "clean_plate",
                            "清洁板序列")
    garbage_files = _windowed(params, garbage_files, "garbage_mask",
                              "垃圾蒙版序列")
    solid_files = _windowed(params, solid_files, "solid_mask",
                            "实心蒙版序列")
    effect_files = _windowed(params, effect_files, "effect_mask",
                             "效果蒙版序列")
    if not files:
        raise BridgeError("PARAM_INVALID", "时间线范围内没有素材帧。")
    for label, seq in (("清洁板", plate_files), ("垃圾蒙版", garbage_files),
                       ("实心蒙版", solid_files),
                       ("效果蒙版", effect_files)):
        _check_broadcast_count(seq, len(files), label)

    screen = int(np.argmax(bg))
    bg_ref, others = _ref_channel(bg[None, None, :], screen, balance)
    dominance = float(bg[screen] - bg_ref[0, 0])
    warnings = []
    if dominance < _MIN_DOMINANCE:
        if not plate_files:
            raise BridgeError(
                "PARAM_INVALID",
                "背景色太灰了（主导通道只比另两通道高 %.0f/255）："
                "多半是取样取错了地方。重新用吸管在幕布上取背景色，"
                "或接上清洁板再抠。" % (dominance * 255.0))
        # 接板也不跳过太灰检查（M2）：主通道由 bg 决定，bg 太灰
        # 说明多半吸错/没吸，蓝幕配默认纯绿会整幅抠错。
        warnings.append(
            "注意：背景色太灰（主导通道只高 %.0f/255）却接了清洁板："
            "抠像主通道仍由背景色决定，多半没吸色或吸错了。"
            "在 DK 上重新用吸管吸幕布色，和清洁板吸同一处。"
            % (dominance * 255.0))
    if legacy_replace:
        warnings.append(
            "注意：Replace 语义已按 Fusion 手册重做（Matte 改判"
            "后补色），旧工程的半透明垫色模式已迁移为 %s，"
            "结果和第一轮不同，请复查边缘。" % replace_mode)
    if view_mode != "final":
        warnings.append(
            "注意：DK 当前是 %s 视图，fg 输出是灰度图不是前景；"
            "导出/接下游前切回 Final。" % view_mode)
    unknown = unknown_node_params_warning(params)
    if unknown:
        warnings.append(unknown)

    out_dir = require_out_dir(params)
    node_id = params.get("node_id", "")
    _check_str(node_id, "节点编号")
    all_inputs = files + plate_files + garbage_files + solid_files \
        + effect_files
    prepare_frame_out_dir(out_dir, all_inputs, len(files))
    _clean_stale_outputs(out_dir, all_inputs)

    fg_outputs, alpha_outputs = [], []
    size = None
    bad_base_ratio = 0.0
    overlap_ratio = 0.0
    plate_channel_warned = False
    for index in range(len(files)):
        _check_stop("Delta Keyer 抠像")
        rgb, orig_alpha = _read_frame(files[index])
        height, width = rgb.shape[:2]
        if size is None:
            size = (width, height)
        elif (width, height) != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "素材第 %d 帧是 %dx%d，和第一帧 %dx%d 对不上。"
                "同一段素材必须同尺寸，检查素材。"
                % (index, width, height, size[0], size[1]))
        plate = None
        plate_valid = None
        if plate_files:
            plate, plate_alpha = _read_frame(_pick(plate_files, index))
            if plate.shape[:2] != (height, width):
                raise BridgeError(
                    "SEQUENCE_FRAME_MISMATCH",
                    "清洁板尺寸是 %dx%d，和素材 %dx%d 对不上。"
                    "清洁板必须和素材同尺寸，检查接线。"
                    % (plate.shape[1], plate.shape[0], width, height))
            # 板 alpha=有效性（M2）：没 alpha 的旧板整板有效；
            # 有 alpha 时洞/裁切/效果黑区权重低，回退全局标尺。
            plate_valid = plate_alpha if plate_alpha is not None \
                else np.ones((height, width), dtype=np.float64)
            if not plate_channel_warned:
                plate_mean = plate.reshape(-1, 3).mean(axis=0)
                if int(np.argmax(plate_mean)) != screen:
                    warnings.append(
                        "注意：清洁板主通道和 DK 背景色主通道不一致"
                        "（板子偏 %s、背景色偏 %s）：多半一边吸错了"
                        "色或接错了板，抠像会整幅不对。两边在同一"
                        "块幕布上重新吸色。"
                        % ("RGB"[int(np.argmax(plate_mean))],
                           "RGB"[screen]))
                plate_channel_warned = True
        # Pre-Blur 素材与板子同模糊（S5），边缘 e/d 不错位。
        work = _blur(rgb, pre_blur)
        plate_work = _blur(plate, pre_blur) if plate is not None else None

        # Pre-Matte（S1）：Key 之前把认出的幕布区拉向背景色/
        # 板子色，拉匀幕布基准；不再是 Key 后乘 alpha 的第二
        # 个阈值。判据与清洁板共用差分尺（M1）+ 累积范围（M7）。
        pre_matte = np.zeros((height, width), dtype=np.float64)
        if pre_enable or view_mode == "pre_matte":
            score = _screen_score(work * 255.0, bg * 255.0,
                                  "ranges" if range_box else "color",
                                  range_width, range_box)
            pre_matte = _smoothstep(
                max(0.0, pre_low - pre_soft / 2.0),
                min(1.0, pre_high + pre_soft / 2.0), score)
            if pre_erode > 0:
                pre_matte = _morph_alpha(pre_matte, -pre_erode)
            if pre_blur_matte > 0:
                pre_matte = np.clip(_blur(pre_matte, pre_blur_matte),
                                    0.0, 1.0)
            if pre_enable:
                target = plate_work if plate_work is not None \
                    else np.broadcast_to(bg, rgb.shape)
                work = work * (1.0 - pre_matte[..., None]) \
                    + target * pre_matte[..., None]

        ref, _ = _ref_channel(work, screen, balance)
        excess_work = work[..., screen] - ref
        if plate_work is not None:
            plate_ref, _ = _ref_channel(plate_work, screen, balance)
            base_plate = plate_work[..., screen] - plate_ref
            floor = max(dominance * _BASE_FLOOR_RATIO, 1e-4)
            bad = (base_plate < floor) & (plate_valid > 0.5)
            bad_base_ratio = max(bad_base_ratio, float(bad.mean()))
            # 安全网：base 钳下限 + 按板有效性在逐像素标尺与
            # 全局标尺间混合，坏板处退化为全局抠像不吃主体。
            base_clamped = np.maximum(base_plate, floor)
            base = base_clamped * plate_valid \
                + max(dominance, floor) * (1.0 - plate_valid)
        else:
            base = max(dominance, 1e-6)
        alpha = np.clip(1.0 - gain * excess_work
                        / np.maximum(base, 1e-6), 0.0, 1.0)
        alpha_key = alpha

        # Matte 页顺序按手册（S2）：Threshold → Restore Fringe
        # → Erode/Dilate → Blur → Clean FG/BG。Restore 带宽随
        # Erode 量与阈值自适应，不再固定 ±2px。
        alpha = _remap(alpha, matte_low, matte_high)
        if restore_fringe > 0:
            band_radius = max(2.0, abs(erode_dilate) + 2.0)
            band = np.clip(_morph_alpha(alpha, band_radius)
                           - _morph_alpha(alpha, -band_radius), 0.0, 1.0)
            alpha = np.clip(
                alpha + restore_fringe * band * (alpha_key - alpha),
                0.0, 1.0)
        alpha = _morph_alpha(alpha, erode_dilate)
        alpha = np.clip(_blur(alpha, matte_blur), 0.0, 1.0)
        alpha = _clean_foreground(alpha, clean_fg)
        alpha = _clean_background(alpha, clean_bg)
        # Matte 视图口径（M6）：garbage/solid/effect 合并之前。
        alpha_matte_view = alpha

        garbage = solid = None
        if garbage_files:
            garbage = _load_mask(_pick(garbage_files, index),
                                 (width, height), "垃圾蒙版")
            if garbage_invert:
                garbage = 1.0 - garbage
        if solid_files:
            solid = _load_mask(_pick(solid_files, index),
                               (width, height), "实心蒙版")
            if solid_invert:
                solid = 1.0 - solid
        if garbage is not None and solid is not None:
            overlap = (garbage > 0.5) & (solid > 0.5)
            overlap_ratio = max(overlap_ratio, float(overlap.mean()))
        if solid_priority == "garbage_wins":
            if solid is not None:
                alpha = alpha + (1.0 - alpha) * solid
            if garbage is not None:
                alpha = alpha * (1.0 - garbage)
        else:
            if garbage is not None:
                alpha = alpha * (1.0 - garbage)
            if solid is not None:
                alpha = alpha + (1.0 - alpha) * solid

        # 去溢色只在边缘带（M5）：半透明区 + 距边缘 2px 内的
        # 实心边，主体内部（绿衣服/眼睛）不动。削掉的量一半
        # 按 spill_balance 补回另两通道保亮度，不补满发灰白。
        fg = rgb.copy()
        if spill_amount > 0:
            semi = np.clip(4.0 * alpha * (1.0 - alpha), 0.0, 1.0)
            band = np.clip(_morph_alpha(alpha, 2.0)
                           - _morph_alpha(alpha, -2.0), 0.0, 1.0)
            # 距 alpha 边缘 >4px 的内部不动：均匀半透明的绿
            # 衣服块内部 alpha 虽半透，也不是 fringe。
            zone = _morph_alpha((band > 0.05).astype(np.float64), 2.0) > 0
            edge_weight = np.maximum(semi, 0.6 * band) * zone
            ref_orig, _ = _ref_channel(rgb, screen, balance)
            excess = np.maximum(0.0, rgb[..., screen] - ref_orig)
            reduction = spill_amount * excess * edge_weight
            fg[..., screen] -= reduction
            fg[..., others[0]] += reduction * 0.5 * (1.0 - spill_balance)
            fg[..., others[1]] += reduction * 0.5 * spill_balance

        # Replace（M5 手册语义）：Matte 操作把 alpha 改大后
        # 新露出像素的颜色来源。increased=最终 alpha 比 Key
        # 原始 alpha 大多少；None 不补、Source 用原图、
        # Hard Color 全补 Replace Color、Soft Color 按量补。
        if replace_mode != "none":
            increased = np.clip(alpha - alpha_key, 0.0, 1.0)
            if replace_mode == "source":
                weight = increased[..., None]
                fg = fg * (1.0 - weight) + rgb * weight
            elif replace_mode == "hard_color":
                weight = (increased > 0.001).astype(np.float64)[..., None]
                fg = fg * (1.0 - weight) + replace_color * weight
            else:  # soft_color
                weight = increased[..., None]
                fg = fg * (1.0 - weight) + replace_color * weight
        # Solid 区补色（S3）：solid 救回的前景可指定颜色，
        # 不带被 Spill 削过的色。
        if solid_replace and solid is not None:
            weight = solid[..., None]
            fg = fg * (1.0 - weight) + solid_color * weight
        fg = np.clip(fg, 0.0, 1.0)

        # 效果蒙版门控最后套用：黑区连 garbage 强制透明也不生效。
        if effect_files:
            effect = _load_mask(_pick(effect_files, index),
                                (width, height), "效果蒙版")
            base_alpha = orig_alpha if orig_alpha is not None \
                else np.ones_like(alpha)
            alpha = base_alpha * (1.0 - effect) + alpha * effect
            fg = rgb * (1.0 - effect[..., None]) \
                + fg * effect[..., None]

        if view_mode == "final":
            fg_image = np.dstack([
                np.uint8(np.clip(np.round(fg * 255.0), 0, 255)),
                np.uint8(np.clip(np.round(alpha * 255.0), 0, 255))])
        else:
            gray_source = {"pre_matte": pre_matte,
                           "matte": alpha_matte_view,
                           "final_alpha": alpha}[view_mode]
            gray = np.uint8(np.clip(np.round(gray_source * 255.0), 0, 255))
            fg_image = np.dstack([gray, gray, gray,
                                  np.full_like(gray, 255)])
        fg_dest = os.path.join(out_dir, "fg_%04d.png" % index)
        Image.fromarray(fg_image, "RGBA").save(fg_dest, compress_level=1)
        alpha_dest = os.path.join(out_dir, "alpha_%04d.png" % index)
        Image.fromarray(
            np.uint8(np.clip(np.round(alpha * 255.0), 0, 255)), "L"
        ).save(alpha_dest, compress_level=1)
        fg_outputs.append(fg_dest)
        alpha_outputs.append(alpha_dest)
        _set_partial(out_dir=out_dir, node_id=node_id,
                     written=index + 1, total=len(files))
        emit_progress("Delta Keyer", index + 1, len(files), node_id)
    if bad_base_ratio > 0.005:
        warnings.append(
            "注意：清洁板有 %.0f%% 区域标尺异常（板上残留主体/"
            "木板/填色不对），这些区域已钳制标尺防吃主体，但"
            "抠像质量会打折。检查底板：调清洁板阈值、Erode，"
            "或用垃圾蒙版把残留物排除后重算底板。"
            % (bad_base_ratio * 100.0))
    if overlap_ratio > 0.001:
        warnings.append(
            "注意：垃圾蒙版与实心蒙版有 %.1f%% 区域重叠，重叠区"
            "按「%s」处理（输入页可改优先级）。"
            % (overlap_ratio * 100.0,
               "实心优先" if solid_priority == "solid_wins"
               else "垃圾优先"))
    result = {
        "node_id": node_id, "out_dir": out_dir,
        "frame_count": len(files), "frames": len(files),
        "first_frame": fg_outputs[0],
        "width": size[0], "height": size[1],
        "fg": fg_outputs, "alpha": alpha_outputs,
        "outputs": build_outputs(node_id, out_dir,
                                 {"fg": fg_outputs,
                                  "alpha": alpha_outputs}),
    }
    if warnings:
        result["warnings"] = warnings
    return result

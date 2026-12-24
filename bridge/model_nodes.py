# -*- coding: utf-8 -*-
"""模型节点桥：参考单帧抠图 / 自动抠像 / 擦除修复 / 新模型改道。

统一走 modules/modelzoo/runner.py 子进程（run_runner("modelzoo", ...)）。
输入口径按模型真实需求：
  - BiRefNet 系 / RVM：只连素材就能跑，不逼粗蒙版；
  - BackgroundMattingV2：素材 + 空背景 plate（单帧广播）；
  - MatAnyone-E / SAM2Matting / mam2 近似：需首帧蒙版，没连时用
    BiRefNet 自动生成首帧蒙版（warning 明说），不强行要求连线；
  - CorridorKey 2.0：hint 可选，没连也能跑；
  - LaMa / PowerPaint：素材 + 擦除蒙版（本职输入）+ 可选文本提示；
  - PixelMatte：粗蒙版自动生成 trimap，没连时全灰 trimap +
    warning（runner 内处理）。
"""
from __future__ import annotations

import os

from common import (
    MODELS_DIR, BridgeError, _as_float, _as_int, _check_str,
    _expand_pattern, require_model, require_model_for_node, require_module,
    route_window,
)
from task_control import _set_partial, run_runner

# 需要首帧蒙版的视频抠像模型（没连蒙版时自动生成，不强行连线）。
_NEEDS_FIRST_MASK = {"matanyone_e", "sam2matting_tiny",
                     "sam2matting_base_plus", "sam2matting_sam3",
                     "mam2_approx", "mam2_original"}
_REF_FRAME_MODELS = {"auto_birefnet", "auto_birefnet_hr", "auto_lucida"}
_AUTO_MODELS = {"auto_rvm", "bmv2_mobilenetv2", "bmv2_resnet50"}
_INPAINT_MODELS = {"lama", "powerpaint_v2_1"}


def _image_size(path):
    try:
        from PIL import Image
        with Image.open(path) as img:
            return img.size
    except Exception:
        return None


def _clean_old(out_dir, patterns, protected):
    for pattern in patterns:
        for old in _expand_pattern(os.path.join(out_dir, pattern)):
            if os.path.normcase(os.path.realpath(old)) in protected:
                continue
            try:
                os.remove(old)
            except OSError as e:
                raise BridgeError(
                    "PARAM_INVALID",
                    "清不掉输出目录里的旧帧：%s\n%s\n文件可能被别的程序"
                    "占住了，关掉再跑；不清掉旧尾巴会混进这次结果。"
                    % (old, e))


def _auto_first_mask(image_file, out_dir):
    """没连粗蒙版时用 BiRefNet 自动生成首帧蒙版（软 alpha 二值化）。"""
    auto_dir = os.path.join(out_dir, "_auto_mask")
    os.makedirs(auto_dir, exist_ok=True)
    _model, path = require_model("auto_birefnet")
    result = run_runner("modelzoo", {
        "model_id": "auto_birefnet", "model_path": path,
        "models_dir": MODELS_DIR, "image_files": [image_file],
        "mask_files": [], "background_files": [],
        "out_dir": auto_dir, "params": {},
    }, expected_frames=1, expected_size=_image_size(image_file))
    alpha_file = (result.get("alpha") or [""])[0]
    if not alpha_file or not os.path.isfile(alpha_file):
        raise BridgeError("RUNNER_BAD_OUTPUT",
                          "自动生成首帧蒙版失败：BiRefNet 没产出 alpha。")
    from PIL import Image
    import numpy as np
    with Image.open(alpha_file) as img:
        arr = np.asarray(img.convert("L"))
    mask = np.where(arr >= 128, 255, 0).astype(np.uint8)
    if not mask.any():
        raise BridgeError(
            "PARAM_INVALID",
            "自动生成首帧蒙版是空的：BiRefNet 在第一帧没找到主体。"
            "把粗选跟踪的蒙版口接到这个节点的蒙版口再跑。")
    mask_path = os.path.join(auto_dir, "mask_0000.png")
    Image.fromarray(mask).save(mask_path, compress_level=1)
    return mask_path


def run_modelzoo(params, model_id, image_files, mask_files,
                 background_files, out_dir, extra_params=None):
    """组装 payload 调 modelzoo runner；返回 runner 结果 dict。"""
    require_module("modelzoo")
    _model, path = require_model(model_id)
    if not image_files:
        raise BridgeError("FILE_NOT_FOUND",
                          "素材序列一帧都找不到：先跑上游导入节点再试；"
                          "旧结果没有动。")
    if not out_dir:
        raise BridgeError("PARAM_INVALID", "没给输出目录（out_dir）。")
    if os.path.exists(out_dir) and not os.path.isdir(out_dir):
        raise BridgeError("PARAM_INVALID",
                          "输出目录指向的是一个文件，不是文件夹：%s" % out_dir)
    warnings = []
    mask_files = list(mask_files or [])
    if model_id in _NEEDS_FIRST_MASK and not mask_files:
        mask_files = [_auto_first_mask(image_files[0], out_dir)]
        warnings.append("没连粗蒙版，已用 BiRefNet 自动生成首帧蒙版；"
                        "主体选得不对时把粗选蒙版口接上再跑。")
    if model_id.startswith("bmv2_") and not background_files:
        raise BridgeError(
            "PARAM_INVALID",
            "BackgroundMattingV2 需要空背景 plate：把同一机位没人的"
            "空背景接到自动抠像节点的空背景口（单帧就行）再跑。")
    if model_id in _INPAINT_MODELS and not mask_files:
        raise BridgeError(
            "PARAM_INVALID",
            "擦除节点需要擦除蒙版：把要擦掉区域的蒙版接到擦除蒙版口"
            "再跑（白=擦掉）。")
    protected = {os.path.normcase(os.path.realpath(p))
                 for p in image_files + mask_files + list(background_files or [])}
    _clean_old(out_dir, ["fg_%04d.png", "alpha_%04d.png", "frame_%04d.png"],
               protected)
    _set_partial(out_dir=out_dir)
    payload_params = {}
    for key in ("warmup", "erode", "dilate", "max_size", "despill_strength",
                "auto_despeckle", "despeckle_size", "hint_quality",
                # CorridorKey 2.0 参数补全（2026-12-23）透传。
                "time_awareness", "low_gpu_memory", "internal_resolution",
                "internal_hint_strength", "carry_hint", "despill_color",
                "output_mode", "linearize_output", "original_passthrough",
                "input_is_linear",
                "threshold", "core_erode", "outer_dilate", "prompt",
                "pixel_subject_crop", "pixel_area_cap",
                "pixel_precision", "pixel_int8", "union_alpha_files",
                "negative_prompt", "steps", "guidance_scale", "seed",
                "downsample_ratio", "backbone_scale",
                # MAM2 原版官方参数（2026-12-24）透传。
                "matter_max_size", "matter_resolution_h",
                "matter_resolution_w", "fill_hole_area",
                "save_masks", "save_trimaps", "unknown_band"):
        if params.get(key) is not None:
            payload_params[key] = params[key]
    if extra_params:
        payload_params.update(extra_params)
    result = run_runner("modelzoo", {
        "model_id": model_id, "model_path": path, "models_dir": MODELS_DIR,
        "image_files": image_files, "mask_files": mask_files,
        "background_files": list(background_files or []),
        "out_dir": out_dir, "params": payload_params,
    }, expected_frames=len(image_files),
        expected_size=_image_size(image_files[0]))
    if warnings:
        result["warning"] = (result.get("warning", "") + " "
                             + " ".join(warnings)).strip()
    return result


def _sequence(params, pattern_key, port, label, required=True):
    pattern = params.get(pattern_key, "") or ""
    if pattern:
        _check_str(pattern, label)
    if not pattern:
        if required:
            raise BridgeError(
                "PARAM_INVALID",
                "没给%s（%s）：把上游节点的输出口接到这个节点的%s口，"
                "再点开始。" % (label, pattern_key, label))
        return []
    files = _expand_pattern(pattern)
    if not files:
        if required:
            raise BridgeError(
                "FILE_NOT_FOUND",
                "%s一帧都找不到：%s\n先跑上游节点把这一段补出来；"
                "旧结果没有动。" % (label, pattern))
        return []
    start, end = route_window(params, files, port, label)
    return files[start:end + 1]


def do_model_node(params):
    """modelNode：参考单帧抠图 / 自动抠像 / 擦除修复节点的统一桥方法。

    params: model, image_pattern, mask_pattern（可选）, 
    background_pattern（可选，BMV2 空背景）, out_dir, 节点参数透传。
    """
    model_id = params.get("model", "")
    if not isinstance(model_id, str) or not model_id:
        raise BridgeError("MODEL_UNKNOWN", "没选模型：先在参数面板选一个模型。")
    if model_id == "inspyrenet":
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "InSPyReNet 没有权重文件（models/InSPyReNet/ 里只有下载"
            "地址文本），接不了。下到权重放进该文件夹后再接。")
    if model_id in _REF_FRAME_MODELS:
        require_model_for_node(
            model_id, "automatting",
            "参考单帧抠图节点只能选 BiRefNet 通用分割 / "
            "BiRefNet HR-Matting / Lucida。")
    elif model_id in _AUTO_MODELS:
        require_model_for_node(model_id, "automatting",
                               "自动抠像节点只能选 RVM / "
                               "BackgroundMattingV2。")
    elif model_id in _INPAINT_MODELS:
        require_model_for_node(model_id, "inpaint",
                               "擦除节点只能选 inpaint 模块的模型。")
    else:
        raise BridgeError("MODEL_UNSUPPORTED",
                          "模型 %s 不属于参考单帧抠图/自动抠像/擦除节点。" % model_id)
    for key, label in (("image_pattern", "素材序列"),
                       ("mask_pattern", "蒙版序列"),
                       ("background_pattern", "空背景序列"),
                       ("out_dir", "输出目录"), ("prompt", "文本提示")):
        if params.get(key) is not None:
            _check_str(params.get(key), label)
    if params.get("downsample_ratio") is not None:
        _as_float(params, "downsample_ratio", 0.25, 0.01, 1.0, "下采样比")
    if params.get("steps") is not None:
        _as_int(params, "steps", 20, 1, 150, "采样步数")
    image_files = _sequence(params, "image_pattern", "image", "素材")
    mask_files = _sequence(params, "mask_pattern", "mask", "蒙版",
                           required=False)
    background_files = _sequence(params, "background_pattern", "background",
                                 "空背景", required=False)
    # 蒙版/空背景单帧广播：只连一帧时不按时间线切（route_window 已切，
    # 单帧序列切完仍是 1 帧）；多帧但与素材不等长时 runner 再报。
    if mask_files and len(mask_files) not in (1, len(image_files)) \
            and model_id in _INPAINT_MODELS:
        raise BridgeError(
            "SEQUENCE_FRAME_MISMATCH",
            "素材 %d 帧、擦除蒙版 %d 帧，帧数对不上（蒙版要么 1 帧"
            "广播、要么与素材等长）。" % (len(image_files), len(mask_files)))
    return run_modelzoo(params, model_id, image_files, mask_files,
                        background_files, params.get("out_dir", ""))

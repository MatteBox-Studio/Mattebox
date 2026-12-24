# -*- coding: utf-8 -*-
"""PixelMatte 精修 runner：PRX-7B + HiDream-8B FP8（2026-12-22）。

接口 run(payload) -> {"fg": [...], "alpha": [...], "message": str,
"warning": str, "pixel_stats": {...}}：
  payload = {"model_id": "pixelmatte_prx7b", "model_path": 权重目录,
    "image_files": [...], "mask_files": [...] 或 [], "out_dir": ...,
    "params": {"threshold": 0.5, "core_erode": 10, "outer_dilate": 30,
               "pixel_subject_crop": true, "pixel_area_cap": 2048,
               }}  # PixelMatte 两骨干均为 FP8 单文件，无精度档
进度打 stderr（PROGRESS <已跑> <总数> <model_id>）。

少封顶三条路线（Hashimoto 2026-12-21 定，逐条验证）：
1. 主体裁剪：按 trimap 非背景区裁主体 bbox（+边距）喂网络，
   同样面积封顶下主体像素更多；alpha 贴回全图后 Refiner 仍
   全分辨率修正，trimap 定死前景/背景不变。
2. 输入封顶可调：网络输入面积封顶 = pixel_area_cap^2（旧固定
   1024^2，16:9 全图约 1365x768）。显存不够（OOM）自动降档
   （x0.75）重跑本帧并在结果 warning 里明说，不静默。
3. 精度：PRX-7B 与 HiDream-8B 均为 FP8 单文件权重（W8A8 真 FP8
   计算 torch._scaled_mm，tensorwise scale + 激活分块动态 scale，
   sm120 不支持 rowwise，只量化 Transformer block 的 Linear，
   首尾 block 与 patch embed/输出头/norm/LayerShift/Refiner 保留
   bf16）。PRX bf16/int8 档已于 2026-12-22 按 Hashimoto 指令移除，
   工程内 bf16 原权重删除（F: 备份保留）；旧工程 pixel_precision=
   bf16/int8 或 pixel_int8=true 时自动按 FP8 跑并回迁移警告，不崩。
网络输入不放大超过裁剪区原生尺寸（放大不产生细节）。
依赖：torch、numpy、Pillow、safetensors。不联网下载权重。
"""
import gc
import json
import math
import os
import sys
import time
import traceback

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

_MODEL_IDS = ("pixelmatte_prx7b", "pixelmatte_hidream8b")
_DEFAULT_AREA_CAP = 2048  # 2026-12-22 FP8 实测后定，见 FP8 报告
_MIN_AREA_CAP = 512
_MAX_AREA_CAP = 2560
_DEFAULT_PRECISION = "fp8"  # 2026-12-22 实测：快约25%、显存8.5/14.9GB、MAE 7.7e-5


def _log(message):
    print(message, file=sys.stderr, flush=True)


def _progress(done, total, model_id):
    print("PROGRESS %d %d %s" % (done, total, model_id),
          file=sys.stderr, flush=True)


# ---------------------------------------------------------------- 参数校验

def _validate(payload):
    if not isinstance(payload, dict):
        raise RuntimeError("pixelmatte 的 payload 必须是对象，收到的是：%s"
                           % type(payload).__name__)
    model_id = payload.get("model_id", "")
    if model_id not in _MODEL_IDS:
        raise RuntimeError(
            "pixelmatte 不认识的 model_id：%r（只支持 %s）。"
            % (model_id, " / ".join(_MODEL_IDS)))
    model_path = payload.get("model_path", "")
    if not isinstance(model_path, str) or not model_path:
        raise RuntimeError("没给模型权重路径（model_path）。")
    if not os.path.isdir(model_path):
        raise RuntimeError(
            "PixelMatte 权重目录找不到：%s\n"
            "PRX-7B FP8 应该是 models\\PixelMatte-PRX-7B-FP8（单文件 "
            "pixelmatte_prx_7b_fp8.safetensors）；HiDream-8B FP8 应该是 "
            "models\\PixelMatte-HiDream-8B-FP8（单文件 "
            "pixelmatte_hidream_8b_fp8.safetensors，约 6.5GB）。"
            % model_path)
    image_files = payload.get("image_files") or []
    mask_files = payload.get("mask_files") or []
    if not isinstance(image_files, list) or not image_files:
        raise RuntimeError("没给素材帧（image_files 为空）。")
    if not isinstance(mask_files, list):
        raise RuntimeError("mask_files 必须是列表或空列表。")
    if mask_files and len(mask_files) not in (1, len(image_files)):
        raise RuntimeError(
            "粗蒙版帧数 %d 和素材帧数 %d 对不上（要么同帧数，"
            "要么一张蒙版套全部帧，要么空列表）。"
            % (len(mask_files), len(image_files)))
    for path in list(image_files) + list(mask_files):
        if not isinstance(path, str) or not os.path.isfile(path):
            raise RuntimeError("帧文件找不到：%s" % (path,))
    out_dir = payload.get("out_dir", "")
    if not isinstance(out_dir, str) or not out_dir:
        raise RuntimeError("没给输出目录（out_dir）。")
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as e:
        raise RuntimeError("建不出输出目录：%s\n%s" % (out_dir, e))

    params = payload.get("params") or {}
    if not isinstance(params, dict):
        raise RuntimeError("params 必须是对象。")
    try:
        threshold = float(params.get("threshold", 0.5))
        core_erode = int(params.get("core_erode", 10))
        outer_dilate = int(params.get("outer_dilate", 10))
        area_cap = int(params.get("pixel_area_cap",
                                  params.get("inference_size",
                                             _DEFAULT_AREA_CAP)))
        seed = int(params.get("seed", 42))
        subject_crop = bool(params.get("pixel_subject_crop", True))
        precision = "fp8"
        migration_warning = ""
        _old_prec = params.get("pixel_precision")
        if (_old_prec is not None and str(_old_prec).lower() != "fp8") \
                or params.get("pixel_int8"):
            migration_warning = (
                "旧工程的 PixelMatte 精度档 %s 已移除（bf16/int8 "
                "2026-12-22 下台），本次自动按 FP8 跑；精修下拉里 "
                "PixelMatte PRX-7B FP8 / HiDream-8B FP8 均为 FP8。"
                % (_old_prec if _old_prec is not None else "int8"))
    except (TypeError, ValueError):
        raise RuntimeError(
            "params 里 threshold/core_erode/outer_dilate/"
            "pixel_area_cap 有不是数字的：%r" % (params,))
    if not 0.0 <= threshold <= 1.0:
        raise RuntimeError("threshold 只能在 0 到 1 之间，收到的是：%s"
                           % threshold)
    if not (0 <= core_erode <= 512 and 0 <= outer_dilate <= 512):
        raise RuntimeError(
            "core_erode/outer_dilate 只能在 0 到 512 之间，收到的是 "
            "%d/%d。" % (core_erode, outer_dilate))
    if not _MIN_AREA_CAP <= area_cap <= _MAX_AREA_CAP:
        _log("警告：pixel_area_cap=%d 超出 %d-%d，已钳制。"
             % (area_cap, _MIN_AREA_CAP, _MAX_AREA_CAP))
        area_cap = max(_MIN_AREA_CAP, min(_MAX_AREA_CAP, area_cap))
    return {
        "model_id": model_id,
        "model_path": model_path,
        "models_dir": payload.get("models_dir", "") or "",
        "image_files": image_files,
        "mask_files": mask_files,
        "out_dir": out_dir,
        "threshold": threshold,
        "core_erode": core_erode,
        "outer_dilate": outer_dilate,
        "area_cap": area_cap,
        "seed": seed,
        "subject_crop": subject_crop, "int8": False,
        "union_alpha_files": params.get("union_alpha_files") or [],
        "precision": precision,
        "migration_warning": migration_warning,
    }


# ---------------------------------------------------------------- trimap

def _morph(mask, kernel, erode):
    """腐蚀/膨胀，口径与 bridge/trimap.py 一致：核统一成奇数，
    边界复制；优先 cv2，没有就用 Pillow Min/Max 滤波精确拆分。"""
    import numpy as np
    if kernel <= 1:
        return mask
    odd = kernel if kernel % 2 == 1 else kernel + 1
    try:
        import cv2
        k = np.ones((odd, odd), np.uint8)
        op = cv2.erode if erode else cv2.dilate
        return op(mask, k, borderType=cv2.BORDER_REPLICATE)
    except ImportError:
        pass
    from PIL import Image, ImageFilter
    img = Image.fromarray(mask)
    half = odd // 2
    filters = {}
    for size in (3, 5, 7):
        filters[size] = (ImageFilter.MinFilter(size) if erode
                         else ImageFilter.MaxFilter(size))
    out = img
    for _ in range(half // 3):
        out = out.filter(filters[7])
    if half % 3 == 1:
        out = out.filter(filters[3])
    elif half % 3 == 2:
        out = out.filter(filters[5])
    return np.asarray(out)


def _make_trimap(mask_arr, threshold, core_erode, outer_dilate):
    """粗蒙版 uint8 -> trimap uint8（255 前景核心 / 128 未知 /
    0 背景），与 bridge/trimap.py 的 make_trimap 同口径。"""
    import numpy as np
    binary = (mask_arr.astype(np.float64) / 255.0
              >= threshold).astype(np.uint8) * 255
    core = _morph(binary, core_erode, erode=True)
    dilated = _morph(binary, outer_dilate, erode=False)
    trimap = np.full(binary.shape, 128, dtype=np.uint8)
    trimap[core > 0] = 255
    trimap[dilated == 0] = 0
    return trimap


def _make_trimap_union(mask_arr, union_arrs, threshold, core_erode):
    """有护栏并集 trimap（2026-12-22 fat_mis f20/f30 实测 D 版）。

    外边界 = 粗蒙版 ∪ 各路软 alpha>0.01，但钳在粗蒙版外扩约
    40px 内（防 CorridorKey 把木板/标记带进未知带，实测无护栏
    木板 alpha>0.5 达 5381px），再外扩约 10px；白区 = 粗蒙版
    腐蚀 core_erode（默认核 10，约 5px/边）。不做幕布色口袋
    强制背景：实测口袋像素 87% 落在 GT 前景内（发丝/躯干），
    强制背景反而吃掉前缕头发。"""
    import numpy as np
    binary = (mask_arr.astype(np.float64) / 255.0
              >= threshold).astype(np.uint8) * 255
    guard = _morph(binary, 81, erode=False) > 0
    outer = binary > 0
    for arr in union_arrs:
        if arr.shape == binary.shape:
            outer |= arr.astype(np.float64) / 255.0 > 0.01
    outer_src = (outer & guard).astype(np.uint8) * 255
    dilated = _morph(outer_src, 21, erode=False)
    core = _morph(binary, core_erode, erode=True)
    trimap = np.full(binary.shape, 128, dtype=np.uint8)
    trimap[core > 0] = 255
    trimap[dilated == 0] = 0
    return trimap


def _load_frame(image_path, mask_path):
    """读一帧原图 + 粗蒙版。返回 (PIL RGB, 蒙版 uint8 数组或 None)。"""
    import numpy as np
    from PIL import Image
    with Image.open(image_path) as img:
        image = img.convert("RGB")
    if mask_path is None:
        return image, None
    with Image.open(mask_path) as mask_img:
        if mask_img.size != image.size:
            _log("警告：粗蒙版 %s 是 %dx%d，素材是 %dx%d，已按最近邻"
                 "缩到素材尺寸，边缘可能错位。"
                 % (mask_path, mask_img.size[0], mask_img.size[1],
                    image.size[0], image.size[1]))
            mask_img = mask_img.resize(image.size, Image.NEAREST)
        mask_arr = np.asarray(mask_img.convert("L"))
    return image, mask_arr


def _save_outputs(out_dir, index, image, alpha):
    import numpy as np
    from PIL import Image
    if not np.all(np.isfinite(alpha)):
        raise RuntimeError(
            "第 %d 帧模型输出的 alpha 里有 NaN/无穷大，结果不可信，"
            "检查素材/蒙版后重跑。" % (index + 1))
    alpha = np.clip(alpha, 0.0, 1.0)
    fg_path = os.path.join(out_dir, "fg_%04d.png" % index)
    alpha_path = os.path.join(out_dir, "alpha_%04d.png" % index)
    image.save(fg_path, compress_level=1)
    Image.fromarray(
        np.clip(np.round(alpha * 255), 0, 255).astype(np.uint8)).save(
            alpha_path, compress_level=1)
    return fg_path, alpha_path


def _mask_for(cfg, index):
    mask_files = cfg["mask_files"]
    if not mask_files:
        return None
    if len(mask_files) == 1:
        return mask_files[0]
    return mask_files[index]


def _import_torch():
    try:
        import torch
    except ImportError as e:
        raise RuntimeError("当前 Python 环境没装 torch：%s" % e)
    return torch


def _device(torch, model_id):
    if torch.cuda.is_available():
        torch.backends.cuda.matmul.allow_tf32 = True
        torch.backends.cudnn.allow_tf32 = True
        return torch.device("cuda")
    raise RuntimeError(
        "PixelMatte PRX-7B 是 7B 模型，没有 CUDA 显卡跑不了"
        "（CPU 上 bf16 推理慢到不可用）。检查显卡驱动和 "
        "torch 的 CUDA 版是否装对。")


def _empty_cache(torch):
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()


# ---------------------------------------------------------------- PixelMatte

def _pixel_working_size(width, height, inference_size, patch):
    """网络输入尺寸：保持长宽比，面积不超过 inference_size^2，
    不放大超过原生尺寸，高宽取 patch 倍数。"""
    scale = min(1.0, inference_size / math.sqrt(width * height))
    work_h = max(patch, round(height * scale / patch) * patch)
    work_w = max(patch, round(width * scale / patch) * patch)
    # 四舍五入后面积可能略超，超 5% 就把长边收一档 patch。
    while work_h * work_w > inference_size * inference_size * 1.05:
        if work_w >= work_h and work_w > patch:
            work_w -= patch
        elif work_h > patch:
            work_h -= patch
        else:
            break
    return work_h, work_w


def _load_pixelmatte(torch, cfg, device):
    """PRX-7B FP8 单文件加载（2026-12-22 本地由 bf16 转换落盘）。

    格式与 HiDream FP8 同构：量化层 weight(float8_e4m3fn) +
    weight_scale（整层 tensorwise），首尾 block 与其余权重 bf16，
    config 在 safetensors metadata 里。bf16 原权重已从工程删除。
    """
    from pixelmatte_vendor.prx_model import (
        HighPassRefiner, build_prx_matting)
    from fp8_linear import FP8Linear, selftest
    folder = cfg["model_path"]
    weights_path = os.path.join(
        folder, "pixelmatte_prx_7b_fp8.safetensors")
    if not os.path.isfile(weights_path):
        raise RuntimeError(
            "PixelMatte PRX-7B FP8 权重文件找不到：%s\n"
            "目录里应该有 pixelmatte_prx_7b_fp8.safetensors"
            "（本地由 PRX bf16 转换，来源见同目录下载地址.txt）。"
            % weights_path)
    try:
        from safetensors import safe_open
    except ImportError as e:
        raise RuntimeError(
            "PixelMatte 需要 safetensors，当前环境没装：%s" % e)
    _log("加载 PixelMatte PRX-7B FP8 权重……")
    started = time.time()
    state, metadata = {}, None
    with safe_open(weights_path, "pt", device=str(device)) as f:
        metadata = f.metadata() or {}
        for key in f.keys():
            state[key] = f.get_tensor(key)
    try:
        config = json.loads(metadata["config"])
    except Exception:
        raise RuntimeError(
            "PRX FP8 文件 metadata 里没有 config，文件可能不是"
            "本机转换的 pixelmatte_prx_7b_fp8.safetensors。")
    if config.get("backbone_type") != "prx":
        raise RuntimeError(
            "这个 PixelMatte 权重 backbone_type=%r，本模块只接 "
            "PRX-7B（backbone_type=prx）；HiDream-8B 请在精修下拉选 PixelMatte HiDream-8B FP8。"
            % (config.get("backbone_type"),))
    for key in ("patch_size", "resolution", "noise_scale", "refiner"):
        if key not in config:
            raise RuntimeError(
                "PixelMatte config 缺字段 %s，权重包可能不完整。" % key)
    model_state = {k[len("model."):]: v for k, v in state.items()
                   if k.startswith("model.")}
    refiner_state = {k[len("refiner."):]: v for k, v in state.items()
                     if k.startswith("refiner.")}
    prompt_embeds = state.get("prompt_embeds")
    if prompt_embeds is None:
        raise RuntimeError(
            "PixelMatte PRX FP8 文件里没有 prompt_embeds"
            "（固定文本提示特征），权重包不完整。")
    if prompt_embeds.ndim == 2:
        prompt_embeds = prompt_embeds[None]
    if not model_state or not refiner_state:
        raise RuntimeError(
            "PixelMatte PRX FP8 文件里缺 model./refiner. "
            "权重，权重包不完整。")
    del state
    fp8_layers = {}
    for key in list(model_state):
        if key.endswith(".weight_scale"):
            base = key[:-len(".weight_scale")]
            fp8_layers[base] = (model_state.pop(base + ".weight"),
                                model_state.pop(key))
    model = build_prx_matting(config.get("backbone") or {})
    result = model.load_state_dict(model_state, strict=False,
                                   assign=True)
    del model_state
    allowed_missing = tuple(
        base + ".weight" for base in fp8_layers)
    bad_missing = [k for k in result.missing_keys
                   if k not in allowed_missing]
    if bad_missing or result.unexpected_keys:
        raise RuntimeError(
            "PRX 骨干权重和结构对不上：missing=%s unexpected=%s"
            % (bad_missing[:8], result.unexpected_keys[:8]))
    selftest(str(device))
    n_fp8 = 0
    for base, (qweight, wscale) in fp8_layers.items():
        parent = model
        parts = base.split(".")
        for part in parts[:-1]:
            parent = parent[int(part)] if part.isdigit() \
                else getattr(parent, part)
        name = parts[-1]
        old = getattr(parent, name)
        bias = old.bias.data if getattr(old, "bias", None) is not None \
            else None
        # bias 已随 load_state_dict assign 进旧 Linear（modulation）
        setattr(parent, name,
                FP8Linear.from_quantized(qweight, wscale, bias))
        n_fp8 += 1
    del fp8_layers
    meta_left = [n for n, p in model.named_parameters()
                 if p.device.type == "meta"] + [
        n for n, b in model.named_buffers()
        if b is not None and b.device.type == "meta"]
    if meta_left:
        raise RuntimeError(
            "PRX 结构里还有没填权重的 meta 参数：%s"
            "（权重文件与结构对不上）。" % meta_left[:8])
    model = model.to(device).eval()
    _empty_cache(torch)
    _log("PixelMatte PRX-7B FP8 量化层 %d（首尾 block bf16），"
         "真 FP8 W8A8 计算。" % n_fp8)
    refiner_cfg = config["refiner"]
    refiner = HighPassRefiner(
        int(refiner_cfg.get("channels", 96)),
        tuple(refiner_cfg.get("dilations", (1, 2, 4, 8, 1, 2, 4, 8))),
        float(refiner_cfg.get("sigma", 24.0)),
        float(refiner_cfg.get("amplitude", 0.5)))
    try:
        refiner.load_state_dict(refiner_state, strict=True)
    except RuntimeError as e:
        raise RuntimeError("PixelMatte Refiner 权重对不上：%s" % e)
    del refiner_state
    try:
        refiner = refiner.to(device, memory_format=torch.channels_last).eval()
    except Exception:
        refiner = refiner.to(device).eval()
    _empty_cache(torch)
    _log("PixelMatte PRX-7B FP8 加载完成，用时 %.1f 秒。"
         % (time.time() - started))
    return model, refiner, prompt_embeds, config


def _load_hidream(torch, cfg, device):
    """HiDream-8B FP8 单文件（1038lab 格式）加载。

    权重本身就是 FP8（逐通道 weight_scale）：首尾两层反量化回
    bf16 保飞发（与 PRX FP8 同口径），其余层重量化为本机
    _scaled_mm 能跑的 tensorwise FP8（sm120 不支持逐通道
    rowwise）。精度档只认 fp8：bf16 需把 8B 权重全反量化
    （约 16GB，16GB 卡必分页），int8 同理无收益，明说报错。
    """
    # 精度档已移除，两骨干恒 FP8（旧工程参数在 _validate 迁移）。
    from pixelmatte_vendor.hidream_model import (
        _PromptEmbeds, build_hidream_matting)
    from pixelmatte_vendor.prx_model import HighPassRefiner
    from fp8_linear import FP8Linear, selftest
    folder = cfg["model_path"]
    weights_path = os.path.join(
        folder, "pixelmatte_hidream_8b_fp8.safetensors")
    if not os.path.isfile(weights_path):
        raise RuntimeError(
            "PixelMatte HiDream-8B FP8 权重文件找不到：%s\n"
            "目录里应该有 pixelmatte_hidream_8b_fp8.safetensors"
            "（1038lab/PixelMatte，约 6.5GB）。" % weights_path)
    try:
        from safetensors import safe_open
    except ImportError as e:
        raise RuntimeError("PixelMatte 需要 safetensors：%s" % e)
    _log("加载 PixelMatte HiDream-8B FP8 权重（约 6.5GB）……")
    started = time.time()
    state, metadata = {}, None
    with safe_open(weights_path, "pt", device=str(device)) as f:
        metadata = f.metadata() or {}
        for key in f.keys():
            state[key] = f.get_tensor(key)
    try:
        config = json.loads(metadata["config"])
    except Exception:
        raise RuntimeError(
            "HiDream FP8 文件 metadata 里没有 config，文件可能"
            "不是 1038lab 的 pixelmatte_hidream_8b_fp8.safetensors。")
    if config.get("backbone_type") != "hidream-o1":
        raise RuntimeError(
            "这个权重 backbone_type=%r，不是 HiDream-8B"
            "（hidream-o1）。" % (config.get("backbone_type"),))
    prompt_embeds = state.pop("prompt_embeds", None)
    if prompt_embeds is None:
        raise RuntimeError("HiDream FP8 文件里没有 prompt_embeds，"
                           "权重包不完整。")
    model_state = {k[len("model."):]: v for k, v in state.items()
                   if k.startswith("model.")}
    refiner_state = {k[len("refiner."):]: v for k, v in state.items()
                     if k.startswith("refiner.")}
    del state
    # FP8 层：weight(float8) + weight_scale(逐通道) 分开处理，
    # 不进 load_state_dict；其余权重正常 assign。
    fp8_layers = {}
    for key in list(model_state):
        if key.endswith(".weight_scale"):
            base = key[:-len(".weight_scale")]
            fp8_layers[base] = (model_state.pop(base + ".weight"),
                                model_state.pop(key))
    model = build_hidream_matting(config)
    # 词表已剪：embed_tokens 换成固定 prompt_embeds；visual 本就
    # 是 _NoVisionTower。两处都不在权重文件里，strict=False 后
    # 逐项核对 missing/unexpected，不静默吞。
    model.backbone.language_model.embed_tokens = _PromptEmbeds(
        prompt_embeds.to(device))
    del prompt_embeds
    result = model.load_state_dict(model_state, strict=False,
                                   assign=True)
    del model_state
    allowed_missing = tuple(
        base + ".weight" for base in fp8_layers)
    bad_missing = [k for k in result.missing_keys
                   if k not in allowed_missing
                   and not k.startswith("backbone.visual.")
                   and "embed_tokens" not in k]
    if bad_missing or result.unexpected_keys:
        raise RuntimeError(
            "HiDream 骨干权重和结构对不上：missing=%s "
            "unexpected=%s" % (bad_missing[:8],
                               result.unexpected_keys[:8]))
    # 不能先 model.to(device)：FP8 层的 weight 还没填，是 meta
    # 张量，.to() 拷贝 meta 直接报错（2026-12-22 实测）。先把
    # FP8 层全替换成真权重，再整体搬。to_empty 也不行，它会把
    # 已 assign 的真权重一起丢成空张量（同日小脚本实测）。
    selftest(str(device))
    import torch.nn as nn
    layers = model.backbone.language_model.layers
    depth = len(layers)
    n_fp8 = 0
    for base, (qweight, wscale) in fp8_layers.items():
        # base 形如 backbone.language_model.layers.3.mlp.gate_proj
        parts = base.split(".")
        blk = int(parts[parts.index("layers") + 1])
        parent = model
        for part in parts[:-1]:
            parent = parent[int(part)] if part.isdigit() \
                else getattr(parent, part)
        name = parts[-1]
        # 逐通道反量化回 bf16（临时），再按口径决定去留
        w_bf16 = (qweight.float() * wscale.float()[:, None]
                  ).to(torch.bfloat16)
        del qweight, wscale
        lin = nn.Linear(w_bf16.shape[1], w_bf16.shape[0], bias=False,
                        device=device, dtype=torch.bfloat16)
        with torch.no_grad():
            lin.weight.copy_(w_bf16)
        del w_bf16
        if blk in (0, depth - 1):
            setattr(parent, name, lin)  # 首尾层 bf16
        else:
            setattr(parent, name, FP8Linear(lin))
            n_fp8 += 1
        del lin
    del fp8_layers
    meta_left = [n for n, p in model.named_parameters()
                 if p.device.type == "meta"] + [
        n for n, b in model.named_buffers()
        if b is not None and b.device.type == "meta"]
    if meta_left:
        raise RuntimeError(
            "HiDream 结构里还有没填权重的 meta 参数：%s"
            "（权重文件与结构对不上）。" % meta_left[:8])
    model = model.to(device).eval()
    _empty_cache(torch)
    _log("PixelMatte HiDream-8B FP8 量化 %d 层（首尾层 bf16），"
         "真 FP8 W8A8 计算。" % n_fp8)
    refiner_cfg = config["refiner"]
    refiner = HighPassRefiner(
        int(refiner_cfg.get("channels", 96)),
        tuple(refiner_cfg.get("dilations", (1, 2, 4, 8, 1, 2, 4, 8))),
        float(refiner_cfg.get("sigma", 24.0)),
        float(refiner_cfg.get("amplitude", 0.5)))
    try:
        refiner.load_state_dict(refiner_state, strict=True)
    except RuntimeError as e:
        raise RuntimeError("PixelMatte Refiner 权重对不上：%s" % e)
    del refiner_state
    try:
        refiner = refiner.to(device, memory_format=torch.channels_last).eval()
    except Exception:
        refiner = refiner.to(device).eval()
    _empty_cache(torch)
    _log("PixelMatte HiDream-8B 加载完成，用时 %.1f 秒。"
         % (time.time() - started))
    return model, refiner, None, config


def _subject_box(trimap, margin=48):
    """trimap 非背景区 bbox + 边距；全灰/空返回 None（不裁）。"""
    import numpy as np
    ys, xs = np.nonzero(trimap > 0)
    if len(xs) == 0 or len(xs) == trimap.size:
        return None
    h, w = trimap.shape
    x0 = max(0, int(xs.min()) - margin)
    x1 = min(w, int(xs.max()) + 1 + margin)
    y0 = max(0, int(ys.min()) - margin)
    y1 = min(h, int(ys.max()) + 1 + margin)
    if (x1 - x0) >= w * 0.98 and (y1 - y0) >= h * 0.98:
        return None
    return x0, y0, x1, y1


def _run_pixelmatte(cfg):
    import numpy as np
    import torch.nn.functional as F
    from PIL import Image
    torch = _import_torch()
    device = _device(torch, cfg["model_id"])
    if not cfg["mask_files"]:
        _log("警告：没给粗蒙版，PixelMatte 用全灰 trimap（整图未知）"
             "自己判断前景，效果会明显变差。接上粗选节点的蒙版"
             "效果才正常。")
    started = time.time()
    hidream = cfg["model_id"] == "pixelmatte_hidream8b"
    if hidream:
        model, refiner, prompt_embeds, config = _load_hidream(
            torch, cfg, device)
    else:
        model, refiner, prompt_embeds, config = _load_pixelmatte(
            torch, cfg, device)
    patch = int(config["patch_size"])
    noise_scale = float(config["noise_scale"])
    fg_files, alpha_files = [], []
    total = len(cfg["image_files"])
    cap = cfg["area_cap"]
    warnings = [cfg["migration_warning"]] \
        if cfg.get("migration_warning") else []
    stats = {"area_cap_requested": cap, "int8": cfg["int8"],
             "precision": cfg["precision"],
             "subject_crop": cfg["subject_crop"]}
    if torch.cuda.is_available():
        torch.cuda.reset_peak_memory_stats()
    try:
        for index, image_path in enumerate(cfg["image_files"]):
            image, mask_arr = _load_frame(
                image_path, _mask_for(cfg, index))
            width, height = image.size
            if mask_arr is None:
                trimap = np.full((height, width), 128, dtype=np.uint8)
            else:
                union_files = []
                _uaf = cfg.get("union_alpha_files") or []
                if index < len(_uaf) and _uaf[index]:
                    union_files = [p for p in _uaf[index]
                                   if isinstance(p, str)
                                   and os.path.isfile(p)]
                if union_files:
                    union_arrs = []
                    for _p in union_files:
                        with Image.open(_p) as _im:
                            union_arrs.append(np.asarray(
                                _im.convert("L").resize(
                                    (width, height), Image.BILINEAR)))
                    trimap = _make_trimap_union(
                        mask_arr, union_arrs, cfg["threshold"],
                        cfg["core_erode"])
                else:
                    trimap = _make_trimap(
                        mask_arr, cfg["threshold"], cfg["core_erode"],
                        cfg["outer_dilate"])
            box = _subject_box(trimap) if cfg["subject_crop"] else None
            if box:
                crop_img = image.crop(box)
                crop_tri = trimap[box[1]:box[3], box[0]:box[2]]
            else:
                crop_img, crop_tri = image, trimap
            cw, ch = crop_img.size
            while True:
                work_h, work_w = _pixel_working_size(cw, ch, cap, patch)
                try:
                    rgb = torch.from_numpy(np.asarray(
                        crop_img.resize((work_w, work_h), Image.BILINEAR)).copy()
                        ).to(device).permute(2, 0, 1)[None].float() / 255 * 2 - 1
                    tri_in = torch.from_numpy(np.asarray(
                        Image.fromarray(crop_tri).resize(
                            (work_w, work_h), Image.NEAREST)).copy()
                        ).to(device)[None, None].float() / 255 * 2 - 1
                    noise = torch.randn(
                        (1, 3, work_h, work_w),
                        generator=torch.Generator("cpu").manual_seed(cfg["seed"])
                        ) * noise_scale
                    with torch.inference_mode():
                        with torch.autocast(device.type, dtype=torch.bfloat16):
                            if hidream:
                                x0 = model(noise.to(device), rgb,
                                           tri_in, sigma=1.0,
                                           layer_shift=True).float()
                            else:
                                x0 = model(noise.to(device), rgb,
                                           tri_in, prompt_embeds,
                                           sigma=1.0,
                                           layer_shift=True).float()
                    break
                except Exception as e:
                    oom = hasattr(torch.cuda, "OutOfMemoryError") and \
                        isinstance(e, torch.cuda.OutOfMemoryError)
                    if not oom or cap <= _MIN_AREA_CAP:
                        raise
                    new_cap = max(_MIN_AREA_CAP, int(cap * 0.75))
                    warnings.append(
                        "显存不够，PixelMatte 输入封顶已自动从 %d 降到 %d "
                        "重跑（第 %d 帧起）。" % (cap, new_cap, index + 1))
                    _log("警告：" + warnings[-1])
                    cap = new_cap
                    _empty_cache(torch)
            if index == 0:
                stats.update({
                    "image_size": [width, height],
                    "crop_box": list(box) if box else None,
                    "crop_size": [cw, ch],
                    "network_input": [work_w, work_h],
                    "area_cap_used": cap})
                _log("PixelMatte 网络输入 %dx%d（素材 %dx%d%s，"
                     "面积封顶 %d^2）。"
                     % (work_w, work_h, width, height,
                        "，主体裁剪 %dx%d" % (cw, ch) if box else "",
                        cap))
            with torch.inference_mode():
                alpha_crop = ((x0.mean(1, keepdim=True) + 1) / 2).clamp(0, 1)
                del x0, rgb, tri_in, noise
                if (work_h, work_w) != (ch, cw):
                    alpha_crop = F.interpolate(
                        alpha_crop, size=(ch, cw), mode="bilinear",
                        align_corners=False).clamp(0, 1)
                if box:
                    alpha = torch.zeros((1, 1, height, width),
                                        device=device)
                    alpha[:, :, box[1]:box[3], box[0]:box[2]] = alpha_crop
                else:
                    alpha = alpha_crop
                del alpha_crop
                # 全分辨率 Refiner（分块）+ trimap 定死前景/背景。
                tri_full = torch.from_numpy(trimap.copy()).to(device)
                sign = ((tri_full == 255).float()
                        - (tri_full == 0).float())[None, None]
                rgb_full = torch.from_numpy(
                    np.asarray(image).copy()).to(device).permute(
                        2, 0, 1)[None].float() / 255 * 2 - 1
                alpha = refiner.forward_tiled(rgb_full, sign, alpha)
                alpha = torch.where(
                    tri_full[None, None] == 0,
                    torch.zeros_like(alpha), alpha)
                alpha = torch.where(
                    tri_full[None, None] == 255,
                    torch.ones_like(alpha), alpha)
                alpha_np = alpha[0, 0].float().cpu().numpy()
            del alpha, tri_full, sign, rgb_full
            fg_path, alpha_path = _save_outputs(
                cfg["out_dir"], index, image, alpha_np)
            fg_files.append(fg_path)
            alpha_files.append(alpha_path)
            _progress(index + 1, total, cfg["model_id"])
            _empty_cache(torch)
    finally:
        del model, refiner, prompt_embeds
        _empty_cache(torch)
    stats["area_cap_used"] = cap
    stats["elapsed_s"] = round(time.time() - started, 1)
    if torch.cuda.is_available():
        stats["vram_peak_mb"] = round(
            torch.cuda.max_memory_allocated() / 1e6)
    message = ("PixelMatte 输入 %s（封顶 %d^2%s%s），显存峰值约 %sMB，"
               "用时 %.1f 秒。" % (
                   "x".join(str(v) for v in stats.get("network_input", [])),
                   cap,
                   "，主体裁剪" if stats.get("crop_box") else "",
                   "，" + cfg["precision"],
                   stats.get("vram_peak_mb", "?"), stats["elapsed_s"]))
    return {"fg": fg_files, "alpha": alpha_files, "message": message,
            "warning": " ".join(warnings), "pixel_stats": stats}


def run(payload):
    """见文件头接口说明。失败抛中文 RuntimeError。"""
    cfg = _validate(payload)
    try:
        return _run_pixelmatte(cfg)
    except Exception as e:
        # OOM 判断必须在 RuntimeError 放行之前：torch 的
        # OutOfMemoryError 本身就是 RuntimeError 子类，先放行
        # 的话下面这段友好文案永远走不到（2026-12-22 实测）。
        torch = sys.modules.get("torch")
        oom_types = ()
        if torch is not None and hasattr(torch.cuda, "OutOfMemoryError"):
            oom_types = (torch.cuda.OutOfMemoryError,)
        if isinstance(e, RuntimeError) and not (
                oom_types and isinstance(e, oom_types)):
            raise
        if oom_types and isinstance(e, oom_types):
            raise RuntimeError(
                "显存不足：已自动降档到封顶下限 %d 仍不够。关掉其他"
                "占显存的程序，或把 PixelMatte 输入封顶调小再试。"
                % _MIN_AREA_CAP) from e
        traceback.print_exc(file=sys.stderr)
        raise RuntimeError(
            "PixelMatte 运行失败：%s: %s（详细堆栈已打到 stderr）"
            % (type(e).__name__, e)) from e

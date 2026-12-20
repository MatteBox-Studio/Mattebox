# -*- coding: utf-8 -*-
"""PixelMatte PRX-7B + SDMatte / SDMatte+ 精修 runner。

接口 run(payload) -> {"fg": [...], "alpha": [...]}：
  payload = {
    "model_id": "pixelmatte_prx7b" | "sdmatte" | "sdmatte_plus",
    "model_path": PixelMatte 是权重目录（config.json +
                  model.safetensors），SDMatte 是 .pth 文件
                  （config 在 .pth 同目录的
                  scheduler/text_encoder/tokenizer/unet/vae 里），
    "models_dir": models 根目录（兜底找 config 用，可空），
    "image_files": [素材帧...],
    "mask_files": [粗蒙版帧...] 或 []（空 = 无提示，全灰 trimap），
    "out_dir": 输出目录，写 alpha_%04d.png + fg_%04d.png
               （fg = 原图 RGB），
    "params": {"threshold": 0.5, "core_erode": 10,
               "outer_dilate": 10, "inference_size": 1024},
  }
进度打 stderr（PROGRESS <已跑> <总数> <model_id>），
失败抛中文 RuntimeError。

两个模型的提示口径不一样，这是按官方代码定的：
- PixelMatte 原生吃 trimap：粗蒙版按 threshold 二值化，
  腐蚀 core_erode 得前景核心（白 255）、膨胀 outer_dilate
  之外是背景（黑 0）、中间是未知带（灰 128），口径与
  bridge/trimap.py 一致（奇数核、BORDER_REPLICATE、
  mask/255 >= threshold）。trimap 标定的前景/背景像素
  输出被钉死为 1/0，未知带由模型算，High-Pass Refiner
  在全分辨率修正细节。
- SDMatte 是 visual prompt 模型（point/box/mask 三种提示
  混合训练）。trimap 只出现在它的数据管线里（算 loss 的
  未知区），不在训练的提示列表里（aux_input_list =
  point/bbox/mask），所以这里用 mask prompt：粗蒙版二值化
  作提示图 + 提示框坐标 + masked self-attention。
  core_erode/outer_dilate 对 SDMatte 不生效（只有
  threshold 生效），界面上给 SDMatte 调这两个参数不会
  有变化，这是模型本身的口径，不是没接上。
- mask_files 为空：PixelMatte 用全灰 trimap（整图未知）；
  SDMatte 用全灰提示（提示图全 0.5、框为全图）。都能跑，
  效果明显变差，stderr 会警告。

显存（RTX 5060 Ti 16GB）：
- PixelMatte PRX-7B 权重 bf16 约 14GB，官方口径 1024x1024
  输入约需 16GB，本身就贴着上限。这里把网络输入面积封顶
  在 inference_size^2（保持长宽比，短边不超过
  inference_size；16:9 时约 1365x768 而不是官方短边 1024
  的 1824x1024），MLP/RMSNorm/RoPE 分块、Refiner 分块，
  逐帧 empty_cache。若仍 OOM，把 inference_size 降到
  896 或 768。
- SDMatte UNet+文本编码器 fp16（约 1.2GB），VAE fp32
  防解码溢出；空文本 embedding 算一次后释放文本编码器；
  self-attention 用 SDPA 不物化分数矩阵。推理尺寸长边
  inference_size、保持长宽比、高宽取 64 倍数（官方测试是
  把图压成 1024x1024 方形，这里不压变形，masked
  attention 的 mask 重采样已适配非方形网格）。

依赖：torch、numpy、Pillow、safetensors（PixelMatte）；
SDMatte 另需 diffusers + accelerate + transformers。
不需要 detectron2（见 pixel_sd_vendor/sdmatte_model.py）。
不联网下载任何权重。
"""
from __future__ import annotations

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

_MODEL_IDS = ("pixelmatte_prx7b", "sdmatte", "sdmatte_plus")
# 两个模型官方推理尺寸都是 1024，再大没训练过且显存必爆，封顶。
_MAX_INFERENCE_SIZE = 1024
_MIN_INFERENCE_SIZE = 256


def _log(message):
    print(message, file=sys.stderr, flush=True)


def _progress(done, total, model_id):
    print("PROGRESS %d %d %s" % (done, total, model_id),
          file=sys.stderr, flush=True)


# ---------------------------------------------------------------- 参数校验

def _validate(payload):
    if not isinstance(payload, dict):
        raise RuntimeError("pixel_sd 的 payload 必须是对象，收到的是：%s"
                           % type(payload).__name__)
    model_id = payload.get("model_id", "")
    if model_id not in _MODEL_IDS:
        raise RuntimeError(
            "pixel_sd 不认识的 model_id：%r（只支持 %s）。"
            % (model_id, " / ".join(_MODEL_IDS)))
    model_path = payload.get("model_path", "")
    if not isinstance(model_path, str) or not model_path:
        raise RuntimeError("没给模型权重路径（model_path）。")
    if model_id == "pixelmatte_prx7b":
        if not os.path.isdir(model_path):
            raise RuntimeError(
                "PixelMatte PRX-7B 权重目录找不到：%s\n"
                "应该是 models\\PixelMatte-PRX-7B，里面有 config.json "
                "和 model.safetensors（约 14GB）。" % model_path)
    else:
        if not os.path.isfile(model_path):
            raise RuntimeError(
                "SDMatte 权重文件找不到：%s\n"
                "应该是 models\\SDMatte\\SDMatte.pth 或 "
                "SDMatte_plus.pth（约 12GB）。" % model_path)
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
        inference_size = int(params.get("inference_size", 1024))
        seed = int(params.get("seed", 42))
        is_trans = int(params.get("is_trans", 0))
    except (TypeError, ValueError):
        raise RuntimeError(
            "params 里 threshold/core_erode/outer_dilate/"
            "inference_size 有不是数字的：%r" % (params,))
    if not 0.0 <= threshold <= 1.0:
        raise RuntimeError("threshold 只能在 0 到 1 之间，收到的是：%s"
                           % threshold)
    if not (0 <= core_erode <= 512 and 0 <= outer_dilate <= 512):
        raise RuntimeError(
            "core_erode/outer_dilate 只能在 0 到 512 之间，收到的是 "
            "%d/%d。" % (core_erode, outer_dilate))
    if inference_size > _MAX_INFERENCE_SIZE:
        _log("警告：inference_size=%d 超过官方推理尺寸 %d，已封顶"
             "（再大没训练过，16GB 显存也必爆）。"
             % (inference_size, _MAX_INFERENCE_SIZE))
        inference_size = _MAX_INFERENCE_SIZE
    if inference_size < _MIN_INFERENCE_SIZE:
        _log("警告：inference_size=%d 太小，已抬到 %d。"
             % (inference_size, _MIN_INFERENCE_SIZE))
        inference_size = _MIN_INFERENCE_SIZE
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
        "inference_size": inference_size,
        "seed": seed,
        "is_trans": 1 if is_trans else 0,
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
    if model_id == "pixelmatte_prx7b":
        raise RuntimeError(
            "PixelMatte PRX-7B 是 7B 模型，没有 CUDA 显卡跑不了"
            "（CPU 上 bf16 推理慢到不可用）。检查显卡驱动和 "
            "torch 的 CUDA 版是否装对。")
    _log("警告：没检测到 CUDA，SDMatte 在 CPU 上跑会很慢"
         "（每帧可能几分钟）。")
    return torch.device("cpu")


def _empty_cache(torch):
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()


# ---------------------------------------------------------------- PixelMatte

def _pixel_working_size(width, height, inference_size, patch):
    """网络输入尺寸：保持长宽比，短边不超过 inference_size，
    且面积不超过 inference_size^2（16GB 显存封顶，见文件头），
    高宽取 patch 倍数。"""
    scale = min(inference_size / min(width, height),
                inference_size / math.sqrt(width * height))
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
    from pixel_sd_vendor.prx_model import (
        HighPassRefiner, build_prx_matting)
    folder = cfg["model_path"]
    config_path = os.path.join(folder, "config.json")
    weights_path = os.path.join(folder, "model.safetensors")
    for path in (config_path, weights_path):
        if not os.path.isfile(path):
            raise RuntimeError(
                "PixelMatte PRX-7B 权重不完整，缺：%s\n"
                "目录里应该有 config.json + model.safetensors。"
                % path)
    with open(config_path, "r", encoding="utf-8") as f:
        config = json.load(f)
    if config.get("backbone_type") != "prx":
        raise RuntimeError(
            "这个 PixelMatte 权重 backbone_type=%r，本模块只接 "
            "PRX-7B（backbone_type=prx），HiDream-8B 没接。"
            % (config.get("backbone_type"),))
    for key in ("patch_size", "resolution", "noise_scale", "refiner"):
        if key not in config:
            raise RuntimeError(
                "PixelMatte config.json 缺字段 %s，权重包可能不完整。"
                % key)
    try:
        from safetensors import safe_open
    except ImportError as e:
        raise RuntimeError(
            "PixelMatte 需要 safetensors，当前环境没装：%s" % e)
    _log("加载 PixelMatte PRX-7B 权重（bf16 约 14GB，直接进显存）……")
    started = time.time()
    state = {}
    with safe_open(weights_path, "pt", device=str(device)) as f:
        for key in f.keys():
            state[key] = f.get_tensor(key)
    model_state = {k[len("model."):]: v for k, v in state.items()
                   if k.startswith("model.")}
    refiner_state = {k[len("refiner."):]: v for k, v in state.items()
                     if k.startswith("refiner.")}
    prompt_embeds = state.get("prompt_embeds")
    if prompt_embeds is None:
        raise RuntimeError(
            "PixelMatte model.safetensors 里没有 prompt_embeds"
            "（固定文本提示特征），权重包不完整。")
    if prompt_embeds.ndim == 2:
        prompt_embeds = prompt_embeds[None]
    if not model_state or not refiner_state:
        raise RuntimeError(
            "PixelMatte model.safetensors 里缺 model./refiner. "
            "权重，权重包不完整。")
    model = build_prx_matting(config.get("backbone") or {})
    try:
        model.load_state_dict(model_state, strict=True, assign=True)
    except RuntimeError as e:
        raise RuntimeError(
            "PixelMatte 骨干权重和结构对不上（config.json 与 "
            "model.safetensors 可能不是同一套）：%s" % e)
    model = model.to(device).eval()
    refiner_cfg = config["refiner"]
    refiner = HighPassRefiner(
        int(refiner_cfg.get("channels", 96)),
        tuple(refiner_cfg.get("dilations", (1, 2, 4, 8, 1, 2, 4, 8))),
        float(refiner_cfg.get("sigma", 24.0)),
        float(refiner_cfg.get("amplitude", 0.5)))
    try:
        # 不用 assign：refiner 权重在文件里是 bf16，拷进 fp32
        # 参数后按 fp32 跑（官方口径，细节修正不丢精度）。
        refiner.load_state_dict(refiner_state, strict=True)
    except RuntimeError as e:
        raise RuntimeError("PixelMatte Refiner 权重对不上：%s" % e)
    try:
        refiner = refiner.to(device, memory_format=torch.channels_last).eval()
    except Exception:
        refiner = refiner.to(device).eval()
    del state, model_state, refiner_state
    _empty_cache(torch)
    _log("PixelMatte PRX-7B 加载完成，用时 %.1f 秒。"
         % (time.time() - started))
    return model, refiner, prompt_embeds, config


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
    model, refiner, prompt_embeds, config = _load_pixelmatte(
        torch, cfg, device)
    patch = int(config["patch_size"])
    noise_scale = float(config["noise_scale"])
    fg_files, alpha_files = [], []
    total = len(cfg["image_files"])
    try:
        for index, image_path in enumerate(cfg["image_files"]):
            image, mask_arr = _load_frame(
                image_path, _mask_for(cfg, index))
            width, height = image.size
            if mask_arr is None:
                trimap = np.full((height, width), 128, dtype=np.uint8)
            else:
                trimap = _make_trimap(
                    mask_arr, cfg["threshold"], cfg["core_erode"],
                    cfg["outer_dilate"])
            work_h, work_w = _pixel_working_size(
                width, height, cfg["inference_size"], patch)
            if index == 0:
                _log("PixelMatte 网络输入 %dx%d（素材 %dx%d，"
                     "面积封顶 %d^2 保 16GB 显存）。"
                     % (work_w, work_h, width, height,
                        cfg["inference_size"]))
            rgb = torch.from_numpy(np.asarray(
                image.resize((work_w, work_h), Image.BILINEAR)).copy()
                ).to(device).permute(2, 0, 1)[None].float() / 255 * 2 - 1
            tri_in = torch.from_numpy(np.asarray(
                Image.fromarray(trimap).resize(
                    (work_w, work_h), Image.NEAREST)).copy()
                ).to(device)[None, None].float() / 255 * 2 - 1
            # 每帧同 seed：同尺寸帧噪声一致，减少视频闪烁
            # （官方单图默认 seed=42）。
            noise = torch.randn(
                (1, 3, work_h, work_w),
                generator=torch.Generator("cpu").manual_seed(cfg["seed"])
                ) * noise_scale
            with torch.inference_mode():
                with torch.autocast(device.type, dtype=torch.bfloat16):
                    x0 = model(noise.to(device), rgb, tri_in,
                               prompt_embeds, sigma=1.0,
                               layer_shift=True).float()
                alpha = ((x0.mean(1, keepdim=True) + 1) / 2).clamp(0, 1)
                del x0, rgb, tri_in, noise
                if (work_h, work_w) != (height, width):
                    if (config.get("downscale", "bilinear") == "area"
                            and work_h >= height and work_w >= width):
                        alpha = F.interpolate(
                            alpha, size=(height, width), mode="area")
                    else:
                        alpha = F.interpolate(
                            alpha, size=(height, width), mode="bilinear",
                            align_corners=False)
                    alpha = alpha.clamp(0, 1)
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
    return {"fg": fg_files, "alpha": alpha_files}


# ---------------------------------------------------------------- SDMatte

def _sd_config_dir(cfg):
    """SDMatte 的 config 目录：优先 .pth 同目录，其次
    models_dir/SDMatte。"""
    candidates = [os.path.dirname(os.path.abspath(cfg["model_path"]))]
    if cfg["models_dir"]:
        candidates.append(os.path.join(cfg["models_dir"], "SDMatte"))
    for folder in candidates:
        if os.path.isfile(os.path.join(folder, "unet", "config.json")):
            return folder
    raise RuntimeError(
        "SDMatte 配置目录找不到（试过：%s）。权重 .pth 同目录下"
        "应该有 scheduler/text_encoder/tokenizer/unet/vae 五个"
        "配置文件夹，检查 models\\SDMatte 是否完整。"
        % "、".join(candidates))


def _load_sd_checkpoint(torch, path):
    """读 SDMatte .pth，取出模型 state_dict。

    官方用 detectron2 的 DetectionCheckpointer 加载，本质是
    checkpoint["model"] -> load_state_dict；文件里还带
    optimizer 等训练状态（所以 12GB 里大半不是模型权重）。
    这里等价实现，不依赖 detectron2。先试 weights_only=True
    （安全读法），checkpoint 里有它不认的类型才退回普通读法。
    """
    _log("读取 SDMatte checkpoint（约 12GB，含训练状态，"
         "只取模型权重）……")
    started = time.time()
    checkpoint = None
    errors = []
    for kwargs in ({"weights_only": True, "mmap": True},
                   {"weights_only": True},
                   {"weights_only": False}):
        try:
            checkpoint = torch.load(path, map_location="cpu", **kwargs)
            if not kwargs.get("weights_only"):
                _log("警告：checkpoint 用普通 pickle 读法打开"
                     "（weights_only 读法不认里面的类型）。"
                     "只对自己下载的官方权重这样做。")
            break
        except Exception as e:  # 换一种读法再试
            errors.append("%s: %s" % (kwargs, e))
    if checkpoint is None:
        raise RuntimeError(
            "SDMatte checkpoint 读不了：%s\n文件可能下载不完整，"
            "重新下载 %s。\n%s" % (path, os.path.basename(path),
                                   "\n".join(errors)))
    if not isinstance(checkpoint, dict):
        raise RuntimeError(
            "SDMatte checkpoint 结构不对（顶层是 %s，不是字典），"
            "文件可能不是 SDMatte 的 .pth。"
            % type(checkpoint).__name__)
    state = None
    for key in ("model", "state_dict"):
        value = checkpoint.get(key)
        if isinstance(value, dict) and value and all(
                hasattr(v, "shape") for v in value.values()):
            state = value
            break
    if state is None and checkpoint and all(
            hasattr(v, "shape") for v in checkpoint.values()):
        state = checkpoint
    if state is None:
        raise RuntimeError(
            "SDMatte checkpoint 里找不到模型权重（顶层键：%s），"
            "文件可能不是 SDMatte/SDMatte+ 的 .pth。"
            % "、".join(list(checkpoint.keys())[:10]))
    # DDP 训练存的权重带 module. 前缀，去掉。
    if state and sum(1 for k in state if k.startswith("module.")) \
            > len(state) // 2:
        state = {k[len("module."):] if k.startswith("module.") else k: v
                 for k, v in state.items()}
    if state is not checkpoint:
        del checkpoint
    gc.collect()
    _log("checkpoint 读完，模型权重 %d 个张量，用时 %.1f 秒。"
         % (len(state), time.time() - started))
    return state


def _load_sdmatte(torch, cfg, device):
    from pixel_sd_vendor.sdmatte_model import build_sdmatte
    config_dir = _sd_config_dir(cfg)
    state = _load_sd_checkpoint(torch, cfg["model_path"])
    _log("按 %s 的 config 构建 SDMatte 结构并加载权重……" % config_dir)
    started = time.time()
    on_cuda = device.type == "cuda"
    model, missing, unexpected = build_sdmatte(
        config_dir, state, half_unet_text=on_cuda)
    del state
    gc.collect()
    # 缺的只许是 buffer 类（position_ids 等），缺权重就是对不上。
    missing_weights = [k for k in missing
                       if k.endswith(".weight") or k.endswith(".bias")]
    unexpected_weights = [k for k in unexpected
                          if k.endswith(".weight") or k.endswith(".bias")]
    if missing_weights or unexpected_weights:
        raise RuntimeError(
            "SDMatte checkpoint 和 config 结构对不上：缺权重 %s；"
            "多出权重 %s。检查 .pth 和 config 是否同一套"
            "（SDMatte/SDMatte+ 共用一套 config）。"
            % (missing_weights[:8], unexpected_weights[:8]))
    if missing or unexpected:
        _log("提示：checkpoint 与结构有非权重键差异（已忽略）："
             "缺 %s，多 %s。" % (missing[:8], unexpected[:8]))
    model.unet = model.unet.to(device).eval()
    model.vae = model.vae.to(device).eval()
    # 空文本 embedding 只算一次，之后释放文本编码器省显存。
    tokenizer_dir = os.path.join(config_dir, "tokenizer")
    try:
        from transformers import CLIPTokenizer
        tokenizer = CLIPTokenizer.from_pretrained(
            tokenizer_dir, local_files_only=True)
    except Exception as e:
        raise RuntimeError(
            "SDMatte tokenizer 加载不了（%s）：%s\n检查 %s 里 "
            "vocab.json/merges.txt 是否完整。"
            % (tokenizer_dir, e, tokenizer_dir))
    text_encoder = model.text_encoder.to(device).eval()
    inputs = tokenizer(
        [""], padding="max_length",
        max_length=tokenizer.model_max_length, truncation=True,
        return_tensors="pt")
    with torch.inference_mode():
        text_hidden = text_encoder(
            inputs.input_ids.to(device))[0].detach()
    del model.text_encoder
    del text_encoder, tokenizer
    _empty_cache(torch)
    _log("SDMatte 加载完成，用时 %.1f 秒。" % (time.time() - started))
    return model, text_hidden


def _sd_working_size(width, height, inference_size):
    """官方口径方形 inference_size x inference_size。

    非方形实测在 UNet attention bias expand 处报维度错误
    （[1,1,1,1,9216] expand 到 [1,5,9216,9216]），官方测试
    本来就把图压成 1024 方形推理、alpha 再拉回原尺寸。
    """
    side = max(64, round(inference_size / 64) * 64)
    side = min(side, _MAX_INFERENCE_SIZE)
    return side, side


def _run_sdmatte(cfg):
    import numpy as np
    import torch.nn.functional as F
    from PIL import Image
    torch = _import_torch()
    device = _device(torch, cfg["model_id"])
    if not cfg["mask_files"]:
        _log("警告：没给粗蒙版，SDMatte 用全灰提示（提示图全 0.5、"
             "提示框为全图）自己判断前景，效果会明显变差。"
             "接上粗选节点的蒙版效果才正常。")
    if cfg["core_erode"] != 10 or cfg["outer_dilate"] != 10:
        _log("提示：SDMatte 用 mask prompt，core_erode/outer_dilate "
             "对它不生效（只有 threshold 生效）。")
    model, text_hidden = _load_sdmatte(torch, cfg, device)
    fg_files, alpha_files = [], []
    total = len(cfg["image_files"])
    try:
        for index, image_path in enumerate(cfg["image_files"]):
            image, mask_arr = _load_frame(
                image_path, _mask_for(cfg, index))
            width, height = image.size
            work_h, work_w = _sd_working_size(
                width, height, cfg["inference_size"])
            if index == 0:
                _log("SDMatte 推理尺寸 %dx%d（素材 %dx%d，"
                     "官方口径压方形推理、alpha 拉回原尺寸）。"
                     % (work_w, work_h, width, height))
            if mask_arr is None:
                prompt = np.full((height, width), 0.5, dtype=np.float32)
                coords = [0.0, 0.0, 1.0, 1.0]
            else:
                binary = (mask_arr.astype(np.float64) / 255.0
                          >= cfg["threshold"])
                prompt = binary.astype(np.float32)
                ys, xs = np.nonzero(binary)
                if xs.size == 0:
                    _log("警告：第 %d 帧粗蒙版是空的（没有前景像素），"
                         "提示框按全图处理，结果多半是空 alpha。"
                         % (index + 1))
                    coords = [0.0, 0.0, 1.0, 1.0]
                else:
                    # 官方 GenMask 的坐标口径：极值像素索引/尺寸。
                    coords = [xs.min() / width, ys.min() / height,
                              xs.max() / width, ys.max() / height]
            rgb = torch.from_numpy(np.asarray(
                image.resize((work_w, work_h), Image.BILINEAR)).copy()
                ).to(device).permute(2, 0, 1)[None].float() / 255 * 2 - 1
            prompt_img = Image.fromarray(
                np.clip(np.round(prompt * 255), 0, 255).astype(np.uint8))
            prompt_t = torch.from_numpy(np.asarray(
                prompt_img.resize((work_w, work_h), Image.NEAREST)).copy()
                ).to(device)[None, None].float() / 255 * 2 - 1
            coords_t = torch.tensor(
                [coords], dtype=torch.float32, device=device)
            with torch.inference_mode():
                alpha = model(rgb, prompt_t, coords_t, text_hidden,
                              is_trans=cfg["is_trans"])
                if (work_h, work_w) != (height, width):
                    alpha = F.interpolate(
                        alpha.float(), size=(height, width),
                        mode="bilinear", align_corners=False)
                alpha_np = alpha[0, 0].float().cpu().numpy()
            del rgb, prompt_t, coords_t, alpha
            fg_path, alpha_path = _save_outputs(
                cfg["out_dir"], index, image, alpha_np)
            fg_files.append(fg_path)
            alpha_files.append(alpha_path)
            _progress(index + 1, total, cfg["model_id"])
            _empty_cache(torch)
    finally:
        del model, text_hidden
        _empty_cache(torch)
    return {"fg": fg_files, "alpha": alpha_files}


# ---------------------------------------------------------------- 入口

def run(payload):
    """见文件头接口说明。失败抛中文 RuntimeError。"""
    cfg = _validate(payload)
    try:
        if cfg["model_id"] == "pixelmatte_prx7b":
            return _run_pixelmatte(cfg)
        return _run_sdmatte(cfg)
    except RuntimeError:
        raise
    except Exception as e:
        # 显存不足给可操作的提示，其余保留堆栈到 stderr 方便排查。
        torch = sys.modules.get("torch")
        oom_types = ()
        if torch is not None and hasattr(torch.cuda, "OutOfMemoryError"):
            oom_types = (torch.cuda.OutOfMemoryError,)
        if oom_types and isinstance(e, oom_types):
            raise RuntimeError(
                "显存不足（%s）：关掉其他占显存的程序，或把 "
                "inference_size 降到 896/768 再试。PixelMatte "
                "PRX-7B 权重本身约 14GB，16GB 显存很紧。"
                % cfg["model_id"]) from e
        traceback.print_exc(file=sys.stderr)
        raise RuntimeError(
            "%s 运行失败：%s: %s（详细堆栈已打到 stderr）"
            % (cfg["model_id"], type(e).__name__, e)) from e

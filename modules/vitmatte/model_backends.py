# -*- coding: utf-8 -*-
"""精修模型的多架构加载与推理分发（ViTMatte / MEMatte / BiRefNet 系）。

runner.py 只管参数校验、trimap 生成、后处理和存盘；哪里加模型、怎么喂
输入、输出是什么形状归这里。所有模型只读本地文件，绝不联网：

- ViTMatte：.pth（按文件名本地构造结构，不联网）+ HF transformers 目录；
- MEMatte：mam2_matter.pth（键是 backbone.* / decoder.*，内置网络定义）；
- BiRefNet 系：HF transformers 自定义代码目录（trust_remote_code），
  模型只看 RGB，输出整图软 alpha；由本模块套 trimap 约束（核心区=1、
  外扩外=0、中间带取模型软 alpha），threshold/core_erode/outer_dilate
  仍然真实生效。
"""
from __future__ import annotations

import json
import os


class ModelError(Exception):
    """加载/推理失败，message 已经是给用户看的中文说明。"""


# ViTMatte .pth 文件名 → 体积结构配置 id（只拿结构定义，不下权重）。
_VITMATTE_PTH_CONFIGS = {
    "vitmatte_s_dis.pth": "hustvl/vitmatte-small-composition-1k",
    "vitmatte_b_dis.pth": "hustvl/vitmatte-base-composition-1k",
}

# BiRefNet 系各模型的官方输入分辨率（handler.py 里写的）：HR-matting 和
# Lucida 是 2048，通用分割版是 1024。目录名认不出来时按 1024 兜底。
_BIREFNET_RESOLUTION = {
    "birefnet_hf": 1024,
    "birefnet_hr_matting": 2048,
    "lucida": 2048,
}

# MEMatte 推理长边上限：直接吃 1080p；4K 先缩到 1920 再算，控显存。
_MEMATTE_MAX_SIDE = 1920


def _read_config(model_path):
    try:
        with open(os.path.join(model_path, "config.json"), "r",
                  encoding="utf-8") as handle:
            return json.load(handle)
    except (OSError, ValueError):
        return {}


def detect_architecture(model_path):
    """按权重路径/目录内容认架构：vitmatte / mematte / birefnet，认不出返回空串。"""
    if os.path.isdir(model_path):
        config = _read_config(model_path)
        if config.get("model_type") == "vitmatte":
            return "vitmatte"
        architectures = config.get("architectures") or []
        if any("BiRefNet" in str(name) for name in architectures):
            return "birefnet"
        return ""
    name = os.path.basename(model_path).lower()
    if name in _VITMATTE_PTH_CONFIGS:
        return "vitmatte"
    if name == "mam2_matter.pth":
        return "mematte"
    return ""


def _load_vitmatte(model_path):
    """返回 (processor, model)。目录直接 from_pretrained；.pth 按文件名
    本地构造结构再装 state dict（不联网）。"""
    import torch
    try:
        from transformers import VitMatteImageProcessor, VitMatteForImageMatting
    except ImportError as e:
        raise ModelError(
            "ViTMatte 缺依赖：%s\n装法：pip install -r "
            "modules/vitmatte/requirements.txt。" % e)
    if os.path.isdir(model_path):
        try:
            processor = VitMatteImageProcessor.from_pretrained(model_path)
            model = VitMatteForImageMatting.from_pretrained(model_path)
        except Exception as e:  # noqa: BLE001 - 目录加载失败也要说人话
            raise ModelError(
                "ViTMatte 模型目录加载失败：%s\n%s\n"
                "目录里要有 config.json 和权重文件；手动拷的话，"
                "按 ViTMatte_S_DIS.pth / ViTMatte_B_DIS.pth 的名字放。"
                % (model_path, e))
        return processor, model
    name = os.path.basename(model_path).lower()
    config_id = _VITMATTE_PTH_CONFIGS.get(name)
    if config_id is None:
        raise ModelError(
            "不认识这个 ViTMatte 权重文件：%s\n"
            "只支持目录里的 ViTMatte_S_DIS.pth / ViTMatte_B_DIS.pth，"
            "或 ViTMatte-B 这类 Hugging Face 目录权重。" % model_path)
    # 结构本地构造，绝不联网：以前 from_pretrained(config_id)
    # 会把整套权重从 HF 下载一遍再被本地 .pth 覆盖，离线机
    # 直接失败、在线机白下几百 MB，与“下载一次后全程离线”
    # 冲突。small 就是 VitMatteConfig 默认值；base 按官方
    # hustvl/vitmatte-base-composition-1k 的 config.json 写死
    # 差异项（hidden 768、backbone 覆盖项），其余走默认。
    try:
        from transformers import VitMatteConfig
        if "base" in config_id:
            config = VitMatteConfig(
                hidden_size=768,
                backbone_config={
                    "image_size": 512, "model_type": "vitdet",
                    "num_channels": 4, "out_features": ["stage12"],
                    "out_indices": [12],
                    "residual_block_indices": [2, 5, 8, 11],
                    "use_relative_position_embeddings": True,
                    "window_block_indices": [0, 1, 3, 4, 6, 7, 9, 10],
                    "window_size": 14,
                })
        else:
            config = VitMatteConfig()
        processor = VitMatteImageProcessor()
        model = VitMatteForImageMatting(config)
    except Exception as e:  # noqa: BLE001 - 结构构造失败也要说人话
        raise ModelError("ViTMatte 模型结构构造失败：%s\n%s" % (config_id, e))
    try:
        state = torch.load(model_path, map_location="cpu", weights_only=True)
    except Exception as e:  # noqa: BLE001 - 权重损坏也要说人话
        raise ModelError(
            "读不懂这个权重文件：%s\n%s\n可能下坏了，删掉重下一次。"
            % (model_path, e))
    try:
        missing, unexpected = model.load_state_dict(state, strict=False)
    except Exception as e:  # noqa: BLE001 - 权重结构不对也要说人话，别抛堆栈
        raise ModelError(
            "权重文件装不进模型结构：%s\n%s\n"
            "可能是下了个别的模型的权重（比如 S 的权重配了 B 的结构），"
            "删掉重下一次。" % (model_path, e))
    if missing or unexpected:
        raise ModelError(
            "权重文件和模型结构对不上，缺了这些层：%s，多了这些层：%s\n"
            "可能下错了版本，删掉重下一次。" % (missing[:5], unexpected[:5]))
    return processor, model


def _predict_vitmatte(processor, model, img, trimap, device):
    import torch
    from PIL import Image
    model.to(device)
    inputs = processor(images=img, trimaps=Image.fromarray(trimap),
                       return_tensors="pt").to(device)
    with torch.no_grad():
        alpha = model(**inputs).alphas[0, 0].cpu().numpy()
    return alpha


def _load_mematte(model_path):
    import torch
    try:
        from mematte import build_mematte_vits
    except ImportError as e:
        raise ModelError(
            "MEMatte 缺依赖：%s\n装法：pip install -r "
            "modules/vitmatte/requirements.txt（需要 timm）。" % e)
    model = build_mematte_vits()
    try:
        checkpoint = torch.load(model_path, map_location="cpu",
                                weights_only=True)
    except Exception as e:  # noqa: BLE001 - 权重损坏也要说人话
        raise ModelError(
            "读不懂这个权重文件：%s\n%s\n可能下坏了，删掉重下一次。"
            % (model_path, e))
    # mam2_matter.pth 是 {"model": state_dict} 外壳；也兼容直接存 state_dict。
    state = checkpoint
    if isinstance(checkpoint, dict) and isinstance(checkpoint.get("model"), dict):
        state = checkpoint["model"]
    try:
        missing, unexpected = model.load_state_dict(state, strict=False)
    except Exception as e:  # noqa: BLE001 - 权重结构不对也要说人话
        raise ModelError(
            "权重文件装不进 MEMatte 结构：%s\n%s\n"
            "可能是下了个别的模型的权重，换回官方的 mam2_matter.pth。"
            % (model_path, e))
    if missing or unexpected:
        raise ModelError(
            "MEMatte 权重和结构对不上，缺了这些层：%s，多了这些层：%s\n"
            "可能下错了版本，删掉重下一次。" % (missing[:5], unexpected[:5]))
    return model


def _predict_mematte(model, img, trimap, device):
    import numpy as np
    import torch
    from PIL import Image
    model.to(device).eval()
    width, height = img.size
    scale = min(1.0, float(_MEMATTE_MAX_SIDE) / max(width, height))
    if scale < 1.0:
        work_size = (max(1, int(round(width * scale))),
                     max(1, int(round(height * scale))))
        work_img = img.resize(work_size, Image.BILINEAR)
        work_trimap = Image.fromarray(trimap).resize(work_size, Image.NEAREST)
    else:
        work_img = img
        work_trimap = Image.fromarray(trimap)
    image_t = (torch.from_numpy(
        np.asarray(work_img, dtype=np.float32) / 255.0)
        .permute(2, 0, 1).unsqueeze(0))
    trimap_t = (torch.from_numpy(
        np.asarray(work_trimap, dtype=np.float32) / 255.0)
        .unsqueeze(0).unsqueeze(0))
    with torch.no_grad():
        alpha = model(image_t.to(device), trimap_t.to(device))
    alpha = np.array(alpha[0, 0].float().cpu().numpy(), dtype=np.float32)
    if alpha.shape != (height, width):
        # 缩回原图尺寸；np.array 复制一份保证可写（后面要按 trimap 约束）
        alpha = np.array(
            Image.fromarray(alpha).resize((width, height), Image.BILINEAR),
            dtype=np.float32)
    return alpha


def _load_birefnet(model_path):
    # transformers 在 import 时读取 HF_MODULES_CACHE：必须在 import 前设好。
    # trust_remote_code 会把自定义模块编译到缓存目录；默认在用户主目录，
    # 这里统一指到系统临时目录，离线也不去连网。
    os.environ.setdefault("HF_HUB_OFFLINE", "1")
    os.environ.setdefault("TRANSFORMERS_OFFLINE", "1")
    if not os.environ.get("HF_MODULES_CACHE"):
        import tempfile
        cache = os.path.join(tempfile.gettempdir(), "mattebox_hf_modules")
        try:
            os.makedirs(cache, exist_ok=True)
            os.environ["HF_MODULES_CACHE"] = cache
        except OSError:
            pass
    try:
        from transformers import AutoModelForImageSegmentation
    except ImportError as e:
        raise ModelError(
            "BiRefNet 系缺依赖：%s\n装法：pip install -r "
            "modules/vitmatte/requirements.txt。" % e)
    try:
        model = AutoModelForImageSegmentation.from_pretrained(
            model_path, trust_remote_code=True)
    except Exception as e:  # noqa: BLE001 - 目录加载失败也要说人话
        raise ModelError(
            "BiRefNet 模型目录加载失败：%s\n%s\n"
            "目录里要有 config.json、birefnet.py、BiRefNet_config.py "
            "和 model.safetensors（或 pytorch_model.bin）。" % (model_path, e))
    return model


def _birefnet_resolution(model_path, model_id):
    if model_id in _BIREFNET_RESOLUTION:
        return _BIREFNET_RESOLUTION[model_id]
    name = os.path.basename(os.path.normpath(model_path)).lower()
    if "hr" in name or "lucida" in name:
        return 2048
    return 1024


def _predict_birefnet(model, img, model_path, model_id, device):
    import numpy as np
    import torch
    from PIL import Image
    try:
        from torchvision import transforms
    except ImportError as e:
        raise ModelError(
            "BiRefNet 系缺依赖：%s\n装法：pip install -r "
            "modules/vitmatte/requirements.txt（需要 torchvision）。" % e)
    resolution = _birefnet_resolution(model_path, model_id)
    transform = transforms.Compose([
        transforms.Resize((resolution, resolution)),
        transforms.ToTensor(),
        transforms.Normalize([0.485, 0.456, 0.406],
                             [0.229, 0.224, 0.225]),
    ])
    tensor = transform(img).unsqueeze(0)
    model.to(device).eval()
    use_half = device == "cuda"
    if use_half:
        model.half()
        tensor = tensor.half()
    with torch.no_grad():
        preds = model(tensor.to(device))[-1].sigmoid().cpu().float()
    alpha = np.array(preds[0, 0].numpy(), dtype=np.float32)
    width, height = img.size
    if alpha.shape != (height, width):
        alpha = np.array(
            Image.fromarray(alpha).resize((width, height), Image.BILINEAR),
            dtype=np.float32)
    return alpha


class RefineSession:
    """精修模型常驻会话：加载一次，逐帧 predict。

    批量精修（整段 51 帧）以前每帧起一个 runner 子进程、重载一遍
    模型，约 12 秒/帧里大头是进程启动+加载。会话把加载摊到一次，
    predict 只剩推理本身。load_ms / last_infer_ms 供计时拆分。
    """

    def __init__(self, model_path, model_id="", model_family=""):
        import time
        self.model_path = model_path
        self.model_id = model_id
        self.architecture = detect_architecture(model_path)
        if not self.architecture:
            raise ModelError(
                "认不出这个精修模型的结构：%s\n"
                "只支持 ViTMatte（.pth 或 Hugging Face 目录）、"
                "MEMatte 的 mam2_matter.pth、BiRefNet 系目录。" % model_path)
        try:
            import torch
        except ImportError as e:
            raise ModelError(
                "精修模块缺依赖：%s\n装法：pip install -r "
                "modules/vitmatte/requirements.txt。" % e)
        self.device = "cuda" if torch.cuda.is_available() else "cpu"
        started = time.perf_counter()
        self.processor = None
        if self.architecture == "vitmatte":
            self.processor, self.model = _load_vitmatte(model_path)
        elif self.architecture == "mematte":
            self.model = _load_mematte(model_path)
        else:
            self.model = _load_birefnet(model_path)
        self.load_ms = (time.perf_counter() - started) * 1000.0
        self.last_infer_ms = 0.0
        self.predict_count = 0

    def predict(self, img, trimap):
        """跑一帧精修推理，返回 float32 2D alpha（可能比原图略大）。"""
        import time
        started = time.perf_counter()
        if self.architecture == "vitmatte":
            alpha = _predict_vitmatte(self.processor, self.model, img,
                                      trimap, self.device)
        elif self.architecture == "mematte":
            alpha = _predict_mematte(self.model, img, trimap, self.device)
        else:
            # birefnet：模型只看原图，粗蒙版按 trimap 约束结果——
            # 核心区（255）一定前景、外扩外（0）一定背景，
            # 中间带用模型算出来的软 alpha。
            import numpy as np
            alpha = np.array(
                _predict_birefnet(self.model, img, self.model_path,
                                  self.model_id, self.device),
                dtype=np.float32)
            alpha[trimap == 0] = 0.0
            alpha[trimap == 255] = 1.0
        self.last_infer_ms = (time.perf_counter() - started) * 1000.0
        self.predict_count += 1
        return alpha


def refine_alpha(model_path, model_id, model_family, img, trimap):
    """跑一次精修推理（单帧兼容入口，内部走常驻会话加载一次）。"""
    return RefineSession(model_path, model_id, model_family).predict(
        img, trimap)

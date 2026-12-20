# -*- coding: utf-8 -*-
"""擦除/重绘 runner：LaMa + PowerPaint v2-1（BrushNet 版）。

接口：run(payload) -> {"image": [输出帧路径...]}
  payload:
    model_id:    "lama" | "powerpaint_v2_1"
    model_path:  LaMa = best.ckpt 路径（也可给 big-lama 目录）；
                 PowerPaint = PowerPaint-v2-1 目录
                 （内含 PowerPaint_Brushnet/ 与 realisticVisionV60B1_v51VAE/）
    models_dir:  models 根目录（model_path 缺失/不对时按约定子目录兜底查找）
    image_files: [帧路径...]
    mask_files:  [擦除蒙版帧...] 必需，白 = 要擦掉/重绘的区域；
                 只有 1 帧时广播到所有帧
    out_dir:     输出目录，写 frame_%04d.png（擦除后整图 RGB，从 0000 起）
    params:      {prompt, negative_prompt, steps, guidance, seed}
                 prompt 只对 PowerPaint 有效：空 = 物体移除，
                 非空 = 文本引导重绘；LaMa 忽略 params
进度打 stderr，失败抛中文 RuntimeError。

出处与许可证：
  - LaMa 网络定义适配自 advimman/lama 的
    saicinpainting/training/modules/ffc.py（Apache-2.0），
    只保留 big-lama 推理所需部分，模块/参数名与官方一致以便
    直接吃 best.ckpt 的 generator.* 权重。FFC 本身源自
    pkumivision/FFC（NeurIPS 2020）。
  - PowerPaint 任务提示（P_ctxt/P_shape/P_obj 多向量 token）、
    A/B/U 三路提示编码与 BrushNet 条件构造适配自
    open-mmlab/PowerPaint 的 app.py、
    powerpaint/pipelines/pipeline_PowerPaint_Brushnet_CA.py、
    powerpaint/utils/utils.py（MIT）。BrushNet_CA 本体与它依赖的
    fork 版 UNet/blocks vendored 在同目录 powerpaint_vendor/
    （官方 powerpaint/models/ 三个文件，MIT，来源与垫片见该目录
    README）：主线 diffusers 没有 BrushNetModel（实测 0.35.2，
    BrushNet 只在 TencentARC 的 diffusers fork 里），主线 UNet
    也没有 BrushNet 的 down/mid/up_block_add_samples 逐层注入
    接口，所以 UNet 必须用 vendor 版；VAE/调度器用主线
    diffusers 的 AutoencoderKL/UniPCMultistepScheduler。
依赖：torch/numpy/Pillow（LaMa）；PowerPaint 另需
diffusers（官方仓库钉的是 0.27.0，PC 实测 0.35.2；
vendor 代码对 0.35.2 做过静态签名核查，本文件另做
运行时签名检查）+ transformers + safetensors，accelerate
仅 from_pretrained 加载时可能用到。
"""
from __future__ import annotations

import inspect
import json
import math
import os
import re
import sys

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F
from PIL import Image, ImageFilter


def _log(msg):
    print("[lama_powerpaint] %s" % msg, file=sys.stderr, flush=True)


def _fail(msg):
    raise RuntimeError(msg)


# ---------------------------------------------------------------- 通用输入

def _validate_payload(payload):
    if not isinstance(payload, dict):
        _fail("payload 必须是字典，收到的是：%s" % type(payload).__name__)
    model_id = payload.get("model_id")
    if model_id not in ("lama", "powerpaint_v2_1"):
        _fail("model_id 必须是 'lama' 或 'powerpaint_v2_1'，收到的是：%r" % (model_id,))
    image_files = payload.get("image_files") or []
    mask_files = payload.get("mask_files") or []
    if not image_files:
        _fail("image_files 为空：没有要擦除的帧。")
    if not mask_files:
        _fail("mask_files 为空：擦除必须给蒙版（白 = 要擦掉的区域）。")
    if len(mask_files) not in (1, len(image_files)):
        _fail("mask_files 有 %d 帧，image_files 有 %d 帧：蒙版要么 1 帧广播，"
              "要么和图像逐帧对应。" % (len(mask_files), len(image_files)))
    for path in list(image_files) + list(mask_files):
        if not os.path.isfile(path):
            _fail("输入文件不存在：%s" % path)
    out_dir = payload.get("out_dir")
    if not out_dir:
        _fail("out_dir 为空：不知道擦除结果写到哪里。")
    os.makedirs(out_dir, exist_ok=True)
    params = payload.get("params") or {}
    if not isinstance(params, dict):
        _fail("params 必须是字典，收到的是：%s" % type(params).__name__)
    return model_id, list(image_files), list(mask_files), out_dir, params


def _load_rgb(path):
    with Image.open(path) as img:
        return np.asarray(img.convert("RGB"))


def _load_mask(path, size_wh):
    """读蒙版为二值 uint8（255 = 要擦掉）。尺寸不一致时最近邻缩放并警告。"""
    with Image.open(path) as img:
        mask = img.convert("L")
        if mask.size != size_wh:
            _log("蒙版尺寸 %s 与帧 %s 不一致，最近邻缩放蒙版：%s"
                 % (mask.size, size_wh, path))
            mask = mask.resize(size_wh, Image.NEAREST)
        arr = np.asarray(mask)
    return np.where(arr > 0, 255, 0).astype(np.uint8)


def _save_rgb(arr_uint8, out_dir, index):
    path = os.path.join(out_dir, "frame_%04d.png" % index)
    Image.fromarray(arr_uint8, mode="RGB").save(path)
    return path


def _device():
    return torch.device("cuda" if torch.cuda.is_available() else "cpu")


def _load_torch_file(path, what):
    """读用户本地权重文件，只取其中的张量/state_dict。

    先试 weights_only=True（只允许张量和基础类型，最安全）；
    LaMa 的 best.ckpt 是 pytorch_lightning checkpoint，里面
    可能带优化器状态、Namespace 等非张量对象，weights_only
    会拒绝。这时才回退 weights_only=False——这是用户自己
    机器上、自己放进 models 目录的权重文件，调用方只从中
    提取 state_dict，不执行其中任何代码逻辑之外的东西；
    不要拿这个回退去加载来历不明的文件。
    """
    try:
        return torch.load(path, map_location="cpu", weights_only=True)
    except Exception as exc:
        _log("%s 用 weights_only=True 加载失败（%s），回退 weights_only=False"
             "（本地权重，只提取 state_dict）" % (what, exc))
    # best.ckpt 里嵌了 pytorch_lightning 的 ModelCheckpoint 对象，
    # 环境没装 pytorch_lightning 时 unpickle 直接失败。注入一个
    # 空壳类让它能解开（只提取 state_dict，不用那个对象）。
    import sys as _sys
    import types as _types
    if "pytorch_lightning" not in _sys.modules:
        for _name in ("pytorch_lightning", "pytorch_lightning.callbacks",
                      "pytorch_lightning.callbacks.model_checkpoint"):
            _sys.modules.setdefault(_name, _types.ModuleType(_name))
        class _ModelCheckpointStub:
            def __setstate__(self, state):
                self.__dict__.update(state or {})
        _sys.modules["pytorch_lightning.callbacks.model_checkpoint"]\
            .ModelCheckpoint = _ModelCheckpointStub
    try:
        return torch.load(path, map_location="cpu", weights_only=False)
    except Exception as exc:
        _fail("%s 加载失败：%s（%s）" % (what, path, exc))


# ================================================================ LaMa
# 网络定义适配自 advimman/lama saicinpainting/training/modules/ffc.py
# （Apache-2.0）。删去了 big-lama 推理用不到的 SE、空间变换、
# gated、判别器；属性名/Sequential 顺序与官方逐一对齐，
# 保证 best.ckpt 的 generator.* 键能 strict 加载。

class _FourierUnit(nn.Module):
    def __init__(self, in_channels, out_channels, groups=1, fft_norm="ortho"):
        super().__init__()
        self.groups = groups
        self.fft_norm = fft_norm
        self.conv_layer = nn.Conv2d(in_channels * 2, out_channels * 2,
                                    kernel_size=1, groups=groups, bias=False)
        self.bn = nn.BatchNorm2d(out_channels * 2)
        self.relu = nn.ReLU(inplace=True)

    def forward(self, x):
        batch = x.shape[0]
        ffted = torch.fft.rfftn(x, dim=(-2, -1), norm=self.fft_norm)
        ffted = torch.stack((ffted.real, ffted.imag), dim=-1)
        ffted = ffted.permute(0, 1, 4, 2, 3).contiguous()
        ffted = ffted.view((batch, -1) + ffted.size()[3:])
        ffted = self.relu(self.bn(self.conv_layer(ffted)))
        ffted = ffted.view((batch, -1, 2) + ffted.size()[2:])
        ffted = ffted.permute(0, 1, 3, 4, 2).contiguous()
        ffted = torch.complex(ffted[..., 0], ffted[..., 1])
        return torch.fft.irfftn(ffted, s=x.shape[-2:], dim=(-2, -1),
                                norm=self.fft_norm)


class _SpectralTransform(nn.Module):
    def __init__(self, in_channels, out_channels, stride=1, groups=1,
                 enable_lfu=True):
        super().__init__()
        self.enable_lfu = enable_lfu
        self.stride = stride
        self.downsample = (nn.AvgPool2d(kernel_size=(2, 2), stride=2)
                           if stride == 2 else nn.Identity())
        self.conv1 = nn.Sequential(
            nn.Conv2d(in_channels, out_channels // 2, kernel_size=1,
                      groups=groups, bias=False),
            nn.BatchNorm2d(out_channels // 2),
            nn.ReLU(inplace=True),
        )
        self.fu = _FourierUnit(out_channels // 2, out_channels // 2, groups)
        if self.enable_lfu:
            self.lfu = _FourierUnit(out_channels // 2, out_channels // 2, groups)
        self.conv2 = nn.Conv2d(out_channels // 2, out_channels, kernel_size=1,
                               groups=groups, bias=False)

    def forward(self, x):
        x = self.downsample(x)
        x = self.conv1(x)
        output = self.fu(x)
        if self.enable_lfu:
            n, c, h, w = x.shape
            split_no = 2
            split_s = h // split_no
            xs = torch.cat(torch.split(x[:, :c // 4], split_s, dim=-2), dim=1)
            xs = torch.cat(torch.split(xs.contiguous(), split_s, dim=-1), dim=1)
            xs = self.lfu(xs.contiguous())
            xs = xs.repeat(1, 1, split_no, split_no).contiguous()
        else:
            xs = 0
        return self.conv2(x + output + xs)


class _FFC(nn.Module):
    def __init__(self, in_channels, out_channels, kernel_size,
                 ratio_gin, ratio_gout, stride=1, padding=0, dilation=1,
                 groups=1, bias=False, enable_lfu=True,
                 padding_type="reflect"):
        super().__init__()
        assert stride in (1, 2)
        self.stride = stride
        in_cg = int(in_channels * ratio_gin)
        in_cl = in_channels - in_cg
        out_cg = int(out_channels * ratio_gout)
        out_cl = out_channels - out_cg
        self.ratio_gin = ratio_gin
        self.ratio_gout = ratio_gout
        self.global_in_num = in_cg

        def _branch(in_c, out_c):
            if in_c == 0 or out_c == 0:
                return nn.Identity()
            return nn.Conv2d(in_c, out_c, kernel_size, stride, padding,
                             dilation, groups, bias, padding_mode=padding_type)

        self.convl2l = _branch(in_cl, out_cl)
        self.convl2g = _branch(in_cl, out_cg)
        self.convg2l = _branch(in_cg, out_cl)
        if in_cg == 0 or out_cg == 0:
            self.convg2g = nn.Identity()
        else:
            self.convg2g = _SpectralTransform(
                in_cg, out_cg, stride, 1 if groups == 1 else groups // 2,
                enable_lfu)
        self.gate = nn.Identity()  # 官方 gated=False 时即 Identity，无参数

    def forward(self, x):
        x_l, x_g = x if type(x) is tuple else (x, 0)
        out_xl, out_xg = 0, 0
        if self.ratio_gout != 1:
            out_xl = self.convl2l(x_l) + self.convg2l(x_g)
        if self.ratio_gout != 0:
            out_xg = self.convl2g(x_l) + self.convg2g(x_g)
        return out_xl, out_xg


class _FFCBNAct(nn.Module):
    def __init__(self, in_channels, out_channels, kernel_size,
                 ratio_gin, ratio_gout, stride=1, padding=0, dilation=1,
                 groups=1, bias=False, padding_type="reflect",
                 enable_lfu=True):
        super().__init__()
        self.ffc = _FFC(in_channels, out_channels, kernel_size,
                        ratio_gin, ratio_gout, stride, padding, dilation,
                        groups, bias, enable_lfu, padding_type=padding_type)
        global_channels = int(out_channels * ratio_gout)
        self.bn_l = (nn.Identity() if ratio_gout == 1
                     else nn.BatchNorm2d(out_channels - global_channels))
        self.bn_g = (nn.Identity() if ratio_gout == 0
                     else nn.BatchNorm2d(global_channels))
        self.act_l = nn.Identity() if ratio_gout == 1 else nn.ReLU(inplace=True)
        self.act_g = nn.Identity() if ratio_gout == 0 else nn.ReLU(inplace=True)

    def forward(self, x):
        x_l, x_g = self.ffc(x)
        return self.act_l(self.bn_l(x_l)), self.act_g(self.bn_g(x_g))


class _FFCResnetBlock(nn.Module):
    def __init__(self, dim, **conv_kwargs):
        super().__init__()
        self.conv1 = _FFCBNAct(dim, dim, kernel_size=3, padding=1, **conv_kwargs)
        self.conv2 = _FFCBNAct(dim, dim, kernel_size=3, padding=1, **conv_kwargs)

    def forward(self, x):
        x_l, x_g = x if type(x) is tuple else (x, 0)
        id_l, id_g = x_l, x_g
        x_l, x_g = self.conv1((x_l, x_g))
        x_l, x_g = self.conv2((x_l, x_g))
        return id_l + x_l, id_g + x_g


class _ConcatTupleLayer(nn.Module):
    def forward(self, x):
        x_l, x_g = x
        if not torch.is_tensor(x_g):
            return x_l
        return torch.cat(x, dim=1)


class _FFCResNetGenerator(nn.Module):
    """官方 FFCResNetGenerator（big-lama 配置实例化）。"""

    def __init__(self, input_nc=4, output_nc=3, ngf=64, n_downsampling=3,
                 n_blocks=18, add_out_act="sigmoid",
                 init_ratio=(0.0, 0.0), down_ratio_gin=0.0,
                 resnet_ratio=0.75, enable_lfu=False, max_features=1024):
        super().__init__()
        model = [nn.ReflectionPad2d(3),
                 _FFCBNAct(input_nc, ngf, kernel_size=7, padding=0,
                           ratio_gin=init_ratio[0], ratio_gout=init_ratio[1],
                           enable_lfu=enable_lfu)]
        for i in range(n_downsampling):
            mult = 2 ** i
            # 官方：最后一层下采样的 ratio_gout 切到 resnet 的 ratio_gin
            ratio_gout = resnet_ratio if i == n_downsampling - 1 else down_ratio_gin
            model += [_FFCBNAct(min(max_features, ngf * mult),
                                min(max_features, ngf * mult * 2),
                                kernel_size=3, stride=2, padding=1,
                                ratio_gin=down_ratio_gin, ratio_gout=ratio_gout,
                                enable_lfu=enable_lfu)]
        feats = min(max_features, ngf * (2 ** n_downsampling))
        for _ in range(n_blocks):
            model += [_FFCResnetBlock(feats, ratio_gin=resnet_ratio,
                                      ratio_gout=resnet_ratio,
                                      enable_lfu=enable_lfu)]
        model += [_ConcatTupleLayer()]
        for i in range(n_downsampling):
            mult = 2 ** (n_downsampling - i)
            model += [nn.ConvTranspose2d(min(max_features, ngf * mult),
                                         min(max_features, int(ngf * mult / 2)),
                                         kernel_size=3, stride=2, padding=1,
                                         output_padding=1),
                      nn.BatchNorm2d(min(max_features, int(ngf * mult / 2))),
                      nn.ReLU(True)]
        model += [nn.ReflectionPad2d(3), nn.Conv2d(ngf, output_nc, kernel_size=7)]
        if add_out_act == "sigmoid":
            model.append(nn.Sigmoid())
        elif add_out_act == "tanh":
            model.append(nn.Tanh())
        elif add_out_act:
            _fail("LaMa config 里 add_out_act=%r 不认识（只支持 sigmoid/tanh）。"
                  % (add_out_act,))
        self.model = nn.Sequential(*model)

    def forward(self, x):
        return self.model(x)


def _resolve_lama_ckpt(payload):
    candidates = []
    model_path = payload.get("model_path") or ""
    models_dir = payload.get("models_dir") or ""
    if model_path:
        candidates.append(model_path)
        candidates.append(os.path.join(model_path, "models", "best.ckpt"))
        candidates.append(os.path.join(model_path, "big-lama", "models", "best.ckpt"))
        candidates.append(os.path.join(model_path, "best.ckpt"))
    if models_dir:
        candidates.append(os.path.join(models_dir, "LaMa", "big-lama", "models", "best.ckpt"))
    for path in candidates:
        if os.path.isfile(path):
            return path
    _fail("找不到 LaMa 权重 best.ckpt，找过：%s。去模型管理里确认 LaMa 已下载，"
          "或检查 model_path。" % "；".join(candidates or ["（model_path/models_dir 都没给）"]))


def _lama_config(ckpt_path):
    """从 ckpt 同级上两层的 config.yaml（big-lama/config.yaml）读 generator
    配置；读不到就用官方 big-lama.yaml 的默认值。不依赖 yaml 库，
    只正则抓需要的标量（hydra 的 ${...} 引用按官方 big-lama 语义解：
    downsample ratio_gin = init ratio_gout，resnet ratio_gout = ratio_gin）。
    """
    cfg = dict(input_nc=4, output_nc=3, ngf=64, n_downsampling=3, n_blocks=18,
               add_out_act="sigmoid", init_ratio=(0.0, 0.0),
               down_ratio_gin=0.0, resnet_ratio=0.75, enable_lfu=False)
    config_path = os.path.join(os.path.dirname(os.path.dirname(ckpt_path)),
                               "config.yaml")
    if not os.path.isfile(config_path):
        _log("没找到 %s，按官方 big-lama 默认配置建网络" % config_path)
        return cfg
    try:
        with open(config_path, "r", encoding="utf-8") as fh:
            text = fh.read()
    except OSError as exc:
        _log("读 LaMa config.yaml 失败（%s），按官方 big-lama 默认配置建网络" % exc)
        return cfg
    # 只看 generator: 段（到下一个顶格键为止）
    match = re.search(r"^generator:\s*\n(.*?)(?=^\S|\Z)", text, re.S | re.M)
    section = match.group(1) if match else text
    if "kind:" in section and "ffc_resnet" not in section:
        _fail("LaMa config.yaml 里 generator.kind 不是 ffc_resnet，本 runner 只支持"
              " big-lama 的 FFC ResNet 生成器：%s" % config_path)

    def _num(key, cast, default):
        m = re.search(r"^\s+%s:\s*([0-9.]+)\s*$" % key, section, re.M)
        return cast(m.group(1)) if m else default

    cfg["input_nc"] = _num("input_nc", int, cfg["input_nc"])
    cfg["output_nc"] = _num("output_nc", int, cfg["output_nc"])
    cfg["ngf"] = _num("ngf", int, cfg["ngf"])
    cfg["n_downsampling"] = _num("n_downsampling", int, cfg["n_downsampling"])
    cfg["n_blocks"] = _num("n_blocks", int, cfg["n_blocks"])
    m = re.search(r"^\s+add_out_act:\s*(\S+)\s*$", section, re.M)
    if m:
        cfg["add_out_act"] = m.group(1).strip("'\"")
    # init_conv_kwargs / resnet_conv_kwargs 里的 ratio_gin
    for block, key in (("init_conv_kwargs", "init"), ("resnet_conv_kwargs", "resnet")):
        # 子块的键比块名多缩进一级（4 空格），只吃这一级，避免串到下个块
        m = re.search(block + r":\s*\n((?:[ ]{4,}.*\n?)+)", section)
        if not m:
            continue
        body = m.group(1)
        gin = re.search(r"ratio_gin:\s*([0-9.]+)", body)
        gout = re.search(r"ratio_gout:\s*([0-9.]+)", body)
        lfu = re.search(r"enable_lfu:\s*(true|True)", body)
        if lfu:
            cfg["enable_lfu"] = True
        if key == "init" and gin and gout:
            cfg["init_ratio"] = (float(gin.group(1)), float(gout.group(1)))
            cfg["down_ratio_gin"] = float(gout.group(1))
        if key == "resnet" and gin:
            cfg["resnet_ratio"] = float(gin.group(1))
    _log("LaMa 配置：ngf=%d n_blocks=%d n_downsampling=%d add_out_act=%s "
         "resnet_ratio=%.2f（%s）"
         % (cfg["ngf"], cfg["n_blocks"], cfg["n_downsampling"],
            cfg["add_out_act"], cfg["resnet_ratio"], config_path))
    return cfg


def _load_lama(payload, device):
    ckpt_path = _resolve_lama_ckpt(payload)
    _log("加载 LaMa 权重：%s" % ckpt_path)
    state = _load_torch_file(ckpt_path, "LaMa best.ckpt")
    if isinstance(state, dict) and "state_dict" in state:
        state = state["state_dict"]
    if not isinstance(state, dict) or not state:
        _fail("LaMa best.ckpt 里没有 state_dict，文件可能损坏或不是 big-lama 权重：%s"
              % ckpt_path)
    gen_state = {}
    for key, value in state.items():
        if key.startswith("generator."):
            gen_state[key[len("generator."):]] = value
    if not gen_state:
        # 有些导出版本直接存生成器权重（键以 model. 开头）
        gen_state = {k: v for k, v in state.items() if k.startswith("model.")}
    if not gen_state:
        _fail("LaMa best.ckpt 的 state_dict 里找不到 generator.* 权重（前几个键：%s），"
              "可能不是 big-lama 的 checkpoint。" % ", ".join(list(state)[:5]))
    model = _FFCResNetGenerator(**_lama_config(ckpt_path))
    try:
        model.load_state_dict(gen_state, strict=True)
    except RuntimeError as exc:
        _fail("LaMa 权重和网络结构对不上（config.yaml 与 best.ckpt 可能不是一套）：%s"
              % exc)
    model.eval().to(device)
    for param in model.parameters():
        param.requires_grad_(False)
    return model


def _pad_to_modulo(arr_chw, mod):
    """官方 pad_img_to_modulo：右/下对称填充到 mod 的倍数。"""
    _, h, w = arr_chw.shape
    pad_h = (mod - h % mod) % mod
    pad_w = (mod - w % mod) % mod
    if pad_h == 0 and pad_w == 0:
        return arr_chw
    return np.pad(arr_chw, ((0, 0), (0, pad_h), (0, pad_w)), mode="symmetric")


def _run_lama(payload, image_files, mask_files, out_dir):
    device = _device()
    model = _load_lama(payload, device)
    outputs = []
    with torch.no_grad():
        for index, image_path in enumerate(image_files):
            mask_path = mask_files[0] if len(mask_files) == 1 else mask_files[index]
            image = _load_rgb(image_path)                      # HWC uint8
            h, w = image.shape[:2]
            mask = _load_mask(mask_path, (w, h))               # HW uint8 0/255
            # 官方 predict 口径：图和蒙版都 /255 到 [0,1]，蒙版二值化
            # (mask>0)，对称填充到 8 的倍数；输入 = [图*(1-mask), mask]
            # 共 4 通道；输出 inpainted = mask*pred + (1-mask)*图。
            img = np.transpose(image, (2, 0, 1)).astype(np.float32) / 255.0
            msk = (mask > 0).astype(np.float32)[None]
            img_pad = _pad_to_modulo(img, 8)
            msk_pad = _pad_to_modulo(msk, 8)
            inp = np.concatenate([img_pad * (1.0 - msk_pad), msk_pad], axis=0)
            tensor = torch.from_numpy(inp[None]).to(device)
            try:
                pred = model(tensor)[0].float().cpu().numpy()
            except RuntimeError as exc:
                if "out of memory" in str(exc).lower():
                    _fail("LaMa 推理显存不足（帧 %dx%d）。先缩小帧尺寸再擦，"
                          "或关掉占显存的程序。原始错误：%s" % (w, h, exc))
                raise
            pred = pred[:, :h, :w]
            # 合成回原图：未擦区域逐像素用原图（uint8 直通，不经浮点
            # 往返，避免官方 clip*255 截断带来的 ±1）；擦除区用预测值。
            pred_u8 = np.clip(np.round(pred * 255.0), 0, 255).astype(np.uint8)
            pred_u8 = np.transpose(pred_u8, (1, 2, 0))
            out = np.where(mask[..., None] > 0, pred_u8, image)
            outputs.append(_save_rgb(out, out_dir, index))
            _log("LaMa 擦除 %d/%d：%s" % (index + 1, len(image_files), outputs[-1]))
    return {"image": outputs}


# ================================================================ PowerPaint
# 任务 token 与提示编码适配自 open-mmlab/PowerPaint（MIT）：
# app.py 的 add_task / predict、pipeline_PowerPaint_Brushnet_CA.py
# 的 _encode_prompt/encode_prompt/__call__、utils/utils.py 的
# TokenizerWrapper/add_tokens/EmbeddingLayerWithFixes。
# 每个任务 token（P_ctxt/P_shape/P_obj）展开为 10 个子 token，
# 其 embedding 存在 text_encoder_brushnet 的
# trainable_embeddings 里，随 pytorch_model.bin 一起加载，
# 所以包装层结构（.wrapped + .trainable_embeddings）必须和
# 官方一致，state_dict 键才对得上。

_TASK_TOKENS = ("P_ctxt", "P_shape", "P_obj")
_VECTORS_PER_TOKEN = 10
_PP_MAX_SIDE = 1024     # 推理长边上限（任务约定）
_PP_PAD_MODULO = 64     # 推理尺寸填充到 64 的倍数（任务约定）


class _TaskTokenizer:
    """CLIPTokenizer 包装：把文本里的 P_ctxt 等替换成 10 个子 token。"""

    def __init__(self, wrapped):
        self.wrapped = wrapped
        self.token_map = {}

    def add_task_tokens(self):
        for name in _TASK_TOKENS:
            subtokens = ["%s_%d" % (name, i) for i in range(_VECTORS_PER_TOKEN)]
            added = self.wrapped.add_tokens(subtokens)
            if added != len(subtokens):
                _fail("给 tokenizer 添加任务 token %s 失败（只加进 %d/%d 个），"
                      "tokenizer 可能已被改过。" % (name, added, len(subtokens)))
            self.token_map[name] = subtokens

    def task_token_span(self, name):
        ids = self(name).input_ids
        return ids[1], ids[-2] + 1

    def __call__(self, text, **kwargs):
        if isinstance(text, list):
            text = [self._replace(t) for t in text]
        else:
            text = self._replace(text)
        return self.wrapped(text, **kwargs)

    def _replace(self, text):
        for name, subtokens in self.token_map.items():
            if name in text:
                text = text.replace(name, " ".join(subtokens))
        return text

    @property
    def model_max_length(self):
        return self.wrapped.model_max_length


class _EmbeddingLayerWithFixes(nn.Module):
    """官方同名包装：新增 token 的 embedding 单独存 trainable_embeddings，
    forward 时把对应位置的向量替换进去（原词表不扩容）。"""

    def __init__(self, wrapped):
        super().__init__()
        self.wrapped = wrapped
        self.num_embeddings = wrapped.weight.shape[0]
        self.external_embeddings = []          # [{name,start,end,embedding}]
        self.trainable_embeddings = nn.ParameterDict()

    @property
    def weight(self):
        return self.wrapped.weight

    def add_embeddings(self, embeddings):
        for emb in embeddings:
            emb = dict(emb)
            emb["embedding"] = nn.Parameter(emb["embedding"])
            self.trainable_embeddings[emb["name"]] = emb["embedding"]
            self.external_embeddings.append(emb)

    def forward(self, input_ids):
        if input_ids.ndim == 1:
            input_ids = input_ids.unsqueeze(0)
        # 新增 token 的 id 超出原词表，先钳到 0 查表，下面再替换向量
        ids_fwd = input_ids.clone()
        ids_fwd[ids_fwd >= self.num_embeddings] = 0
        inputs_embeds = self.wrapped(ids_fwd)
        vecs = []
        for input_id, embedding in zip(input_ids, inputs_embeds):
            new_embedding = embedding
            for ext in self.external_embeddings:
                new_embedding = self._replace(input_id, new_embedding, ext)
            vecs.append(new_embedding)
        return torch.stack(vecs)

    @staticmethod
    def _replace(input_ids, embedding, ext):
        start, end = ext["start"], ext["end"]
        if not (input_ids == start).any():
            return embedding
        pieces = []
        s_idx, e_idx = 0, 0
        while e_idx < len(input_ids):
            if input_ids[e_idx] == start:
                if e_idx != 0:
                    pieces.append(embedding[s_idx:e_idx])
                got = [int(i) for i in input_ids[e_idx:e_idx + end - start]]
                if got != list(range(start, end)):
                    _fail("任务 token %s 的子 token 序列不完整（期望 %s，实际 %s），"
                          "提示可能被截断。" % (ext["name"], list(range(start, end)), got))
                pieces.append(ext["embedding"].to(embedding.dtype))
                s_idx = e_idx + end - start
                e_idx = s_idx + 1
            else:
                e_idx += 1
        if e_idx == len(input_ids):
            pieces.append(embedding[s_idx:e_idx])
        return torch.cat(pieces, dim=0)


def _resolve_powerpaint_dir(payload):
    candidates = []
    model_path = payload.get("model_path") or ""
    models_dir = payload.get("models_dir") or ""
    if model_path:
        candidates.append(model_path)
        candidates.append(os.path.join(model_path, "PowerPaint-v2-1"))
    if models_dir:
        candidates.append(os.path.join(models_dir, "PowerPaint-v2-1"))
    for path in candidates:
        if (os.path.isfile(os.path.join(
                path, "PowerPaint_Brushnet", "diffusion_pytorch_model.safetensors"))
                and os.path.isdir(os.path.join(path, "realisticVisionV60B1_v51VAE"))):
            return path
    _fail("找不到 PowerPaint-v2-1 权重目录（需要内含 PowerPaint_Brushnet/ 和 "
          "realisticVisionV60B1_v51VAE/），找过：%s。去模型管理里确认 "
          "PowerPaint 已下载，或检查 model_path。"
          % "；".join(candidates or ["（model_path/models_dir 都没给）"]))


def _load_powerpaint(payload, device, params):
    try:
        from diffusers import AutoencoderKL, UniPCMultistepScheduler
    except ImportError as exc:
        _fail("PowerPaint 需要 diffusers + accelerate，当前环境没装：%s。"
              "LaMa 不受影响，可以先用 LaMa 擦除。" % exc)
    # BrushNet_CA 与 fork 版 UNet：主线 diffusers 没有 BrushNetModel，
    # 主线 UNet 也没有 down/mid/up_block_add_samples 注入接口，
    # 用同目录 vendored 的官方代码（powerpaint_vendor/，MIT）。
    _here = os.path.dirname(os.path.abspath(__file__))
    if _here not in sys.path:
        sys.path.insert(0, _here)
    try:
        from powerpaint_vendor import BrushNetModel, UNet2DConditionModel
    except ImportError as exc:
        _fail("PowerPaint 的 vendored BrushNet 代码加载失败"
              "（powerpaint_vendor/ 缺失，或与当前 diffusers 版本不兼容）：%s。"
              "LaMa 不受影响，可以先用 LaMa 擦除。" % exc)
    try:
        from transformers import CLIPTextModel, CLIPTokenizer
    except ImportError as exc:
        _fail("PowerPaint 需要 transformers，当前环境没装：%s" % exc)

    root = _resolve_powerpaint_dir(payload)
    base = os.path.join(root, "realisticVisionV60B1_v51VAE")
    brushnet_dir = os.path.join(root, "PowerPaint_Brushnet")
    dtype = torch.float16 if device.type == "cuda" else torch.float32
    _log("加载 PowerPaint v2-1：%s（dtype=%s）" % (root, dtype))

    def _from_pretrained(cls, subfolder):
        try:
            return cls.from_pretrained(base, subfolder=subfolder,
                                       torch_dtype=dtype, local_files_only=True)
        except Exception as exc:
            _fail("加载 PowerPaint 底模组件 %s 失败（%s/%s）：%s"
                  % (subfolder, base, subfolder, exc))

    vae = _from_pretrained(AutoencoderKL, "vae")
    unet = _from_pretrained(UNet2DConditionModel, "unet")
    # text_encoder：编码用户提示（U 路）；text_encoder_brushnet：
    # 编码任务提示（A/B 路），权重随后被 pytorch_model.bin 覆盖。
    # 官方 text_encoder_brushnet 初值来自 SD1.5，这里用底模的
    # text_encoder 做初值——bin 是整份文本编码器权重，初值只影响
    # strict=False 时没被覆盖的极少数键。
    text_encoder = _from_pretrained(CLIPTextModel, "text_encoder")
    text_encoder_brushnet = _from_pretrained(CLIPTextModel, "text_encoder")
    try:
        raw_tokenizer = CLIPTokenizer.from_pretrained(
            base, subfolder="tokenizer", local_files_only=True)
    except Exception as exc:
        _fail("加载 PowerPaint tokenizer 失败（%s/tokenizer）：%s" % (base, exc))
    tokenizer = _TaskTokenizer(raw_tokenizer)
    tokenizer.add_task_tokens()

    # 给 brushnet 文本编码器挂任务 token embedding（官方 add_tokens）
    embedding_layer = text_encoder_brushnet.text_model.embeddings.token_embedding
    wrapped_layer = _EmbeddingLayerWithFixes(embedding_layer)
    text_encoder_brushnet.text_model.embeddings.token_embedding = wrapped_layer
    init_id = raw_tokenizer("a").input_ids[1]
    token_infos = []
    for name in _TASK_TOKENS:
        start, end = tokenizer.task_token_span(name)
        init = embedding_layer.weight[init_id].detach().clone()
        token_infos.append({
            "name": name, "start": start, "end": end,
            "embedding": init[None].repeat(_VECTORS_PER_TOKEN, 1),
        })
    wrapped_layer.add_embeddings(token_infos)

    bin_path = os.path.join(brushnet_dir, "pytorch_model.bin")
    if not os.path.isfile(bin_path):
        _fail("缺 PowerPaint 任务提示权重：%s" % bin_path)
    _log("加载任务提示文本编码器权重：%s" % bin_path)
    state = _load_torch_file(bin_path, "PowerPaint pytorch_model.bin")
    if isinstance(state, dict) and "state_dict" in state:
        state = state["state_dict"]
    if not isinstance(state, dict):
        _fail("PowerPaint pytorch_model.bin 不是 state_dict，文件可能损坏：%s" % bin_path)
    result = text_encoder_brushnet.load_state_dict(state, strict=False)
    missing_task = [k for k in result.missing_keys if "trainable_embeddings" in k]
    if missing_task:
        _fail("pytorch_model.bin 里缺任务 token embedding（%s），这份权重和 "
              "PowerPaint v2-1 对不上。" % ", ".join(missing_task))
    if result.missing_keys or result.unexpected_keys:
        _log("任务提示权重加载：missing=%s unexpected=%s（strict=False，官方口径）"
             % (result.missing_keys[:5], result.unexpected_keys[:5]))

    # BrushNet：vendored 官方 BrushNet_CA（下采样前三块/中块/
    # 上采样后三块带交叉注意力，吃任务提示）。
    # 配置其余项从底模 UNet 的 config 抄（官方 from_unet 口径），
    # 权重随后由 safetensors 全量覆盖，不需要 from_unet 拷权重。
    ucfg = unet.config
    def _cfg(key, default):
        return getattr(ucfg, key, default)
    try:
        brushnet = BrushNetModel(
            in_channels=_cfg("in_channels", 4),
            conditioning_channels=5,
            flip_sin_to_cos=_cfg("flip_sin_to_cos", True),
            freq_shift=_cfg("freq_shift", 0),
            down_block_types=("CrossAttnDownBlock2D", "CrossAttnDownBlock2D",
                              "CrossAttnDownBlock2D", "DownBlock2D"),
            mid_block_type="UNetMidBlock2DCrossAttn",
            up_block_types=("UpBlock2D", "CrossAttnUpBlock2D",
                            "CrossAttnUpBlock2D", "CrossAttnUpBlock2D"),
            only_cross_attention=_cfg("only_cross_attention", False),
            block_out_channels=tuple(_cfg("block_out_channels", (320, 640, 1280, 1280))),
            layers_per_block=_cfg("layers_per_block", 2),
            downsample_padding=_cfg("downsample_padding", 1),
            mid_block_scale_factor=_cfg("mid_block_scale_factor", 1),
            act_fn=_cfg("act_fn", "silu"),
            norm_num_groups=_cfg("norm_num_groups", 32),
            norm_eps=_cfg("norm_eps", 1e-5),
            cross_attention_dim=_cfg("cross_attention_dim", 768),
            transformer_layers_per_block=_cfg("transformer_layers_per_block", 1),
            attention_head_dim=_cfg("attention_head_dim", 8),
            num_attention_heads=_cfg("num_attention_heads", None),
            use_linear_projection=_cfg("use_linear_projection", False),
            upcast_attention=_cfg("upcast_attention", False),
            resnet_time_scale_shift=_cfg("resnet_time_scale_shift", "default"),
        )
    except TypeError as exc:
        _fail("vendored BrushNetModel 接口和预期不一致"
              "（powerpaint_vendor/ 可能被改过，或与当前 diffusers 不兼容）：%s"
              % exc)
    if not getattr(brushnet.down_blocks[0], "has_cross_attention", False):
        _fail("vendored BrushNetModel 的下采样块没有交叉注意力，PowerPaint v2-1 "
              "跑不了（powerpaint_vendor/ 可能被改过）。")
    if "down_block_add_samples" not in inspect.signature(unet.forward).parameters:
        _fail("vendored UNet2DConditionModel 不支持 BrushNet 残差注入"
              "（down_block_add_samples，powerpaint_vendor/ 可能被改过）。")

    safetensors_path = os.path.join(brushnet_dir, "diffusion_pytorch_model.safetensors")
    _log("加载 BrushNet 权重：%s" % safetensors_path)
    try:
        from safetensors.torch import load_file
        brushnet_state = load_file(safetensors_path)
    except ImportError as exc:
        _fail("PowerPaint 需要 safetensors 包来读 BrushNet 权重：%s" % exc)
    except Exception as exc:
        _fail("读 BrushNet 权重失败：%s（%s）" % (safetensors_path, exc))
    try:
        brushnet.load_state_dict(brushnet_state, strict=True)
    except RuntimeError as exc:
        _fail("BrushNet 权重和网络结构对不上（权重版本或 vendor 代码问题）：%s" % exc)
    brushnet = brushnet.to(dtype)

    # 调度器：官方把底模 scheduler 配置换成 UniPCMultistepScheduler
    scheduler_config_path = os.path.join(base, "scheduler", "scheduler_config.json")
    try:
        with open(scheduler_config_path, "r", encoding="utf-8") as fh:
            scheduler_config = json.load(fh)
        scheduler = UniPCMultistepScheduler.from_config(scheduler_config)
    except Exception as exc:
        _fail("构造 UniPC 调度器失败（%s）：%s" % (scheduler_config_path, exc))

    for module in (vae, unet, brushnet, text_encoder, text_encoder_brushnet):
        module.eval().to(device)
        for param in module.parameters():
            param.requires_grad_(False)
    if params.get("attention_slicing"):
        for name, module in (("unet", unet), ("brushnet", brushnet)):
            try:
                module.set_attention_slice("auto")
                _log("%s 已开 attention slicing" % name)
            except Exception as exc:
                _log("%s 开 attention slicing 失败（忽略）：%s" % (name, exc))

    return {
        "vae": vae, "unet": unet, "brushnet": brushnet,
        "text_encoder": text_encoder,
        "text_encoder_brushnet": text_encoder_brushnet,
        "tokenizer": tokenizer, "scheduler": scheduler, "dtype": dtype,
    }


def _encode_text(tokenizer, text_encoder, text, device):
    inputs = tokenizer(text, padding="max_length",
                       max_length=tokenizer.model_max_length,
                       truncation=True, return_tensors="pt")
    with torch.no_grad():
        embeds = text_encoder(inputs.input_ids.to(device))[0]
    return embeds


def _powerpaint_prompts(params):
    """官方 app.py add_task 的 v2（BrushNet）口径。

    prompt 空 -> 物体移除：U 路 = " empty scene blur"（官方在
    prompt 后拼），A/B 路 = " P_ctxt"，负 A/B = " P_obj"。
    prompt 非空 -> 文本引导：U 路 = prompt，A/B 路 = " P_obj"，
    负 A/B = "P_obj"。用户 negative_prompt 只进 U 路负提示。
    tradoff=1（官方 fitting_degree 默认），A/B 插值即取 A。
    """
    prompt = (params.get("prompt") or "").strip()
    negative = params.get("negative_prompt") or ""
    if not prompt:
        return {
            "prompt_u": " empty scene blur", "negative_u": negative,
            "prompt_a": " P_ctxt", "prompt_b": " P_ctxt",
            "negative_a": " P_obj", "negative_b": " P_obj",
            "task": "object-removal",
        }
    return {
        "prompt_u": prompt, "negative_u": negative,
        "prompt_a": " P_obj", "prompt_b": " P_obj",
        "negative_a": "P_obj", "negative_b": "P_obj",
        "task": "text-guided",
    }


def _pp_infer_size(w, h):
    """长边压到 1024 以内，再向上填充到 64 的倍数。返回
    (缩放后宽高, 填充后宽高)。"""
    scale = min(1.0, _PP_MAX_SIDE / max(w, h))
    sw = max(1, int(round(w * scale)))
    sh = max(1, int(round(h * scale)))
    pw = int(math.ceil(sw / _PP_PAD_MODULO)) * _PP_PAD_MODULO
    ph = int(math.ceil(sh / _PP_PAD_MODULO)) * _PP_PAD_MODULO
    return (sw, sh), (pw, ph)


def _run_powerpaint(payload, image_files, mask_files, out_dir, params):
    device = _device()
    if device.type != "cuda":
        _log("警告：没检测到 CUDA，PowerPaint 在 CPU 上会非常慢。")
    pipe = _load_powerpaint(payload, device, params)
    prompts = _powerpaint_prompts(params)
    steps = int(params.get("steps") or 20)  # 与节点默认一致，45 步 5 帧要十几分钟
    steps = max(1, min(steps, 150))
    guidance = params.get("guidance")
    if guidance is None:
        # 官方 UI 默认 7.5；物体移除官方建议 >=10
        guidance = 10.0 if prompts["task"] == "object-removal" else 7.5
    guidance = float(guidance)
    seed = int(params.get("seed") or 0)
    do_cfg = guidance > 1.0
    _log("PowerPaint 任务=%s steps=%d guidance=%.1f seed=%d prompt=%r"
         % (prompts["task"], steps, guidance, seed, prompts["prompt_u"]))

    tokenizer = pipe["tokenizer"]
    # A/B 路（任务提示，brushnet 文本编码器）与 U 路（用户提示，
    # 底模文本编码器）；CFG 时拼 [负, 正]。全序列共用一份编码。
    # 官方 tradoff（fitting_degree）默认 1：任务嵌入 = A*1 + B*0，
    # 且本 runner 两种任务里 A==B，直接取 A 路编码即可
    task_pos = _encode_text(tokenizer, pipe["text_encoder_brushnet"],
                            prompts["prompt_a"], device)
    user_pos = _encode_text(tokenizer, pipe["text_encoder"],
                            prompts["prompt_u"], device)
    if do_cfg:
        task_neg = _encode_text(tokenizer, pipe["text_encoder_brushnet"],
                                prompts["negative_a"], device)
        user_neg = _encode_text(tokenizer, pipe["text_encoder"],
                                prompts["negative_u"], device)
        task_embeds = torch.cat([task_neg, task_pos])
        user_embeds = torch.cat([user_neg, user_pos])
    else:
        task_embeds, user_embeds = task_pos, user_pos

    vae, unet, brushnet, scheduler = (pipe["vae"], pipe["unet"],
                                      pipe["brushnet"], pipe["scheduler"])
    dtype = pipe["dtype"]
    vae_scale = 2 ** (len(vae.config.block_out_channels) - 1)
    outputs = []
    for index, image_path in enumerate(image_files):
        mask_path = mask_files[0] if len(mask_files) == 1 else mask_files[index]
        image = _load_rgb(image_path)
        h, w = image.shape[:2]
        mask = _load_mask(mask_path, (w, h))
        (sw, sh), (pw, ph) = _pp_infer_size(w, h)

        # 缩放到推理尺寸，右/下填充到 64 倍数：图反射填充、蒙版补 0
        img_small = np.asarray(Image.fromarray(image).resize((sw, sh), Image.LANCZOS))
        mask_small = np.asarray(Image.fromarray(mask).resize((sw, sh), Image.NEAREST))
        img_pad = np.pad(img_small, ((0, ph - sh), (0, pw - sw), (0, 0)),
                         mode="reflect")
        mask_pad = np.pad(mask_small, ((0, ph - sh), (0, pw - sw)),
                          mode="constant")
        # 官方 app.py：喂给 BrushNet 的图先把蒙版区涂黑
        masked = img_pad.astype(np.float32) * (mask_pad[..., None] == 0)
        img_tensor = torch.from_numpy(
            np.transpose(masked / 127.5 - 1.0, (2, 0, 1))[None]
        ).to(device=device, dtype=dtype)
        # 官方 pipeline 的蒙版条件通道：归一化 RGB 蒙版求和 <0 即
        # 黑区（未擦区）=1、白区（擦除区）=0，降采样到 latent 尺寸
        cond_mask = torch.from_numpy(
            (mask_pad == 0).astype(np.float32)[None, None]).to(device, dtype)

        # 每帧同 seed：初始噪声与 VAE 条件采样都可复现，序列帧间
        # 噪声一致，减少闪烁（官方单图是随机采样）
        torch.manual_seed(seed)
        generator = torch.Generator(device=device).manual_seed(seed)
        with torch.no_grad():
            cond_latents = (vae.encode(img_tensor).latent_dist.sample()
                            * vae.config.scaling_factor)
            mask_latent = F.interpolate(
                cond_mask, size=cond_latents.shape[-2:], mode="nearest")
            conditioning = torch.cat([cond_latents, mask_latent], dim=1)
            if do_cfg:
                conditioning = torch.cat([conditioning] * 2)

            scheduler.set_timesteps(steps, device=device)
            latents = torch.randn(
                (1, unet.config.in_channels, ph // vae_scale, pw // vae_scale),
                generator=generator, device=device, dtype=dtype)
            latents = latents * scheduler.init_noise_sigma
            extra_kwargs = {}
            step_params = inspect.signature(scheduler.step).parameters
            if "generator" in step_params:
                extra_kwargs["generator"] = generator

            for step_i, t in enumerate(scheduler.timesteps):
                latent_input = torch.cat([latents] * 2) if do_cfg else latents
                latent_input = scheduler.scale_model_input(latent_input, t)
                down_res, mid_res, up_res = brushnet(
                    latent_input, t,
                    encoder_hidden_states=task_embeds,
                    brushnet_cond=conditioning,
                    conditioning_scale=1.0,
                    guess_mode=False,
                    return_dict=False,
                )
                noise_pred = unet(
                    latent_input, t,
                    encoder_hidden_states=user_embeds,
                    down_block_add_samples=list(down_res),
                    mid_block_add_sample=mid_res,
                    up_block_add_samples=list(up_res),
                    return_dict=False,
                )[0]
                if do_cfg:
                    uncond, text = noise_pred.chunk(2)
                    noise_pred = uncond + guidance * (text - uncond)
                latents = scheduler.step(noise_pred, t, latents,
                                         **extra_kwargs, return_dict=False)[0]
                if (step_i + 1) % 10 == 0 or step_i == 0:
                    _log("PowerPaint 帧 %d/%d 步 %d/%d"
                         % (index + 1, len(image_files), step_i + 1, steps))
            decoded = vae.decode(latents / vae.config.scaling_factor,
                                 return_dict=False)[0]
        result = (decoded.float() / 2 + 0.5).clamp(0, 1)[0]
        result = np.transpose(result.cpu().numpy(), (1, 2, 0))
        result_u8 = np.clip(np.round(result * 255.0), 0, 255).astype(np.uint8)
        result_u8 = result_u8[:sh, :sw]                       # 去填充
        result_u8 = np.asarray(Image.fromarray(result_u8).resize((w, h), Image.LANCZOS))
        # 官方 blending 口径：蒙版高斯模糊（radius=3）做 alpha，
        # 未擦区域贴回原图（官方 app 算了这一步但没用上，这里用上，
        # 保证未擦区不被扩散模型改动）
        blur = Image.fromarray(mask).filter(ImageFilter.GaussianBlur(radius=3))
        alpha = (np.asarray(blur).astype(np.float32) / 255.0)[..., None]
        out = np.clip(np.round(result_u8.astype(np.float32) * alpha
                               + image.astype(np.float32) * (1.0 - alpha)),
                      0, 255).astype(np.uint8)
        outputs.append(_save_rgb(out, out_dir, index))
        _log("PowerPaint 擦除 %d/%d：%s" % (index + 1, len(image_files), outputs[-1]))
    return {"image": outputs}


# ---------------------------------------------------------------- 入口

def run(payload):
    model_id, image_files, mask_files, out_dir, params = _validate_payload(payload)
    _log("开始擦除：model=%s 帧数=%d out_dir=%s" % (model_id, len(image_files), out_dir))
    if model_id == "lama":
        return _run_lama(payload, image_files, mask_files, out_dir)
    return _run_powerpaint(payload, image_files, mask_files, out_dir, params)

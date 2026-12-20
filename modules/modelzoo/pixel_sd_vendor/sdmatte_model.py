# -*- coding: utf-8 -*-
"""SDMatte 推理结构（本地适配版，不依赖 detectron2）。

detectron2 在官方仓库里只出现在 configs/（LazyCall 配置）、
inference.py（LazyConfig/instantiate/DetectionCheckpointer）、
evaluation.py 和 utils/logger.py；模型本体
modeling/SDMatte/meta_arch.py 和 utils/replace.py（CustomUNet）
都不 import detectron2。唯一间接牵连是 meta_arch 里
``from utils import ...``，而 utils/__init__.py 会 import
logger（detectron2）。所以这里把需要的三件事自己实现，
完全绕开 detectron2：
- 配置实例化：直接读本地 config 目录的 JSON，按
  diffusers/transformers 类的签名过滤字段后构造；
- checkpoint 加载：pixel_sd.py 读 .pth 后把 state_dict 传进来
  （官方 DetectionCheckpointer 本质也是取 checkpoint["model"]
  再 load_state_dict）；
- CustomUNet 的改动：标准 UNet2DConditionModel + 附加的
  aux_conv_in / point_embedding / bbox_embedding /
  bbox_time_proj，以及自定义 forward（不透明度 embedding
  代替 timestep、坐标 embedding、mask 提示的 cross-attention
  只进 mid block、masked self-attention 进 down/mid/up）。

与官方的差异（数学等价或为新版 diffusers 做的适配）：
- attention 用自写 processor + scaled_dot_product_attention，
  不再用官方 AttnProcessor 的 baddbmm 显式分数矩阵
  （1024 输入时 self-attention 分数矩阵是 GB 级，16GB 显存
  吃不消；SDPA 的 softmax(QK*scale+mask)V 与之等价）。
- masked self-attention 的 mask 重采样支持非方形网格：
  官方 custom_prepare_attention_mask 用 sqrt 假设方形
  （官方测试把图压成 1024x1024）。这里按 latent 网格的
  整数倍缩小关系重采样，保持长宽比也能跑；方形时与官方一致。
- 不构造 scheduler（单步推理，timestep=None，官方也不用它
  做采样步），不构造 detectron2 的数据/评估管线。

官方代码 MIT，见同目录 NOTICE.md。
"""
from __future__ import annotations

import inspect
import json
import os

import torch
import torch.nn as nn
import torch.nn.functional as F

# 官方 configs/SDMatte.py 的 model_kwargs 里钉死的三组开关：
# attention mask 进 down/mid/up 全部；视觉提示的 cross-attention
# （aux token）只进 mid，down/up 用空文本 embedding。
USE_ATTENTION_MASK_LIST = [True, True, True]
USE_ENCODER_HIDDEN_STATES_LIST = [False, True, False]


class MaskedAttnProcessor(nn.Module):
    """diffusers Attention 的 processor 替身：masked self-attention。

    attention_mask 是提示 mask 在 latent 网格上展平的加性偏置
    （提示内 0、提示外 -10000），只作用于 self-attention 的 key
    维：token 只能 attend 到提示区域内的 token。cross-attention
    收到的是 encoder_attention_mask（本模块恒为 None）。
    """

    def __init__(self):
        super().__init__()
        # 当前帧的 latent 网格 (h, w)，unet_forward 前设置。
        self.latent_grid = None

    def _prepare_mask(self, attention_mask, key_length, dtype):
        if attention_mask is None:
            return None
        mask = attention_mask
        if mask.ndim == 2:
            mask = mask[:, None, :]
        # mask: [B, 1, latent_h*latent_w]
        current = mask.shape[-1]
        if current != key_length:
            grid = self.latent_grid
            if grid is not None and grid[0] * grid[1] == current:
                # key 网格是 latent 网格按 2 的幂缩小（down/mid/up
                # 各级 self-attention），按整数倍关系还原高宽。
                ratio = current // key_length
                scale = int(round(ratio ** 0.5))
                if scale * scale != ratio or grid[0] % scale or grid[1] % scale:
                    raise RuntimeError(
                        "SDMatte attention mask 网格对不上：latent 网格 "
                        "%dx%d，key 长度 %d。推理尺寸高宽要是 64 的倍数。"
                        % (grid[1], grid[0], key_length))
                mask = mask.view(mask.shape[0], 1, grid[0], grid[1])
                mask = F.interpolate(
                    mask.float(), size=(grid[0] // scale, grid[1] // scale),
                    mode="nearest")
                mask = mask.reshape(mask.shape[0], 1, key_length)
            else:
                # 没有网格信息时退回官方的方形假设。
                cur = int(round(current ** 0.5))
                tgt = int(round(key_length ** 0.5))
                if cur * cur != current or tgt * tgt != key_length:
                    raise RuntimeError(
                        "SDMatte attention mask 长度 %d 没法重采样到 %d，"
                        "且没有 latent 网格信息。" % (current, key_length))
                mask = mask.view(mask.shape[0], 1, cur, cur)
                mask = F.interpolate(
                    mask.float(), size=(tgt, tgt), mode="nearest")
                mask = mask.reshape(mask.shape[0], 1, key_length)
        # mask 已是 [B,1,L]，SDPA 要 [B,1,1,L]；写成 [:,None,None,:]
        # 会多一维变 5D，expand 直接报错（实测）。
        return mask[:, :, None, :].to(dtype)

    def __call__(self, attn, hidden_states, encoder_hidden_states=None,
                 attention_mask=None, temb=None, *args, **kwargs):
        residual = hidden_states
        if getattr(attn, "spatial_norm", None) is not None:
            hidden_states = attn.spatial_norm(hidden_states, temb)
        input_ndim = hidden_states.ndim
        if input_ndim == 4:
            batch, channel, height, width = hidden_states.shape
            hidden_states = hidden_states.view(
                batch, channel, height * width).transpose(1, 2)
        if getattr(attn, "group_norm", None) is not None:
            hidden_states = attn.group_norm(
                hidden_states.transpose(1, 2)).transpose(1, 2)
        query = attn.to_q(hidden_states)
        if encoder_hidden_states is None:
            encoder_hidden_states = hidden_states
        elif getattr(attn, "norm_cross", None) is not None:
            encoder_hidden_states = attn.norm_cross(encoder_hidden_states)
        key = attn.to_k(encoder_hidden_states)
        value = attn.to_v(encoder_hidden_states)

        heads = int(getattr(attn, "heads", 0) or
                    getattr(attn, "num_heads", 0) or 1)
        batch = query.shape[0]
        head_dim = query.shape[-1] // heads
        query = query.view(batch, -1, heads, head_dim).transpose(1, 2)
        key = key.view(batch, -1, heads, head_dim).transpose(1, 2)
        value = value.view(batch, -1, heads, head_dim).transpose(1, 2)
        mask = self._prepare_mask(
            attention_mask, key.shape[2], query.dtype)
        scale = getattr(attn, "scale", None)
        if scale is None:
            scale = head_dim ** -0.5
        hidden_states = F.scaled_dot_product_attention(
            query, key, value, attn_mask=mask, dropout_p=0.0, scale=scale)
        hidden_states = hidden_states.transpose(1, 2).reshape(
            batch, -1, heads * head_dim)
        # to_out 在 diffusers 里是 ModuleList([Linear, Dropout])，
        # 个别版本可能是单个 Linear，两种都认。
        to_out = attn.to_out
        if isinstance(to_out, nn.ModuleList):
            hidden_states = to_out[0](hidden_states)
            if len(to_out) > 1:
                hidden_states = to_out[1](hidden_states)
        else:
            hidden_states = to_out(hidden_states)
        if input_ndim == 4:
            hidden_states = hidden_states.transpose(-1, -2).reshape(
                batch, channel, height, width)
        if getattr(attn, "residual_connection", False):
            hidden_states = hidden_states + residual
        rescale = getattr(attn, "rescale_output_factor", 1.0) or 1.0
        if rescale != 1.0:
            hidden_states = hidden_states / rescale
        return hidden_states


def _install_processors(unet):
    """给 UNet 里所有 Attention 模块换上 MaskedAttnProcessor。
    用鸭子类型认 Attention（有 to_q/to_k/to_v/to_out/processor），
    不 import diffusers 的 Attention 类，免得版本路径变化就断。"""
    processors = []
    for module in unet.modules():
        if (hasattr(module, "to_q") and hasattr(module, "to_k")
                and hasattr(module, "to_v") and hasattr(module, "to_out")
                and hasattr(module, "processor")):
            processor = MaskedAttnProcessor()
            module.processor = processor
            processors.append(processor)
    if not processors:
        raise RuntimeError(
            "SDMatte UNet 里没找到 attention 模块，diffusers 版本"
            "可能太新或太旧，结构对不上。")
    return processors


def _call_block(block, **kwargs):
    """按 block.forward 的签名过滤参数再调用：diffusers 各版本
    down/mid/up block 的参数表有增减（scale、additional_residuals
    等），只传它认的。"""
    try:
        params = inspect.signature(block.forward).parameters
    except (TypeError, ValueError):
        return block(**kwargs)
    if any(p.kind == inspect.Parameter.VAR_KEYWORD
           for p in params.values()):
        return block(**kwargs)
    return block(**{k: v for k, v in kwargs.items() if k in params})


def _pick(options, use_list):
    """按 [down, mid, up] 开关表选值：开的用 options[0]，
    关的用 options[1]（官方 _get_value 的口径）。"""
    return tuple(options[0] if use else options[1] for use in use_list)


def unet_forward(unet, processors, sample, trans, aux_hidden_states,
                 text_hidden_states, coords, attention_mask, latent_grid):
    """CustomUNet.forward 的等价实现。

    sample: [B,8,h,w]（原图 latent + 提示 latent 拼通道）；
    trans: [B] 不透明度（1=不透明，0=透明），代替 timestep；
    aux_hidden_states: 提示 token（只进 mid block cross-attention）；
    text_hidden_states: 空文本 embedding（进 down/up）；
    coords: [B,4] 提示框归一化坐标 [x_min,y_min,x_max,y_max]；
    attention_mask: [B,latent_h*latent_w]，提示内 1、提示外 0。
    """
    for processor in processors:
        processor.latent_grid = latent_grid
    if attention_mask is not None:
        attention_mask = (1 - attention_mask.to(sample.dtype)) * -10000.0
        attention_mask = attention_mask.unsqueeze(1)
    center = False
    config = getattr(unet, "config", None)
    if config is not None:
        center = bool(config.get("center_input_sample", False)
                      if hasattr(config, "get")
                      else getattr(config, "center_input_sample", False))
    if center:
        sample = 2 * sample - 1.0

    down_mask, mid_mask, up_mask = _pick(
        (attention_mask, None), USE_ATTENTION_MASK_LIST)
    down_enc, mid_enc, up_enc = _pick(
        (aux_hidden_states, text_hidden_states),
        USE_ENCODER_HIDDEN_STATES_LIST)

    # 不透明度 embedding 代替时间 embedding，再加坐标 embedding。
    trans = trans.expand(sample.shape[0])
    emb = unet.time_proj(trans).to(sample.dtype)
    emb = unet.time_embedding(emb)
    coords_emb = unet.bbox_time_proj(coords.flatten())
    coords_emb = coords_emb.reshape(sample.shape[0], -1).to(emb.dtype)
    emb = emb + unet.bbox_embedding(coords_emb)

    sample = unet.conv_in(sample)
    down_residuals = (sample,)
    for block in unet.down_blocks:
        if getattr(block, "has_cross_attention", False):
            sample, res_samples = _call_block(
                block, hidden_states=sample, temb=emb,
                encoder_hidden_states=down_enc, attention_mask=down_mask,
                encoder_attention_mask=None)
        else:
            sample, res_samples = _call_block(
                block, hidden_states=sample, temb=emb)
        down_residuals += res_samples

    if unet.mid_block is not None:
        if getattr(unet.mid_block, "has_cross_attention", False):
            sample = _call_block(
                unet.mid_block, hidden_states=sample, temb=emb,
                encoder_hidden_states=mid_enc, attention_mask=mid_mask,
                encoder_attention_mask=None)
        else:
            sample = _call_block(
                unet.mid_block, hidden_states=sample, temb=emb)

    # 输入不是 8 倍数时 up block 需要知道目标尺寸（官方逻辑；
    # 本模块的推理尺寸是 64 倍数，正常走不到）。
    forward_upsample = any(
        dim % (2 ** unet.num_upsamplers) != 0 for dim in sample.shape[-2:])
    for i, block in enumerate(unet.up_blocks):
        is_final = i == len(unet.up_blocks) - 1
        res_samples = down_residuals[-len(block.resnets):]
        down_residuals = down_residuals[:-len(block.resnets)]
        upsample_size = None
        if not is_final and forward_upsample:
            upsample_size = down_residuals[-1].shape[2:]
        if getattr(block, "has_cross_attention", False):
            sample = _call_block(
                block, hidden_states=sample, temb=emb,
                res_hidden_states_tuple=res_samples,
                encoder_hidden_states=up_enc, attention_mask=up_mask,
                encoder_attention_mask=None, upsample_size=upsample_size)
        else:
            sample = _call_block(
                block, hidden_states=sample, temb=emb,
                res_hidden_states_tuple=res_samples,
                upsample_size=upsample_size)

    if getattr(unet, "conv_norm_out", None) is not None:
        sample = unet.conv_norm_out(sample)
        sample = unet.conv_act(sample)
    return unet.conv_out(sample)


class SDMatteModel(nn.Module):
    """text_encoder + vae + unet 三件套，参数名与官方 checkpoint
    一致（text_encoder.* / vae.* / unet.*，unet 里含附加的
    aux_conv_in / point_embedding / bbox_embedding）。"""

    def __init__(self, text_encoder, vae, unet):
        super().__init__()
        self.text_encoder = text_encoder
        self.vae = vae
        self.unet = unet
        self.processors = _install_processors(unet)

    @property
    def vae_scaling_factor(self):
        config = getattr(self.vae, "config", None)
        if config is not None and hasattr(config, "get"):
            return float(config.get("scaling_factor", 0.18215))
        return float(getattr(config, "scaling_factor", 0.18215))

    def _vae_encode(self, image):
        """image [B,3,H,W] 在 [-1,1] -> latent（已乘 scaling_factor）。
        走官方的 encoder+quant_conv 取均值，不采样。"""
        if hasattr(self.vae, "encoder") and hasattr(self.vae, "quant_conv"):
            moments = self.vae.quant_conv(self.vae.encoder(image))
            mean, _ = torch.chunk(moments, 2, dim=1)
            return mean * self.vae_scaling_factor
        return self.vae.encode(image).latent_dist.mean * \
            self.vae_scaling_factor

    def _vae_decode(self, latent):
        """latent 是未除 scaling_factor 的 UNet 输出。"""
        latent = latent / self.vae_scaling_factor
        if hasattr(self.vae, "post_quant_conv") and \
                hasattr(self.vae, "decoder"):
            return self.vae.decoder(self.vae.post_quant_conv(latent))
        return self.vae.decode(latent).sample

    def forward(self, rgb, prompt_mask, coords, text_hidden_states,
                is_trans=0):
        """rgb [1,3,H,W] 在 [-1,1]（fp32，VAE 用）；
        prompt_mask [1,1,H,W] 在 [-1,1]（二值提示 -1/1，
        或无提示时全 0 灰）；coords [1,4] 归一化提示框；
        text_hidden_states 空文本 embedding。
        返回 alpha [1,1,H,W] 在 [0,1]。"""
        unet_dtype = next(self.unet.parameters()).dtype
        device = rgb.device
        rgb_latent = self._vae_encode(rgb)
        aux_latent = self._vae_encode(prompt_mask.repeat(1, 3, 1, 1))
        # 提示 latent 经 aux_conv_in 变成 mid block 的 cross-attention
        # token：[B, C, h, w] -> [B, h*w, C]。
        aux_hidden = self.unet.aux_conv_in(aux_latent.to(unet_dtype))
        batch, channels = aux_hidden.shape[0], aux_hidden.shape[1]
        aux_hidden = aux_hidden.view(batch, channels, -1).permute(0, 2, 1)
        # masked self-attention 的 mask：提示降到 latent 网格展平。
        # 官方口径 (mask+1)/2 后最近邻降 1/8。
        latent_h, latent_w = rgb_latent.shape[2], rgb_latent.shape[3]
        attention_mask = F.interpolate(
            (prompt_mask.float() + 1) / 2, size=(latent_h, latent_w),
            mode="nearest").flatten(start_dim=1)
        unet_input = torch.cat(
            [rgb_latent, aux_latent], dim=1).to(unet_dtype)
        trans = torch.full(
            (batch,), 1 - int(is_trans), device=device, dtype=torch.long)
        label_latent = unet_forward(
            self.unet, self.processors, unet_input, trans,
            aux_hidden, text_hidden_states.to(unet_dtype),
            coords.to(device), attention_mask, (latent_h, latent_w))
        stacked = self._vae_decode(label_latent.float())
        alpha = stacked.float().mean(dim=1, keepdim=True)
        return (alpha.clamp(-1.0, 1.0) + 1.0) / 2.0


def _read_json(path):
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)


def _filtered_kwargs(cls, config, overrides=None):
    """只保留 cls.__init__ 认的字段：config.json 里有
    _class_name/_diffusers_version 和 SDMatte 自己的附加字段
    （bbox_time_embed_dim 等），标准类不认的直接丢掉。"""
    params = inspect.signature(cls.__init__).parameters
    kwargs = {k: v for k, v in dict(config).items() if k in params}
    if overrides:
        kwargs.update(overrides)
    return kwargs


def _shape_of(state, key):
    tensor = state.get(key)
    if tensor is None:
        raise RuntimeError(
            "SDMatte checkpoint 里缺关键权重 %s，文件可能不是"
            "SDMatte/SDMatte+ 的 .pth，或者下载不完整。" % key)
    return tuple(tensor.shape)


def build_sdmatte(config_dir, state, half_unet_text=True):
    """按本地 config 目录 + checkpoint state_dict 构建模型并加载。

    config_dir 下要有 text_encoder/vae/unet 的 config.json
    （只有 config、没有权重文件，权重全在 .pth 里）。
    附加层（aux_conv_in/point_embedding/bbox_embedding）的维度
    直接从 checkpoint 的权重形状读，不猜 config 里的附加字段。
    返回 (model, missing, unexpected)。
    """
    try:
        from diffusers import AutoencoderKL, UNet2DConditionModel
        from diffusers.models.embeddings import Timesteps, TimestepEmbedding
    except ImportError as e:
        raise RuntimeError(
            "SDMatte 需要 diffusers（和 accelerate），当前环境没装：%s\n"
            "装法：pip install diffusers accelerate（装进 MatteBox 的 "
            "Python 环境）。" % e)
    try:
        from transformers import CLIPTextConfig, CLIPTextModel
    except ImportError as e:
        raise RuntimeError(
            "SDMatte 需要 transformers，当前环境没装：%s" % e)

    for sub in ("text_encoder", "vae", "unet"):
        path = os.path.join(config_dir, sub, "config.json")
        if not os.path.isfile(path):
            raise RuntimeError(
                "SDMatte 配置文件找不到：%s\n权重 .pth 同目录下应该有 "
                "scheduler/text_encoder/tokenizer/unet/vae 五个配置"
                "文件夹，检查 models\\SDMatte 是否完整。" % path)
    text_config = CLIPTextConfig.from_pretrained(
        os.path.join(config_dir, "text_encoder"), local_files_only=True)
    vae_config = _read_json(os.path.join(config_dir, "vae", "config.json"))
    unet_config = _read_json(os.path.join(config_dir, "unet", "config.json"))

    conv_in_shape = _shape_of(state, "unet.conv_in.weight")
    aux_shape = _shape_of(state, "unet.aux_conv_in.weight")
    point_shape = _shape_of(state, "unet.point_embedding.linear_1.weight")
    bbox_shape = _shape_of(state, "unet.bbox_embedding.linear_1.weight")
    if bbox_shape[1] % 4 != 0:
        raise RuntimeError(
            "SDMatte bbox_embedding 输入维 %d 不是 4 的倍数，"
            "checkpoint 结构对不上。" % bbox_shape[1])

    # UNet/文本编码器在 CUDA 上用 fp16 构建：随机初始化后立刻被
    # checkpoint 覆盖，fp16 建省一半内存和时间；VAE 保持 fp32
    # （SD 的 VAE 用 fp16 解码偶尔溢出出 NaN，fp32 只多 160MB）。
    default_dtype = torch.get_default_dtype()
    try:
        if half_unet_text:
            torch.set_default_dtype(torch.float16)
        text_encoder = CLIPTextModel(text_config)
        unet = UNet2DConditionModel(**_filtered_kwargs(
            UNet2DConditionModel, unet_config,
            overrides={"in_channels": conv_in_shape[1]}))
        unet.aux_conv_in = nn.Conv2d(
            aux_shape[1], aux_shape[0], kernel_size=3, padding=1)
        unet.point_embedding = TimestepEmbedding(
            point_shape[1], point_shape[0])
        unet.bbox_embedding = TimestepEmbedding(
            bbox_shape[1], bbox_shape[0])
        # 坐标 embedding：4 个坐标各映射到 bbox 输入维/4 再拼起来。
        # flip_sin_to_cos/freq_shift 跟 unet config 的时间 embedding 一致。
        unet.bbox_time_proj = Timesteps(
            bbox_shape[1] // 4,
            bool(unet_config.get("flip_sin_to_cos", True)),
            int(unet_config.get("freq_shift", 0)))
    finally:
        torch.set_default_dtype(default_dtype)
    vae = AutoencoderKL(**_filtered_kwargs(AutoencoderKL, vae_config))

    model = SDMatteModel(text_encoder, vae, unet)
    incompatible = model.load_state_dict(state, strict=False)
    return model, list(incompatible.missing_keys), \
        list(incompatible.unexpected_keys)

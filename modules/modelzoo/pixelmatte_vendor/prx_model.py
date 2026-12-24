# -*- coding: utf-8 -*-
"""PixelMatte PRX-7B 推理结构（本地适配版）。

结构与参数名按官方 White-YC/pixelmatte 的 PRX 路径实现，权重键名必须
与 model.safetensors 一致：model.img_in / time_in / txt_in /
resolution_embedder / blocks / final_layer / cond_seg / layer_shift，
以及 refiner.stem / c1 / c2 / head。只保留 PRX-7B 需要的部分，
不带 HiDream-8B 的 third_party 代码（LayerShift 从 hidream.py 里
单独抽出来，它本身与骨干无关）。

与官方的差异（都是为了在 RTX 5060 Ti 16GB + Python 3.10 +
torch 2.9 上跑得动，数学等价）：
- Block 的 MLP、RMSNorm、RoPE、FinalLayer 按 token 分块计算，
  降低激活峰值显存；分块只切 token 维，每 token 的计算不变。
- HighPassRefiner 提供分块（tile）推理：残差网络按带 halo 的
  小块算，高斯去均值在全图 1 通道上算，结果与整图推理一致
  （halo >= 感受野半径时严格一致，贴边块不额外填充，
  与官方卷积的零填充口径一致）。
- 不联网下载：权重由 pixelmatte.py 从本地目录加载。

官方代码 Apache-2.0，见同目录 NOTICE.md。
Python 3.10 兼容性：本文件只用 torch>=2.0 的 API
（scaled_dot_product_attention、meta device、load_state_dict
assign=True 在 pixelmatte.py 里用），没有 3.11+ 语法。
"""
from __future__ import annotations

import math

import torch
import torch.nn as nn
import torch.nn.functional as F

# matte / image / trimap 三段 token，共用同一套 2D 旋转位置。
NUM_SEGMENTS = 3
# 分块大小（token 数）：只影响激活峰值，不影响结果。
_CHUNK = 4096


class LayerShift(nn.Module):
    """每层一个可学习向量，加到「碰到 trimap 未知区」的 matte token 上。

    官方放在 hidream.py 里，PRX 路径也用它；这里单独抽出，
    免得为了一个参数把整个 HiDream/Qwen3-VL 代码带进来。
    """

    def __init__(self, depth, dim):
        super().__init__()
        self.shift = nn.Parameter(torch.zeros(depth, dim))

    @staticmethod
    def token_mask(trimap, patch_size):
        """trimap [B,1,H,W]（-1 背景 / 0 未知 / 1 前景）
        -> [B, token数, 1]，patch 里只要有一个未知像素就是 1。"""
        unknown = (trimap.float().abs() < 0.9).float()
        return (F.avg_pool2d(unknown, patch_size) > 0).flatten(1).unsqueeze(-1)


def _timestep_embedding(t, dim, max_period=10000.0, scale=1.0):
    half = dim // 2
    freqs = torch.exp(
        -math.log(max_period)
        * torch.arange(0, half, dtype=torch.float32, device=t.device) / half)
    emb = scale * t[:, None].float() * freqs[None, :]
    return torch.cat([torch.cos(emb), torch.sin(emb)], dim=-1)


def _rope_table(ids, axes_dim, theta):
    """ids [L, 轴数] -> 旋转矩阵 [1,1,L,sum(axes_dim)/2,2,2]（float32）。"""
    parts = []
    for i, d in enumerate(axes_dim):
        omega = 1.0 / (theta ** (
            torch.arange(0, d, 2, dtype=torch.float64, device=ids.device) / d))
        ang = ids[:, i].to(torch.float64)[:, None] * omega[None, :]
        rot = torch.stack(
            [torch.cos(ang), -torch.sin(ang),
             torch.sin(ang), torch.cos(ang)], dim=-1)
        parts.append(rot.reshape(*rot.shape[:-1], 2, 2).float())
    return torch.cat(parts, dim=-3)[None, None]


def _apply_rope(x, freqs):
    """x [B,heads,L,head_dim]，freqs [1,1,L,head_dim/2,2,2]。
    按 L 分块，免得 float32 中间量整段驻留显存。"""
    if x.shape[2] <= _CHUNK:
        pairs = x.float().reshape(*x.shape[:-1], -1, 1, 2)
        out = freqs[..., 0] * pairs[..., 0] + freqs[..., 1] * pairs[..., 1]
        return out.reshape(*x.shape).type_as(x)
    outs = []
    for start in range(0, x.shape[2], _CHUNK):
        outs.append(_apply_rope(
            x[:, :, start:start + _CHUNK],
            freqs[:, :, start:start + _CHUNK]))
    return torch.cat(outs, dim=2)


def _img2seq(img, p):
    b, c, h, w = img.shape
    return (img.reshape(b, c, h // p, p, w // p, p)
            .permute(0, 2, 4, 1, 3, 5).reshape(b, -1, c * p * p))


def _seq2img(seq, p, h, w):
    b, _, d = seq.shape
    c = d // (p * p)
    return (seq.reshape(b, h // p, w // p, c, p, p)
            .permute(0, 3, 1, 4, 2, 5).reshape(b, c, h, w))


class _RMSNorm(nn.Module):
    def __init__(self, dim, eps=1e-6):
        super().__init__()
        self.eps = eps
        self.weight = nn.Parameter(torch.ones(dim))

    def forward(self, x):
        # 统计量在 float32 里算（与官方一致），按行分块降峰值。
        shape = x.shape
        flat = x.reshape(-1, shape[-1])
        if flat.shape[0] <= _CHUNK:
            normed = flat * torch.rsqrt(
                flat.float().pow(2).mean(-1, keepdim=True) + self.eps)
            if self.weight.dtype in (torch.float16, torch.bfloat16):
                normed = normed.to(self.weight.dtype)
            return (normed * self.weight).reshape(shape)
        outs = [self.forward(flat[i:i + _CHUNK])
                for i in range(0, flat.shape[0], _CHUNK)]
        return torch.cat(outs, dim=0).reshape(shape)


class _MLPEmbedder(nn.Module):
    def __init__(self, in_dim, hidden):
        super().__init__()
        self.in_layer = nn.Linear(in_dim, hidden)
        self.silu = nn.SiLU()
        self.out_layer = nn.Linear(hidden, hidden)

    def forward(self, x):
        return self.out_layer(self.silu(self.in_layer(x)))


class _ResolutionEmbedder(nn.Module):
    def __init__(self, hidden, max_period):
        super().__init__()
        self.max_period = max_period
        self.mlp = _MLPEmbedder(256, hidden)

    def forward(self, h, w, dtype):
        emb = torch.cat([
            _timestep_embedding(h, 128, self.max_period),
            _timestep_embedding(w, 128, self.max_period)], dim=-1)
        return self.mlp(emb.to(dtype))


class _Attention(nn.Module):
    """图像 token 对 [文本 token, 图像 token] 做注意力；
    RoPE 只加在图像 token 上。参数名与官方/diffusers PRX 一致。"""

    def __init__(self, dim, heads):
        super().__init__()
        self.heads = heads
        self.head_dim = dim // heads
        self.img_qkv_proj = nn.Linear(dim, dim * 3, bias=False)
        self.norm_q = _RMSNorm(self.head_dim)
        self.norm_k = _RMSNorm(self.head_dim)
        self.txt_kv_proj = nn.Linear(dim, dim * 2, bias=False)
        self.norm_added_k = _RMSNorm(self.head_dim)
        self.to_out = nn.ModuleList(
            [nn.Linear(dim, dim, bias=False), nn.Dropout(0.0)])

    def forward(self, x, txt, rope):
        b, length, _ = x.shape
        qkv = self.img_qkv_proj(x).reshape(
            b, length, 3, self.heads, self.head_dim).permute(2, 0, 3, 1, 4)
        q, k, v = qkv[0], qkv[1], qkv[2]
        q = _apply_rope(self.norm_q(q), rope)
        k = _apply_rope(self.norm_k(k), rope)
        txt_kv = self.txt_kv_proj(txt).reshape(
            b, txt.shape[1], 2, self.heads, self.head_dim).permute(2, 0, 3, 1, 4)
        txt_k = self.norm_added_k(txt_kv[0])
        txt_v = txt_kv[1]
        k = torch.cat([txt_k.to(k.dtype), k], dim=2)
        v = torch.cat([txt_v.to(v.dtype), v], dim=2)
        out = F.scaled_dot_product_attention(q.to(v.dtype), k.to(v.dtype), v)
        out = out.transpose(1, 2).reshape(b, length, self.heads * self.head_dim)
        return self.to_out[0](out)


class _Modulation(nn.Module):
    def __init__(self, dim):
        super().__init__()
        self.lin = nn.Linear(dim, 6 * dim)

    def forward(self, vec):
        parts = self.lin(F.silu(vec))[:, None, :].chunk(6, dim=-1)
        return parts[:3], parts[3:]


class _Block(nn.Module):
    def __init__(self, dim, heads, mlp_ratio):
        super().__init__()
        hidden = int(dim * mlp_ratio)
        self.img_pre_norm = nn.LayerNorm(dim, elementwise_affine=False, eps=1e-6)
        self.attention = _Attention(dim, heads)
        self.post_attention_layernorm = nn.LayerNorm(
            dim, elementwise_affine=False, eps=1e-6)
        self.gate_proj = nn.Linear(dim, hidden, bias=False)
        self.up_proj = nn.Linear(dim, hidden, bias=False)
        self.down_proj = nn.Linear(hidden, dim, bias=False)
        self.mlp_act = nn.GELU(approximate="tanh")
        self.modulation = _Modulation(dim)

    def _mlp(self, h):
        # MLP 中间维是 token 数的显存大头（12544 维），按 token 分块。
        if h.shape[1] <= _CHUNK:
            return self.down_proj(
                self.mlp_act(self.gate_proj(h)) * self.up_proj(h))
        outs = []
        for start in range(0, h.shape[1], _CHUNK):
            part = h[:, start:start + _CHUNK]
            outs.append(self.down_proj(
                self.mlp_act(self.gate_proj(part)) * self.up_proj(part)))
        return torch.cat(outs, dim=1)

    def forward(self, x, txt, vec, rope, shift=None):
        """shift [B,n,dim] 或 None：加到前 n 个 token（matte 段）的
        MLP 输入上（LayerShift）。"""
        (a_shift, a_scale, a_gate), (m_shift, m_scale, m_gate) = \
            self.modulation(vec)
        x = x + a_gate * self.attention(
            (1 + a_scale) * self.img_pre_norm(x) + a_shift, txt, rope)
        h = (1 + m_scale) * self.post_attention_layernorm(x) + m_shift
        if shift is not None:
            n = shift.shape[1]
            h = torch.cat([h[:, :n] + shift, h[:, n:]], dim=1)
        return x + m_gate * self._mlp(h)


class _FinalLayer(nn.Module):
    def __init__(self, dim, out_dim):
        super().__init__()
        self.norm_final = nn.LayerNorm(dim, elementwise_affine=False, eps=1e-6)
        self.linear = nn.Linear(dim, out_dim)
        self.adaLN_modulation = nn.Sequential(nn.SiLU(), nn.Linear(dim, 2 * dim))

    def forward(self, x, vec):
        shift, scale = self.adaLN_modulation(vec).chunk(2, dim=1)
        if x.shape[1] <= _CHUNK:
            return self.linear(
                (1 + scale[:, None, :]) * self.norm_final(x) + shift[:, None, :])
        outs = []
        for start in range(0, x.shape[1], _CHUNK):
            part = x[:, start:start + _CHUNK]
            outs.append(self.linear(
                (1 + scale[:, None, :]) * self.norm_final(part)
                + shift[:, None, :]))
        return torch.cat(outs, dim=1)


class PRXMatting(nn.Module):
    """PRX 骨干的抠像版：token 序列 [噪声 matte][原图][trimap]，
    三段共用 2D RoPE 位置，条件段（原图+trimap）加一个可学习段向量；
    文本条件是 checkpoint 里存好的固定 prompt 特征，不需要文本编码器；
    直接预测干净 matte（x-prediction），取第一段 token。"""

    def __init__(self, in_channels=3, patch_size=16, context_in_dim=2048,
                 hidden_size=3584, mlp_ratio=3.5, num_heads=28, depth=24,
                 axes_dim=(64, 64), theta=10000, time_factor=1000.0,
                 time_max_period=10000, bottleneck_size=768, **_ignored):
        super().__init__()
        self.patch_size = patch_size
        self.hidden_size = hidden_size
        self.axes_dim = list(axes_dim)
        self.theta = theta
        self.time_factor = time_factor
        self.time_max_period = time_max_period
        patch_dim = in_channels * patch_size ** 2
        self.img_in = nn.Sequential(
            nn.Linear(patch_dim, bottleneck_size),
            nn.Linear(bottleneck_size, hidden_size))
        self.time_in = _MLPEmbedder(256, hidden_size)
        self.txt_in = nn.Linear(context_in_dim, hidden_size)
        self.resolution_embedder = _ResolutionEmbedder(
            hidden_size, time_max_period)
        self.blocks = nn.ModuleList(
            _Block(hidden_size, num_heads, mlp_ratio) for _ in range(depth))
        self.final_layer = _FinalLayer(hidden_size, patch_dim)
        self.cond_seg = nn.Parameter(torch.zeros(hidden_size))
        self.layer_shift = LayerShift(depth, hidden_size)
        self._rope_cache = {}

    def _positions(self, rows, cols, device):
        key = (rows, cols, str(device))
        if key not in self._rope_cache:
            # 同尺寸帧复用；只留最近一种尺寸，免得缓存涨显存。
            self._rope_cache.clear()
            ids = torch.zeros(rows, cols, 2, device=device)
            ids[..., 0] = torch.arange(rows, device=device)[:, None]
            ids[..., 1] = torch.arange(cols, device=device)[None, :]
            self._rope_cache[key] = _rope_table(
                torch.cat([ids.reshape(-1, 2)] * NUM_SEGMENTS, dim=0),
                self.axes_dim, self.theta)
        return self._rope_cache[key]

    def forward(self, x, image, trimap, prompt_embeds,
                sigma=1.0, layer_shift=True):
        """x [B,3,H,W] 噪声 matte；image [B,3,H,W]、trimap [B,1,H,W]
        都在 [-1,1]；prompt_embeds [1,T,context_in_dim]。
        返回预测的干净 matte [B,3,H,W]，范围约 [-1,1]。"""
        b, c, h, w = x.shape
        p = self.patch_size
        if c != 3 or h % p != 0 or w % p != 0:
            raise RuntimeError(
                "PixelMatte 网络输入高宽必须是 patch 大小 %d 的倍数，"
                "收到的是 %dx%d。" % (p, w, h))
        rows, cols = h // p, w // p
        n = rows * cols
        tokens = self.img_in(torch.cat([
            _img2seq(x, p),
            _img2seq(image, p),
            _img2seq(trimap.expand(-1, 3, -1, -1), p)], dim=1))
        # 条件段加段向量；原地加省一份整段拷贝（推理模式下安全）。
        tokens[:, n:] = tokens[:, n:] + self.cond_seg.to(tokens.dtype)
        txt = self.txt_in(
            prompt_embeds.to(tokens.dtype).expand(b, -1, -1))
        sigma_t = torch.full((b,), float(sigma), device=x.device)
        vec = self.time_in(_timestep_embedding(
            sigma_t, 256, self.time_max_period,
            self.time_factor).to(tokens.dtype))
        size_t = lambda v: torch.full((b,), float(v), device=x.device)
        vec = vec + self.resolution_embedder(size_t(h), size_t(w), vec.dtype)
        rope = self._positions(rows, cols, x.device)
        mask = (LayerShift.token_mask(trimap, p).to(tokens.dtype)
                if layer_shift else None)
        for index, block in enumerate(self.blocks):
            shift = (None if mask is None else
                     self.layer_shift.shift[index].to(tokens.dtype) * mask)
            tokens = block(tokens, txt, vec, rope, shift)
        return _seq2img(self.final_layer(tokens[:, :n], vec), p, h, w)


def build_prx_matting(backbone_config):
    """在 meta device 上建空结构，之后用
    load_state_dict(..., assign=True) 把 bf16 权重直接填进去，
    不先随机初始化一份 7B 参数。"""
    with torch.device("meta"):
        return PRXMatting(**dict(backbone_config or {}))


def _gaussian_kernel(sigma):
    radius = int(math.ceil(3 * sigma))
    u = torch.arange(-radius, radius + 1, dtype=torch.float32)
    kernel = torch.exp(-u ** 2 / (2 * sigma ** 2))
    return kernel / kernel.sum()


class HighPassRefiner(nn.Module):
    """全分辨率细节修正小网络：从（原图, trimap 符号, 粗 alpha）
    预测残差，再减去未知区内的高斯局部均值，只改细于高斯窗的
    细节，不动粗 matte 的整体走向。"""

    def __init__(self, channels=96, dilations=(1, 2, 4, 8, 1, 2, 4, 8),
                 sigma=24.0, amplitude=0.5):
        super().__init__()
        self.dilations = tuple(int(d) for d in dilations)
        self.stem = nn.Conv2d(5, channels, 3, padding=1)
        self.c1 = nn.ModuleList(
            nn.Conv2d(channels, channels, 3, padding=d, dilation=d)
            for d in self.dilations)
        self.c2 = nn.ModuleList(
            nn.Conv2d(channels, channels, 3, padding=1)
            for _ in self.dilations)
        self.head = nn.Conv2d(channels, 1, 3, padding=1)
        self.amplitude = float(amplitude)
        self.register_buffer(
            "kernel", _gaussian_kernel(float(sigma)), persistent=False)

    @property
    def receptive_radius(self):
        # stem(1) + 每对 c1(dilation=d)/c2 各扩 d/1 + head(1)
        return 2 + sum(d + 1 for d in self.dilations)

    def _blur(self, x):
        r = self.kernel.numel() // 2
        kernel = self.kernel.to(dtype=x.dtype)
        x = F.conv2d(x, kernel.view(1, 1, 1, -1), padding=(0, r))
        return F.conv2d(x, kernel.view(1, 1, -1, 1), padding=(r, 0))

    def residual(self, image, trimap_sign, alpha):
        h = self.stem(torch.cat(
            [image, trimap_sign, alpha * 2 - 1], dim=1).contiguous(
                memory_format=torch.channels_last))
        for c1, c2 in zip(self.c1, self.c2):
            h = h + c2(F.gelu(c1(F.gelu(h))))
        return self.amplitude * torch.tanh(self.head(F.gelu(h)))

    def _combine(self, trimap_sign, alpha, residual):
        unknown = (trimap_sign == 0).to(alpha.dtype)
        corrected = residual - self._blur(unknown * residual) / \
            self._blur(unknown).clamp_min(1e-3)
        return (alpha + unknown * corrected).clamp(0, 1)

    def forward(self, image, trimap_sign, alpha):
        """image [B,3,H,W] 在 [-1,1]；trimap_sign [B,1,H,W]
        取 -1 背景 / 0 未知 / 1 前景；alpha [B,1,H,W] 在 [0,1]。"""
        return self._combine(
            trimap_sign, alpha, self.residual(image, trimap_sign, alpha))

    def forward_tiled(self, image, trimap_sign, alpha, tile=384):
        """与 forward 等价的分块版：残差网络按 tile+halo 分块算，
        高斯去均值在全图 1 通道上算（便宜）。全分辨率整图跑
        96 通道卷积的激活在 1080p 下接近 GB 级，骨干权重已经
        占了约 14GB，必须分块。"""
        _, _, h, w = image.shape
        if h <= tile and w <= tile:
            return self.forward(image, trimap_sign, alpha)
        halo = max(64, self.receptive_radius + 8)
        residual = torch.empty_like(alpha)
        for y0 in range(0, h, tile):
            for x0 in range(0, w, tile):
                y1, x1 = min(h, y0 + tile), min(w, x0 + tile)
                # 贴边块的取样边缘就是图像边缘，卷积零填充口径
                # 与整图一致；内侧靠 halo 保证核心区不受填充影响。
                sy0, sx0 = max(0, y0 - halo), max(0, x0 - halo)
                sy1, sx1 = min(h, y1 + halo), min(w, x1 + halo)
                part = self.residual(
                    image[:, :, sy0:sy1, sx0:sx1].contiguous(
                        memory_format=torch.channels_last),
                    trimap_sign[:, :, sy0:sy1, sx0:sx1],
                    alpha[:, :, sy0:sy1, sx0:sx1])
                residual[:, :, y0:y1, x0:x1] = part[
                    :, :, y0 - sy0:y1 - sy0, x0 - sx0:x1 - sx0]
        return self._combine(trimap_sign, alpha, residual)

# -*- coding: utf-8 -*-
"""真 FP8 W8A8 Linear（torch._scaled_mm，Blackwell FP8 Tensor Core）。

2026-12-22 实测：RTX 5060 Ti (sm120) + torch 2.9.1 的 _scaled_mm
不支持 rowwise（逐 token/逐通道）scale，只支持 tensorwise。
故实现为 tensorwise + M 分块：权重整层一个 scale（float8_e4m3fn），
激活按 1024 行分块、每块动态 amax scale，逐块 _scaled_mm。
分块对随机+离群激活的相对误差与整层 tensorwise 基本一致
（误差由 e4m3 尾数主导，约 3.8%），分块主要为速度
（真实层形状 GEMM 约为 bf16 的 1.3-1.45 倍，含激活量化开销）。
不是反量化回 bf16 再 matmul。
M 补齐到 128 的倍数（modulation 的 M=1、txt_kv 的 M=19 也走 FP8）；
K/N 需为 16 的倍数（PixelMatte 各层均满足）。
自检 selftest() 在量化前跑小 GEMM 与 bf16 对照，失败直接抛错，
不静默退回反量化实现。
"""
import torch
import torch.nn as nn
import torch.nn.functional as F

_E4M3_MAX = 448.0
_M_PAD = 128
_M_CHUNK = 1024


class FP8Linear(nn.Module):
    def __init__(self, src):
        super().__init__()
        w = src.weight.data
        n, k = w.shape
        if k % 16 or n % 16:
            raise RuntimeError(
                "FP8Linear 只接 K/N 为 16 倍数的层，收到 %dx%d" % (n, k))
        amax = w.abs().amax().float()
        scale = (amax / _E4M3_MAX).clamp(min=1e-12)
        inv = (_E4M3_MAX / amax.clamp(min=1e-4)).to(torch.bfloat16)
        q = (w.to(torch.bfloat16) * inv).to(torch.float8_e4m3fn)
        self.register_buffer("qweight", q.contiguous())
        self.register_buffer("weight_scale",
                             scale.reshape(1).contiguous())
        if src.bias is not None:
            self.register_buffer(
                "bias", src.bias.data.to(torch.bfloat16).contiguous())
        else:
            self.register_buffer("bias", None)
        self.in_features = k
        self.out_features = n

    @classmethod
    def from_quantized(cls, qweight, weight_scale, bias=None):
        """从落盘 FP8 权重直接构造（不反量化）。weight_scale 为
        整层 tensorwise scale（shape [1] 或标量）。"""
        obj = cls.__new__(cls)
        nn.Module.__init__(obj)
        obj.register_buffer("qweight", qweight.contiguous())
        obj.register_buffer(
            "weight_scale",
            weight_scale.float().reshape(1).contiguous())
        if bias is not None:
            obj.register_buffer(
                "bias", bias.to(torch.bfloat16).contiguous())
        else:
            obj.register_buffer("bias", None)
        obj.out_features, obj.in_features = qweight.shape
        return obj

    def forward(self, x):
        shape = x.shape
        x2 = x.reshape(-1, shape[-1])
        if x2.dtype != torch.bfloat16:
            x2 = x2.to(torch.bfloat16)
        x2 = x2.contiguous()
        m = x2.shape[0]
        outs = []
        for s in range(0, m, _M_CHUNK):
            xc = x2[s:s + _M_CHUNK]
            mc = xc.shape[0]
            amax = xc.abs().max().float()
            scale_a = (amax / _E4M3_MAX).clamp(min=1e-12).reshape(1)
            inv = (_E4M3_MAX / amax.clamp(min=1e-4)).to(torch.bfloat16)
            x_q = (xc * inv).to(torch.float8_e4m3fn)
            m_pad = max(_M_PAD, (mc + _M_PAD - 1) // _M_PAD * _M_PAD)
            if m_pad != mc:
                x_q = F.pad(x_q, (0, 0, 0, m_pad - mc))
            out = torch._scaled_mm(
                x_q, self.qweight.t(), scale_a=scale_a,
                scale_b=self.weight_scale, out_dtype=torch.bfloat16)
            outs.append(out[:mc] if m_pad != mc else out)
        out = outs[0] if len(outs) == 1 else torch.cat(outs, dim=0)
        if self.bias is not None:
            out = out + self.bias
        return out.reshape(shape[:-1] + (self.out_features,))


def selftest(device="cuda"):
    """小 GEMM 对照 bf16；返回 True。失败抛 RuntimeError。"""
    if not torch.cuda.is_available():
        raise RuntimeError("FP8 需要 CUDA 显卡，当前环境没有。")
    torch.manual_seed(0)
    for (m, k, n) in [(128, 3584, 10752), (19, 3584, 7168),
                      (1, 3584, 21504), (8640, 12544, 3584)]:
        lin = nn.Linear(k, n, bias=True, device=device,
                        dtype=torch.bfloat16)
        with torch.no_grad():
            lin.weight.mul_(0.02)
            lin.bias.mul_(0.02)
        x = torch.randn(m, k, device=device, dtype=torch.bfloat16)
        ref = F.linear(x, lin.weight, lin.bias)
        fp8 = FP8Linear(lin)
        got = fp8(x)
        rel = ((got.float() - ref.float()).norm()
               / ref.float().norm().clamp(min=1e-6)).item()
        if not torch.isfinite(got).all() or rel > 0.05:
            raise RuntimeError(
                "FP8 自检失败（M=%d K=%d N=%d 相对误差 %.4f），"
                "这张卡/torch 版本的 _scaled_mm 不可用，"
                "请把 PixelMatte 精度档切到 bf16。" % (m, k, n, rel))
    return True


def quantize_fp8(model, skip_blocks=None, min_params=1_000_000):
    """把 Transformer block 里的 Linear 换成 FP8Linear。

    只动名字含 blocks. 且参数量 >= min_params 的层（PRX-7B 每 block
    img_qkv/txt_kv/to_out/gate/up/down/modulation 共 7 层）。
    patch embed、txt_in、time/resolution embedder、final_layer、norm、
    LayerShift、Refiner 保持原精度。
    skip_blocks=None（默认）时自动保留首尾两个 block 为 bf16：
    2026-12-22 fat_mis f20 实测，全量化 alpha 差分 MAE 9.1e-4、
    7779 像素差 >0.1（发梢绿边变硬）；保留首尾后 MAE 6.7e-5、
    >0.1 像素 0，接近 int8 的无损水平，显存只多约 0.6GB。
    返回 (层数, 省MB)。
    """
    if skip_blocks is None:
        idx = set()
        for name, _ in model.named_modules():
            parts = name.split(".")
            for marker in ("blocks", "layers"):
                if marker in parts:
                    try:
                        idx.add(int(parts[parts.index(marker) + 1]))
                    except (ValueError, IndexError):
                        pass
        skip = {min(idx), max(idx)} if idx else set()
    else:
        skip = set(skip_blocks)
    # 先收集 (父模块, 属性名) 目标，不持有旧 Linear 本身：
    # 若把 named_modules() 列表化，旧 bf16 权重在量化全程不释放，
    # 峰值 bf16+fp8 约 21GB > 16GB 显存，Windows 分页后量化与
    # 随后推理都慢数倍（2026-12-22 实测量化 21s、forward 分钟级）。
    targets = []
    for parent_name, parent in model.named_modules():
        for name, child in parent.named_children():
            full = (parent_name + "." + name) if parent_name else name
            if not isinstance(child, nn.Linear):
                continue
            if "blocks." not in full and "layers." not in full:
                continue
            if child.weight.numel() < min_params:
                continue
            parts = full.split(".")
            blk = -1
            for marker in ("blocks", "layers"):
                if marker in parts:
                    try:
                        blk = int(parts[parts.index(marker) + 1])
                    except (ValueError, IndexError):
                        pass
                    break
            if blk in skip:
                continue
            targets.append((parent, name))
    count, saved = 0, 0
    for parent, name in targets:
        child = getattr(parent, name)
        saved += child.weight.numel()  # bf16 2B -> fp8 1B
        new = FP8Linear(child)
        setattr(parent, name, new)
        del child, new
        count += 1
    return count, saved / 1e6

# -*- coding: utf-8 -*-
"""RVM + BackgroundMattingV2 runner（MatteBox modelzoo）。

接口：run(payload) -> {"fg": [...], "alpha": [...]}
  payload:
    model_id: 'rvm_mobilenetv3' | 'bmv2_mobilenetv2' | 'bmv2_resnet50'
              （'auto_rvm' 作为 rvm_mobilenetv3 的别名接受）
    model_path: 权重 .pth 绝对路径
    image_files: [帧 PNG, ...]（按序，RVM 时序状态逐帧传递）
    background_files: [空背景 plate 帧, ...] 或 []。
              BMV2 必需：单帧广播到全序列，或与 image_files 等长逐帧配对；
              RVM 不需要（给了也忽略）。
    mask_files: 忽略（两个模型都不吃粗蒙版/trimap）。
    out_dir: 输出目录，写 fg_%04d.png（RGB straight 前景）+
             alpha_%04d.png（灰度 alpha），序号从 0000 起。
    params: 可选 dict：
              downsample_ratio（RVM，默认 0.25，0<ratio<=1）
              backbone_scale（BMV2，默认 0.25，0<scale<=0.5）
              refine_mode（BMV2，默认 'sampling'；'thresholding'/'full'）
              refine_sample_pixels（BMV2 sampling，默认 80000）
              refine_threshold（BMV2 thresholding，默认 0.1）
              device（可选 'cuda'/'cpu'，默认有 CUDA 用 CUDA）
  进度打 stderr；失败抛中文 RuntimeError。

网络定义出处与许可证：
  - RVM: PeterL1n/RobustVideoMatting（https://github.com/PeterL1n/RobustVideoMatting），
    GPL-3.0。本文件按其 model/ 下 mobilenetv3.py / lraspp.py / decoder.py /
    deep_guided_filter.py / fast_guided_filter.py / model.py 重写适配，
    模块命名与官方一致以便 state_dict strict=True 对齐。
    注意：官方 mobilenetv3 变体 backbone 是 MobileNetV3-Large 结构的
    自定义配置（features 0..16，末层 960 通道），不是 torchvision 的
    mobilenet_v3_small。rvm_mobilenetv3.pth 共 380 个 tensor，与
    Large 编码器(308) + LRASPP(7) + RecurrentDecoder(46) +
    project_mat/seg(4) + DeepGuidedFilterRefiner(15) 逐项吻合。
  - BMV2: PeterL1n/BackgroundMattingV2
    （https://github.com/PeterL1n/BackgroundMattingV2），MIT License，
    Copyright (c) 2020 University of Washington。本文件按其 model/ 下
    mobilenet.py / resnet.py / decoder.py / refiner.py / model.py 重写适配；
    ASPP 直接用 torchvision 的实现（官方同样如此），保证键名对齐。

与官方的适配差异（不改变权重结构与数学口径）：
  - 只保留单帧 4D 前向（去掉官方 5D 时间序列分支）；RVM 的 recurrent
    state 由本 runner 逐帧传递，等价于官方 seq_chunk=1。
  - BMV2 refiner 只保留官方默认的 unfold 裁 patch + scatter_nd 回填
    （roi_align/gather 分支不带）。
  - BMV2 官方要求 H、W 能被 4 整除；这里对不整除的帧做 replicate
    填充到 4 的倍数、输出再裁回原尺寸，官方会直接 assert 失败。
  - BMV2 权重若不含 refiner.*（MattingBase 权重），按无 refiner 结构
    strict 加载并在全分辨率跑 base；含 refiner.* 则按 MattingRefine。
    RVM 同理：含 refiner.box_filter.weight 用 deep guided filter，
    否则用无参数的 fast guided filter。两种情况都 strict=True。

预处理/后处理口径（按官方 inference 代码确认）：
  - 两者输入都是 RGB、0~1 float（官方 ToTensor，无外部归一化）。
  - RVM 编码器内部对输入做 ImageNet mean/std 归一化
    （mean=[0.485,0.456,0.406], std=[0.229,0.224,0.225]），
    decoder 的 src 跳连与 refiner 用的是未归一化的 0~1 原图。
    输出 fgr = clamp(残差 + src, 0, 1)，pha = clamp(pha, 0, 1)，
    fgr 是 straight 前景（不预乘 alpha）。
  - BMV2 全程不归一化：src 与 bgr 各 0~1，沿通道拼成 6 通道进
    backbone（首层卷积 6 通道）。pha = clamp(pha,0,1)，
    fgr = clamp(残差 + src, 0, 1)，straight 前景。
"""
from __future__ import annotations

import os
import sys

try:
    import numpy as np
    import torch
    from torch import nn
    from torch.nn import functional as F
    from PIL import Image
    from torchvision.models.mobilenetv2 import MobileNetV2
    from torchvision.models.mobilenetv3 import InvertedResidualConfig, MobileNetV3
    from torchvision.models.resnet import Bottleneck, ResNet
    from torchvision.models.segmentation.deeplabv3 import ASPP
    from torchvision.transforms.functional import normalize as _tv_normalize
except Exception as _exc:  # pragma: no cover - 环境缺失时给中文报错
    raise RuntimeError(
        "RVM/BMV2 runner 依赖导入失败（需要 torch/torchvision/numpy/pillow）：%s" % _exc
    ) from _exc


def _log(msg):
    print(msg, file=sys.stderr, flush=True)


# =====================================================================
# RVM（RobustVideoMatting，GPL-3.0）—— 按官方 model/ 重写，单帧 4D 版
# =====================================================================

class _RvmMobileNetV3Encoder(MobileNetV3):
    """官方 MobileNetV3LargeEncoder：Large 配置，去掉 avgpool/classifier，
    返回 1/2、1/4、1/8、1/32 四级特征（16/24/40/960 通道）。"""

    def __init__(self):
        super().__init__(
            inverted_residual_setting=[
                InvertedResidualConfig(16, 3, 16, 16, False, "RE", 1, 1, 1),
                InvertedResidualConfig(16, 3, 64, 24, False, "RE", 2, 1, 1),    # f1 前
                InvertedResidualConfig(24, 3, 72, 24, False, "RE", 1, 1, 1),
                InvertedResidualConfig(24, 5, 72, 40, True, "RE", 2, 1, 1),     # f2 前
                InvertedResidualConfig(40, 5, 120, 40, True, "RE", 1, 1, 1),
                InvertedResidualConfig(40, 5, 120, 40, True, "RE", 1, 1, 1),
                InvertedResidualConfig(40, 3, 240, 80, False, "HS", 2, 1, 1),   # f3 前
                InvertedResidualConfig(80, 3, 200, 80, False, "HS", 1, 1, 1),
                InvertedResidualConfig(80, 3, 184, 80, False, "HS", 1, 1, 1),
                InvertedResidualConfig(80, 3, 184, 80, False, "HS", 1, 1, 1),
                InvertedResidualConfig(80, 3, 480, 112, True, "HS", 1, 1, 1),
                InvertedResidualConfig(112, 3, 672, 112, True, "HS", 1, 1, 1),
                InvertedResidualConfig(112, 5, 672, 160, True, "HS", 2, 2, 1),  # f4 前
                InvertedResidualConfig(160, 5, 960, 160, True, "HS", 1, 2, 1),
                InvertedResidualConfig(160, 5, 960, 160, True, "HS", 1, 2, 1),
            ],
            last_channel=1280,
        )
        del self.avgpool
        del self.classifier

    def forward(self, x):
        # 官方口径：编码器内部做 ImageNet 归一化，输入本身是 0~1。
        x = _tv_normalize(x, [0.485, 0.456, 0.406], [0.229, 0.224, 0.225])
        x = self.features[0](x)
        x = self.features[1](x)
        f1 = x                      # 16 通道，1/2
        x = self.features[2](x)
        x = self.features[3](x)
        f2 = x                      # 24 通道，1/4
        x = self.features[4](x)
        x = self.features[5](x)
        x = self.features[6](x)
        f3 = x                      # 40 通道，1/8
        for i in range(7, 17):
            x = self.features[i](x)
        f4 = x                      # 960 通道，1/32
        return f1, f2, f3, f4


class _RvmLRASPP(nn.Module):
    def __init__(self, in_channels, out_channels):
        super().__init__()
        self.aspp1 = nn.Sequential(
            nn.Conv2d(in_channels, out_channels, 1, bias=False),
            nn.BatchNorm2d(out_channels),
            nn.ReLU(True),
        )
        self.aspp2 = nn.Sequential(
            nn.AdaptiveAvgPool2d(1),
            nn.Conv2d(in_channels, out_channels, 1, bias=False),
            nn.Sigmoid(),
        )

    def forward(self, x):
        return self.aspp1(x) * self.aspp2(x)


class _RvmConvGRU(nn.Module):
    def __init__(self, channels, kernel_size=3, padding=1):
        super().__init__()
        self.channels = channels
        self.ih = nn.Sequential(
            nn.Conv2d(channels * 2, channels * 2, kernel_size, padding=padding),
            nn.Sigmoid(),
        )
        self.hh = nn.Sequential(
            nn.Conv2d(channels * 2, channels, kernel_size, padding=padding),
            nn.Tanh(),
        )

    def forward(self, x, h):
        if h is None:
            h = torch.zeros(
                (x.size(0), x.size(1), x.size(2), x.size(3)),
                device=x.device, dtype=x.dtype,
            )
        r, z = self.ih(torch.cat([x, h], dim=1)).split(self.channels, dim=1)
        c = self.hh(torch.cat([x, r * h], dim=1))
        h = (1 - z) * h + z * c
        return h, h


class _RvmAvgPool(nn.Module):
    def __init__(self):
        super().__init__()
        self.avgpool = nn.AvgPool2d(2, 2, count_include_pad=False, ceil_mode=True)

    def forward(self, s0):
        s1 = self.avgpool(s0)
        s2 = self.avgpool(s1)
        s3 = self.avgpool(s2)
        return s1, s2, s3


class _RvmBottleneckBlock(nn.Module):
    def __init__(self, channels):
        super().__init__()
        self.channels = channels
        self.gru = _RvmConvGRU(channels // 2)

    def forward(self, x, r):
        a, b = x.split(self.channels // 2, dim=1)
        b, r = self.gru(b, r)
        return torch.cat([a, b], dim=1), r


class _RvmUpsamplingBlock(nn.Module):
    def __init__(self, in_channels, skip_channels, src_channels, out_channels):
        super().__init__()
        self.out_channels = out_channels
        self.upsample = nn.Upsample(scale_factor=2, mode="bilinear", align_corners=False)
        self.conv = nn.Sequential(
            nn.Conv2d(in_channels + skip_channels + src_channels,
                      out_channels, 3, 1, 1, bias=False),
            nn.BatchNorm2d(out_channels),
            nn.ReLU(True),
        )
        self.gru = _RvmConvGRU(out_channels // 2)

    def forward(self, x, f, s, r):
        x = self.upsample(x)
        x = x[:, :, :s.size(2), :s.size(3)]
        x = torch.cat([x, f, s], dim=1)
        x = self.conv(x)
        a, b = x.split(self.out_channels // 2, dim=1)
        b, r = self.gru(b, r)
        return torch.cat([a, b], dim=1), r


class _RvmOutputBlock(nn.Module):
    def __init__(self, in_channels, src_channels, out_channels):
        super().__init__()
        self.upsample = nn.Upsample(scale_factor=2, mode="bilinear", align_corners=False)
        self.conv = nn.Sequential(
            nn.Conv2d(in_channels + src_channels, out_channels, 3, 1, 1, bias=False),
            nn.BatchNorm2d(out_channels),
            nn.ReLU(True),
            nn.Conv2d(out_channels, out_channels, 3, 1, 1, bias=False),
            nn.BatchNorm2d(out_channels),
            nn.ReLU(True),
        )

    def forward(self, x, s):
        x = self.upsample(x)
        x = x[:, :, :s.size(2), :s.size(3)]
        x = torch.cat([x, s], dim=1)
        return self.conv(x)


class _RvmRecurrentDecoder(nn.Module):
    def __init__(self, feature_channels, decoder_channels):
        super().__init__()
        self.avgpool = _RvmAvgPool()
        self.decode4 = _RvmBottleneckBlock(feature_channels[3])
        self.decode3 = _RvmUpsamplingBlock(
            feature_channels[3], feature_channels[2], 3, decoder_channels[0])
        self.decode2 = _RvmUpsamplingBlock(
            decoder_channels[0], feature_channels[1], 3, decoder_channels[1])
        self.decode1 = _RvmUpsamplingBlock(
            decoder_channels[1], feature_channels[0], 3, decoder_channels[2])
        self.decode0 = _RvmOutputBlock(decoder_channels[2], 3, decoder_channels[3])

    def forward(self, s0, f1, f2, f3, f4, r1, r2, r3, r4):
        s1, s2, s3 = self.avgpool(s0)
        x4, r4 = self.decode4(f4, r4)
        x3, r3 = self.decode3(x4, f3, s3, r3)
        x2, r2 = self.decode2(x3, f2, s2, r2)
        x1, r1 = self.decode1(x2, f1, s1, r1)
        x0 = self.decode0(x1, s0)
        return x0, r1, r2, r3, r4


class _RvmProjection(nn.Module):
    def __init__(self, in_channels, out_channels):
        super().__init__()
        self.conv = nn.Conv2d(in_channels, out_channels, 1)

    def forward(self, x):
        return self.conv(x)


class _RvmDeepGuidedFilterRefiner(nn.Module):
    """官方默认 refiner（downsample_ratio != 1 时把低分辨率结果引导上采样）。"""

    def __init__(self, hid_channels=16):
        super().__init__()
        self.box_filter = nn.Conv2d(4, 4, kernel_size=3, padding=1,
                                    bias=False, groups=4)
        self.box_filter.weight.data[...] = 1 / 9
        self.conv = nn.Sequential(
            nn.Conv2d(4 * 2 + hid_channels, hid_channels, kernel_size=1, bias=False),
            nn.BatchNorm2d(hid_channels),
            nn.ReLU(True),
            nn.Conv2d(hid_channels, hid_channels, kernel_size=1, bias=False),
            nn.BatchNorm2d(hid_channels),
            nn.ReLU(True),
            nn.Conv2d(hid_channels, 4, kernel_size=1, bias=True),
        )

    def forward(self, fine_src, base_src, base_fgr, base_pha, base_hid):
        fine_x = torch.cat([fine_src, fine_src.mean(1, keepdim=True)], dim=1)
        base_x = torch.cat([base_src, base_src.mean(1, keepdim=True)], dim=1)
        base_y = torch.cat([base_fgr, base_pha], dim=1)

        mean_x = self.box_filter(base_x)
        mean_y = self.box_filter(base_y)
        cov_xy = self.box_filter(base_x * base_y) - mean_x * mean_y
        var_x = self.box_filter(base_x * base_x) - mean_x * mean_x

        a = self.conv(torch.cat([cov_xy, var_x, base_hid], dim=1))
        b = mean_y - a * mean_x

        h, w = fine_src.shape[2:]
        a = F.interpolate(a, (h, w), mode="bilinear", align_corners=False)
        b = F.interpolate(b, (h, w), mode="bilinear", align_corners=False)

        out = a * fine_x + b
        fgr, pha = out.split([3, 1], dim=1)
        return fgr, pha


class _RvmFastGuidedFilterRefiner(nn.Module):
    """无参数版 refiner（权重里没有 refiner.* 时用，官方 fast_guided_filter）。"""

    def __init__(self):
        super().__init__()
        self.r = 1
        self.eps = 1e-5

    def _box_filter(self, x):
        kernel_size = 2 * self.r + 1
        kernel_x = torch.full(
            (x.shape[1], 1, 1, kernel_size), 1 / kernel_size,
            device=x.device, dtype=x.dtype)
        kernel_y = torch.full(
            (x.shape[1], 1, kernel_size, 1), 1 / kernel_size,
            device=x.device, dtype=x.dtype)
        x = F.conv2d(x, kernel_x, padding=(0, self.r), groups=x.shape[1])
        x = F.conv2d(x, kernel_y, padding=(self.r, 0), groups=x.shape[1])
        return x

    def forward(self, fine_src, base_src, base_fgr, base_pha, base_hid=None):
        fine_x = torch.cat([fine_src, fine_src.mean(1, keepdim=True)], dim=1)
        base_x = torch.cat([base_src, base_src.mean(1, keepdim=True)], dim=1)
        base_y = torch.cat([base_fgr, base_pha], dim=1)

        mean_x = self._box_filter(base_x)
        mean_y = self._box_filter(base_y)
        cov_xy = self._box_filter(base_x * base_y) - mean_x * mean_y
        var_x = self._box_filter(base_x * base_x) - mean_x * mean_x
        a = cov_xy / (var_x + self.eps)
        b = mean_y - a * mean_x
        a = F.interpolate(a, fine_src.shape[2:], mode="bilinear", align_corners=False)
        b = F.interpolate(b, fine_src.shape[2:], mode="bilinear", align_corners=False)
        out = a * fine_x + b
        fgr, pha = out.split([3, 1], dim=1)
        return fgr, pha


class _RvmNetwork(nn.Module):
    """官方 MattingNetwork(variant='mobilenetv3') 的单帧版。"""

    def __init__(self, refiner="deep_guided_filter"):
        super().__init__()
        self.backbone = _RvmMobileNetV3Encoder()
        self.aspp = _RvmLRASPP(960, 128)
        self.decoder = _RvmRecurrentDecoder([16, 24, 40, 128], [80, 40, 32, 16])
        self.project_mat = _RvmProjection(16, 4)
        self.project_seg = _RvmProjection(16, 1)
        if refiner == "deep_guided_filter":
            self.refiner = _RvmDeepGuidedFilterRefiner()
        else:
            self.refiner = _RvmFastGuidedFilterRefiner()

    def forward(self, src, r1, r2, r3, r4, downsample_ratio):
        if downsample_ratio != 1:
            src_sm = F.interpolate(
                src, scale_factor=downsample_ratio, mode="bilinear",
                align_corners=False, recompute_scale_factor=False)
        else:
            src_sm = src
        f1, f2, f3, f4 = self.backbone(src_sm)
        f4 = self.aspp(f4)
        hid, r1, r2, r3, r4 = self.decoder(src_sm, f1, f2, f3, f4, r1, r2, r3, r4)
        fgr_residual, pha = self.project_mat(hid).split([3, 1], dim=1)
        if downsample_ratio != 1:
            fgr_residual, pha = self.refiner(src, src_sm, fgr_residual, pha, hid)
        fgr = (fgr_residual + src).clamp(0.0, 1.0)
        pha = pha.clamp(0.0, 1.0)
        return fgr, pha, r1, r2, r3, r4


# =====================================================================
# BMV2（BackgroundMattingV2，MIT）—— 按官方 model/ 重写
# =====================================================================

class _Bmv2MobileNetV2Encoder(MobileNetV2):
    """官方 MobileNetV2Encoder：首层改 in_channels 通道，删最后一层
    （1280 通道）与 classifier，后段改 dilation 保持输出 stride 16。
    返回 x4(320,1/16), x3(32,1/8), x2(24,1/4), x1(16,1/2), x0(输入)。"""

    def __init__(self, in_channels=6):
        super().__init__()
        if in_channels != 3:
            self.features[0][0] = nn.Conv2d(in_channels, 32, 3, 2, 1, bias=False)
        self.features = self.features[:-1]
        self.features[14].conv[1][0].stride = (1, 1)
        for feature in self.features[15:]:
            feature.conv[1][0].dilation = (2, 2)
            feature.conv[1][0].padding = (2, 2)
        del self.classifier

    def forward(self, x):
        x0 = x
        x = self.features[0](x)
        x = self.features[1](x)
        x1 = x
        x = self.features[2](x)
        x = self.features[3](x)
        x2 = x
        x = self.features[4](x)
        x = self.features[5](x)
        x = self.features[6](x)
        x3 = x
        for i in range(7, 18):
            x = self.features[i](x)
        x4 = x
        return x4, x3, x2, x1, x0


class _Bmv2ResNetEncoder(ResNet):
    """官方 ResNetEncoder(resnet50)：首层改 in_channels 通道，
    layer4 改 dilation 保持输出 stride 16，删 avgpool/fc。
    返回 x4(2048,1/16), x3(512,1/8), x2(256,1/4), x1(64,1/2), x0(输入)。"""

    def __init__(self, in_channels=6):
        super().__init__(
            block=Bottleneck,
            layers=[3, 4, 6, 3],
            replace_stride_with_dilation=[False, False, True],
        )
        if in_channels != 3:
            self.conv1 = nn.Conv2d(in_channels, 64, 7, 2, 3, bias=False)
        del self.avgpool
        del self.fc

    def forward(self, x):
        x0 = x
        x = self.conv1(x)
        x = self.bn1(x)
        x = self.relu(x)
        x1 = x
        x = self.maxpool(x)
        x = self.layer1(x)
        x2 = x
        x = self.layer2(x)
        x3 = x
        x = self.layer3(x)
        x = self.layer4(x)
        x4 = x
        return x4, x3, x2, x1, x0


class _Bmv2Decoder(nn.Module):
    def __init__(self, channels, feature_channels):
        super().__init__()
        self.conv1 = nn.Conv2d(feature_channels[0] + channels[0],
                               channels[1], 3, padding=1, bias=False)
        self.bn1 = nn.BatchNorm2d(channels[1])
        self.conv2 = nn.Conv2d(feature_channels[1] + channels[1],
                               channels[2], 3, padding=1, bias=False)
        self.bn2 = nn.BatchNorm2d(channels[2])
        self.conv3 = nn.Conv2d(feature_channels[2] + channels[2],
                               channels[3], 3, padding=1, bias=False)
        self.bn3 = nn.BatchNorm2d(channels[3])
        self.conv4 = nn.Conv2d(feature_channels[3] + channels[3],
                               channels[4], 3, padding=1)
        self.relu = nn.ReLU(True)

    def forward(self, x4, x3, x2, x1, x0):
        x = F.interpolate(x4, size=x3.shape[2:], mode="bilinear", align_corners=False)
        x = torch.cat([x, x3], dim=1)
        x = self.relu(self.bn1(self.conv1(x)))
        x = F.interpolate(x, size=x2.shape[2:], mode="bilinear", align_corners=False)
        x = torch.cat([x, x2], dim=1)
        x = self.relu(self.bn2(self.conv2(x)))
        x = F.interpolate(x, size=x1.shape[2:], mode="bilinear", align_corners=False)
        x = torch.cat([x, x1], dim=1)
        x = self.relu(self.bn3(self.conv3(x)))
        x = F.interpolate(x, size=x0.shape[2:], mode="bilinear", align_corners=False)
        x = torch.cat([x, x0], dim=1)
        return self.conv4(x)


class _Bmv2Refiner(nn.Module):
    """官方 Refiner：只保留默认 unfold 裁 patch + scatter_nd 回填分支。
    输入 pha/fgr 为粗结果（fgr 是残差，未加 src），输出全分辨率
    pha 与 fgr 残差。"""

    def __init__(self, mode="sampling", sample_pixels=80_000,
                 threshold=0.1, kernel_size=3):
        super().__init__()
        self.mode = mode
        self.sample_pixels = sample_pixels
        self.threshold = threshold
        self.kernel_size = kernel_size
        channels = [32, 24, 16, 12, 4]
        self.conv1 = nn.Conv2d(channels[0] + 6 + 4, channels[1],
                               kernel_size, bias=False)
        self.bn1 = nn.BatchNorm2d(channels[1])
        self.conv2 = nn.Conv2d(channels[1], channels[2], kernel_size, bias=False)
        self.bn2 = nn.BatchNorm2d(channels[2])
        self.conv3 = nn.Conv2d(channels[2] + 6, channels[3],
                               kernel_size, bias=False)
        self.bn3 = nn.BatchNorm2d(channels[3])
        self.conv4 = nn.Conv2d(channels[3], channels[4], kernel_size, bias=True)
        self.relu = nn.ReLU(True)

    def forward(self, src, bgr, pha, fgr, err, hid):
        h_full, w_full = src.shape[2:]
        h_half, w_half = h_full // 2, w_full // 2
        h_quat, w_quat = h_full // 4, w_full // 4
        src_bgr = torch.cat([src, bgr], dim=1)

        if self.mode != "full":
            err_q = F.interpolate(err, (h_quat, w_quat),
                                  mode="bilinear", align_corners=False)
            ref = self._select_refinement_regions(err_q)
            idx = torch.nonzero(ref.squeeze(1))
            idx = idx[:, 0], idx[:, 1], idx[:, 2]
            if idx[0].size(0) > 0:
                pad = 3 if self.kernel_size == 3 else 0
                x = torch.cat([hid, pha, fgr], dim=1)
                x = F.interpolate(x, (h_half, w_half),
                                  mode="bilinear", align_corners=False)
                x = self._crop_patch(x, idx, 2, pad)
                y = F.interpolate(src_bgr, (h_half, w_half),
                                  mode="bilinear", align_corners=False)
                y = self._crop_patch(y, idx, 2, pad)
                x = self.relu(self.bn1(self.conv1(torch.cat([x, y], dim=1))))
                x = self.relu(self.bn2(self.conv2(x)))
                x = F.interpolate(x, 8 if self.kernel_size == 3 else 4,
                                  mode="nearest")
                y = self._crop_patch(src_bgr, idx, 4,
                                     2 if self.kernel_size == 3 else 0)
                x = self.relu(self.bn3(self.conv3(torch.cat([x, y], dim=1))))
                x = self.conv4(x)
                out = torch.cat([pha, fgr], dim=1)
                out = F.interpolate(out, (h_full, w_full),
                                    mode="bilinear", align_corners=False)
                out = self._replace_patch(out, x, idx)
                pha, fgr = out[:, :1], out[:, 1:]
            else:
                pha = F.interpolate(pha, (h_full, w_full),
                                    mode="bilinear", align_corners=False)
                fgr = F.interpolate(fgr, (h_full, w_full),
                                    mode="bilinear", align_corners=False)
        else:
            x = torch.cat([hid, pha, fgr], dim=1)
            x = F.interpolate(x, (h_half, w_half),
                              mode="bilinear", align_corners=False)
            y = F.interpolate(src_bgr, (h_half, w_half),
                              mode="bilinear", align_corners=False)
            if self.kernel_size == 3:
                x = F.pad(x, (3, 3, 3, 3))
                y = F.pad(y, (3, 3, 3, 3))
            x = self.relu(self.bn1(self.conv1(torch.cat([x, y], dim=1))))
            x = self.relu(self.bn2(self.conv2(x)))
            if self.kernel_size == 3:
                x = F.interpolate(x, (h_full + 4, w_full + 4))
                y = F.pad(src_bgr, (2, 2, 2, 2))
            else:
                x = F.interpolate(x, (h_full, w_full), mode="nearest")
                y = src_bgr
            x = self.relu(self.bn3(self.conv3(torch.cat([x, y], dim=1))))
            x = self.conv4(x)
            pha, fgr = x[:, :1], x[:, 1:]
        return pha, fgr

    def _select_refinement_regions(self, err):
        if self.mode == "sampling":
            b, _, h, w = err.shape
            flat = err.view(b, -1)
            k = max(1, min(self.sample_pixels // 16, flat.size(1)))
            idx = flat.topk(k, dim=1, sorted=False).indices
            ref = torch.zeros_like(flat)
            ref.scatter_(1, idx, 1.0)
            # 官方 prevent_oversampling=True：err 为 0 的 patch 不精修。
            ref.mul_(flat.gt(0).float())
            return ref.view(b, 1, h, w)
        return err.gt(self.threshold).float()

    @staticmethod
    def _crop_patch(x, idx, size, padding):
        if padding != 0:
            x = F.pad(x, (padding,) * 4)
        return (x.permute(0, 2, 3, 1)
                 .unfold(1, size + 2 * padding, size)
                 .unfold(2, size + 2 * padding, size)[idx[0], idx[1], idx[2]])

    @staticmethod
    def _replace_patch(x, y, idx):
        xb, xc, xh, xw = x.shape
        yb, yc, yh, yw = y.shape
        x = x.view(xb, xc, xh // yh, yh, xw // yw, yw).permute(0, 2, 4, 1, 3, 5)
        x[idx[0], idx[1], idx[2]] = y
        return x.permute(0, 3, 1, 4, 2, 5).view(xb, xc, xh, xw)


class _Bmv2Network(nn.Module):
    """官方 MattingRefine（with_refiner=True）/ MattingBase（False）。
    输入 src、bgr 均为 0~1 RGB，不做任何归一化，拼 6 通道进 backbone。
    输出 pha、fgr 均 clamp 到 0~1，fgr 为 straight 前景。"""

    def __init__(self, backbone, with_refiner=True, backbone_scale=0.25,
                 refine_mode="sampling", refine_sample_pixels=80_000,
                 refine_threshold=0.1):
        super().__init__()
        self.with_refiner = with_refiner
        self.backbone_scale = backbone_scale
        if backbone == "resnet50":
            self.backbone = _Bmv2ResNetEncoder(in_channels=6)
            self.aspp = ASPP(2048, [3, 6, 9])
            self.decoder = _Bmv2Decoder([256, 128, 64, 48, 37],
                                        [512, 256, 64, 6])
        else:
            self.backbone = _Bmv2MobileNetV2Encoder(in_channels=6)
            self.aspp = ASPP(320, [3, 6, 9])
            self.decoder = _Bmv2Decoder([256, 128, 64, 48, 37],
                                        [32, 24, 16, 6])
        if with_refiner:
            self.refiner = _Bmv2Refiner(refine_mode, refine_sample_pixels,
                                        refine_threshold, kernel_size=3)

    def _base(self, src, bgr):
        x = torch.cat([src, bgr], dim=1)
        x, x3, x2, x1, x0 = self.backbone(x)
        x = self.aspp(x)
        return self.decoder(x, x3, x2, x1, x0)

    def forward(self, src, bgr):
        if not self.with_refiner:
            x = self._base(src, bgr)
            pha = x[:, 0:1].clamp(0.0, 1.0)
            fgr = (x[:, 1:4] + src).clamp(0.0, 1.0)
            return pha, fgr
        src_sm = F.interpolate(src, scale_factor=self.backbone_scale,
                               mode="bilinear", align_corners=False,
                               recompute_scale_factor=True)
        bgr_sm = F.interpolate(bgr, scale_factor=self.backbone_scale,
                               mode="bilinear", align_corners=False,
                               recompute_scale_factor=True)
        x = self._base(src_sm, bgr_sm)
        pha_sm = x[:, 0:1].clamp(0.0, 1.0)
        fgr_sm = x[:, 1:4]               # 残差，refiner 后再加 src
        err_sm = x[:, 4:5].clamp(0.0, 1.0)
        hid_sm = x[:, 5:].relu()
        pha, fgr = self.refiner(src, bgr, pha_sm, fgr_sm, err_sm, hid_sm)
        pha = pha.clamp(0.0, 1.0)
        fgr = (fgr + src).clamp(0.0, 1.0)
        return pha, fgr


# =====================================================================
# runner：payload 校验 / 权重加载 / 逐帧推理 / 写 PNG
# =====================================================================

_MODEL_ALIASES = {"auto_rvm": "rvm_mobilenetv3"}
_KNOWN_MODELS = ("rvm_mobilenetv3", "bmv2_mobilenetv2", "bmv2_resnet50")


def _load_state_dict(model_path):
    if not isinstance(model_path, str) or not model_path:
        raise RuntimeError("model_path 必须是权重文件路径，收到的是：%r" % (model_path,))
    if not os.path.isfile(model_path):
        raise RuntimeError(
            "权重文件不存在：%s\n去模型管理里确认对应模型已下载、路径无误再试。" % model_path)
    try:
        sd = torch.load(model_path, map_location="cpu", weights_only=True)
    except Exception as exc:
        raise RuntimeError("权重文件读取失败：%s（%s）" % (model_path, exc)) from exc
    if isinstance(sd, dict) and "state_dict" in sd and \
            not any(k.startswith("backbone.") for k in sd):
        sd = sd["state_dict"]
    if not isinstance(sd, dict) or not sd:
        raise RuntimeError("权重文件里不是 state_dict：%s" % model_path)
    # 去掉 DataParallel 的 module. 前缀（官方权重没有，防万一）。
    if all(k.startswith("module.") for k in sd):
        sd = {k[len("module."):]: v for k, v in sd.items()}
    return sd


def _load_strict(model, sd, model_id, model_path):
    try:
        model.load_state_dict(sd, strict=True)
    except RuntimeError as exc:
        raise RuntimeError(
            "%s 权重与网络结构对不上（strict 加载失败），权重文件可能选错或已损坏：%s\n%s"
            % (model_id, model_path, exc)) from exc
    return model


def _build_model(model_id, sd, params, device, model_path):
    if model_id == "rvm_mobilenetv3":
        if "backbone.features.16.0.weight" not in sd:
            feats = sorted({k.split(".")[2] for k in sd
                            if k.startswith("backbone.features.")},
                           key=lambda s: int(s) if s.isdigit() else 999)
            raise RuntimeError(
                "RVM 权重 backbone 结构不对：官方 rvm_mobilenetv3.pth 是 "
                "MobileNetV3-Large 配置（backbone.features.0..16，末层 960 通道），"
                "这份权重里只有 features.%s，疑似选错权重文件：%s"
                % ("/".join(feats) or "（无）", model_path))
        refiner = ("deep_guided_filter" if "refiner.box_filter.weight" in sd
                   else "fast_guided_filter")
        model = _RvmNetwork(refiner=refiner)
        _log("[RVM] refiner=%s，权重 tensor 数=%d" % (refiner, len(sd)))
    else:
        backbone = "resnet50" if model_id == "bmv2_resnet50" else "mobilenetv2"
        first_key = ("backbone.conv1.weight" if backbone == "resnet50"
                     else "backbone.features.0.0.weight")
        first = sd.get(first_key)
        if first is None or first.ndim != 4 or first.shape[1] != 6:
            raise RuntimeError(
                "BMV2 权重首层卷积不对：%s 应为 6 通道输入（图像+空背景），"
                "实际 %s，疑似选错权重文件：%s"
                % (first_key,
                   "缺失" if first is None else "shape=%s" % (tuple(first.shape),),
                   model_path))
        with_refiner = any(k.startswith("refiner.") for k in sd)
        model = _Bmv2Network(
            backbone,
            with_refiner=with_refiner,
            backbone_scale=params["backbone_scale"],
            refine_mode=params["refine_mode"],
            refine_sample_pixels=params["refine_sample_pixels"],
            refine_threshold=params["refine_threshold"],
        )
        _log("[BMV2] backbone=%s，refiner=%s，权重 tensor 数=%d"
             % (backbone, "有" if with_refiner else "无（MattingBase 权重）", len(sd)))
    _load_strict(model, sd, model_id, model_path)
    return model.eval().to(device)


def _read_rgb(path, what):
    """读一帧为 (1,3,H,W) float32 0~1 tensor（CPU）与 (W,H)。"""
    if not isinstance(path, str) or not os.path.isfile(path):
        raise RuntimeError("%s文件不存在：%r" % (what, path))
    try:
        with Image.open(path) as img:
            rgb = img.convert("RGB")
            arr = np.asarray(rgb, dtype=np.float32) / 255.0
    except RuntimeError:
        raise
    except Exception as exc:
        raise RuntimeError("%s读取失败：%s（%s）" % (what, path, exc)) from exc
    tensor = torch.from_numpy(np.ascontiguousarray(arr.transpose(2, 0, 1)))
    return tensor.unsqueeze(0), (arr.shape[1], arr.shape[0])


def _save_png(tensor_chw, path, mode):
    """tensor_chw: CPU float 0~1，(3,H,W) 存 RGB，(1,H,W) 存灰度。"""
    arr = tensor_chw.detach().clamp(0.0, 1.0).numpy()
    arr = np.rint(arr * 255.0).astype(np.uint8)
    if mode == "RGB":
        img = Image.fromarray(arr.transpose(1, 2, 0), mode="RGB")
    else:
        img = Image.fromarray(arr[0], mode="L")
    img.save(path)


def _parse_params(model_id, raw):
    if raw is None:
        raw = {}
    if not isinstance(raw, dict):
        raise RuntimeError("params 必须是 dict，收到的是：%r" % (raw,))
    params = {}
    try:
        params["downsample_ratio"] = float(raw.get("downsample_ratio", 0.25))
        params["backbone_scale"] = float(raw.get("backbone_scale", 0.25))
        params["refine_sample_pixels"] = int(raw.get("refine_sample_pixels", 80_000))
        params["refine_threshold"] = float(raw.get("refine_threshold", 0.1))
    except (TypeError, ValueError) as exc:
        raise RuntimeError("params 里有非数字参数：%s" % exc) from exc
    params["refine_mode"] = raw.get("refine_mode", "sampling")
    params["device"] = raw.get("device")

    if model_id == "rvm_mobilenetv3":
        if not (0.0 < params["downsample_ratio"] <= 1.0):
            raise RuntimeError(
                "downsample_ratio 必须在 (0, 1] 内，收到的是：%r"
                % (params["downsample_ratio"],))
    else:
        if not (0.0 < params["backbone_scale"] <= 0.5):
            raise RuntimeError(
                "backbone_scale 必须在 (0, 0.5] 内，收到的是：%r"
                % (params["backbone_scale"],))
        if params["refine_mode"] not in ("sampling", "thresholding", "full"):
            raise RuntimeError(
                "refine_mode 只能是 sampling/thresholding/full，收到的是：%r"
                % (params["refine_mode"],))
        if params["refine_sample_pixels"] <= 0:
            raise RuntimeError(
                "refine_sample_pixels 必须为正整数，收到的是：%r"
                % (params["refine_sample_pixels"],))
        if not (0.0 <= params["refine_threshold"] <= 1.0):
            raise RuntimeError(
                "refine_threshold 必须在 [0, 1] 内，收到的是：%r"
                % (params["refine_threshold"],))
    return params


def _pick_device(params):
    want = params.get("device")
    if want:
        if want not in ("cuda", "cpu"):
            raise RuntimeError("device 只能是 'cuda' 或 'cpu'，收到的是：%r" % (want,))
        if want == "cuda" and not torch.cuda.is_available():
            raise RuntimeError("params 指定了 cuda，但当前环境没有可用 CUDA。")
        return torch.device(want)
    return torch.device("cuda" if torch.cuda.is_available() else "cpu")


def run(payload):
    if not isinstance(payload, dict):
        raise RuntimeError("payload 必须是 dict，收到的是：%s" % type(payload).__name__)
    model_id = _MODEL_ALIASES.get(payload.get("model_id"), payload.get("model_id"))
    if model_id not in _KNOWN_MODELS:
        raise RuntimeError(
            "不支持的 model_id：%r（应为 rvm_mobilenetv3 / bmv2_mobilenetv2 / "
            "bmv2_resnet50）" % (payload.get("model_id"),))
    image_files = payload.get("image_files") or []
    if not isinstance(image_files, (list, tuple)) or not image_files:
        raise RuntimeError("image_files 为空：先连素材序列再跑。")
    background_files = payload.get("background_files") or []
    if not isinstance(background_files, (list, tuple)):
        raise RuntimeError("background_files 必须是列表，收到的是：%r" % (background_files,))
    out_dir = payload.get("out_dir")
    if not isinstance(out_dir, str) or not out_dir:
        raise RuntimeError("out_dir 必须是输出目录路径，收到的是：%r" % (out_dir,))
    # mask_files 按接口忽略：RVM/BMV2 都不吃粗蒙版。
    params = _parse_params(model_id, payload.get("params"))

    is_bmv2 = model_id != "rvm_mobilenetv3"
    if is_bmv2:
        if not background_files:
            raise RuntimeError(
                "BackgroundMattingV2 必须连空背景（plate）：把空背景口连上"
                "同一机位的空镜帧（单帧即可，会广播到全序列）再跑。")
        if len(background_files) not in (1, len(image_files)):
            raise RuntimeError(
                "空背景帧数对不上：素材 %d 帧、空背景 %d 帧；空背景要么 1 帧"
                "（广播到全序列），要么与素材等长逐帧配对。"
                % (len(image_files), len(background_files)))

    device = _pick_device(params)
    sd = _load_state_dict(payload.get("model_path"))
    model = _build_model(model_id, sd, params, device, payload.get("model_path"))
    del sd
    os.makedirs(out_dir, exist_ok=True)

    tag = "RVM" if not is_bmv2 else "BMV2"
    total = len(image_files)
    _log("[%s] 开始：%d 帧，device=%s，输出 %s" % (tag, total, device, out_dir))
    if not is_bmv2:
        _log("[RVM] downsample_ratio=%s" % params["downsample_ratio"])
    elif getattr(model, "with_refiner", False):
        _log("[BMV2] backbone_scale=%s，refine_mode=%s，refine_sample_pixels=%d，"
             "refine_threshold=%s"
             % (params["backbone_scale"], params["refine_mode"],
                params["refine_sample_pixels"], params["refine_threshold"]))

    # 单帧空背景只读一次并缓存；逐帧配对时每帧读对应 plate。
    cached_bg = None
    if is_bmv2 and len(background_files) == 1:
        cached_bg = _read_rgb(background_files[0], "空背景")

    fg_paths, alpha_paths = [], []
    rec = [None, None, None, None]   # RVM recurrent state r1..r4
    prev_size = None
    with torch.no_grad():
        for i, image_path in enumerate(image_files):
            src, size = _read_rgb(image_path, "素材帧")
            bgr = bg_size = None
            if is_bmv2:
                if cached_bg is not None:
                    bgr, bg_size = cached_bg
                else:
                    bgr, bg_size = _read_rgb(background_files[i], "空背景帧")
            try:
                if not is_bmv2:
                    if prev_size is not None and size != prev_size:
                        _log("[RVM] 第 %d 帧尺寸变化（%s -> %s），时序状态重置。"
                             % (i, prev_size, size))
                        rec = [None, None, None, None]
                    prev_size = size
                    fgr, pha, rec[0], rec[1], rec[2], rec[3] = model(
                        src.to(device), rec[0], rec[1], rec[2], rec[3],
                        params["downsample_ratio"])
                else:
                    if bg_size != size:
                        _log("[BMV2] 警告：第 %d 帧空背景尺寸 %s 与素材 %s 不一致，"
                             "已把空背景缩放对齐（plate 应与素材同机位同尺寸）。"
                             % (i, bg_size, size))
                        bgr = F.interpolate(bgr, size=(size[1], size[0]),
                                            mode="bilinear", align_corners=False)
                    # 官方要求 H、W 被 4 整除：replicate 填充后推理再裁回。
                    pad_h = (-size[1]) % 4
                    pad_w = (-size[0]) % 4
                    src_in, bgr_in = src, bgr
                    if pad_h or pad_w:
                        src_in = F.pad(src, (0, pad_w, 0, pad_h), mode="replicate")
                        bgr_in = F.pad(bgr, (0, pad_w, 0, pad_h), mode="replicate")
                    pha, fgr = model(src_in.to(device), bgr_in.to(device))
                    if pad_h or pad_w:
                        pha = pha[:, :, :size[1], :size[0]]
                        fgr = fgr[:, :, :size[1], :size[0]]
            except RuntimeError as exc:
                if "out of memory" in str(exc).lower():
                    raise RuntimeError(
                        "%s 第 %d/%d 帧显存不足：调小 %s 或降低素材分辨率再试。（%s）"
                        % (tag, i + 1, total,
                           "downsample_ratio" if not is_bmv2 else "backbone_scale",
                           exc)) from exc
                raise RuntimeError(
                    "%s 第 %d/%d 帧推理失败（%s）：%s"
                    % (tag, i + 1, total, image_path, exc)) from exc

            fg_path = os.path.join(out_dir, "fg_%04d.png" % i)
            alpha_path = os.path.join(out_dir, "alpha_%04d.png" % i)
            _save_png(fgr[0].cpu(), fg_path, "RGB")
            _save_png(pha[0].cpu(), alpha_path, "L")
            fg_paths.append(fg_path)
            alpha_paths.append(alpha_path)
            _log("[%s] 帧 %d/%d 完成" % (tag, i + 1, total))

    _log("[%s] 全部完成：%d 帧 -> %s" % (tag, total, out_dir))
    return {"fg": fg_paths, "alpha": alpha_paths}

# -*- coding: utf-8 -*-
"""CorridorKey 网络架构（GreenFormer）。

按 CorridorKey 官方实现（nikopueringer/CorridorKey v1，
CorridorKeyModule/core/model_transformer.py）适配到 MatteBox：
类名、层名和权重键名与官方一致，官方 safetensors 权重才能严格
加载；只接本体，不接 GVM / VideoMaMa 粗蒙版生成器。

CorridorKey 由 Corridor Digital（Niko Pueringer 等）开源，
许可证 CORRIDOR KEY LICENCE 1.0（CC BY-NC-SA 4.0 + 附加条款）：
非商业使用、保留 CorridorKey 名称与署名、衍生同许可证。
详见同目录 LICENSE-CorridorKey.md。权重不随 MatteBox 分发，
用户在模型管理里自己下载到 models/corridorkey/。

结构一句话：timm hiera_base_plus_224 编码器吃 4 通道
（RGB 做 ImageNet 归一化 + 粗蒙版提示 AlphaHint），alpha / fg
双 DecoderHead 解码，再过 CNNRefiner 在 logit 空间做残差修正，
最后 sigmoid 出线性 Alpha 和 straight 前景色。
"""
from __future__ import annotations


def build_greenformer(img_size):
    """建 GreenFormer。torch/timm 没装时抛 ImportError，
    runner 负责翻成中文人话（装法写在 requirements.txt）。"""
    import timm
    import torch
    import torch.nn as nn
    import torch.nn.functional as F

    class MLP(nn.Module):
        """线性投影：把一层特征的通道数统一到 embedding_dim。"""

        def __init__(self, input_dim, embed_dim=256):
            super().__init__()
            self.proj = nn.Linear(input_dim, embed_dim)

        def forward(self, x):
            return self.proj(x)

    class DecoderHead(nn.Module):
        """四层特征各投影到同一通道数，上采样到最细一层后融合预测。"""

        def __init__(self, feature_channels, embedding_dim=256,
                     output_dim=1):
            super().__init__()
            self.linear_c4 = MLP(feature_channels[3], embedding_dim)
            self.linear_c3 = MLP(feature_channels[2], embedding_dim)
            self.linear_c2 = MLP(feature_channels[1], embedding_dim)
            self.linear_c1 = MLP(feature_channels[0], embedding_dim)
            self.linear_fuse = nn.Conv2d(
                embedding_dim * 4, embedding_dim, kernel_size=1,
                bias=False)
            self.bn = nn.BatchNorm2d(embedding_dim)
            self.relu = nn.ReLU(inplace=True)
            self.dropout = nn.Dropout(0.1)
            self.classifier = nn.Conv2d(
                embedding_dim, output_dim, kernel_size=1)

        def _project(self, linear, feat, size):
            n = feat.shape[0]
            out = linear(feat.flatten(2).transpose(1, 2))
            out = out.transpose(1, 2).view(
                n, -1, feat.shape[2], feat.shape[3])
            if out.shape[2:] != size:
                out = F.interpolate(out, size=size, mode="bilinear",
                                    align_corners=False)
            return out

        def forward(self, features):
            c1, c2, c3, c4 = features
            size = c1.shape[2:]
            fused = self.linear_fuse(torch.cat([
                self._project(self.linear_c4, c4, size),
                self._project(self.linear_c3, c3, size),
                self._project(self.linear_c2, c2, size),
                self._project(self.linear_c1, c1, size),
            ], dim=1))
            fused = self.relu(self.bn(fused))
            return self.classifier(self.dropout(fused))

    class RefinerBlock(nn.Module):
        """带空洞的残差块（GroupNorm，小 batch 也稳）。"""

        def __init__(self, channels, dilation=1):
            super().__init__()
            self.conv1 = nn.Conv2d(
                channels, channels, kernel_size=3,
                padding=dilation, dilation=dilation)
            self.gn1 = nn.GroupNorm(8, channels)
            self.relu = nn.ReLU(inplace=True)
            self.conv2 = nn.Conv2d(
                channels, channels, kernel_size=3,
                padding=dilation, dilation=dilation)
            self.gn2 = nn.GroupNorm(8, channels)

        def forward(self, x):
            out = self.relu(self.gn1(self.conv1(x)))
            out = self.gn2(self.conv2(out))
            return self.relu(out + x)

    class CNNRefinerModule(nn.Module):
        """CNN 精修器：吃 RGB + 粗预测（alpha+fg），出 logit 修正量。

        空洞 1/2/4/8 串联，感受野约 65px，专治编码器的块状伪影。
        输出乘 10（官方做法）：精修器预测小而稳的数，放大成
        足够强的修正。
        """

        def __init__(self, in_channels=7, hidden_channels=64,
                     out_channels=4):
            super().__init__()
            self.stem = nn.Sequential(
                nn.Conv2d(in_channels, hidden_channels, kernel_size=3,
                          padding=1),
                nn.GroupNorm(8, hidden_channels),
                nn.ReLU(inplace=True),
            )
            self.res1 = RefinerBlock(hidden_channels, dilation=1)
            self.res2 = RefinerBlock(hidden_channels, dilation=2)
            self.res3 = RefinerBlock(hidden_channels, dilation=4)
            self.res4 = RefinerBlock(hidden_channels, dilation=8)
            self.final = nn.Conv2d(hidden_channels, out_channels,
                                   kernel_size=1)
            nn.init.normal_(self.final.weight, mean=0.0, std=1e-3)
            nn.init.constant_(self.final.bias, 0)

        def forward(self, img, coarse_pred):
            x = torch.cat([img, coarse_pred], dim=1)
            x = self.stem(x)
            x = self.res1(x)
            x = self.res2(x)
            x = self.res3(x)
            x = self.res4(x)
            return self.final(x) * 10.0

    class GreenFormer(nn.Module):
        """CorridorKey 本体：4 通道输入 → {alpha, fg}。"""

        def __init__(self, img_size):
            super().__init__()
            # 不下预训练权重：官方 checkpoint 里带全部权重
            # （含按推理尺寸训练的位置嵌入），离线也能建模。
            self.encoder = timm.create_model(
                "hiera_base_plus_224.mae_in1k_ft_in1k",
                pretrained=False, features_only=True,
                img_size=img_size)
            self._patch_input_layer(4)
            try:
                feature_channels = self.encoder.feature_info.channels()
            except (AttributeError, TypeError):
                feature_channels = [112, 224, 448, 896]
            self.alpha_decoder = DecoderHead(
                feature_channels, 256, output_dim=1)
            self.fg_decoder = DecoderHead(
                feature_channels, 256, output_dim=3)
            self.refiner = CNNRefinerModule(
                in_channels=7, hidden_channels=64, out_channels=4)

        def _patch_input_layer(self, in_channels):
            """第一层卷积从 3 通道扩到 4 通道（多出的提示通道置零，
            真权重随后从 checkpoint 严格加载覆盖）。"""
            try:
                patch_embed = self.encoder.model.patch_embed.proj
                owner = self.encoder.model.patch_embed
            except AttributeError:
                patch_embed = self.encoder.patch_embed.proj
                owner = self.encoder.patch_embed
            weight = patch_embed.weight.data
            bias = patch_embed.bias.data \
                if patch_embed.bias is not None else None
            out_channels, _, k, _ = weight.shape
            new_conv = nn.Conv2d(
                in_channels, out_channels, kernel_size=k,
                stride=patch_embed.stride, padding=patch_embed.padding,
                bias=bias is not None)
            new_conv.weight.data[:, :3] = weight
            new_conv.weight.data[:, 3:] = 0.0
            if bias is not None:
                new_conv.bias.data = bias
            owner.proj = new_conv

        def forward(self, x):
            input_size = x.shape[2:]
            features = self.encoder(x)
            alpha_logits = F.interpolate(
                self.alpha_decoder(features), size=input_size,
                mode="bilinear", align_corners=False)
            fg_logits = F.interpolate(
                self.fg_decoder(features), size=input_size,
                mode="bilinear", align_corners=False)
            # 精修器吃概率（0-1 好归一），修正加在 logit 空间，
            # 不会被 sigmoid 饱和卡住。
            coarse = torch.cat([torch.sigmoid(alpha_logits),
                                torch.sigmoid(fg_logits)], dim=1)
            delta = self.refiner(x[:, :3], coarse)
            return {
                "alpha": torch.sigmoid(alpha_logits + delta[:, 0:1]),
                "fg": torch.sigmoid(fg_logits + delta[:, 1:4]),
            }

    return GreenFormer(img_size)

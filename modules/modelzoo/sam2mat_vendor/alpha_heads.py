# -*- coding: utf-8 -*-
"""SAM2Matting 的 alpha 头（ROI/unknown-region 预测 + 三级 alpha 预测）。

来源：FudanCVL/SAM2Matting 官方仓库
  sam2/modeling/sam2matting_base.py（SAM2MattingBase 的头部分）
  sam3/model/sam3_tracker_base.py（Sam3TrackerBase 里标 SAM3Matting 的部分）
两处头的结构与权重键名完全一致（unknown_region_predictor /
unknown_fusion / unknown_alpha_predictor / alpha_pred1..3），
这里抽成一个 mixin，分别挂到 pip 已装的 sam2 / sam3 predictor 子类上，
不再整包搬官方改过的 sam2/sam3 副本。许可证见同目录 LICENSE
（CC BY-NC 4.0，Copyright (c) 2026 FudanCVL）。

与官方的差异只有一处：_forward_alpha_heads 合并了 SAM3 版对
3 维 img 的 unsqueeze 处理（SAM2 版没有，传 4 维时行为一致）。
"""
from __future__ import annotations

import torch
import torch.nn as nn
import torch.nn.functional as F

# alpha 头权重键名前缀：加载 checkpoint 时用它校验头有没有真加载上，
# 缺了就是随机初始化的头，alpha 全是假的，必须报错不能静默跑。
ALPHA_HEAD_PREFIXES = (
    "unknown_region_predictor.",
    "unknown_fusion.",
    "unknown_alpha_predictor.",
    "alpha_pred1.",
    "alpha_pred2.",
    "alpha_pred3.",
)


class AlphaHeadsMixin:
    """给 SAM2/SAM3 tracker 挂 matting 头。宿主类须是 nn.Module，
    在其 __init__ 末尾调 self._build_alpha_heads()。"""

    def _build_alpha_heads(self):
        self._build_unknown_region_predictor()
        self._build_unknown_alpha_predictor()

    def _build_unknown_region_predictor(self):
        self.unknown_region_predictor = nn.ModuleDict({
            "scale_64": nn.Sequential(
                nn.Conv2d(32 + 1 + 3, 128, kernel_size=3, padding=1),
                nn.BatchNorm2d(128),
                nn.ReLU(inplace=True),
                nn.Conv2d(128, 64, kernel_size=3, padding=1),
                nn.BatchNorm2d(64),
                nn.ReLU(inplace=True),
            ),
            "scale_128": nn.Sequential(
                nn.Conv2d(64 + 1 + 3, 128, kernel_size=3, padding=1),
                nn.BatchNorm2d(128),
                nn.ReLU(inplace=True),
                nn.Conv2d(128, 64, kernel_size=3, padding=1),
                nn.BatchNorm2d(64),
                nn.ReLU(inplace=True),
            ),
            "scale_256": nn.Sequential(
                nn.Conv2d(256 + 1 + 3, 256, kernel_size=3, padding=1),
                nn.BatchNorm2d(256),
                nn.ReLU(inplace=True),
                nn.Conv2d(256, 64, kernel_size=3, padding=1),
                nn.BatchNorm2d(64),
                nn.ReLU(inplace=True),
            ),
        })

        self.unknown_fusion = nn.Sequential(
            nn.Conv2d(64 * 3, 64, kernel_size=3, padding=1),
            nn.BatchNorm2d(64),
            nn.ReLU(inplace=True),
            nn.Conv2d(64, 32, kernel_size=3, padding=1),
            nn.BatchNorm2d(32),
            nn.ReLU(inplace=True),
            nn.Conv2d(32, 1, kernel_size=1),
        )

    def _build_unknown_alpha_predictor(self):
        self.unknown_alpha_predictor = nn.ModuleDict({
            "scale_64": nn.Sequential(
                nn.ConvTranspose2d(256 + 1 + 3, 512, kernel_size=4,
                                   padding=1, stride=2),
                nn.BatchNorm2d(512),
                nn.ReLU(inplace=True),
                nn.Conv2d(512, 128, kernel_size=3, padding=1),
                nn.BatchNorm2d(128),
                nn.ReLU(inplace=True),
                nn.Conv2d(128, 64, kernel_size=3, padding=1),
                nn.BatchNorm2d(64),
                nn.ReLU(inplace=True),
            ),
            "scale_128": nn.Sequential(
                nn.ConvTranspose2d(64 + 3 + 1 + 1, 256, kernel_size=4,
                                   padding=1, stride=2),
                nn.BatchNorm2d(256),
                nn.ReLU(inplace=True),
                nn.Conv2d(256, 64, kernel_size=3, padding=1),
                nn.BatchNorm2d(64),
                nn.ReLU(inplace=True),
            ),
            "scale_256": nn.Sequential(
                nn.ConvTranspose2d(32 + 1 + 3 + 1, 256, kernel_size=4,
                                   padding=1, stride=2),
                nn.BatchNorm2d(256),
                nn.ReLU(inplace=True),
                nn.Conv2d(256, 128, kernel_size=3, padding=1),
                nn.BatchNorm2d(128),
                nn.ReLU(inplace=True),
                nn.Conv2d(128, 64, kernel_size=3, padding=1),
                nn.BatchNorm2d(64),
                nn.ReLU(inplace=True),
            ),
        })

        self.alpha_pred1 = nn.Sequential(
            nn.Conv2d(64, 32, kernel_size=3, padding=1),
            nn.BatchNorm2d(32),
            nn.ReLU(inplace=True),
            nn.Conv2d(32, 1, kernel_size=1),
            nn.Sigmoid(),
        )
        self.alpha_pred2 = nn.Sequential(
            nn.Conv2d(64, 32, kernel_size=3, padding=1),
            nn.BatchNorm2d(32),
            nn.ReLU(inplace=True),
            nn.Conv2d(32, 1, kernel_size=1),
            nn.Sigmoid(),
        )
        self.alpha_pred3 = nn.Sequential(
            nn.Conv2d(64, 32, kernel_size=3, padding=1),
            nn.BatchNorm2d(32),
            nn.ReLU(inplace=True),
            nn.Conv2d(32, 1, kernel_size=1),
            nn.Sigmoid(),
        )

    def _detect_unknown_region(self, high_res_features, mask_inputs, img):
        # ROI Detection（官方原样）
        features_4 = high_res_features[0]
        features_8 = high_res_features[1]
        features_16 = (high_res_features[2]
                       if len(high_res_features) > 2 else high_res_features[1])

        mask_scale_2 = F.interpolate(
            mask_inputs, size=features_4.shape[2:4],
            mode="bilinear", align_corners=False)
        mask_scale_4 = F.interpolate(
            mask_inputs, size=features_8.shape[2:4],
            mode="bilinear", align_corners=False)
        mask_scale_8 = F.interpolate(
            mask_inputs, size=features_16.shape[2:4],
            mode="bilinear", align_corners=False)
        img_scale_2 = F.interpolate(
            img, size=features_4.shape[2:4],
            mode="bilinear", align_corners=False)
        img_scale_4 = F.interpolate(
            img, size=features_8.shape[2:4],
            mode="bilinear", align_corners=False)
        img_scale_8 = F.interpolate(
            img, size=features_16.shape[2:4],
            mode="bilinear", align_corners=False)

        features_4_with_mask = torch.cat(
            [features_4, mask_scale_2, img_scale_2], dim=1)
        features_8_with_mask = torch.cat(
            [features_8, mask_scale_4, img_scale_4], dim=1)
        features_16_with_mask = torch.cat(
            [features_16, mask_scale_8, img_scale_8], dim=1)

        feat_64 = self.unknown_region_predictor["scale_64"](
            features_4_with_mask)
        feat_128 = self.unknown_region_predictor["scale_128"](
            features_8_with_mask)
        feat_256 = self.unknown_region_predictor["scale_256"](
            features_16_with_mask)

        target_size = feat_64.shape[2:4]
        feat_128_up = F.interpolate(
            feat_128, size=target_size, mode="bilinear", align_corners=False)
        feat_256_up = F.interpolate(
            feat_256, size=target_size, mode="bilinear", align_corners=False)

        fused_features = torch.cat(
            [feat_64, feat_128_up, feat_256_up], dim=1)
        unknown_region_logits = self.unknown_fusion(fused_features)

        return unknown_region_logits, img_scale_2, img_scale_4, img_scale_8

    def _forward_alpha_heads(
        self,
        input=None,
        backbone_features=None,
        point_inputs=None,
        mask_inputs=None,
        high_res_features=None,
        image=None,
        frame_idx=None,
        unknown_region_inputs=None,
        trimap_input=None,
    ):
        # 签名并了 SAM2 版与 SAM3 版（SAM3 多 unknown_region_inputs /
        # trimap_input 两个形参，官方实现里都没真用上）。
        img = input if input is not None else image
        if img.dim() == 3:
            img = img.unsqueeze(0).repeat(mask_inputs.shape[0], 1, 1, 1)

        unknown_region_inputs, img_scale_2, img_scale_4, img_scale_8 = \
            self._detect_unknown_region(high_res_features, mask_inputs, img)
        # unknown_region_inputs: the detected ROI

        ste_mask = (unknown_region_inputs.sigmoid() > 0.65).float()
        ste_mask = ste_mask * 0.5 + (1 - ste_mask) * mask_inputs
        # ste_mask: the pseudo trimap

        mask_256 = ste_mask
        mask_128 = F.interpolate(
            ste_mask, size=high_res_features[1].shape[2:4],
            mode="bilinear", align_corners=False)
        mask_64 = F.interpolate(
            ste_mask, size=high_res_features[2].shape[2:4],
            mode="bilinear", align_corners=False)

        m_f_img1 = torch.cat(
            [high_res_features[2], mask_64, img_scale_8], dim=1)
        alpha1 = self.unknown_alpha_predictor["scale_64"](m_f_img1)
        alpha1 = self.alpha_pred1(alpha1)

        m_f_img2 = torch.cat(
            [high_res_features[1], mask_128, img_scale_4, alpha1], dim=1)
        alpha2 = self.unknown_alpha_predictor["scale_128"](m_f_img2)
        alpha2 = self.alpha_pred2(alpha2)

        m_f_img3 = torch.cat(
            [high_res_features[0], mask_256, img_scale_2, alpha2], dim=1)
        alpha3 = self.unknown_alpha_predictor["scale_256"](m_f_img3)
        alpha3 = self.alpha_pred3(alpha3)

        return alpha3, None, None

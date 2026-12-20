# -*- coding: utf-8 -*-
"""??? MEMatte ViT-S ???????? LICENSE / ??????

????? Matting-Anything-2 ? configs/models/mematte_small.yaml?
???? models/vitmatte/mam2_matter.pth?MEMatte ViT-S?? 117MB??
"""
from __future__ import annotations

from functools import partial

from torch import nn

from .detail_capture import Detail_Capture
from .matting import LightweightMatter
from .vit import ViT

PIXEL_MEAN = (0.485, 0.456, 0.406)
PIXEL_STD = (0.229, 0.224, 0.225)


def build_mematte_vits():
    """? mematte_small.yaml ?? LightweightMatter(ViT-S + Detail_Capture)?"""
    backbone = ViT(
        in_chans=4,
        img_size=1024,
        patch_size=16,
        embed_dim=384,
        depth=12,
        num_heads=6,
        drop_path_rate=0.0,
        window_size=14,
        mlp_ratio=4,
        qkv_bias=True,
        norm_layer=partial(nn.LayerNorm, eps=1e-6),
        window_block_indexes=[0, 1, 3, 4, 6, 7, 9, 10],
        residual_block_indexes=[2, 5, 8, 11],
        use_rel_pos=True,
        out_feature="last_feat",
        topk=0.25,
        multi_score=True,
        max_number_token=12000,
    )
    decoder = Detail_Capture()
    return LightweightMatter(
        backbone=backbone, decoder=decoder,
        pixel_mean=list(PIXEL_MEAN), pixel_std=list(PIXEL_STD),
        size_divisibility=32,
    )

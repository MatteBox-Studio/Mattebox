# -*- coding: utf-8 -*-
"""SAM2Matting vendor：只含官方相对上游 SAM2/SAM3 改动的部分。

alpha_heads.py   matting 头（ROI + 三级 alpha），SAM2/SAM3 共用
sam2_predictor.py SAM2.1 Tiny/Base+ predictor 子类 + 构造
sam3_predictor.py SAM3 predictor 子类 + 构造
LICENSE          CC BY-NC 4.0（Copyright (c) 2026 FudanCVL）

上游 sam2/sam3 本体用 pip 已装的 SAM-2==1.0 / sam3==0.1.0，
不在这里复制。详见 README.md。
"""

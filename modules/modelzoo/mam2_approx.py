# -*- coding: utf-8 -*-
"""mam2 近似管线（非原版）：SAM2.1 Hiera-Large 跟踪 + MEMatte 逐帧精修。

mam2（Matting Anything 2）官方推理源码缺失，mam2_main.pt 是带 LoRA 的
SAM2 类结构、没有官方代码驱动不了。这里用已接通的 SAM2.1 Large 按首帧
蒙版跟踪出粗 mask，再用 mam2 的精修权重 mam2_matter.pth（MEMatte）
逐帧出软 alpha，近似 mam2 的「选跟 + 软 alpha」效果。界面与报告都
明说这是近似管线、不是 mam2 原版。

接口：run(payload) -> {"fg": [...], "alpha": [...], "warning": str}
  payload: model_path=mam2_main.pt（仅作已装校验）, models_dir,
    image_files[], mask_files[]（首帧蒙版必需，桥在没连时自动生成）,
    out_dir, params{threshold, core_erode, outer_dilate}
"""
from __future__ import annotations

import os
import shutil
import sys
import tempfile

_HERE = os.path.dirname(os.path.abspath(__file__))


def run(payload):
    image_files = payload.get("image_files") or []
    mask_files = payload.get("mask_files") or []
    out_dir = payload.get("out_dir") or ""
    models_dir = payload.get("models_dir") or ""
    params = payload.get("params") or {}
    if not image_files:
        raise RuntimeError("mam2 近似管线没给素材帧。")
    if not mask_files or not os.path.isfile(mask_files[0]):
        raise RuntimeError(
            "mam2 近似管线需要首帧蒙版：把粗选跟踪的蒙版口接到抠像节点"
            "的蒙版口，或断开蒙版口让它自动生成首帧蒙版再跑。")
    if not out_dir:
        raise RuntimeError("mam2 近似管线没给输出目录。")
    sam2_weights = os.path.join(models_dir, "SAM2.1", "sam2.1_hiera_large.pt")
    mematte_weights = os.path.join(models_dir, "mam2", "mam2_matter.pth")
    for label, path in (("SAM2.1 Large", sam2_weights),
                        ("MEMatte mam2_matter.pth", mematte_weights)):
        if not os.path.isfile(path):
            raise RuntimeError("mam2 近似管线缺 %s 权重：%s" % (label, path))
    os.makedirs(out_dir, exist_ok=True)
    try:
        import numpy as np
        import torch
        from PIL import Image
    except ImportError as e:
        raise RuntimeError("mam2 近似管线缺依赖：%s" % e)
    device = "cuda" if torch.cuda.is_available() else "cpu"
    tmp = tempfile.mkdtemp(prefix="mattebox_mam2approx_")
    try:
        frame_dir = os.path.join(tmp, "frames")
        os.makedirs(frame_dir)
        for i, path in enumerate(image_files):
            if not os.path.isfile(path):
                raise RuntimeError("第 %d 帧素材找不到：%s" % (i, path))
            dest = os.path.join(frame_dir, "%05d.jpg" % i)
            try:
                os.link(path, dest)
            except OSError:
                with Image.open(path) as img:
                    img.convert("RGB").save(dest, quality=95)
        # SAM2.1 Large 按首帧蒙版跟踪
        try:
            from sam2.build_sam import build_sam2_video_predictor
        except ImportError as e:
            raise RuntimeError("mam2 近似管线缺 sam2 包：%s" % e)
        predictor = build_sam2_video_predictor(
            "configs/sam2.1/sam2.1_hiera_l.yaml", sam2_weights, device=device)
        with Image.open(mask_files[0]) as _m:
            seed = np.asarray(_m.convert("L")) >= 128
        total = len(image_files)
        masks = {}
        autocast = (torch.autocast("cuda", dtype=torch.bfloat16)
                    if device == "cuda" else _nullcontext())
        with torch.inference_mode(), autocast:
            state = predictor.init_state(video_path=frame_dir)
            predictor.add_new_mask(state, 0, 1, seed)
            for frame_idx, _ids, logits in predictor.propagate_in_video(state):
                masks[frame_idx] = (logits[0] > 0.0).cpu().numpy().squeeze()
                print("PROGRESS %d %d mam2_approx_track"
                      % (len(masks), total), file=sys.stderr, flush=True)
        del predictor
        if device == "cuda":
            torch.cuda.empty_cache()
        if len(masks) != total:
            raise RuntimeError("SAM2.1 跟踪只出了 %d/%d 帧粗 mask。"
                               % (len(masks), total))
        # MEMatte 逐帧精修软 alpha
        sys.path.insert(0, os.path.abspath(os.path.join(_HERE, "..", "vitmatte")))
        sys.path.insert(0, os.path.abspath(os.path.join(_HERE, "..", "..", "bridge")))
        from model_backends import ModelError, RefineSession
        from trimap import make_trimap
        try:
            session = RefineSession(mematte_weights, "mematte_vits", "mematte")
        except ModelError as e:
            raise RuntimeError(str(e))
        fg_files, alpha_files = [], []
        for i, path in enumerate(image_files):
            with Image.open(path) as _img:
                img = _img.convert("RGB")
            mask_u8 = (masks[i].astype(np.uint8) * 255)
            if mask_u8.shape != (img.size[1], img.size[0]):
                mask_u8 = np.asarray(Image.fromarray(mask_u8).resize(
                    img.size, Image.NEAREST))
            trimap = make_trimap(
                mask_u8, threshold=float(params.get("threshold", 0.5)),
                core_erode=int(params.get("core_erode", 10)),
                outer_dilate=int(params.get("outer_dilate", 10)))
            try:
                alpha = session.predict(img, trimap)
            except ModelError as e:
                raise RuntimeError(str(e))
            alpha = np.clip(alpha[:img.size[1], :img.size[0]], 0.0, 1.0)
            fg_path = os.path.join(out_dir, "fg_%04d.png" % i)
            alpha_path = os.path.join(out_dir, "alpha_%04d.png" % i)
            img.save(fg_path, compress_level=1)
            Image.fromarray(np.clip(np.round(alpha * 255), 0, 255)
                            .astype(np.uint8)).save(alpha_path, compress_level=1)
            fg_files.append(fg_path)
            alpha_files.append(alpha_path)
            print("PROGRESS %d %d mam2_approx" % (i + 1, total),
                  file=sys.stderr, flush=True)
        return {"fg": fg_files, "alpha": alpha_files,
                "warning": "mam2 官方源码缺失，这是 SAM2.1 Large 跟踪 + "
                           "MEMatte 精修的近似管线，不是 mam2 原版。"}
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


class _nullcontext:
    def __enter__(self):
        return None

    def __exit__(self, *exc):
        return False

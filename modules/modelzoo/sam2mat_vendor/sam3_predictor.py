# -*- coding: utf-8 -*-
"""SAM2Matting（SAM3 版）视频 predictor。

官方改动点（相对上游 SAM3）只有三处，本文件逐一对应，不整包搬 sam3 副本：
1. sam3/model/sam3_tracker_base.py 里标 SAM3Matting 的 alpha 头
   → alpha_heads.AlphaHeadsMixin，挂在本类上（键名不变）。
2. sam3/model/sam3matting_video_predictor.py：add_new_mask 先二值化、
   reset_state 清点、propagate_in_video 每帧多算 alpha
   → 本类覆写这三个方法（去掉 tqdm，进度由 runner 报）。
3. 同文件 build_sam3matting_video_predictor：用 sam3.model_builder 的
   _create_tracker_* / _create_vision_backbone 拼 tracker
   → build_sam3matting_predictor() 同口径拼装，类换成本类。

checkpoint 是 {model, optimizer, ...} 外壳，model 键里
detector.backbone.vision_backbone.* 是视觉骨干、tracker.* 是跟踪器
（含 alpha 头）；官方 inference_video_sam3.py 把前者改前缀为
backbone.vision_backbone.*、后者去掉 tracker. 前缀再 strict=False
加载，检测器其余部分（文本编码器等）丢弃。这里同口径，但 alpha 头
缺键直接报错，不静默用随机头出图。
许可证见同目录 LICENSE（CC BY-NC 4.0）。
"""
from __future__ import annotations

import sys

import torch
import torch.nn.functional as F

from sam3.model.sam3_tracking_predictor import Sam3TrackerPredictor

from .alpha_heads import ALPHA_HEAD_PREFIXES, AlphaHeadsMixin


class SAM3MattingVideoPredictor(Sam3TrackerPredictor, AlphaHeadsMixin):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self._build_alpha_heads()

    @torch.inference_mode()
    def reset_state(self, inference_state):
        self.clear_all_points_in_video(inference_state)

    @torch.inference_mode()
    def add_new_mask(
        self,
        inference_state,
        frame_idx,
        obj_id,
        mask,
        add_mask_to_memory=False,
    ):
        m = mask
        while m.dim() > 2 and m.shape[0] == 1:
            m = m.squeeze(0)
        if m.dim() != 2:
            raise ValueError(
                "mask 压不成二维，原始形状 = %s" % (tuple(mask.shape),))
        binary_mask = (m > 0.0).to(dtype=torch.bool, device=m.device)
        frame_idx_out, obj_ids, _low_res, video_res_masks = \
            super().add_new_mask(
                inference_state=inference_state,
                frame_idx=frame_idx,
                obj_id=obj_id,
                mask=binary_mask,
                add_mask_to_memory=add_mask_to_memory,
            )
        return frame_idx_out, obj_ids, video_res_masks

    @torch.inference_mode()
    def propagate_in_video(
        self,
        inference_state,
        start_frame_idx=None,
        max_frame_num_to_track=None,
        reverse=False,
        tqdm_disable=False,
        obj_ids=None,
        run_mem_encoder=True,
        propagate_preflight=True,
    ):
        """官方 sam3matting 版流程（去 tqdm）。

        yield: (frame_idx, obj_ids, video_res_masks, alpha, None)
        alpha 形状 (1, H, W) tensor，值域 0-1，原视频尺寸。
        官方版 yield 的是 alpha 的 numpy 数组，这里给 tensor，
        runner 两种都认。
        """
        if propagate_preflight:
            self.propagate_in_video_preflight(inference_state)

        output_dict = inference_state["output_dict"]
        consolidated_frame_inds = inference_state["consolidated_frame_inds"]

        obj_ids = inference_state["obj_ids"]
        batch_size = self._get_obj_num(inference_state)

        if len(output_dict["cond_frame_outputs"]) == 0:
            raise RuntimeError(
                "还没有提示：先用 add_new_mask 给首帧 mask 再传播。")

        clear_non_cond_mem = self.clear_non_cond_mem_around_input and (
            self.clear_non_cond_mem_for_multi_obj or batch_size <= 1)

        processing_order = self._get_processing_order(
            inference_state, start_frame_idx, max_frame_num_to_track, reverse)

        video_H = inference_state["video_height"]
        video_W = inference_state["video_width"]
        device = inference_state["device"]

        for frame_idx in processing_order:
            if frame_idx in consolidated_frame_inds["cond_frame_outputs"]:
                storage_key = "cond_frame_outputs"
                current_out = output_dict[storage_key][frame_idx]
                pred_masks = current_out["pred_masks"]
                if clear_non_cond_mem:
                    self._clear_non_cond_mem_around_input(
                        inference_state, frame_idx)
            elif frame_idx in consolidated_frame_inds["non_cond_frame_outputs"]:
                storage_key = "non_cond_frame_outputs"
                current_out = output_dict[storage_key][frame_idx]
                pred_masks = current_out["pred_masks"]
            else:
                storage_key = "non_cond_frame_outputs"
                current_out, pred_masks = self._run_single_frame_inference(
                    inference_state=inference_state,
                    output_dict=output_dict,
                    frame_idx=frame_idx,
                    batch_size=batch_size,
                    is_init_cond_frame=False,
                    point_inputs=None,
                    mask_inputs=None,
                    reverse=reverse,
                    run_mem_encoder=run_mem_encoder,
                )
                output_dict[storage_key][frame_idx] = current_out

            self._add_output_per_object(
                inference_state, frame_idx, current_out, storage_key)
            inference_state["frames_already_tracked"][frame_idx] = {
                "reverse": reverse}

            _, video_res_masks = self._get_orig_video_res_output(
                inference_state, pred_masks)

            (
                image,
                _,
                current_vision_feats,
                _,
                feat_sizes,
            ) = self._get_image_feature(
                inference_state, frame_idx, batch_size)

            high_res_features = [
                x.permute(1, 2, 0).view(x.size(1), x.size(2), *s).detach()
                for x, s in zip(current_vision_feats, feat_sizes)
            ]

            pred_masks_gpu = pred_masks.to(device, non_blocking=True)
            mask_288 = F.interpolate(
                pred_masks_gpu.float(),
                size=(288, 288),
                mode="bilinear",
                align_corners=False,
                antialias=True,
            )
            binary_mask_288 = (mask_288 > 0.0).float()

            alpha, _alpha_ms, _unknown = self._forward_alpha_heads(
                input=image,
                backbone_features=None,
                point_inputs=None,
                mask_inputs=binary_mask_288,
                unknown_region_inputs=None,
                high_res_features=high_res_features,
                image=None,
                trimap_input=None,
            )

            alpha_up = F.interpolate(
                alpha.float(),
                size=(video_H, video_W),
                mode="bilinear",
                align_corners=False,
            )

            yield frame_idx, obj_ids, video_res_masks, alpha_up, None


def _load_tracker_state_dict(ckpt_path):
    """官方 inference_video_sam3.load_tracker_state_dict 同口径改键。"""
    ckpt = torch.load(ckpt_path, map_location="cpu", weights_only=True)
    if not isinstance(ckpt, dict) or "model" not in ckpt:
        raise RuntimeError(
            "SAM2Matting-SAM3 权重格式不对（应是含 model 键的外壳）：%s"
            % ckpt_path)
    sd = ckpt["model"]
    out = {}
    for k, v in sd.items():
        if k.startswith("detector.backbone.vision_backbone."):
            out[k[len("detector."):]] = v
        elif k.startswith("tracker."):
            out[k[len("tracker."):]] = v
    return out


def build_sam3matting_predictor(ckpt_path, device="cuda"):
    """按官方 build_sam3matting_video_predictor 原参数拼装。"""
    try:
        from sam3.model_builder import (
            _create_tracker_maskmem_backbone,
            _create_tracker_transformer,
            _create_vision_backbone,
        )
        from sam3.model.vl_combiner import SAM3VLBackbone
    except ImportError as e:
        raise RuntimeError(
            "pip 已装的 sam3 包里找不到拼 tracker 的内部函数"
            "（_create_tracker_* / SAM3VLBackbone），sam3 版本可能对不上：%s"
            % e) from e

    maskmem_backbone = _create_tracker_maskmem_backbone()
    transformer = _create_tracker_transformer()
    vision_backbone = _create_vision_backbone()
    backbone = SAM3VLBackbone(scalp=1, visual=vision_backbone, text=None)

    predictor = SAM3MattingVideoPredictor(
        image_size=1008,
        num_maskmem=7,
        backbone=backbone,
        backbone_stride=14,
        transformer=transformer,
        maskmem_backbone=maskmem_backbone,
        multimask_output_in_sam=True,
        multimask_output_for_tracking=True,
        multimask_min_pt_num=0,
        multimask_max_pt_num=1,
        max_cond_frames_in_attn=4,
        non_overlap_masks_for_mem_enc=False,
        forward_backbone_per_frame_for_eval=True,
        sam_mask_decoder_extra_args={
            "dynamic_multimask_via_stability": True,
            "dynamic_multimask_stability_delta": 0.05,
            "dynamic_multimask_stability_thresh": 0.98,
        },
    )

    sd = _load_tracker_state_dict(ckpt_path)
    missing, unexpected = predictor.load_state_dict(sd, strict=False)
    head_missing = [k for k in missing
                    if k.startswith(ALPHA_HEAD_PREFIXES)]
    if head_missing:
        raise RuntimeError(
            "SAM2Matting-SAM3 权重里缺 alpha 头参数（%d 个，如 %s），"
            "权重可能下错/下坏：%s"
            % (len(head_missing), head_missing[0], ckpt_path))
    if missing or unexpected:
        print("SAM2Matting-SAM3 权重键名未完全对上：missing=%s unexpected=%s"
              % (missing, unexpected), file=sys.stderr, flush=True)
    predictor.to(device)
    predictor.eval()
    return predictor

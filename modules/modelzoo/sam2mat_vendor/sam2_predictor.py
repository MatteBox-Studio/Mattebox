# -*- coding: utf-8 -*-
"""SAM2Matting（SAM2.1 Tiny / Base+）视频 predictor。

官方改动点（相对上游 SAM2）只有三处，本文件逐一对应，不整包搬 sam2 副本：
1. sam2/modeling/sam2matting_base.py：SAM2Base 子类多挂 alpha 头
   → alpha_heads.AlphaHeadsMixin，挂在本类上（键名不变）。
2. sam2/sam2matting_video_predictor.py：_run_single_frame_inference
   多算一遍 alpha、propagate_in_video 多 yield alpha
   → 本类覆写这两个方法。官方版返回 4 元组、add_new_mask 等也跟着
   改解包；这里保持 pip 版的 2 元组返回、alpha 塞进 current_out，
   pip 版 add_new_mask / add_new_points_or_box 不用改就能用。
3. sam2/build_sam.py 的 build_sam2matting_video_predictor +
   sam2/configs/sam2matting-sam2.1{tiny,base+}.yaml
   → build_sam2matting_predictor() 按 yaml 原值直接构造 pip 的
   sam2 类（不走 hydra 配置文件，免得 _target_ 指向 vendor 类时
   依赖导入路径）。yaml 与 pip 自带 sam2.1_hiera_t/b+ 配置的差别
   只有 _target_ 换成 matting 版，其余 hiera/记忆参数一致。

其余（init_state / add_new_mask / 记忆传播）全用 pip 已装的
SAM-2==1.0。许可证见同目录 LICENSE（CC BY-NC 4.0）。
"""
from __future__ import annotations

import sys

import torch
import torch.nn.functional as F

from sam2.sam2_video_predictor import SAM2VideoPredictor
from sam2.utils.misc import fill_holes_in_mask_scores

from .alpha_heads import ALPHA_HEAD_PREFIXES, AlphaHeadsMixin


class SAM2MattingVideoPredictor(SAM2VideoPredictor, AlphaHeadsMixin):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self._build_alpha_heads()

    def _run_single_frame_inference(
        self,
        inference_state,
        output_dict,
        frame_idx,
        batch_size,
        is_init_cond_frame,
        point_inputs,
        mask_inputs,
        reverse,
        run_mem_encoder,
        prev_sam_mask_logits=None,
    ):
        # 前半段与 pip SAM2VideoPredictor 同名方法一致；后半段是官方
        # sam2matting_video_predictor.py 多出来的 alpha 计算。
        (
            _,
            backbone_fpn,
            current_vision_feats,
            current_vision_pos_embeds,
            feat_sizes,
        ) = self._get_image_feature(inference_state, frame_idx, batch_size)

        assert point_inputs is None or mask_inputs is None
        current_out = self.track_step(
            frame_idx=frame_idx,
            is_init_cond_frame=is_init_cond_frame,
            current_vision_feats=current_vision_feats,
            current_vision_pos_embeds=current_vision_pos_embeds,
            feat_sizes=feat_sizes,
            point_inputs=point_inputs,
            mask_inputs=mask_inputs,
            output_dict=output_dict,
            num_frames=inference_state["num_frames"],
            track_in_reverse=reverse,
            run_mem_encoder=run_mem_encoder,
            prev_sam_mask_logits=prev_sam_mask_logits,
        )

        storage_device = inference_state["storage_device"]
        maskmem_features = current_out["maskmem_features"]
        if maskmem_features is not None:
            maskmem_features = maskmem_features.to(torch.bfloat16)
            maskmem_features = maskmem_features.to(
                storage_device, non_blocking=True)
        pred_masks_gpu = current_out["pred_masks"]

        if self.fill_hole_area > 0:
            pred_masks_gpu = fill_holes_in_mask_scores(
                pred_masks_gpu, self.fill_hole_area)

        # --- SAM2Matting 新增：用跟踪 mask + 高分辨率特征算 alpha ---
        high_res_features = backbone_fpn["backbone_fpn"]
        mask_for_alpha = (pred_masks_gpu > 0).to(dtype=torch.float16)
        # offload_video_to_cpu 时帧在 CPU，alpha 头的特征在 GPU，必须对齐。
        img = inference_state["images"][frame_idx].unsqueeze(0).to(
            pred_masks_gpu.device)
        alpha, _alpha_upscaled, _unknown_region = self._forward_alpha_heads(
            mask_inputs=mask_for_alpha,
            high_res_features=high_res_features,
            image=img,
        )
        alpha = F.interpolate(
            alpha,
            size=(inference_state["video_height"],
                  inference_state["video_width"]),
            mode="bilinear", align_corners=False,
        ).squeeze(0)

        maskmem_pos_enc = self._get_maskmem_pos_enc(
            inference_state, current_out)
        compact_current_out = {
            "maskmem_features": maskmem_features,
            "maskmem_pos_enc": maskmem_pos_enc,
            "pred_masks": pred_masks_gpu,
            "obj_ptr": current_out["obj_ptr"],
            "object_score_logits": current_out["object_score_logits"],
            # pip 版没有这两键；propagate_in_video 覆写版从这里取 alpha。
            "alpha": alpha,
            "unknown_region": None,
        }
        return compact_current_out, pred_masks_gpu

    @torch.inference_mode()
    def propagate_in_video(
        self,
        inference_state,
        start_frame_idx=None,
        max_frame_num_to_track=None,
        reverse=False,
    ):
        """与 pip 版同流程，每帧多 yield 一个 alpha（官方 matting 版口径）。

        yield: (frame_idx, obj_ids, video_res_masks, alpha)
        alpha 形状 (1, H, W)，值域 0-1，已还原到原视频尺寸。
        """
        self.propagate_in_video_preflight(inference_state)

        obj_ids = inference_state["obj_ids"]
        num_frames = inference_state["num_frames"]
        batch_size = self._get_obj_num(inference_state)

        if start_frame_idx is None:
            start_frame_idx = min(
                t
                for obj_output_dict
                in inference_state["output_dict_per_obj"].values()
                for t in obj_output_dict["cond_frame_outputs"]
            )
        if max_frame_num_to_track is None:
            max_frame_num_to_track = num_frames
        if reverse:
            end_frame_idx = max(start_frame_idx - max_frame_num_to_track, 0)
            if start_frame_idx > 0:
                processing_order = range(start_frame_idx, end_frame_idx - 1, -1)
            else:
                processing_order = []
        else:
            end_frame_idx = min(
                start_frame_idx + max_frame_num_to_track, num_frames - 1)
            processing_order = range(start_frame_idx, end_frame_idx + 1)

        for frame_idx in processing_order:
            pred_masks_per_obj = [None] * batch_size
            alpha = None
            for obj_idx in range(batch_size):
                obj_output_dict = \
                    inference_state["output_dict_per_obj"][obj_idx]

                if frame_idx in obj_output_dict["cond_frame_outputs"]:
                    storage_key = "cond_frame_outputs"
                    current_out = obj_output_dict[storage_key][frame_idx]
                    device = inference_state["device"]
                    pred_masks = current_out["pred_masks"].to(
                        device, non_blocking=True)
                    alpha = current_out["alpha"]
                    if self.clear_non_cond_mem_around_input:
                        self._clear_obj_non_cond_mem_around_input(
                            inference_state, frame_idx, obj_idx)
                else:
                    storage_key = "non_cond_frame_outputs"
                    current_out, pred_masks = \
                        self._run_single_frame_inference(
                            inference_state=inference_state,
                            output_dict=obj_output_dict,
                            frame_idx=frame_idx,
                            batch_size=1,
                            is_init_cond_frame=False,
                            point_inputs=None,
                            mask_inputs=None,
                            reverse=reverse,
                            run_mem_encoder=True,
                        )
                    alpha = current_out["alpha"]
                    obj_output_dict[storage_key][frame_idx] = current_out

                pred_masks_per_obj[obj_idx] = pred_masks

            if len(pred_masks_per_obj) > 1:
                all_pred_masks = torch.cat(pred_masks_per_obj, dim=0)
            else:
                all_pred_masks = pred_masks_per_obj[0]
            _, video_res_masks = self._get_orig_video_res_output(
                inference_state, all_pred_masks)

            yield frame_idx, obj_ids, video_res_masks, alpha


def _build_image_encoder(variant):
    """按官方 sam2matting-sam2.1{tiny,base+}.yaml 原值构造。"""
    from sam2.modeling.backbones.hieradet import Hiera
    from sam2.modeling.backbones.image_encoder import FpnNeck, ImageEncoder
    from sam2.modeling.position_encoding import PositionEmbeddingSine

    if variant == "tiny":
        trunk = Hiera(
            embed_dim=96,
            num_heads=1,
            stages=[1, 2, 7, 2],
            global_att_blocks=[5, 7, 9],
            window_pos_embed_bkg_spatial_size=[7, 7],
        )
        backbone_channel_list = [768, 384, 192, 96]
    elif variant == "base_plus":
        trunk = Hiera(embed_dim=112, num_heads=2)
        backbone_channel_list = [896, 448, 224, 112]
    else:
        raise ValueError("未知 SAM2Matting 规格：%r" % (variant,))
    neck = FpnNeck(
        position_encoding=PositionEmbeddingSine(
            num_pos_feats=256, normalize=True, scale=None, temperature=10000),
        d_model=256,
        backbone_channel_list=backbone_channel_list,
        fpn_top_down_levels=[2, 3],
        fpn_interp_model="nearest",
    )
    return ImageEncoder(scalp=1, trunk=trunk, neck=neck)


def _build_memory_attention():
    from sam2.modeling.memory_attention import (
        MemoryAttention, MemoryAttentionLayer)
    from sam2.modeling.sam.transformer import RoPEAttention

    layer = MemoryAttentionLayer(
        activation="relu",
        dim_feedforward=2048,
        dropout=0.1,
        pos_enc_at_attn=False,
        self_attention=RoPEAttention(
            rope_theta=10000.0, feat_sizes=[64, 64], embedding_dim=256,
            num_heads=1, downsample_rate=1, dropout=0.1),
        d_model=256,
        pos_enc_at_cross_attn_keys=True,
        pos_enc_at_cross_attn_queries=False,
        cross_attention=RoPEAttention(
            rope_theta=10000.0, feat_sizes=[64, 64], rope_k_repeat=True,
            embedding_dim=256, num_heads=1, downsample_rate=1, dropout=0.1,
            kv_in_dim=64),
    )
    return MemoryAttention(
        d_model=256, pos_enc_at_input=True, layer=layer, num_layers=4)


def _build_memory_encoder():
    from sam2.modeling.memory_encoder import (
        CXBlock, Fuser, MaskDownSampler, MemoryEncoder)
    from sam2.modeling.position_encoding import PositionEmbeddingSine

    return MemoryEncoder(
        out_dim=64,
        position_encoding=PositionEmbeddingSine(
            num_pos_feats=64, normalize=True, scale=None, temperature=10000),
        mask_downsampler=MaskDownSampler(
            kernel_size=3, stride=2, padding=1),
        fuser=Fuser(
            layer=CXBlock(
                dim=256, kernel_size=7, padding=3,
                layer_scale_init_value=1e-6, use_dwconv=True),
            num_layers=2),
    )


def build_sam2matting_predictor(variant, ckpt_path, device="cuda"):
    """variant ∈ {'tiny', 'base_plus'}；checkpoint 是 {model, optimizer, ...}
    外壳，只取 model 键（官方 build_sam._load_checkpoint 同口径）。"""
    predictor = SAM2MattingVideoPredictor(
        # 官方 build 追加 fill_hole_area=8，但它要 sam2 的 _C 扩展，
        # 离线装的包没编（现有粗选 engine 同样关掉）；关掉只少填小洞。
        fill_hole_area=0,
        image_encoder=_build_image_encoder(variant),
        memory_attention=_build_memory_attention(),
        memory_encoder=_build_memory_encoder(),
        num_maskmem=7,
        image_size=1024,
        sigmoid_scale_for_mem_enc=20.0,
        sigmoid_bias_for_mem_enc=-10.0,
        # 官方 build_sam2matting_video_predictor 追加的后处理开关：
        binarize_mask_from_pts_for_mem_enc=True,
        sam_mask_decoder_extra_args={
            "dynamic_multimask_via_stability": True,
            "dynamic_multimask_stability_delta": 0.05,
            "dynamic_multimask_stability_thresh": 0.98,
        },
        use_mask_input_as_output_without_sam=True,
        directly_add_no_mem_embed=True,
        no_obj_embed_spatial=True,
        use_high_res_features_in_sam=True,
        multimask_output_in_sam=True,
        iou_prediction_use_sigmoid=True,
        use_obj_ptrs_in_encoder=True,
        add_tpos_enc_to_obj_ptrs=True,
        proj_tpos_enc_in_obj_ptrs=True,
        use_signed_tpos_enc_to_obj_ptrs=True,
        only_obj_ptrs_in_the_past_for_eval=True,
        pred_obj_scores=True,
        pred_obj_scores_mlp=True,
        fixed_no_obj_ptr=True,
        multimask_output_for_tracking=True,
        use_multimask_token_for_obj_ptr=True,
        multimask_min_pt_num=0,
        multimask_max_pt_num=1,
        use_mlp_for_obj_ptr_proj=True,
        compile_image_encoder=False,
    )

    ckpt = torch.load(ckpt_path, map_location="cpu", weights_only=True)
    if not isinstance(ckpt, dict) or "model" not in ckpt:
        raise RuntimeError(
            "SAM2Matting 权重格式不对（应是含 model 键的外壳）：%s" % ckpt_path)
    missing, unexpected = predictor.load_state_dict(
        ckpt["model"], strict=False)
    _check_alpha_heads_loaded(missing, unexpected, ckpt_path)
    predictor.to(device)
    predictor.eval()
    return predictor


def _check_alpha_heads_loaded(missing, unexpected, ckpt_path):
    """官方只 print missing/unexpected；这里 alpha 头缺键直接报错，
    其余缺/多键打到 stderr 留痕（不假装全对上）。"""
    head_missing = [k for k in missing
                    if k.startswith(ALPHA_HEAD_PREFIXES)]
    if head_missing:
        raise RuntimeError(
            "SAM2Matting 权重里缺 alpha 头参数（%d 个，如 %s），"
            "权重可能下错/下坏：%s"
            % (len(head_missing), head_missing[0], ckpt_path))
    if missing or unexpected:
        print("SAM2Matting 权重键名未完全对上：missing=%s unexpected=%s"
              % (missing, unexpected), file=sys.stderr, flush=True)

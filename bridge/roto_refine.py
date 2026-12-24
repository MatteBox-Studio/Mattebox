# -*- coding: utf-8 -*-
"""Roto 精修核心：灰带准备、精修缓存指纹、批量 runner 调用、窄带合并。

单帧精修预览（roto_nodes.do_roto_refine_preview）与整段精修
（apply_refine）共用同一套准备/缓存/合并逻辑，保证预览看到的
软 alpha 与整段跑完一致、且整段跑时预览帧命中缓存。
"""
from __future__ import annotations

import os
import time

from common import (BridgeError, require_model, require_model_for_node,
                    require_module)
from roto_post import narrow_band_merge
from roto_strokes import (
    canonical, make_refine_overlay, refine_strokes_for_range, sha1_of,
    warp_refine_region,
)
from task_control import _check_stop, run_runner
import sam2_live


def _load_alpha_array(path):
    from PIL import Image
    import numpy as np
    with Image.open(path) as img:
        return np.asarray(img.convert("L"), dtype=np.float32) / 255.0




def _refine_overlay_for_frame(strokes, reader, frame, base_alpha,
                              width, height):
    """全部精修笔区域搬移到目标帧并合成灰带覆盖层（整段/单帧共用）。"""
    import numpy as np
    combined = np.zeros((height, width, 4), dtype=np.uint8)
    erase_mask = np.zeros((height, width), dtype=bool)
    used = False
    target_rgb = None
    target_mask = base_alpha >= 0.5
    for stroke in strokes:
        sf = stroke["frame"]
        # 擦除笔单独画区域（make_refine_overlay 对擦除笔是扣除语义，
        # 单笔调用会得到空图），搬移后再从精修区域里减。
        draw = dict(stroke, kind="refine") \
            if stroke["kind"] == "refine_erase" else stroke
        src_overlay = make_refine_overlay([draw], width, height)
        if sf == frame:
            overlay = src_overlay
        else:
            if target_rgb is None:
                target_rgb = reader.rgb(frame)
            overlay, _region = warp_refine_region(
                src_overlay, reader.rgb(sf), target_rgb, target_mask,
                stroke["radius"])
        mask = overlay[..., 3] > 40
        if stroke["kind"] == "refine_erase":
            # 擦除笔和精修笔一样随主体搬移，再从精修区域里扣除。
            erase_mask |= mask
            continue
        combined[mask, 0] = 128
        combined[mask, 1] = 128
        combined[mask, 2] = 128
        combined[mask, 3] = 255
        used = used or bool(mask.any())
    if erase_mask.any():
        combined[erase_mask] = 0
        used = bool((combined[..., 3] > 40).any())
    return combined, used


def _refine_cache_fp(base_alpha, overlay_rgba, params, family):
    """精修缓存指纹：基础 alpha 内容 + 灰带 + 模型/trimap 参数。

    基础 alpha 按像素内容哈希（不按文件字节）：单帧精修预览的
    基础 mask 与整段传播的锚点 mask 像素相同就同指纹，整段跑时
    直接命中预览算好的缓存。v2 起旧缓存作废重算一次。
    """
    import numpy as np
    base_u8 = np.clip(np.round(base_alpha * 255.0), 0, 255).astype(np.uint8)
    return sha1_of({
        "v": 2, "base": sha1_of(base_u8.tobytes()),
        "shape": list(base_u8.shape),
        "overlay": sha1_of(overlay_rgba.tobytes()),
        "model": params["refine_model"], "family": family,
        "erode": params["trimap_erode"], "dilate": params["trimap_dilate"],
    })[:20]


def _prepare_refine_job(out_dir, params, source_key, reader, frame,
                        base_alpha, base_path, width, height, family):
    """准备一帧精修任务：灰带、缓存指纹、命中则直接合并。"""
    import numpy as np
    from PIL import Image
    strokes = [s for s in params["strokes"]
               if s["kind"] in ("refine", "refine_erase")]
    if not any(s["kind"] == "refine" for s in strokes):
        return None
    combined, used = _refine_overlay_for_frame(
        strokes, reader, frame, base_alpha, width, height)
    if not used:
        if any(s["kind"] == "refine_erase" for s in strokes):
            # 精修区域被擦光：结果就是基础 alpha，不必跑模型。
            # 缓存指纹随灰带走，擦除前后的精修缓存互不误用。
            return {"frame": frame, "base_alpha": base_alpha,
                    "overlay": combined, "cache_dir": "", "vit_out": "",
                    "cache_hit": True, "merged": base_alpha,
                    "erased_all": True}
        return None
    fp = _refine_cache_fp(base_alpha, combined, params, family)
    cache_root = os.path.join(out_dir, "roto", "refine", "cache")
    cache_dir = os.path.join(cache_root, fp)
    vit_out = os.path.join(cache_dir, "vit_alpha.png")
    job = {"frame": frame, "base_alpha": base_alpha, "overlay": combined,
           "cache_dir": cache_dir, "vit_out": vit_out,
           "cache_hit": os.path.isfile(vit_out), "merged": None}
    if job["cache_hit"]:
        vit = _load_alpha_array(vit_out)
        if vit.shape == (height, width):
            job["merged"] = narrow_band_merge(
                base_alpha, vit, combined[..., 3] > 40,
                params["refine_band"])
            return job
        job["cache_hit"] = False
    # 未命中：写 runner 输入（原图/基础 mask/灰带），等批量调用。
    input_root = os.path.join(out_dir, "roto", "refine", "inputs",
                              source_key[:12])
    os.makedirs(cache_dir, exist_ok=True)
    os.makedirs(input_root, exist_ok=True)
    image_path = os.path.join(input_root, "source_%04d.png" % frame)
    if not os.path.isfile(image_path):
        reader.pil(frame).save(image_path + ".part", format="PNG",
                               compress_level=1)
        os.replace(image_path + ".part", image_path)
    if base_path and os.path.isfile(base_path):
        mask_path = base_path
    else:
        mask_path = os.path.join(input_root, "base_%04d.png" % frame)
        base_u8 = np.clip(np.round(base_alpha * 255.0), 0, 255).astype(
            np.uint8)
        Image.fromarray(base_u8, "L").save(mask_path + ".part",
                                           format="PNG", compress_level=1)
        os.replace(mask_path + ".part", mask_path)
    overlay_hash = sha1_of(combined.tobytes())
    overlay_path = os.path.join(input_root,
                                "overlay_%s.png" % overlay_hash[:12])
    Image.fromarray(combined, "RGBA").save(
        overlay_path + ".part", format="PNG", compress_level=1)
    os.replace(overlay_path + ".part", overlay_path)
    job["runner_item"] = {"image": image_path, "mask": mask_path,
                          "out": vit_out, "trimap_overlay": overlay_path}
    return job


def _run_refine_jobs(jobs, params, refine_path, family, width, height):
    """未命中缓存的精修帧一次 runner 调用批量跑（模型只加载一次）。

    返回计时统计；每个 job 的 merged 在此填好（窄带合并现算，
    改 refine_band 不必重跑模型）。
    """
    import numpy as np
    from PIL import Image
    stats = {"frames": len(jobs),
             "cache_hits": sum(1 for j in jobs if j["cache_hit"]),
             "computed": 0, "load_ms": 0.0, "infer_ms_total": 0.0,
             "runner_ms": 0.0, "model_loads": 0}
    misses = [j for j in jobs if not j["cache_hit"]]
    if misses:
        _check_stop("Roto 精修")
        payload = {
            "model_path": refine_path, "model_id": params["refine_model"],
            "model_family": family, "threshold": 0.5,
            "core_erode": params["trimap_erode"],
            "outer_dilate": params["trimap_dilate"],
            "despill": False, "feather": 0, "blur_radius": 0,
            "shrink_expand": 0,
            "batch": [j["runner_item"] for j in misses],
        }
        started = time.perf_counter()
        result = run_runner("vitmatte", payload,
                            expected_frames=len(misses),
                            expected_size=(width, height))
        stats["runner_ms"] = (time.perf_counter() - started) * 1000.0
        stats["load_ms"] = float(result.get("load_ms", 0.0) or 0.0)
        stats["infer_ms_total"] = float(
            sum(result.get("infer_ms") or []))
        stats["model_loads"] = int(result.get("model_loads", 1) or 1)
        stats["computed"] = len(misses)
        for job in misses:
            if not os.path.isfile(job["vit_out"]):
                raise BridgeError(
                    "RUNNER_FAILED",
                    "ViTMatte 没有产出精修 alpha（第 %d 帧）。" % job["frame"])
            vit = _load_alpha_array(job["vit_out"])
            job["merged"] = narrow_band_merge(
                job["base_alpha"], vit, job["overlay"][..., 3] > 40,
                params["refine_band"])
            cache_alpha = os.path.join(job["cache_dir"], "alpha.png")
            Image.fromarray(
                np.clip(np.round(job["merged"] * 255.0), 0, 255).astype(
                    np.uint8), "L").save(cache_alpha + ".part",
                                         format="PNG", compress_level=1)
            os.replace(cache_alpha + ".part", cache_alpha)
    return stats


def _refine_model(params):
    sam2_live.release()
    require_module("vitmatte")
    if params.get("refine_model") == "mematte_vits":
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "MEMatte ViT-S 已挪到粗选跟踪节点，Roto 精修请改选 ViTMatte。")
    require_model_for_node(
        params["refine_model"], "vitmatte",
        "Roto 画笔的精修模型只能选 vitmatte 模块里的 ViTMatte / BiRefNet 系；MEMatte ViT-S 在粗选跟踪节点。")
    model_obj, path = require_model(params["refine_model"])
    return model_obj, path




def _apply_refine(out_dir, params, source_key, reader, plan, frames, owner_of,
                  base_alphas, base_file_of, width, height, tick):
    """整段精修：逐帧准备灰带/缓存，未命中帧一次批量调用跑完。

    精修笔区域随传播带到每一帧：所有段共用全部精修笔，逐帧搬移
    区域。（按段分配会在修正锚点之后的段丢掉精修。）
    返回 (refined, refine_frames, stats)。
    """
    strokes = [s for s in params["strokes"]
               if s["kind"] in ("refine", "refine_erase")]
    if not any(s["kind"] == "refine" for s in strokes):
        return {}, set(), {}
    model_obj, refine_path = _refine_model(params)
    family = model_obj.get("family", "")
    jobs = []
    for frame in frames:
        if owner_of[frame] is None:
            continue
        _check_stop("Roto 精修")
        job = _prepare_refine_job(
            out_dir, params, source_key, reader, frame, base_alphas[frame],
            base_file_of[frame], width, height, family)
        if job is not None:
            jobs.append(job)
    stats = _run_refine_jobs(jobs, params, refine_path, family,
                             width, height)
    refined, refine_frames = {}, set()
    for job in jobs:
        refined[job["frame"]] = job["merged"]
        refine_frames.add(job["frame"])
        tick("refine", job["frame"], refined=True,
             cache_hit=bool(job["cache_hit"]))
    return refined, refine_frames, stats


# ---- 冻结 / 解冻 -------------------------------------------------------------


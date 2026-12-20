# -*- coding: utf-8 -*-
"""Roto 画笔节点业务：单帧笔触预览、按锚点分段传播、逐帧精修、后处理与冻结。

桥方法：
  rotoBrushPreview  当前帧预览（SAM2 常驻会话 + 按帧特征缓存；
                    只背景笔时以已有传播 mask 为种子修正预览）
  rotoBrushRefinePreview 单帧精修预览（精修笔松手即出软 alpha，
                    与整段精修共用缓存）
  rotoBrush         分段传播 + 精修 + 后处理（长任务；精修批量
                    一次 runner 调用、模型只加载一次）
  rotoBrushFreeze   冻结基础 alpha（传播+精修）到 out_dir/frozen/
  rotoBrushApplyPost 冻结/已有基础 alpha 时实时套后处理，不重传播
  rotoBrushUnfreeze 解冻并清掉冻结缓存
"""
from __future__ import annotations

import json
import os
import shutil
import time
from fractions import Fraction

from common import (
    BridgeError, _as_bool, _as_float, _as_int, _expand_pattern,
    require_model, require_model_for_node, require_module, sequence_window,
)
from node_outputs import build_outputs, require_out_dir
from roto_post import (
    apply_frozen_post, apply_post, clear_frozen, finish_frame,
    freeze_sequence, materialize_post, narrow_band_merge, post_params,
    read_frozen_manifest, write_base_sequence, write_sequence,
    cleanup_old_frames,
)
from roto_strokes import (
    PREVIEW_MODEL_FOR, anchor_frames, canonical, make_refine_overlay,
    normalize_model, owner_for, parse_strokes, plan_segments,
    prompt_points_for_frame, raw_prompt_count,
    refine_strokes_for_range, sample_prompt, seed_prompt_points,
    segment_range_for, sha1_of, strokes_at, strokes_fingerprint,
    warp_refine_region,
)
from roto_segments import (
    _anchor_points, _clear_segment, _detect_lost, _find_segment_frame_file,
    _greedy_anchor_points,
    _frame_source, _freeze_fingerprint, _lost_for_segment, _mask_areas,
    _read_meta, _run_matanyone_segment, _run_sam_segment, _seg_dir,
    _segment_complete, _segment_fingerprint, _seed_mask_for,
    _seed_sam_mask, _source_key, _total_frames,
)
from roto_refine import (
    _apply_refine, _load_alpha_array, _prepare_refine_job, _refine_model,
    _run_refine_jobs,
)
from task_control import (
    _check_stop, _set_partial, current_task, emit_progress, run_runner,
)
import sam2_live


def _parse_roto_params(params, total):
    """校验并归一所有节点参数（不创建目录、不加载模型）。"""
    direction = params.get("track_direction") or "both"
    if direction not in ("both", "forward", "backward"):
        raise BridgeError(
            "PARAM_INVALID",
            "传播方向只能是双向（both）/ 向前（forward）/ 向后（backward），"
            "收到的是：%r。" % (params.get("track_direction"),))
    out = {
        "track_direction": direction,
        "feather": _as_int(params, "feather", 0, 0, 64, "羽化"),
        "contrast": _as_float(params, "contrast", 1.0, 0.0, 4.0, "对比"),
        "shift_edge": _as_int(params, "shift_edge", 0, -64, 64, "边缘偏移"),
        "reduce_chatter": _as_float(params, "reduce_chatter", 0.0, 0.0, 1.0, "减少抖动"),
        "model": normalize_model(params.get("model")),
        "refine_enable": _as_bool(params, "refine_enable", True, "精修开关"),
        "trimap_erode": _as_int(params, "trimap_erode", 10, 0, 64, "trimap 收缩"),
        "trimap_dilate": _as_int(params, "trimap_dilate", 10, 0, 64, "trimap 扩张"),
        "refine_band": _as_int(params, "refine_band", 6, 0, 64, "精修窄带宽度"),
        "despill": _as_bool(params, "despill", True, "去溢色开关"),
        "despill_strength": _as_int(params, "despill_strength", 85, 0, 100, "去溢色强度"),
        "despill_radius": _as_int(params, "despill_radius", 12, 1, 64, "去溢色半径"),
        "refine_model": params.get("refine_model") or "vitmatte_base_hf",
        "threshold": _as_float(params, "threshold", 0.0, -10.0, 10.0, "Mask 阈值"),
        "fill_hole": _as_bool(params, "fill_hole", True, "填洞开关"),
        "precision": params.get("precision") or "bfloat16",
        "base_frame": params.get("base_frame", -1),
        "strokes": parse_strokes(params.get("strokes")),
    }
    if not isinstance(out["refine_model"], str):
        raise BridgeError("PARAM_INVALID", "精修模型（refine_model）必须是模型 id 文字。")
    if out["precision"] not in ("bfloat16", "float16", "off"):
        raise BridgeError("PARAM_INVALID", "计算精度只能是 bfloat16 / float16 / off。")
    base = out["base_frame"]
    if isinstance(base, bool) or not isinstance(base, int):
        if isinstance(base, float) and base.is_integer():
            base = int(base)
        elif base is None:
            base = -1
        else:
            raise BridgeError("PARAM_INVALID", "基准帧（base_frame）必须是整数。")
    out["base_frame"] = base
    if total <= 0:
        raise BridgeError("NO_FRAME_DIR", "没有素材帧：先跑上游导入节点。")
    start, end = sequence_window(params, total)
    out["start_frame"], out["end_frame"] = start, end
    return out


def do_roto_preview(params):
    """当前帧画完一笔的即时预览（只读通道；不占长任务位）。"""
    running = current_task()
    if running is not None:
        raise BridgeError(
            "TASK_ALREADY_RUNNING",
            "有任务在跑（%s），画笔预览等它跑完再画。" % running["method"])
    out_dir = require_out_dir(params)
    source = params.get("video_source")
    frame_dir = params.get("frame_dir") or ""
    total = _total_frames(params)
    if total <= 0:
        raise BridgeError(
            "NO_FRAME_DIR",
            "没有帧文件夹：先在导入节点导入视频（导入时会把视频解成帧），"
            "再来画面里画 Roto 笔触。")
    frame_idx = _as_int(params, "frame_idx", 0, 0, 10 ** 9, "画笔帧")
    if frame_idx >= total:
        raise BridgeError(
            "PARAM_INVALID",
            "画笔帧 %d 超出范围：这段片子只有 %d 帧（0 到 %d）。"
            % (frame_idx, total, total - 1))
    p = _parse_roto_params(dict(params, start_frame=0, end_frame=-1), total)
    strokes = p["strokes"]
    # 帧尺寸
    width, height = 0, 0
    if source and source.get("width") and source.get("height"):
        width, height = int(source["width"]), int(source["height"])
    elif frame_dir and os.path.isdir(frame_dir):
        from PIL import Image
        path = os.path.join(frame_dir, "frame_%04d.png" % frame_idx)
        if os.path.isfile(path):
            with Image.open(path) as img:
                width, height = img.size
    if not width or not height:
        raise BridgeError("PARAM_INVALID", "读不到当前帧尺寸，无法换算笔触坐标。")
    if not strokes_at(strokes, frame_idx, ("fg", "bg")):
        raise BridgeError(
            "PARAM_INVALID",
            "当前帧还没有前景/背景笔触：先在画面上画一笔（左键前景、Alt 背景）。")
    seed_path = params.get("seed_mask_path") or _find_segment_frame_file(
        out_dir, frame_idx)
    points_raw = raw_prompt_count(strokes, frame_idx, width, height)
    preview_model = PREVIEW_MODEL_FOR[p["model"]]
    mask_path = os.path.join(out_dir, "roto", "preview", "preview_mask.png")
    os.makedirs(os.path.dirname(mask_path), exist_ok=True)
    p["config"] = params.get("config") or ""
    try:
        # 背景点贪心试加验收：会把主体打洞的背景点自动不用，
        # 多画背景笔不再斑驳（fat_mis 第31帧实测修复）。
        points, labels, greedy, final_mask = _greedy_anchor_points(
            p, strokes, frame_idx, width, height, seed_path, source,
            frame_dir, out_dir, node_id=params.get("node_id", ""))
        shutil.copyfile(final_mask, mask_path)
        result = greedy["result"]
    except BridgeError:
        raise
    except Exception as e:  # noqa: BLE001
        raise BridgeError(
            "PREVIEW_FAILED",
            "Roto 画笔预览失败：%s\n第一次加载模型较慢，再画一笔试一次。" % e)
    coverage = greedy["coverage"]
    out = {
        "mask": mask_path,
        "frame": result.get("frame", frame_idx),
        "coverage": coverage,
        "ms": result.get("ms", 0),
        "width": result.get("width", width),
        "height": result.get("height", height),
        "cache_hit": bool(result.get("cache_hit", False)),
        "encode_ms": result.get("encode_ms", 0.0),
        "decode_ms": result.get("decode_ms", 0.0),
        "feature_cache_size": result.get("feature_cache_size", 0),
        "model_used": preview_model,
        "points": len(points),
        "points_raw": points_raw,
        "points_capped": points_raw > len(points),
        "bg_only": not strokes_at(strokes, frame_idx, ("fg",)),
    }
    # 占比异常骤降警告：多半是背景笔压到主体了，提醒而不是默默斑驳。
    prev = params.get("prev_coverage")
    if isinstance(prev, (int, float)) and prev > 0.01 \
            and coverage < 0.6 * float(prev):
        out["warning"] = (
            "预览占比从 %.1f%% 骤降到 %.1f%%：背景笔可能压到主体了，"
            "检查最近一笔背景笔的位置，或撤销它。"
            % (float(prev) * 100.0, coverage * 100.0))
    elif greedy["rejected_bg"]:
        out["warning"] = (
            "有 %d 个背景点试加后会把主体打洞，已自动不用（保留 %d 个）："
            "多画背景笔不会再斑驳；想剔除的物体没去掉时，"
            "把背景笔直接画在它上面再试。"
            % (greedy["rejected_bg"], greedy["accepted_bg"]))
    elif out["points_capped"]:
        out["warning"] = (
            "提示点已全局限额（原始 %d 个 → 实际 %d 个）："
            "背景点逐个试加验收，只保留不打洞的。"
            % (points_raw, len(points)))
    return out


# ---- 分段传播 ----------------------------------------------------------------

def do_roto_brush(params):
    """Roto 画笔主任务：单帧预览之外的分段传播 → 精修 → 后处理 → 写最终序列。"""
    out_dir = require_out_dir(params)
    source = params.get("video_source")
    frame_dir = params.get("frame_dir") or ""
    total_all = _total_frames(params)
    if total_all <= 0:
        raise BridgeError(
            "NO_FRAME_DIR",
            "没有素材帧：先在导入节点导入视频/图片序列，再运行 Roto 画笔。")
    p = _parse_roto_params(params, total_all)
    p["config"] = params.get("config") or ""
    strokes = p["strokes"]
    if not strokes:
        raise BridgeError("PARAM_INVALID", "还没有任何笔触：先在画面上画一笔前景笔。")
    start, end = p["start_frame"], p["end_frame"]
    plan = plan_segments(strokes, start, end, p["track_direction"], p["base_frame"])
    base = plan["base_frame"]
    model_id = p["model"]
    require_module("sam2")
    require_model(model_id)
    if model_id == "matanyone2":
        require_module("matanyone2")
        require_model_for_node("matanyone2", "matanyone2", "MatAnyone 模型。")
    _check_stop("Roto 画笔")
    # 常驻预览会话占着显存：整段任务开始前先放掉，把显存让给 runner。
    sam2_live.release()
    source_key = _source_key(params, source, frame_dir, total_all)
    reader = _frame_source(params, source, frame_dir, total_all)
    try:
        width, height = reader.size()
        n_out = end - start + 1
        progress = {"done": 0, "total": max(1, len(plan["segments"]) + 2 * n_out)}

        def tick(label, frame=0, **detail):
            progress["done"] += 1
            emit_progress("rotoBrush", progress["done"], progress["total"],
                          stage=label, at_frame=frame, **detail)

        # 1) 每个锚点独立传播并缓存（同锚点笔触没变就复用整段缓存）。
        segment_info = {}
        # 只背景笔修正段依赖种子段先算完（种子 mask 在种子段缓存里）；
        # 前景段先行、修正段随后，所有权拼合顺序不变。
        ordered_segments = sorted(
            plan["segments"], key=lambda s: bool(s.get("bg_only")))
        emit_progress("rotoBrush", progress["done"], progress["total"],
                      stage="传播中（整段计算，进度暂时不动）")
        for seg in ordered_segments:
            _check_stop("Roto 分段传播")
            anchor = seg["anchor"]
            cache_lo, cache_hi = seg["cache_lo"], seg["cache_hi"]
            seg_dir = _seg_dir(out_dir, anchor, start, end)
            seed_path = None
            seed_key = ""
            if seg.get("bg_only"):
                seed_info = segment_info.get(seg.get("seed_anchor"))
                if seed_info is None:
                    raise BridgeError(
                        "PARAM_INVALID",
                        "第 %d 帧只有背景笔，但种子段（第 %s 帧）还没算："
                        "先画一笔前景笔并传播，再来修正。"
                        % (anchor, seg.get("seed_anchor")))
                seed_path = os.path.join(
                    seed_info["dir"],
                    "%s%04d.png" % (seed_info["prefix"], anchor))
                if not os.path.isfile(seed_path):
                    raise BridgeError(
                        "PARAM_INVALID",
                        "第 %d 帧只有背景笔，种子段没有传播到这一帧："
                        "先运行一次传播，再只画背景笔修正。" % anchor)
                with open(seed_path, "rb") as handle:
                    seed_key = sha1_of(
                        seed_info["fingerprint"] + sha1_of(handle.read()))
            fingerprint = _segment_fingerprint(
                p, source_key, anchor, start, end, model_id, seed_key)
            meta = _read_meta(seg_dir)
            soft = model_id == "matanyone2"
            if meta and meta.get("fingerprint") == fingerprint \
                    and _segment_complete(seg_dir, meta, cache_lo, cache_hi, soft):
                reused = True
                lost = [f for f in (meta.get("lost") or [])
                        if cache_lo <= f <= cache_hi]
                files = list(meta.get("files") or [])
            else:
                reused = False
                _clear_segment(seg_dir)
                if model_id == "matanyone2":
                    _seed_sam_mask(seg_dir, p, source, frame_dir, anchor,
                                   width, height, seed_path)
                    _run_matanyone_segment(seg_dir, p, source, frame_dir, anchor,
                                           cache_lo, cache_hi, width, height,
                                           reader if source else None,
                                           _seed_mask_for(seg_dir, anchor))
                    prefix = "alpha_"
                else:
                    _run_sam_segment(seg_dir, p, source, frame_dir, model_id,
                                     anchor, cache_lo, cache_hi, width,
                                     height, seed_path)
                    prefix = "mask_"
                files = ["%s%04d.png" % (prefix, f)
                         for f in range(cache_lo, cache_hi + 1)]
                lost = _lost_for_segment(seg_dir, prefix, anchor,
                                         cache_lo, cache_hi,
                                         p["track_direction"])
                meta = {"fingerprint": fingerprint, "anchor": anchor,
                        "range": [start, end], "cache_range": [cache_lo, cache_hi],
                        "direction": p["track_direction"], "model": model_id,
                        "soft_alpha": soft, "files": files,
                        "lost": lost, "prefix": prefix,
                        "bg_only": bool(seg.get("bg_only")),
                        "seed_anchor": seg.get("seed_anchor")}
                tmp = os.path.join(seg_dir, "meta.json.part")
                with open(tmp, "w", encoding="utf-8") as handle:
                    json.dump(meta, handle, ensure_ascii=False, indent=2)
                os.replace(tmp, os.path.join(seg_dir, "meta.json"))
            segment_info[anchor] = {"dir": seg_dir, "prefix": meta.get("prefix") or (
                "alpha_" if soft else "mask_"), "reused": reused,
                "lost": lost, "fingerprint": fingerprint,
                "cache_lo": cache_lo, "cache_hi": cache_hi,
                "bg_only": bool(seg.get("bg_only")),
                "seed_anchor": seg.get("seed_anchor")}
            _set_partial(out_dir=out_dir, segments=len(segment_info))
            tick("propagate", anchor, anchor=anchor, reused=reused)

        # 2) 按所有权拼出每帧基础 alpha（MatAnyone 保持软 alpha 不二值化）。
        import numpy as np
        from PIL import Image
        frames = list(range(start, end + 1))
        base_alphas = {}
        owner_of = {}
        base_file_of = {}
        lost_frames = []
        for frame in frames:
            _check_stop("Roto 拼合分段")
            anchor = owner_for(plan, frame)
            owner_of[frame] = anchor
            if anchor is None:
                base_alphas[frame] = np.zeros((height, width), dtype=np.float32)
                base_file_of[frame] = None
                continue
            info = segment_info[anchor]
            path = os.path.join(info["dir"], "%s%04d.png" % (info["prefix"], frame))
            if not os.path.isfile(path):
                raise BridgeError(
                    "RUNNER_FAILED",
                    "分段缓存缺帧：锚点 %d 没有第 %d 帧的结果（%s）。重新运行。"
                    % (anchor, frame, path))
            with Image.open(path) as img:
                arr = np.asarray(img.convert("L"), dtype=np.float32) / 255.0
            if arr.shape != (height, width):
                raise BridgeError(
                    "MASK_VIDEO_SIZE_MISMATCH",
                    "分段缓存尺寸 %dx%d 与素材 %dx%d 不一致。"
                    % (arr.shape[1], arr.shape[0], width, height))
            base_alphas[frame] = arr
            base_file_of[frame] = path
            if frame in info["lost"]:
                lost_frames.append(frame)

        # 3) 精修笔：区域随所属传播段带到段内每一帧，逐帧过 ViTMatte。
        refined = {}
        refine_frames = set()
        refine_stats = {}
        emit_progress("rotoBrush", progress["done"], progress["total"],
                      stage="精修中（批量计算发丝边缘）")
        if p["refine_enable"]:
            refine_needed = any(s["kind"] == "refine" for s in strokes)
            if refine_needed:
                refined, refine_frames, refine_stats = _apply_refine(
                    out_dir, p, source_key, reader, plan, frames, owner_of,
                    base_alphas, base_file_of, width, height, tick)
        for frame, alpha in refined.items():
            base_alphas[frame] = alpha

        # 4) 后处理 + 写最终 alpha/fg 序列。
        groups = {}
        for frame in frames:
            anchor = owner_of[frame]
            groups[frame] = ("frame", frame) if anchor is None \
                else (anchor, frame in refine_frames)
        rgb_by_frame = {}
        for frame in frames:
            _check_stop("Roto 写帧")
            rgb_by_frame[frame] = reader.rgb(frame).astype(np.float32) / 255.0
        # 基础 alpha（传播+精修、后处理之前）单独存：冻结只锁它，
        # Feather/Contrast/Shift/Chatter/去溢色之后可实时重套。
        write_base_sequence(out_dir, frames, rgb_by_frame, base_alphas)
        processed = apply_post(base_alphas, None, groups, p)
        fg_files, alpha_files = write_sequence(
            out_dir, frames, rgb_by_frame, processed, p)
        cleanup_old_frames(out_dir, n_out)
        # 全部写出成功后才失效旧冻结并记录结果指纹（失败时冻结保留）。
        clear_frozen(out_dir)
        manifest_path = _result_manifest_path(out_dir)
        os.makedirs(os.path.dirname(manifest_path), exist_ok=True)
        with open(manifest_path, "w", encoding="utf-8") as fh:
            json.dump({"fingerprint": _params_fingerprint(params),
                       "seg_fingerprint": _seg_fingerprint(params),
                       "post": post_params(params),
                       "groups": [list(groups[f]) for f in frames],
                       "frame_count": n_out, "source": source_key}, fh)
    finally:
        reader.close()

    anchors_out = [a - start for a in plan["anchors"]]
    tracking = {
        "dir": out_dir, "frames": list(range(n_out)),
        "marks": anchors_out, "reference": base - start,
        "pending": [], "lost": sorted({f - start for f in lost_frames}),
        "base_frame": base - start, "model": model_id,
        "segments": [{"anchor": s["anchor"] - start, "lo": s["lo"] - start,
                      "hi": s["hi"] - start,
                      "reused": segment_info[s["anchor"]]["reused"],
                      "bg_only": bool(s.get("bg_only")),
                      "seed_anchor": (None if s.get("seed_anchor") is None
                                      else s["seed_anchor"] - start)}
                     for s in plan["segments"]],
        "refined": sorted(f - start for f in refine_frames),
        "refine_stats": refine_stats,
        "source": source_key,
    }
    routes = {"fg": fg_files, "alpha": alpha_files}
    outputs = build_outputs(params.get("node_id", ""), out_dir, routes)
    outputs["frame_count"] = n_out
    outputs["tracking"] = tracking
    outputs["frozen"] = False
    result = {"outputs": outputs, "fg": fg_files, "alpha": alpha_files,
              "frame_count": n_out, "tracking": tracking, "frozen": False}
    lost_out = sorted({f - start for f in lost_frames})
    if lost_out:
        result["warning"] = (
            "第 %s 帧疑似跟丢（空 mask 或相邻帧面积突变超过 4 倍/小于 1/4），"
            "时间轴已标红；在这些帧补一笔修正笔再运行，只重算该帧之后的段。"
            % "、".join(str(f) for f in lost_out[:12]))
    tick("done", end)
    return result


def do_roto_refine_preview(params):
    """单帧精修预览：精修笔松手即看当前帧软 alpha（治盲画）。

    基础 alpha 优先用界面传来的当前预览/结果 mask，其次分段缓存，
    再其次对当前帧提示笔现算 SAM 预览。精修结果与整段共用缓存
    指纹，整段跑到这一帧直接命中。只读通道，不占长任务位；
    界面用代次号作废过期回包，新笔触不被在飞预览阻塞。
    """
    running = current_task()
    if running is not None:
        raise BridgeError(
            "TASK_ALREADY_RUNNING",
            "有任务在跑（%s），精修预览等它跑完再画。" % running["method"])
    started = time.perf_counter()
    out_dir = require_out_dir(params)
    source = params.get("video_source")
    frame_dir = params.get("frame_dir") or ""
    total = _total_frames(params)
    if total <= 0:
        raise BridgeError(
            "NO_FRAME_DIR",
            "没有帧文件夹：先在导入节点导入视频/图片序列，再画精修笔。")
    frame_idx = _as_int(params, "frame_idx", 0, 0, 10 ** 9, "画笔帧")
    if frame_idx >= total:
        raise BridgeError(
            "PARAM_INVALID",
            "画笔帧 %d 超出范围：这段片子只有 %d 帧（0 到 %d）。"
            % (frame_idx, total, total - 1))
    p = _parse_roto_params(dict(params, start_frame=0, end_frame=-1), total)
    p["config"] = params.get("config") or ""
    if not any(s["kind"] == "refine" for s in p["strokes"]):
        raise BridgeError(
            "PARAM_INVALID",
            "还没有精修笔：切到精修笔工具，沿头发/半透明边缘画一笔。")
    if not p["refine_enable"]:
        raise BridgeError(
            "PARAM_INVALID",
            "精修开关是关的：先在参数里打开「精修」，再画精修笔。")
    source_key = _source_key(params, source, frame_dir, total)
    reader = _frame_source(params, source, frame_dir, total)
    try:
        width, height = reader.size()
        base_path = params.get("base_mask_path") or _find_segment_frame_file(
            out_dir, frame_idx)
        base_source = "segment" if base_path else ""
        if params.get("base_mask_path"):
            base_source = "preview"
        if not base_path or not os.path.isfile(base_path):
            if not strokes_at(p["strokes"], frame_idx, ("fg", "bg")):
                raise BridgeError(
                    "PARAM_INVALID",
                    "当前帧还没有基础分割：先画前景笔出预览或运行传播，"
                    "再画精修笔看效果。")
            preview = do_roto_preview(params)
            base_path = preview["mask"]
            base_source = "preview"
        base_alpha = _load_alpha_array(base_path)
        if base_alpha.shape != (height, width):
            raise BridgeError(
                "MASK_VIDEO_SIZE_MISMATCH",
                "基础 mask 尺寸 %dx%d 与素材 %dx%d 不一致。"
                % (base_alpha.shape[1], base_alpha.shape[0], width, height))
        model_obj, refine_path = _refine_model(p)
        family = model_obj.get("family", "")
        job = _prepare_refine_job(out_dir, p, source_key, reader, frame_idx,
                                  base_alpha, base_path, width, height,
                                  family)
        if job is None:
            raise BridgeError(
                "PARAM_INVALID",
                "精修笔区域没有落到主体边缘附近：沿头发/半透明边缘重画一笔。")
        stats = _run_refine_jobs([job], p, refine_path, family,
                                 width, height)
        import numpy as np
        from PIL import Image
        processed = apply_post({frame_idx: job["merged"]}, None,
                               {frame_idx: ("preview", True)}, p)[frame_idx]
        rgb = reader.rgb(frame_idx).astype(np.float32) / 255.0
        fg, alpha_u8 = finish_frame(rgb, processed, p)
        preview_dir = os.path.join(out_dir, "roto", "preview")
        os.makedirs(preview_dir, exist_ok=True)
        alpha_path = os.path.join(preview_dir, "refine_alpha.png")
        fg_path = os.path.join(preview_dir, "refine_fg.png")
        Image.fromarray(alpha_u8, "L").save(alpha_path + ".part",
                                            format="PNG", compress_level=1)
        os.replace(alpha_path + ".part", alpha_path)
        Image.fromarray(fg, "RGBA").save(fg_path + ".part", format="PNG",
                                         compress_level=1)
        os.replace(fg_path + ".part", fg_path)
        soft = int(((processed > 0.03) & (processed < 0.97)).sum())
        return {
            "mask": alpha_path, "fg": fg_path, "frame": frame_idx,
            "coverage": float((processed > 0.5).mean()),
            "soft_pixels": soft,
            "ms": round((time.perf_counter() - started) * 1000.0, 1),
            "cache_hit": bool(job["cache_hit"]),
            "load_ms": stats["load_ms"],
            "infer_ms": stats["infer_ms_total"],
            "base_source": base_source,
            "width": width, "height": height,
            "refine_preview": True,
        }
    finally:
        reader.close()


def _scan_root_count(out_dir):
    count = 0
    while os.path.isfile(os.path.join(out_dir, "alpha_%04d.png" % count)) \
            and os.path.isfile(os.path.join(out_dir, "fg_%04d.png" % count)):
        count += 1
    return count



def _result_manifest_path(out_dir):
    return os.path.join(out_dir, "roto", "result_manifest.json")


def _params_fingerprint(params):
    """笔触+生效参数指纹：冻结前与结果 manifest 比对，防旧结果冒充新参数。"""
    keys = ("strokes", "track_direction", "feather", "contrast", "shift_edge",
            "reduce_chatter", "model", "refine_enable", "trimap_erode",
            "trimap_dilate", "refine_model", "refine_band", "despill",
            "despill_strength", "despill_radius",
            "base_frame", "start_frame", "end_frame")
    return sha1_of({k: params.get(k) for k in keys})


# 分割类参数：改了基础 alpha 就失效（必须重传播/重精修）。
# 后处理类（feather/contrast/shift_edge/reduce_chatter/despill*）
# 不在这里：冻结后可调，实时重套不重传播（对标 AE Freeze）。
_SEG_KEYS = ("strokes", "track_direction", "model", "refine_enable",
             "trimap_erode", "trimap_dilate", "refine_model", "refine_band",
             "threshold", "fill_hole", "precision",
             "base_frame", "start_frame", "end_frame")


def _seg_fingerprint(params):
    return sha1_of({k: params.get(k) for k in _SEG_KEYS})


def _read_result_manifest(out_dir):
    path = _result_manifest_path(out_dir)
    if not os.path.isfile(path):
        return {}
    try:
        with open(path, encoding="utf-8") as fh:
            return json.load(fh)
    except (OSError, ValueError):
        return {}


def do_roto_freeze(params):
    out_dir = require_out_dir(params)
    count = _scan_root_count(out_dir)
    if count <= 0:
        raise BridgeError(
            "PARAM_INVALID",
            "还没有可冻结的结果：先运行 Roto 画笔节点算完整段，再点冻结。")
    manifest = _read_result_manifest(out_dir)
    seg_fp = _seg_fingerprint(params)
    root_post_matches = True
    if manifest:
        if manifest.get("seg_fingerprint"):
            # 新版结果：只认分割指纹，后处理改过也能冻（成品按
            # 当前后处理从基础 alpha 现套）；分割改过仍拒绝旧结果。
            if manifest["seg_fingerprint"] != seg_fp:
                raise BridgeError(
                    "PARAM_INVALID",
                    "笔触或分割参数已改动、结果还没重算，不能冻结旧结果："
                    "先运行 Roto 画笔节点，再点冻结。")
            root_post_matches = manifest.get("post") == post_params(params)
        elif manifest.get("fingerprint") != _params_fingerprint(params):
            raise BridgeError(
                "PARAM_INVALID",
                "笔触或参数已改动、结果还没重算，不能冻结旧结果："
                "先运行 Roto 画笔节点，再点冻结。")
        if manifest.get("frame_count") not in (None, count):
            raise BridgeError(
                "PARAM_INVALID",
                "结果帧数与上次运行不一致（%s 对 %d），先重跑再冻结。"
                % (manifest.get("frame_count"), count))
    fingerprint = _freeze_fingerprint(params, out_dir, count)
    frozen = freeze_sequence(dict(params, frame_count=count), fingerprint,
                             seg_fingerprint=seg_fp,
                             groups=manifest.get("groups"),
                             root_post_matches=root_post_matches)
    outputs = build_outputs(params.get("node_id", ""), out_dir,
                            {"fg": frozen["fg_files"], "alpha": frozen["alpha_files"]})
    outputs["frame_count"] = count
    outputs["frozen"] = True
    outputs["frozen_dir"] = frozen["dir"]
    outputs["frozen_fingerprint"] = fingerprint
    if isinstance(params.get("tracking"), dict):
        outputs["tracking"] = params["tracking"]
    # 冻结输出走了 frozen/ 目录；老字段仍带路径，方便调用方直读。
    return {"frozen": True, "outputs": outputs,
            "fg": frozen["fg_files"], "alpha": frozen["alpha_files"],
            "frame_count": count, "fingerprint": fingerprint}


def do_roto_apply_post(params):
    """后处理实时套用：冻结时套到 frozen/，未冻结套到节点输出。

    只从已存基础 alpha（传播+精修）重算 Feather/Contrast/Shift/
    Chatter/去溢色，绝不重传播。分割类改动指纹对不上就拒绝；
    没有基础 alpha（旧版结果/没跑过）回 applied=False 让界面
    按老路标脏重跑；旧版 v1 冻结则明说未套用（见 roto_post）。
    """
    out_dir = require_out_dir(params)
    seg_fp = _seg_fingerprint(params)
    if read_frozen_manifest(out_dir):
        result = apply_frozen_post(params, seg_fp)
        outputs = build_outputs(params.get("node_id", ""), out_dir,
                                {"fg": result["fg_files"],
                                 "alpha": result["alpha_files"]})
        outputs["frame_count"] = result["frame_count"]
        outputs["frozen"] = True
        if isinstance(params.get("tracking"), dict):
            outputs["tracking"] = params["tracking"]
        result["outputs"] = outputs
        return result
    manifest = _read_result_manifest(out_dir)
    count = int(manifest.get("frame_count", 0) or 0)
    base = os.path.join(out_dir, "roto", "base")
    if not manifest.get("seg_fingerprint") or count <= 0:
        return {"applied": False, "reason": "no_base",
                "message": "还没有基础 alpha（先运行整段），后处理改动"
                           "等下次运行生效。"}
    if manifest["seg_fingerprint"] != seg_fp:
        return {"applied": False, "reason": "seg_changed",
                "message": "笔触或分割参数已改动，后处理等重跑传播后"
                           "一起生效。"}
    post = post_params(params)
    if manifest.get("post") == post:
        return {"applied": False, "unchanged": True, "frame_count": count}
    fg_files, alpha_files, ms = materialize_post(
        base, out_dir, count, post, manifest.get("groups"))
    manifest["post"] = post
    manifest["fingerprint"] = _params_fingerprint(params)
    with open(_result_manifest_path(out_dir), "w", encoding="utf-8") as fh:
        json.dump(manifest, fh)
    outputs = build_outputs(params.get("node_id", ""), out_dir,
                            {"fg": fg_files, "alpha": alpha_files})
    outputs["frame_count"] = count
    outputs["frozen"] = False
    if isinstance(params.get("tracking"), dict):
        outputs["tracking"] = params["tracking"]
    return {"applied": True, "frozen": False, "frame_count": count,
            "ms": ms, "fg_files": fg_files, "alpha_files": alpha_files,
            "outputs": outputs, "propagated": False}


def do_roto_unfreeze(params):
    out_dir = params.get("out_dir", "")
    if not isinstance(out_dir, str) or not out_dir:
        raise BridgeError("PARAM_INVALID", "没给节点输出目录（out_dir），无法解冻。")
    manifest = read_frozen_manifest(out_dir)
    removed = clear_frozen(out_dir)
    count = _scan_root_count(out_dir) if os.path.isdir(out_dir) else 0
    outputs = {}
    if count > 0:
        files_alpha = [os.path.join(out_dir, "alpha_%04d.png" % i)
                       for i in range(count)]
        files_fg = [os.path.join(out_dir, "fg_%04d.png" % i)
                    for i in range(count)]
        outputs = build_outputs(params.get("node_id", ""), out_dir,
                                {"fg": files_fg, "alpha": files_alpha})
        outputs["frame_count"] = count
        outputs["frozen"] = False
    return {"frozen": False, "removed": bool(removed),
            "outputs": outputs, "had_manifest": bool(manifest),
            "frame_count": count}

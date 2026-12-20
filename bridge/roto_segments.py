# -*- coding: utf-8 -*-
"""Roto 分段传播：素材读取、锚点提示点（含只背景笔种子点）、
按锚点分段的 SAM/MatAnyone 传播与段缓存指纹。

桥方法入口在 roto_nodes；本文件只放可复用的传播机制。
段指纹覆盖种子来源（只背景笔修正段含种子段指纹与种子 mask
内容哈希），防止旧段缓存污染修正结果。
"""
from __future__ import annotations

import json
import os
import shutil
from fractions import Fraction

from common import (
    BridgeError, _expand_pattern, require_model, require_module,
    sequence_window,
)
from roto_refine import _load_alpha_array
from roto_strokes import (
    BG_PROMPT_CAP, PREVIEW_MODEL_FOR, bg_candidate_points,
    bg_trial_accepted, canonical, prompt_points_for_frame,
    seed_prompt_points, sha1_of, strokes_at, strokes_fingerprint,
)
from task_control import _check_stop, run_runner
import sam2_live


def _source_key(params, source, frame_dir, total):
    if source:
        return sha1_of({"id": source.get("id", ""), "path": source.get("path", ""),
                        "stamp": source.get("stamp", ""), "origin": source.get("origin", 0),
                        "width": source.get("width", 0), "height": source.get("height", 0)})
    first = os.path.join(frame_dir, "frame_0000.png") if frame_dir else ""
    stamp = os.path.getmtime(first) if first and os.path.isfile(first) else 0
    return sha1_of({"dir": frame_dir, "count": total, "stamp": stamp})


def _frame_source(params, source, frame_dir, total):
    """帧读取器：优先 video_source（原片/序列），否则 frame_%04d.png 目录。"""
    if source:
        from source_video import Reader
        reader = Reader(source)
        return _SourceReader(reader, total, None)
    if not frame_dir or not os.path.isdir(frame_dir):
        raise BridgeError(
            "NO_FRAME_DIR",
            "没有帧文件夹：先在导入节点导入视频/图片序列，再运行 Roto 画笔。")
    return _SourceReader(None, total, frame_dir)


class _SourceReader:
    """统一读原片 RGB 帧（0..total-1），带一个小 LRU 降低重复解码。"""

    def __init__(self, reader, total, frame_dir):
        self.reader = reader
        self.frame_dir = frame_dir
        self.total = total
        self.rate = 25.0
        if reader is not None:
            self.width = reader.source.get("width") or 0
            self.height = reader.source.get("height") or 0
            rate = reader.rate
            try:
                self.rate = float(rate) if rate else 25.0
            except (TypeError, ValueError):
                self.rate = 25.0
        else:
            from PIL import Image
            path = os.path.join(frame_dir, "frame_0000.png")
            with Image.open(path) as img:
                self.width, self.height = img.size
        self._cache = {}

    def pil(self, index):
        from PIL import Image
        image = self._cache.get(index)
        if image is not None:
            return image
        if self.reader is not None:
            image = self.reader.image(index).convert("RGB")
        else:
            path = os.path.join(self.frame_dir, "frame_%04d.png" % index)
            if not os.path.isfile(path):
                raise BridgeError("FILE_NOT_FOUND", "第 %d 帧不存在：%s" % (index, path))
            with Image.open(path) as img:
                image = img.convert("RGB")
        if len(self._cache) > 32:
            self._cache.clear()
        self._cache[index] = image
        return image

    def rgb(self, index):
        import numpy as np
        return np.asarray(self.pil(index), dtype=np.uint8)

    def size(self):
        if self.width and self.height:
            return self.width, self.height
        return self.pil(0).size

    def close(self):
        if self.reader is not None:
            self.reader.close()
        self._cache.clear()


def _total_frames(params):
    source = params.get("video_source")
    if source:
        return int(source.get("frame_count") or 0)
    frame_dir = params.get("frame_dir") or ""
    if frame_dir and os.path.isdir(frame_dir):
        return len(_expand_pattern(os.path.join(frame_dir, "frame_%04d.png")))
    return 0




def _anchor_points(strokes, anchor, width, height, seed_mask_path=None):
    """锚点帧提示点：有前景笔走正常采样+全局限额；只背景笔时以
    已有传播 mask 深内部采样前景种子点 + 背景负点（AE 式修正）。"""
    points, labels = prompt_points_for_frame(strokes, anchor, width, height)
    if any(v == 1 for v in labels):
        return points, labels
    bg_points = [pt for pt, lab in zip(points, labels) if lab == 0]
    if not bg_points:
        return points, labels
    if not seed_mask_path or not os.path.isfile(seed_mask_path):
        raise BridgeError(
            "PARAM_INVALID",
            "第 %d 帧只有背景笔，还没有可作种子的传播结果："
            "先画一笔前景笔并运行传播，之后就能在问题帧只画背景笔修正。"
            % anchor)
    seed_alpha = _load_alpha_array(seed_mask_path)
    if seed_alpha.shape != (height, width):
        raise BridgeError(
            "MASK_VIDEO_SIZE_MISMATCH",
            "种子 mask 尺寸 %dx%d 与素材 %dx%d 不一致，不能作修正种子。"
            % (seed_alpha.shape[1], seed_alpha.shape[0], width, height))
    fg_points = seed_prompt_points(seed_alpha >= 0.5, bg_points)
    if not fg_points:
        raise BridgeError(
            "PARAM_INVALID",
            "第 %d 帧的传播 mask 是空的，没法作修正种子："
            "在这一帧画一笔前景笔再运行。" % anchor)
    return fg_points + bg_points, [1] * len(fg_points) + [0] * len(bg_points)


def _greedy_anchor_points(params, strokes, anchor, width, height,
                          seed_mask_path, source, frame_dir, out_dir,
                          node_id="", release_after=False):
    """锚点提示点（贪心试加版）：背景点逐个试解码验收再用。

    旧策略按距离选 3 个背景点，fat_mis 第 31 帧 6 笔背景笔
    把主体打斑驳（19.3%→17.7%）。现在：先纯前景解码作基准，
    背景候选点（后画优先）逐个试加，删除量/删除位置过验收
    才保留（bg_trial_accepted），最多保留 BG_PROMPT_CAP 个。
    预览与传播共用本函数，所见即所得。返回
    (points, labels, info, final_mask_path)；final_mask 是接受
    集的解码结果。无背景笔时只解码一次。解码失败向上抛，
    调用方决定是否回退旧选点。
    """
    import numpy as np
    from PIL import Image
    base_points, base_labels = _anchor_points(
        strokes, anchor, width, height, seed_mask_path)
    fg_points = [p for p, l in zip(base_points, base_labels) if l == 1]
    candidates = bg_candidate_points(strokes, anchor, width, height,
                                     fg_points)
    preview_dir = os.path.join(out_dir, "roto", "preview")
    os.makedirs(preview_dir, exist_ok=True)
    trial_path = os.path.join(preview_dir, "greedy_trial_mask.png")
    final_path = os.path.join(preview_dir, "greedy_final_mask.png")
    preview_model = PREVIEW_MODEL_FOR[params["model"]]
    require_module("sam2")
    _model, model_path = require_model(preview_model)

    def decode(points, labels, mask_path):
        payload = {
            "frame_dir": frame_dir or "", "model_path": model_path,
            "config": params.get("config") or "",
            "precision": params["precision"], "out_dir": out_dir,
            "node_id": node_id, "frame_idx": anchor, "obj_id": 1,
            "points": points, "labels": labels,
            "threshold": params["threshold"],
            "fill_hole": params["fill_hole"], "mask_path": mask_path,
        }
        if source:
            payload["video_source"] = source
        result = sam2_live.roto(payload)
        with Image.open(result.get("mask") or mask_path) as img:
            mask = np.asarray(img.convert("L")) > 127
        return mask, result

    cur_mask, result = decode(fg_points, [1] * len(fg_points), final_path)
    baseline_area = int(cur_mask.sum())
    accepted, rejected = [], 0
    for cand in candidates:
        if len(accepted) >= BG_PROMPT_CAP:
            break
        trial_points = fg_points + accepted + [cand]
        trial_labels = [1] * len(fg_points) + [0] * (len(accepted) + 1)
        trial_mask, trial_result = decode(trial_points, trial_labels,
                                          trial_path)
        if bg_trial_accepted(cur_mask, trial_mask, cand,
                             baseline_area, width):
            accepted.append(cand)
            cur_mask = trial_mask
            result = trial_result
            shutil.copyfile(trial_path, final_path)
        else:
            rejected += 1
    points = fg_points + accepted
    labels = [1] * len(fg_points) + [0] * len(accepted)
    info = {"accepted_bg": len(accepted), "rejected_bg": rejected,
            "candidates_bg": len(candidates), "result": result,
            "coverage": float(cur_mask.mean()) if cur_mask.size else 0.0}
    if release_after:
        # 整段 runner 马上要加载模型：放掉常驻预览会话让显存。
        sam2_live.release()
    return points, labels, info, final_path


def _find_segment_frame_file(out_dir, frame):
    """在分段缓存里找某帧已有的传播 mask/alpha（最新的一份）。"""
    root = os.path.join(out_dir, "roto", "segments")
    if not os.path.isdir(root):
        return None
    best = None
    for name in os.listdir(root):
        seg_dir = os.path.join(root, name)
        if not os.path.isdir(seg_dir):
            continue
        for prefix in ("mask_", "alpha_"):
            path = os.path.join(seg_dir, "%s%04d.png" % (prefix, frame))
            if os.path.isfile(path):
                stamp = os.path.getmtime(path)
                if best is None or stamp > best[0]:
                    best = (stamp, path)
    return best[1] if best else None





def _seg_dir(out_dir, anchor, start, end):
    return os.path.join(out_dir, "roto", "segments",
                        "%d-%d-%d" % (anchor, start, end))


def _segment_fingerprint(params, source_key, anchor, start, end, model_id,
                         seed_key=""):
    """段缓存指纹：只认这个锚点自己的笔触和输入/模型设置。

    不含相邻锚点/区间边界：在第 k 帧补笔时，它之前的锚点段指纹不变，
    旧缓存只有覆盖范围够用就直接复用，只重算第 k 帧之后的新段。
    """
    strokes = params["strokes"]
    anchor_strokes = strokes_at(strokes, anchor, ("fg", "bg"))
    return sha1_of({
        "v": 6,  # v6: 背景点贪心试加验收选点（防多笔斑驳）
        # 只背景笔修正段的种子来源（种子段指纹+种子 mask 内容）：
        # 种子变了修正段必须重算，防旧段缓存污染。
        "seed": seed_key,
        "source": source_key,
        "model": model_id,
        "anchor": anchor,
        "clip": [start, end],
        "direction": params["track_direction"],
        "strokes": strokes_fingerprint(anchor_strokes),
        "threshold": params["threshold"],
        "fill_hole": params["fill_hole"],
        "precision": params["precision"],
    })


def _read_meta(seg_dir):
    path = os.path.join(seg_dir, "meta.json")
    if not os.path.isfile(path):
        return None
    try:
        with open(path, "r", encoding="utf-8") as handle:
            return json.load(handle)
    except (OSError, ValueError):
        return None


def _clear_segment(seg_dir):
    os.makedirs(seg_dir, exist_ok=True)
    for name in os.listdir(seg_dir):
        if name.startswith(("mask_", "alpha_")) and name.endswith(".png") \
                or name == "meta.json":
            try:
                os.remove(os.path.join(seg_dir, name))
            except OSError:
                pass


def _segment_complete(seg_dir, meta, lo, hi, soft):
    """旧缓存是否仍覆盖本次需要的 [lo, hi] 且文件齐全。"""
    if not meta or not meta.get("files"):
        return False
    cached = meta.get("cache_range") or []
    if len(cached) != 2 or not (cached[0] <= lo and hi <= cached[1]):
        return False
    prefix = "alpha_" if soft else "mask_"
    for frame in range(lo, hi + 1):
        if not os.path.isfile(os.path.join(seg_dir, "%s%04d.png" % (prefix, frame))):
            return False
    return True


def _propagation_order(anchor, lo, hi, direction):
    """按 runner 实际传播顺序列出段内帧（用于逐帧面积/跟丢检查）。"""
    if direction == "backward":
        return [anchor] + list(range(anchor - 1, lo - 1, -1))
    if direction == "forward":
        return list(range(anchor, hi + 1))
    return list(range(anchor, hi + 1)) + list(range(anchor - 1, lo - 1, -1))


def _lost_for_segment(seg_dir, prefix, anchor, lo, hi, direction):
    """分支内逐帧检查跟丢：空 mask 或相邻帧面积突变超过 4 倍/小于 1/4。"""
    lost = set()
    chains = []
    if direction == "backward":
        chains.append([anchor] + list(range(anchor - 1, lo - 1, -1)))
    elif direction == "forward":
        chains.append(list(range(anchor, hi + 1)))
    else:
        chains.append(list(range(anchor, hi + 1)))
        chains.append([anchor] + list(range(anchor - 1, lo - 1, -1)))
    for order in chains:
        if not order:
            continue
        areas = _mask_areas(seg_dir, prefix, order, 0)
        lost.update(_detect_lost(order, areas))
    return sorted(lost)


def _detect_lost(frames, area_by_frame):
    lost = []
    for index, frame in enumerate(frames):
        area = area_by_frame.get(frame, 0)
        if area <= 0:
            lost.append(frame)
            continue
        if index > 0:
            prev = area_by_frame.get(frames[index - 1], 0)
            if prev > 0 and (area < 0.25 * prev or area > 4.0 * prev):
                lost.append(frame)
    return sorted(set(lost))


def _mask_areas(seg_dir, prefix, frames, total_pixels):
    from PIL import Image
    import numpy as np
    areas = {}
    for frame in frames:
        path = os.path.join(seg_dir, "%s%04d.png" % (prefix, frame))
        if not os.path.isfile(path):
            areas[frame] = 0
            continue
        with Image.open(path) as img:
            arr = np.asarray(img.convert("L"))
        areas[frame] = int((arr > 127).sum()) if prefix == "mask_" \
            else int((arr > 8).sum())
    return areas


def _run_sam_segment(seg_dir, params, source, frame_dir, model_id, anchor,
                     cache_lo, cache_hi, width, height, seed_mask_path=None):
    out_dir = os.path.dirname(os.path.dirname(os.path.dirname(seg_dir)))
    points, labels, _info, _mask = _greedy_anchor_points(
        params, params["strokes"], anchor, width, height,
        seed_mask_path, source, frame_dir, out_dir,
        release_after=True)
    _model, path = require_model(model_id)
    payload = {
        "frame_dir": frame_dir or "",
        "model_path": path,
        "config": params.get("config") or "",
        "out_dir": seg_dir,
        "frame_idx": anchor,
        "obj_id": 1,
        "points": points,
        "labels": labels,
        "prompts": [{"frame": anchor, "obj_id": 1,
                     "points": points, "labels": labels}],
        "track_start": anchor,
        "track_bounds": [cache_lo, cache_hi],
        "track_direction": "both",
        "threshold": params["threshold"],
        "fill_hole": params["fill_hole"],
        "precision": params["precision"],
        "non_overlap_masks": False,
        "multimask_on_first_click": True,
        "offload_video_to_cpu": True,
        "offload_state_to_cpu": False,
        "async_load_frames": False,
    }
    if source:
        payload["video_source"] = source
    result = run_runner("sam2", payload, expected_frames=cache_hi - cache_lo + 1,
                        expected_size=(width, height))
    files = ["mask_%04d.png" % f for f in range(cache_lo, cache_hi + 1)]
    for name in files:
        if not os.path.isfile(os.path.join(seg_dir, name)):
            raise BridgeError(
                "RUNNER_FAILED",
                "SAM 分段传播没有交出第 %s 帧 mask（段 %d–%d）。请重新运行。"
                % (name, cache_lo, cache_hi))
    return result


def _write_av_video(reader, frame_list, path, width, height):
    import av
    with av.open(str(path), "w") as container:
        rate = Fraction(reader.rate or 25.0).limit_denominator(100000)
        stream = container.add_stream("ffv1", rate=rate)
        stream.width, stream.height = width, height
        stream.pix_fmt = "bgr0"
        for index in frame_list:
            _check_stop("读取 Roto 同步帧")
            frame = av.VideoFrame.from_image(reader.pil(index).convert("RGB"))
            container.mux(stream.encode(frame))
        container.mux(stream.encode())


def _run_matanyone_chunk(reader, seed_mask, frame_list, chunk_dir, out_dir,
                         model_path, width, height, fps):
    """对一段顺序帧列表跑 MatAnyone2，返回按 frame_list 顺序的软 alpha 路径。"""
    import tempfile
    os.makedirs(chunk_dir, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="roto-ma-", dir=out_dir) as temp:
        video = os.path.join(temp, "chunk.avi")
        _write_av_video(reader, frame_list, video, width, height)
        run_dir = os.path.join(temp, "matte")
        payload = {
            "video": video, "mask": seed_mask, "model_path": model_path,
            "module": "matanyone2", "out_dir": run_dir,
            "warmup": min(10, len(frame_list)), "erode": 10, "dilate": 10,
            "max_size": -1, "temporal_smooth": False, "fps": fps,
        }
        result = run_runner("matanyone2", payload, expected_frames=len(frame_list),
                            expected_size=(width, height))
        alphas = result.get("alpha") or []
        copied = []
        for index, src in enumerate(alphas):
            dst = os.path.join(chunk_dir, "alpha_%04d.png" % frame_list[index])
            shutil.copyfile(src, dst + ".part")
            os.replace(dst + ".part", dst)
            copied.append(dst)
        return copied


def _run_matanyone_segment(seg_dir, params, source, frame_dir, anchor,
                           cache_lo, cache_hi, width, height, reader, seed_mask):
    _model, ma_path = require_model("matanyone2")
    # 先放掉常驻 SAM 预览会话，给 MatAnyone 子进程让出显存。
    sam2_live.release()
    for name in os.listdir(seg_dir):
        if name.startswith("alpha_") and name.endswith(".png"):
            os.remove(os.path.join(seg_dir, name))
    fps = reader.rate if reader is not None else 25.0
    if reader is None:
        feeder = _frame_source({}, None, frame_dir, _total_frames({"frame_dir": frame_dir}))
        try:
            _run_matanyone_with_feeder(seg_dir, feeder, ma_path, anchor,
                                       cache_lo, cache_hi, width, height, fps)
        finally:
            feeder.close()
        return
    _run_matanyone_with_feeder(seg_dir, reader, ma_path, anchor,
                               cache_lo, cache_hi, width, height, fps)


def _run_matanyone_with_feeder(seg_dir, feeder, model_path, anchor, cache_lo,
                               cache_hi, width, height, fps):
    if cache_lo == cache_hi == anchor:
        # 单帧段：种子 mask 直接作该帧软 alpha（不阈值化处理之外无帧可传播）。
        seed = _seed_mask_for(seg_dir, anchor)
        dst = os.path.join(seg_dir, "alpha_%04d.png" % anchor)
        if os.path.abspath(seed) != os.path.abspath(dst):
            shutil.copyfile(seed, dst)
        return
    if cache_lo < anchor:
        # 向后：把帧倒过来从锚点向片头跑，输出再倒回真实帧号。
        back_frames = list(range(anchor, cache_lo - 1, -1))
        _run_matanyone_chunk(feeder, _seed_mask_for(seg_dir, anchor),
                             back_frames, seg_dir, os.path.dirname(seg_dir),
                             model_path, width, height, fps)
    if cache_hi > anchor:
        fwd_frames = list(range(anchor, cache_hi + 1))
        tmp_chunk = os.path.join(seg_dir, "_fwd")
        try:
            _run_matanyone_chunk(feeder, _seed_mask_for(seg_dir, anchor),
                                 fwd_frames, tmp_chunk,
                                 os.path.dirname(seg_dir), model_path,
                                 width, height, fps)
            for frame in fwd_frames:
                src = os.path.join(tmp_chunk, "alpha_%04d.png" % frame)
                dst = os.path.join(seg_dir, "alpha_%04d.png" % frame)
                os.replace(src, dst)
        finally:
            shutil.rmtree(tmp_chunk, ignore_errors=True)


def _seed_mask_for(seg_dir, anchor):
    path = os.path.join(seg_dir, "mask_%04d.png" % anchor)
    if not os.path.isfile(path):
        raise BridgeError("RUNNER_FAILED", "MatAnyone 传播缺少锚点种子 mask：%s" % path)
    return path


def _seed_sam_mask(seg_dir, params, source, frame_dir, anchor, width, height,
                   seed_mask_path=None):
    """MatAnyone 的锚点种子：用现有 SAM2.1 单帧分割出二值 mask。

    只背景笔修正锚点时，种子点来自已有传播 mask 内部 + 背景负点。
    """
    require_module("sam2")
    _model, path = require_model(PREVIEW_MODEL_FOR["matanyone2"])
    os.makedirs(seg_dir, exist_ok=True)
    mask_path = os.path.join(seg_dir, "mask_%04d.png" % anchor)
    out_dir = os.path.dirname(os.path.dirname(os.path.dirname(seg_dir)))
    _points, _labels, _info, final_mask = _greedy_anchor_points(
        params, params["strokes"], anchor, width, height,
        seed_mask_path, source, frame_dir, out_dir,
        release_after=True)
    shutil.copyfile(final_mask, mask_path)
    if not os.path.isfile(mask_path):
        raise BridgeError("RUNNER_FAILED", "SAM2.1 没有产出锚点种子 mask（第 %d 帧）。" % anchor)
    return mask_path


def _freeze_fingerprint(params, out_dir, count):
    p = dict(params)
    p.pop("tracking", None)
    sizes = []
    for i in range(count):
        for prefix in ("fg", "alpha"):
            path = os.path.join(out_dir, "%s_%04d.png" % (prefix, i))
            try:
                sizes.append(os.path.getsize(path))
            except OSError:
                sizes.append(-1)
    p["sizes"] = sizes
    return sha1_of(p)



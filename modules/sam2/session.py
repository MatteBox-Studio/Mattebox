# -*- coding: utf-8 -*-
"""SAM2 交互式预览会话：常驻子进程，读一行请求回一行 JSON。

为什么单开一个进程：点一下就要看到当前帧遮罩，不能每点一次都重新
加载权重、重建 predictor（几秒起，显存还得重新分配）。这个进程把
predictor 和整段帧留在内存里，连续点选只跑当前帧那一次前向。

协议（NDJSON，stdout 一行一个回包；日志走 stderr）：
  {"id":1,"cmd":"init","frame_dir":"...","model_path":"...",
   "config":"...","options":{"fill_hole_area":8,...}}
      → {"id":1,"ok":true,"frames":N,"width":W,"height":H,"device":"cuda"}
  {"id":2,"cmd":"preview","frame_idx":12,"points":[[x,y]],"labels":[1],
   "box":null,"obj_id":1,"threshold":0.0,"fill_hole":true,
   "mask_path":".../preview_mask.png"}
      → {"id":2,"ok":true,"mask":"...","frame":12,"coverage":0.073,"ms":210}
  {"id":3,"cmd":"release"}   → 放掉模型和帧（显存/内存还回去）
  {"id":4,"cmd":"shutdown"}  → 回包后退出

preview 每次都从干净状态重贴当前这帧的提示点（reset_state 后重建
对象），所以“看到的 = 这组点在这一帧的结果”，不会被上一轮跟踪的
旧记忆影响；要连片段一起算还是走 runner 的整段跟踪任务。
失败回 {"ok":false,"code":...,"message":...}，进程不退出。
"""
from __future__ import annotations

import json
import os
import sys
import tempfile
import time
from collections import OrderedDict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

for _stream in (sys.stdin, sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

import engine  # noqa: E402


def reply(payload):
    sys.stdout.write(json.dumps(payload, ensure_ascii=False) + "\n")
    sys.stdout.flush()


def log(message):
    print(message, file=sys.stderr, flush=True)


class FrameFeatureCache:
    """按帧图像特征 LRU 缓存（Roto 画笔预览用）。

    官方 predictor._get_image_feature 只在 inference_state["cached_features"]
    里留最近一帧；每画一笔都重新编码整帧太慢。这里按帧号缓存
    (image, backbone_out)，命中时直接塞回 cached_features 走解码，
    不再跑 forward_image；同时记录编码/解码耗时，供预览回包验证。
    """

    def __init__(self, predictor, limit=24):
        self.predictor = predictor
        self.limit = max(1, int(limit))
        self.original = predictor._get_image_feature
        self.cache = OrderedDict()
        self.hits = []
        self.encode_ms = 0.0
        self.decode_ms = 0
        predictor._get_image_feature = self._get_image_feature

    def reset_stats(self):
        self.hits = []
        self.encode_ms = 0.0
        self.decode_ms = 0.0

    def stats(self):
        return {
            "cache_hit": bool(self.hits) and all(self.hits),
            "encode_ms": round(self.encode_ms, 2),
            "decode_ms": round(self.decode_ms, 2),
            "cache_size": len(self.cache),
        }

    def _get_image_feature(self, inference_state, frame_idx, batch_size):
        state_cache = inference_state.get("cached_features") or {}
        if frame_idx in self.cache:
            self.cache.move_to_end(frame_idx)
            inference_state["cached_features"] = {
                frame_idx: self.cache[frame_idx]}
            started = time.perf_counter()
            result = self.original(inference_state, frame_idx, batch_size)
            self.decode_ms += (time.perf_counter() - started) * 1000.0
            self.hits.append(True)
            return result
        started = time.perf_counter()
        result = self.original(inference_state, frame_idx, batch_size)
        elapsed = (time.perf_counter() - started) * 1000.0
        self.encode_ms += elapsed
        self.hits.append(False)
        state_cache = inference_state.get("cached_features") or {}
        entry = state_cache.get(frame_idx)
        if entry is not None and entry[1] is not None:
            self.cache[frame_idx] = entry
            self.cache.move_to_end(frame_idx)
            while len(self.cache) > self.limit:
                self.cache.popitem(last=False)
        return result


class Session:
    def __init__(self):
        self.predictor = None
        self.state = None
        self.total = 0
        self.width = 0
        self.height = 0
        self.device = "cpu"
        self.scratch = ""
        self.mapping = None
        self.frames = None
        self.feature_cache = None

    def init(self, req):
        frame_dir = req.get('video_source') or req.get("frame_dir") or ""
        model_path = req.get("model_path") or ""
        options = engine.options_from_payload(req)
        init_options = engine.init_options(req)
        torch = engine._require_torch()

        self.release()
        self.total = engine.frame_sequence(frame_dir)
        config = engine.resolve_config(model_path, req.get("config") or "")
        self.device = "cuda" if torch.cuda.is_available() else "cpu"
        self.scratch = req.get("scratch_dir") or ""
        log("会话加载：设备 %s，模型 %s，帧目录 %s（%d 帧）"
            % (self.device, model_path, frame_dir, self.total))
        self.predictor = engine.build_predictor(
            model_path, config, self.device, options)
        # 按帧特征缓存：SAM2 直接挂在 predictor 上；SAM3 系列挂在
        # 内部 tracker 上（add_new_points 走 tracker._get_image_feature）。
        cache_owner = self.predictor
        if hasattr(self.predictor, "tracker") \
                and hasattr(self.predictor.tracker, "_get_image_feature"):
            cache_owner = self.predictor.tracker
        if hasattr(cache_owner, "_get_image_feature"):
            self.feature_cache = FrameFeatureCache(cache_owner)
        with engine.autocast(torch, self.device,
                             engine.precision(req.get("precision") or
                                              "bfloat16")), \
                torch.inference_mode():
            self.mapping = engine.mapped_frames(frame_dir, self.total,
                                                self.scratch or tempfile.gettempdir())
            frames = self.mapping.__enter__()
            self.frames = frames
            try:
                self.state = engine.init_state(self.predictor, frames, init_options)
            except Exception:
                self.release()
                raise
        self.width = int(self.state.get("video_width") or 0)
        self.height = int(self.state.get("video_height") or 0)
        # 预热：第一帧前向要十几秒（CUDA 上下文 + cuDNN 选核），
        # 先拿第 0 帧中心点跑一遍再清掉，第一下点选就是热的速度。
        # 预热失败不算加载失败（比如 1x1 图），只记一行日志。
        if self.width > 0 and self.height > 0 and engine.np is not None:
            try:
                started = time.perf_counter()
                self.predictor.add_new_points_or_box(
                    inference_state=self.state, frame_idx=0, obj_id=1,
                    points=engine.np.array(
                        [[self.width / 2.0, self.height / 2.0]],
                        dtype=engine.np.float32),
                    labels=engine.np.array([1], dtype=engine.np.int32))
                self.predictor.reset_state(self.state)
                log("预热完成：%.1f 秒" % (time.perf_counter() - started))
            except Exception as e:  # noqa: BLE001 - 预热失败不拦加载
                log("预热跳过：%r" % (e,))
        return {"frames": self.total, "width": self.width,
                "height": self.height, "device": self.device}

    def preview(self, req):
        if self.predictor is None or self.state is None:
            raise engine.EngineError("预览会话还没加载：先导入素材。")
        torch = engine._require_torch()
        frame_idx = req.get("frame_idx", 0)
        if isinstance(frame_idx, bool) or not isinstance(frame_idx, int):
            raise engine.EngineError("打点帧必须是整数，收到的是：%r" % (frame_idx,))
        if frame_idx < 0 or frame_idx >= self.total:
            raise engine.EngineError(
                "打点帧 %d 超出范围：这段片子只有 %d 帧（0 到 %d）。"
                % (frame_idx, self.total, self.total - 1))
        obj_id = req.get("obj_id", 1)
        if isinstance(obj_id, bool) or not isinstance(obj_id, int) or obj_id < 1:
            raise engine.EngineError("目标编号必须是正整数，收到的是：%r"
                                     % (obj_id,))
        threshold = req.get("threshold", 0.0)
        if isinstance(threshold, bool) or not isinstance(threshold, (int, float)):
            raise engine.EngineError("Mask 阈值必须是数字，收到的是：%r"
                                     % (threshold,))
        threshold = float(threshold)
        if threshold != threshold or abs(threshold) == float("inf"):
            raise engine.EngineError("Mask 阈值不是有限数字：%r" % (threshold,))
        fill_hole = req.get("fill_hole", True)
        if not isinstance(fill_hole, bool):
            raise engine.EngineError("填洞开关必须是 true/false。")
        mask_path = req.get("mask_path") or ""
        if not mask_path:
            raise engine.EngineError("没给预览 mask 的输出路径。")
        prompts = engine.prompt_sets(req, self.total, (self.width, self.height))
        if any(p['frame'] != frame_idx for p in prompts) or not any(
                p['obj_id'] == obj_id for p in prompts):
            raise engine.EngineError("预览需要当前帧、当前目标的提示。")

        started = time.perf_counter()
        with engine.autocast(torch, self.device,
                             engine.precision(req.get("precision") or
                                              "bfloat16")), \
                torch.inference_mode():
            # 每次从干净状态重贴提示：结果只由当前这组点和这一帧决定。
            self.predictor.reset_state(self.state)
            (_, ids, logits), exact = engine.apply_prompts(
                self.predictor, self.state, prompts, req.get('seed_masks'),
                frames=self.frames, threshold=threshold)
            masks = engine.object_masks(ids, logits, threshold, fill_hole,
                                        self.predictor.non_overlap_masks)
            if exact:
                import corrections
                corrections.preserve(masks, frame_idx, req['base_track'], exact,
                                     self.predictor.non_overlap_masks)
            mask = masks[obj_id]
        engine.write_mask(mask_path, mask)
        coverage = float(mask.mean()) if mask.size else 0.0
        return {"mask": mask_path, "frame": frame_idx,
                "coverage": round(coverage, 5),
                "ms": int((time.perf_counter() - started) * 1000),
                "width": self.width, "height": self.height}

    def roto(self, req):
        """Roto 画笔单帧预览：只解码当前帧提示，不重新编码已缓存帧。"""
        if self.predictor is None or self.state is None:
            raise engine.EngineError("预览会话还没加载：先导入素材。")
        torch = engine._require_torch()
        frame_idx = req.get("frame_idx", 0)
        if isinstance(frame_idx, bool) or not isinstance(frame_idx, int):
            raise engine.EngineError("画笔帧必须是整数，收到的是：%r" % (frame_idx,))
        if frame_idx < 0 or frame_idx >= self.total:
            raise engine.EngineError(
                "画笔帧 %d 超出范围：这段片子只有 %d 帧（0 到 %d）。"
                % (frame_idx, self.total, self.total - 1))
        obj_id = req.get("obj_id", 1)
        if isinstance(obj_id, bool) or not isinstance(obj_id, int) or obj_id < 1:
            raise engine.EngineError("目标编号必须是正整数，收到的是：%r" % (obj_id,))
        threshold = req.get("threshold", 0.0)
        if isinstance(threshold, bool) or not isinstance(threshold, (int, float)):
            raise engine.EngineError("Mask 阈值必须是数字，收到的是：%r" % (threshold,))
        threshold = float(threshold)
        if threshold != threshold or abs(threshold) == float("inf"):
            raise engine.EngineError("Mask 阈值不是有限数字：%r" % (threshold,))
        fill_hole = req.get("fill_hole", True)
        if not isinstance(fill_hole, bool):
            raise engine.EngineError("填洞开关必须是 true/false。")
        mask_path = req.get("mask_path") or ""
        if not mask_path:
            raise engine.EngineError("没给预览 mask 的输出路径。")
        points = req.get("points") or []
        labels = req.get("labels") or []
        if not isinstance(points, list) or not points:
            raise engine.EngineError("当前帧没有前景/背景笔触提示点。")
        if not isinstance(labels, list) or len(labels) != len(points):
            raise engine.EngineError("提示点 %d 个、标签 %d 个，数量对不上。"
                                     % (len(points), len(labels)))
        if not any(int(v) == 1 for v in labels):
            raise engine.EngineError(
                "当前帧只有背景笔触：至少画一笔前景笔，才能分割出主体。")
        prompts = engine.prompt_sets(
            {"frame_idx": frame_idx, "obj_id": obj_id,
             "points": points, "labels": labels},
            self.total, (self.width, self.height))
        started = time.perf_counter()
        if self.feature_cache is not None:
            self.feature_cache.reset_stats()
        with engine.autocast(torch, self.device,
                             engine.precision(req.get("precision") or
                                              "bfloat16")), \
                torch.inference_mode():
            # 从干净提示状态重贴当前帧这一组笔触；图像特征保留在
            # FrameFeatureCache 里，下一笔只重跑提示编码和解码。
            self.predictor.reset_state(self.state)
            (_, ids, logits), exact = engine.apply_prompts(
                self.predictor, self.state, prompts, None,
                frames=self.frames, threshold=threshold)
            masks = engine.object_masks(ids, logits, threshold, fill_hole,
                                        self.predictor.non_overlap_masks)
            if obj_id not in masks:
                raise engine.EngineError("模型没有返回当前目标的 mask。")
            mask = masks[obj_id]
        engine.write_mask(mask_path, mask)
        coverage = float(mask.mean()) if mask.size else 0.0
        stats = self.feature_cache.stats() if self.feature_cache is not None else {
            "cache_hit": False, "encode_ms": 0.0, "decode_ms": 0.0,
            "cache_size": 0}
        return {"mask": mask_path, "frame": frame_idx,
                "coverage": round(coverage, 5),
                "ms": int((time.perf_counter() - started) * 1000),
                "width": self.width, "height": self.height,
                "cache_hit": stats["cache_hit"],
                "encode_ms": stats["encode_ms"],
                "decode_ms": stats["decode_ms"],
                "feature_cache_size": stats["cache_size"]}

    def track(self, req, emit):
        """整段跟踪复用常驻 predictor：不重加载权重（2026-12-20）。
        逻辑与 runner.py 同口径（提示/seed/base/方向/窗口），进度和
        阶段经 emit 事件行实时回桥，界面状态栏分阶段显示。"""
        if self.predictor is None or self.state is None:
            raise engine.EngineError("跟踪会话还没加载：先导入素材。")
        torch = engine._require_torch()
        payload = req.get("payload") or {}
        out_dir = payload.get("out_dir") or ""
        if not out_dir:
            raise engine.EngineError("没给 mask 输出目录（out_dir）。")
        threshold = payload.get("threshold", 0.0)
        if isinstance(threshold, bool) or not isinstance(threshold, (int, float)):
            raise engine.EngineError("Mask 阈值必须是数字。")
        threshold = float(threshold)
        fill_hole = payload.get("fill_hole", True)
        if not isinstance(fill_hole, bool):
            raise engine.EngineError("填洞开关必须是 true/false。")
        direction = payload.get("track_direction") or "both"
        if direction not in ("both", "forward", "backward"):
            raise engine.EngineError("跟踪方向只能是 both / forward / backward。")
        prompts = engine.prompt_sets(payload, self.total,
                                     (self.width, self.height))
        first_frame, last_frame = prompts[0]["frame"], prompts[-1]["frame"]
        os.makedirs(out_dir, exist_ok=True)
        for name in os.listdir(out_dir):
            if name.startswith("mask_") and name.endswith(".png"):
                digits = name[5:-4]
                if digits.isdigit() and int(digits) >= self.total:
                    try:
                        os.remove(os.path.join(out_dir, name))
                    except OSError:
                        pass
        init_options = engine.init_options(payload)
        started = time.perf_counter()
        timings = {}
        written = {}
        with engine.autocast(torch, self.device,
                             engine.precision(payload.get("precision")
                                              or "bfloat16")), \
                torch.inference_mode():
            emit({"event": "phase", "phase": "init_state"})
            t0 = time.perf_counter()
            state = engine.init_state(self.predictor, self.frames,
                                      init_options)
            timings["init_state_s"] = round(time.perf_counter() - t0, 2)
            self.state = state
            base = payload.get('base_track')
            start = payload.get('track_start',
                                last_frame if direction == 'backward'
                                else first_frame)
            window = None
            emit({"event": "phase", "phase": "apply_prompts"})
            t0 = time.perf_counter()
            detail_only = bool(base and base['detail_only']) and any(
                s.get('add_points') and s['frame'] == start
                for s in payload.get('seed_masks') or [])
            _, exact = engine.apply_prompts(
                self.predictor, state, prompts, payload.get('seed_masks'),
                frames=self.frames, threshold=threshold,
                detail_only=detail_only)
            timings["apply_prompts_s"] = round(time.perf_counter() - t0, 2)
            if base:
                import corrections
                base['frames'] = set(base['frames'])
                if base['detail_only'] and len(base['objects']) == 1:
                    detail = corrections.detail_window(
                        payload['seed_masks'], exact, start,
                        self.predictor.image_size)
                    if detail:
                        window, obj, added = detail
                        state = engine.init_state(
                            self.predictor,
                            engine.DetailFrames(self.frames, self.total,
                                                window),
                            init_options)
                        self.state = state
                        self.predictor.add_new_mask(state, start, obj, added)
            objects = sorted({p["obj_id"] for p in prompts})
            object_dirs = {str(i): os.path.join(out_dir, "objects", str(i))
                           for i in objects if len(objects) > 1}
            lo, hi = payload.get('track_bounds', [0, self.total - 1])
            order = range(lo, hi + 1)
            emit({"event": "phase", "phase": "propagating",
                  "total": len(order)})

            def predict(distance, reverse):
                for f_idx, ids, logits in self.predictor.propagate_in_video(
                        state, start_frame_idx=start,
                        max_frame_num_to_track=distance, reverse=reverse):
                    if sorted(ids) != objects:
                        raise engine.EngineError(
                            "第 %d 帧跟踪目标不全。" % f_idx)
                    yield f_idx, engine.object_masks(
                        ids, logits, threshold, fill_hole,
                        self.predictor.non_overlap_masks)

            def emit_frame(f_idx, masks, reverse):
                if base:
                    import corrections
                    corrections.preserve(
                        masks, f_idx, base, exact,
                        self.predictor.non_overlap_masks)
                mask = None
                for key, part in masks.items():
                    if object_dirs:
                        engine.write_mask(
                            os.path.join(object_dirs[str(key)],
                                         "mask_%04d.png" % f_idx), part)
                    mask = part if mask is None else mask | part
                path = os.path.join(out_dir, "mask_%04d.png" % f_idx)
                engine.write_mask(path + '.part', mask)
                os.replace(path + '.part', path)
                written[f_idx] = path
                emit({"event": "progress", "done": len(written),
                      "total": len(order), "frame": f_idx,
                      "reverse": bool(reverse), "mask": path})

            t0 = time.perf_counter()
            for reverse, distance in [(False, hi - start),
                                      (True, start - lo)]:
                if distance == 0 and (reverse or start > lo):
                    continue
                predictions = predict(distance, reverse)
                if window:
                    import corrections
                    predictions = corrections.track_details(
                        predictions, self.frames, window, obj)
                for item in predictions:
                    if item[0] not in written:
                        emit_frame(*item, reverse)
            timings["propagate_s"] = round(time.perf_counter() - t0, 2)
        missing = [i for i in order if i not in written]
        if missing:
            raise engine.EngineError(
                "SAM2 跟踪完只出了 %d 帧 mask，这段片子有 %d 帧："
                "缺的第 %d 帧没有 mask，抠像会错位，请重跑一次。"
                % (len(written), self.total, missing[0]))
        return {"ok": True, "masks": [written[i] for i in order],
                "frames": len(written),
                "seconds": round(time.perf_counter() - started, 2),
                "object_dirs": object_dirs, "device": self.device,
                "resident": True, "timings": timings}

    def release(self):
        had = self.predictor is not None
        if self.mapping is not None:
            self.mapping.__exit__(None, None, None)
            self.mapping = None
        self.predictor = None
        self.feature_cache = None
        self.state = None
        self.frames = None
        if had:
            try:
                import gc
                import torch
                gc.collect()
                if torch.cuda.is_available():
                    torch.cuda.empty_cache()
            except Exception:  # noqa: BLE001 - 释放失败不影响回包
                pass
        return {"released": had}


def main():
    session = Session()
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            req = json.loads(line)
        except ValueError:
            reply({"id": None, "ok": False, "code": "BAD_JSON",
                   "message": "请求不是合法 JSON。"})
            continue
        if not isinstance(req, dict):
            reply({"id": None, "ok": False, "code": "BAD_JSON",
                   "message": "请求必须是一个 JSON 对象。"})
            continue
        req_id = req.get("id")
        cmd = req.get("cmd")
        if cmd == "shutdown":
            session.release()
            reply({"id": req_id, "ok": True, "result": {"bye": True}})
            return 0
        try:
            if cmd == "init":
                result = session.init(req)
            elif cmd == "preview":
                result = session.preview(req)
            elif cmd == "roto":
                result = session.roto(req)
            elif cmd == "track":
                result = session.track(
                    req, lambda e: reply({"id": req_id, **e}))
            elif cmd == "release":
                result = session.release()
            else:
                raise engine.EngineError("不认识的命令：%r" % (cmd,))
            reply({"id": req_id, "ok": True, "result": result})
        except engine.EngineError as e:
            reply({"id": req_id, "ok": False, "code": "SESSION_FAILED",
                   "message": str(e)})
        except Exception as e:  # noqa: BLE001 - 会话不能因为一次请求退出
            log("预览会话出错：%r" % (e,))
            reply({"id": req_id, "ok": False, "code": "SESSION_FAILED",
                   "message": "粗选预览失败：%s\n常见原因：显存不够"
                              "（换小一档模型）、权重坏了。" % e})
    session.release()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(0)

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

    def release(self):
        had = self.predictor is not None
        if self.mapping is not None:
            self.mapping.__exit__(None, None, None)
            self.mapping = None
        self.predictor = None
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

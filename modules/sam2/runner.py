# -*- coding: utf-8 -*-
"""粗选模块（SAM2）runner：桥的子进程，一次跑一个整段跟踪任务。

输入（stdin 一行 JSON）：
  {"video": "...", "frame_dir": "...", "model_path": "...",
   "config": "configs/sam2.1/sam2.1_hiera_b+.yaml",
    "prompts": [{"frame": 5, "obj_id": 1, "points": [[x, y]], "labels": [1],
                "box": [x1, y1, x2, y2]}],
   "points": [[x, y], ...], "labels": [1, ...], "box": [x1, y1, x2, y2],
   "obj_id": 1, "frame_idx": 0, "threshold": 0.0,
   "fill_hole": true, "track_direction": "both",
   "non_overlap_masks": false, "multimask_on_first_click": true,
   "max_cond_frames_in_attn": -1, "memory_temporal_stride": 1,
   "clear_non_cond_mem": false, "add_all_frames_as_cond": false,
   "precision": "bfloat16", "offload_video_to_cpu": true,
   "offload_state_to_cpu": false, "async_load_frames": false,
   "out_dir": "..."}
  prompts 是逐帧提示（每帧每目标一条，补点修正用）；老调用只有顶层
  points/labels/box + frame_idx，会被折成一条，行为不变。
输出（stdout 最后一行 JSON）：
  {"ok": true, "masks": [".../mask_0000.png", ...], "frames": N}
  失败时退出码非零，stderr 写人话报错。

帧读取、权重构建、遮罩写盘都在 engine.py（预览会话共用同一份）。
依赖：torch + sam2（装法见 README「离线装 Python 环境」）。
"""
from __future__ import annotations

import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

# stdio 钉 UTF-8：Windows 默认 cp936 时中文 NDJSON 请求会乱码。
for _stream in (sys.stdin, sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

import engine  # noqa: E402


def fail(message):
    print(message, file=sys.stderr)
    sys.exit(1)


def _failure_message(exc):
    """把 runner 异常翻成人话：已知原因说真实原因，不拿显存/权重
    损坏这种通用猜测误导用户（SAM3.1 起点无提示就曾被这么报）。"""
    text = str(exc)
    if "No existing output found for frame" in text:
        return ("粗选跟踪失败：跟踪起点那帧没有打点提示也没有已有"
                "结果，模型无从传播（%s）。把播放头移到打点/关键帧"
                "再重跑；新版界面会自动吸附到最近打点帧。" % text)
    lowered = text.lower()
    if "out of memory" in lowered or "cuda error" in lowered:
        return ("粗选跟踪失败：显存不够（%s）。换小一档模型或"
                "降分辨率再试。" % text)
    return "粗选跟踪失败：%s" % text


def _progress(done, total, frame, reverse):
    # 进度走 stderr 的 PROGRESS 行，桥实时转成 taskProgress：
    # stdout 只留最后一行 JSON，别混进度进去。
    # tqdm 的刷新行可能没有换行符，避免进度拼到它的行尾。
    print("\nPROGRESS %d %d sam2 %d %d" % (done, total, frame, reverse),
          file=sys.stderr, flush=True)


def _as_float(payload, key, default, label, low, high):
    value = payload.get(key, default)
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        fail("%s 必须是数字，收到的是：%r" % (label, value))
    value = float(value)
    if value != value or abs(value) == float("inf"):
        fail("%s 不是有限数字：%r" % (label, value))
    if value < low or value > high:
        fail("%s 超出范围：%g（允许 %g 到 %g）" % (label, value, low, high))
    return value


def main():
    try:
        payload = json.load(sys.stdin)
    except ValueError:
        fail("输入不是合法 JSON。")
    if not isinstance(payload, dict):
        fail("输入必须是一个 JSON 对象，收到的是：%s" % type(payload).__name__)
    for _k in ("video", "frame_dir", "model_path", "out_dir", "config"):
        if payload.get(_k) is not None and not isinstance(payload.get(_k), str):
            fail("%s 必须是文字路径，收到的是：%r" % (_k, payload.get(_k)))
    frame_dir = payload.get('video_source') or payload.get("frame_dir", "")
    model_path = payload.get("model_path", "")
    out_dir = payload.get("out_dir", "")
    if not out_dir:
        fail("没给 mask 输出目录（out_dir）。")

    try:
        total_frames = engine.frame_sequence(frame_dir)
        frame_idx = payload.get("frame_idx", 0)
        obj_id = payload.get("obj_id", 1)
        for key, label, default in (("frame_idx", "打点帧", 0),
                                    ("obj_id", "目标编号", 1)):
            value = payload.get(key, default)
            if isinstance(value, bool) or (isinstance(value, float)
                                           and not value.is_integer()):
                fail("%s 必须是整数，收到的是：%r" % (label, value))
            if not isinstance(value, int) and not isinstance(value, float):
                fail("%s 必须是整数，收到的是：%r" % (label, value))
        frame_idx = int(frame_idx)
        obj_id = int(obj_id)
        if frame_idx < 0 or frame_idx >= total_frames:
            fail("打点帧 %d 超出范围：帧文件夹里只有 %d 帧（0 到 %d）。"
                 % (frame_idx, total_frames, total_frames - 1))
        if obj_id < 1:
            fail("目标编号必须是正整数，收到的是：%d" % obj_id)
        threshold = _as_float(payload, "threshold", 0.0, "Mask 阈值", -10.0, 10.0)
        fill_hole = payload.get("fill_hole", True)
        if not isinstance(fill_hole, bool):
            fail("填洞开关必须是 true/false，收到的是：%r" % (fill_hole,))
        direction = payload.get("track_direction") or "both"
        if direction not in ("both", "forward", "backward"):
            fail("跟踪方向只能是 both / forward / backward，收到的是：%r"
                 % (direction,))
        width, height = 0, 0
        try:
            from PIL import Image
            with Image.open(os.path.join(frame_dir,
                                         "frame_%04d.png" % frame_idx)) as im:
                width, height = im.size
        except Exception:  # noqa: BLE001 - 读不到尺寸就让 engine 少校验坐标
            pass
        if isinstance(frame_dir, dict):
            width, height = frame_dir['width'], frame_dir['height']
        prompts = engine.prompt_sets(
            payload, total_frames,
            (width, height) if width and height else None)
        first_frame = prompts[0]["frame"]
        last_frame = prompts[-1]["frame"]
        # 下游按 frame_0000 起整段展开：缺哪一头都会让抠像错位，
        # 所以单向跟踪只允许贴着边界用，别的直接说清怎么办。
        if 'track_start' not in payload and direction == "forward" and first_frame != 0:
            fail("只向前跟踪会缺第 0 到 %d 帧的 mask，抠像会错位。\n"
                 "要只向前，把最早的提示放到第 0 帧；要双向就把跟踪方向"
                 "改回“双向”。" % (first_frame - 1))
        if 'track_start' not in payload and direction == "backward" and last_frame != total_frames - 1:
            fail("只向后跟踪会缺第 %d 到 %d 帧的 mask，抠像会错位。\n"
                 "要只向后，把最晚的提示放到最后一帧（第 %d 帧）；要双向就"
                 "把跟踪方向改回“双向”。"
                 % (last_frame + 1, total_frames - 1, total_frames - 1))
        options = engine.options_from_payload(payload)
        init_options = engine.init_options(payload)
        precision = engine.precision(payload.get("precision") or "bfloat16")
        config = engine.resolve_config(model_path, payload.get("config") or "")
    except engine.EngineError as e:
        fail(str(e))

    # 输出目录现在就建、建不出来现在就报：别等模型加载完、跟踪跑完
    # 才发现写不出去。先清掉旧的 mask_####.png 尾巴（重跑更短的片子
    # 时旧帧会被下游多算一帧），只动自己的产物。
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as e:
        fail("建不出 mask 输出目录：%s\n%s" % (out_dir, e))
    for name in os.listdir(out_dir):
        if not (name.startswith("mask_") and name.endswith(".png")):
            continue
        digits = name[5:-4]
        if not digits.isdigit() or int(digits) < total_frames:
            continue
        try:
            os.remove(os.path.join(out_dir, name))
        except OSError:
            pass

    torch = engine._require_torch()
    device = "cuda" if torch.cuda.is_available() else "cpu"
    print("设备：%s，模型：%s，精度：%s，方向：%s"
          % (device, model_path, precision, direction), file=sys.stderr, flush=True)
    try:
        predictor = engine.build_predictor(model_path, config, device, options)
    except engine.EngineError as e:
        fail(str(e))

    started = time.perf_counter()
    written = {}
    try:
        with engine.autocast(torch, device, precision), torch.inference_mode(), \
                engine.mapped_frames(frame_dir, total_frames, out_dir) as frames:
            state = engine.init_state(predictor, frames, init_options)
            # 每帧的提示都当条件帧贴一遍（补点修正就是这么生效的）：
            # 旧帧的点留在旧帧，新帧的点贴新帧，互不挪位。
            base = payload.get('base_track')
            start = payload.get('track_start', last_frame if direction == 'backward' else first_frame)
            window = None
            _, exact = engine.apply_prompts(predictor, state, prompts, payload.get('seed_masks'),
                                            frames=frames, threshold=threshold,
                                            detail_only=bool(base and base['detail_only']))
            if base:
                import corrections
                base['frames'] = set(base['frames'])
                if base['detail_only'] and len(base['objects']) == 1:
                    detail = corrections.detail_window(payload['seed_masks'], exact, start, predictor.image_size)
                    if detail:
                        window, obj, added = detail
                        del state
                        state = engine.init_state(predictor, engine.DetailFrames(frames, total_frames, window),
                                                  init_options)
                        predictor.add_new_mask(state, start, obj, added)
            objects = sorted({p["obj_id"] for p in prompts})
            object_dirs = {str(i): os.path.join(out_dir, "objects", str(i))
                           for i in objects if len(objects) > 1}
            print("提示帧：%s"
                  % ", ".join(str(p["frame"]) for p in prompts),
                  file=sys.stderr, flush=True)

            lo, hi = payload.get('track_bounds', [0, total_frames - 1])
            order = range(lo, hi + 1)

            def predict(distance, reverse):
                for f_idx, ids, logits in predictor.propagate_in_video(state, start_frame_idx=start,
                        max_frame_num_to_track=distance, reverse=reverse):
                    if sorted(ids) != objects:
                        raise engine.EngineError("第 %d 帧跟踪目标不全。" % f_idx)
                    yield f_idx, engine.object_masks(ids, logits, threshold, fill_hole,
                                                     predictor.non_overlap_masks)

            def emit(f_idx, masks, reverse):
                if base:
                    corrections.preserve(masks, f_idx, base, exact, predictor.non_overlap_masks)
                mask = None
                for key, part in masks.items():
                    if object_dirs:
                        engine.write_mask(os.path.join(object_dirs[str(key)],
                                          "mask_%04d.png" % f_idx), part)
                    mask = part if mask is None else mask | part
                path = os.path.join(out_dir, "mask_%04d.png" % f_idx)
                engine.write_mask(path + '.part', mask)
                os.replace(path + '.part', path)
                written[f_idx] = path
                _progress(len(written), len(order), f_idx, reverse)

            for reverse, distance in [(False, hi - start), (True, start - lo)]:
                if distance == 0 and (reverse or start > lo):
                    continue
                predictions = predict(distance, reverse)
                if window:
                    predictions = corrections.track_details(predictions, frames, window, obj)
                for item in predictions:
                    if item[0] not in written:
                        emit(*item, reverse)
    except engine.EngineError as e:
        fail(str(e))
    except Exception as e:  # noqa: BLE001 - 英文堆栈用户看不懂
        fail(_failure_message(e))

    missing = [i for i in order if i not in written]
    if missing:
        fail("SAM2 跟踪完只出了 %d 帧 mask，这段片子有 %d 帧：缺的第 %d 帧"
             "没有 mask，抠像会错位，请重跑一次。"
             % (len(written), total_frames, missing[0]))
    masks = [written[i] for i in order]
    print(json.dumps({"ok": True, "masks": masks, "frames": len(masks),
                      "seconds": round(time.perf_counter() - started, 2),
                      "object_dirs": object_dirs, "device": device}, ensure_ascii=False))


if __name__ == "__main__":
    try:
        main()
    except SystemExit:
        raise
    except Exception as e:  # noqa: BLE001 - 英文堆栈用户看不懂，包中文
        fail(_failure_message(e))

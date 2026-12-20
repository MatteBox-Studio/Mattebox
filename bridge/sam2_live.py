# -*- coding: utf-8 -*-
"""SAM2 交互式预览：桥和 modules/sam2/session.py 之间的管线管理者。

点一下就要看到当前帧遮罩，所以模型和整段帧必须留在内存里——
每次重新加载权重（几秒起）没法用。这里起一个常驻子进程，
请求/回包走 NDJSON（和桥协议同一套写法），参数一变就换进程：

  - frame_dir / 模型 / 精度 / 推理开关变了 → 重开（旧模型和帧一起放掉）；
  - 只改点、框、阈值、填洞 → 同一个进程里重贴提示，只跑当前帧；
  - 整段跟踪任务开始前由 matte_tasks 调 release()，把显存和内存让给
    runner（runner 是另一个进程，会自己再加载一份）。
"""
from __future__ import annotations

import atexit
import json
import os
import queue
import subprocess
import sys
import threading
import time

from common import BridgeError, log, module_dir, require_model, require_module, _emit

# 会话参数（变了就要重建进程）：帧目录、权重、配置、精度和这些开关。
_KEY_KEYS = (
    "frame_dir", "video_source", "model_path", "config", "precision",
    "non_overlap_masks", "clear_non_cond_mem", "add_all_frames_as_cond",
    "max_cond_frames_in_attn", "memory_temporal_stride",
    "multimask_on_first_click",
    "offload_video_to_cpu", "offload_state_to_cpu", "async_load_frames",
)

_INIT_TIMEOUT = 180.0
_PREVIEW_TIMEOUT = 120.0

_EOF = object()


def session_script():
    return os.path.join(module_dir("sam2"), "session.py")


class _Session:
    """一个常驻预览进程。文件读写全在锁里，调用方不用自己串行。"""

    def __init__(self, key):
        self.key = key
        self._id = 0
        self._lock = threading.Lock()
        self._closed = False
        self._lines = queue.Queue()
        self._stderr = []
        script = session_script()
        if not os.path.isfile(script):
            raise BridgeError(
                "MODULE_NOT_INSTALLED",
                "预览会话脚本不见了：%s\n从安装包把 modules/sam2/ 拷回来再试。"
                % script)
        env = dict(os.environ)
        env.setdefault("PYTHONUTF8", "1")
        self.proc = subprocess.Popen(
            [sys.executable, script], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, encoding="utf-8", errors="replace", env=env)
        threading.Thread(target=self._read_stdout, daemon=True).start()
        threading.Thread(target=self._read_stderr, daemon=True).start()

    # ---- 读线程 -----------------------------------------------------
    def _read_stdout(self):
        try:
            for line in self.proc.stdout:
                line = line.strip()
                if not line:
                    continue
                try:
                    message = json.loads(line)
                except ValueError:
                    log("[sam2 预览] 回包不是 JSON：%s" % line[:300])
                    continue
                if isinstance(message, dict) and message.get("id") is not None:
                    self._lines.put(message)
        finally:
            self._lines.put(_EOF)

    def _read_stderr(self):
        try:
            for line in self.proc.stderr:
                line = line.rstrip()
                if not line:
                    continue
                self._stderr.append(line)
                if len(self._stderr) > 40:
                    del self._stderr[:-40]
                log("[sam2 预览] %s" % line)
        except (OSError, ValueError):
            pass

    # ---- 请求 -------------------------------------------------------
    def request(self, payload, timeout, what):
        with self._lock:
            if self._closed:
                raise BridgeError("PREVIEW_FAILED", "预览会话已经关了，重试一次。")
            self._id += 1
            payload = dict(payload, id=self._id)
            line = json.dumps(payload, ensure_ascii=False) + "\n"
            try:
                self.proc.stdin.write(line)
                self.proc.stdin.flush()
            except (OSError, ValueError):
                self._closed = True
                raise BridgeError(
                    "PREVIEW_FAILED",
                    "%s：预览进程不在了。\n%s\n重试一次会重新加载。"
                    % (what, self._stderr_tail()))
            deadline = time.monotonic() + timeout
            while True:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    self._closed = True
                    self._kill()
                    raise BridgeError(
                        "PREVIEW_FAILED",
                        "%s：%d 秒没回，算了。第一次加载权重比较慢，"
                        "再点一次试试；一直不回就去模型管理换小一档模型。"
                        % (what, int(timeout)))
                try:
                    message = self._lines.get(timeout=remaining)
                except queue.Empty:
                    continue
                if message is _EOF:
                    self._closed = True
                    raise BridgeError(
                        "PREVIEW_FAILED",
                        "%s：预览进程退出了。\n%s"
                        % (what, self._stderr_tail()))
                if message.get("id") != payload["id"]:
                    continue  # 上一轮超时的迟到回包，丢掉
                if not message.get("ok"):
                    raise BridgeError(
                        "PREVIEW_FAILED",
                        str(message.get("message")
                            or "SAM2 预览失败了（没给原因）。"))
                return message.get("result") or {}

    def _stderr_tail(self):
        return "\n".join(self._stderr[-6:]) or "（没有更多日志）"

    # ---- 关 ---------------------------------------------------------
    def _kill(self):
        proc = self.proc
        if proc.poll() is not None:
            return
        try:
            proc.terminate()
            proc.wait(timeout=3)
        except (OSError, subprocess.TimeoutExpired):
            try:
                proc.kill()
            except OSError:
                pass

    def close(self):
        with self._lock:
            if not self._closed:
                self._closed = True
                try:
                    self.proc.stdin.write(
                        json.dumps({"id": 0, "cmd": "shutdown"}) + "\n")
                    self.proc.stdin.flush()
                    self.proc.stdin.close()
                    self.proc.wait(timeout=5)
                    return
                except (OSError, ValueError, subprocess.TimeoutExpired):
                    pass
            self._kill()


_lock = threading.Lock()
_session = None


def _params_key(params):
    return tuple(params.get(key) for key in _KEY_KEYS)


def _start(params):
    global _session
    key = _params_key(params)
    if _session is not None and _session.key == key and not _session._closed:
        return _session
    if _session is not None:
        _session.close()
        _session = None
    session = _Session(key)
    try:
        info = session.request(
            {"cmd": "init",
             "frame_dir": params.get("frame_dir"),
             "model_path": params.get("model_path"),
             "config": params.get("config") or "",
             "precision": params.get("precision") or "bfloat16",
             "scratch_dir": params.get("out_dir") or "",
             **{k: params[k] for k in _KEY_KEYS if params.get(k) is not None}},
            _INIT_TIMEOUT, "加载模型")
    except BridgeError:
        session.close()
        raise
    log("[sam2 预览] 会话就绪：%s 帧，%sx%s，设备 %s"
        % (info.get("frames"), info.get("width"), info.get("height"),
           info.get("device")))
    _session = session
    return session


def preview(params):
    """贴提示、出当前帧遮罩。params 由 matte_tasks.do_sam2_preview 备好。"""
    with _lock:
        def phase(name):
            if params.get('node_id'):
                _emit({'event': 'previewPhase', 'data': {'node_id': params['node_id'],
                       'frame': params['frame_idx'], 'phase': name}})

        if _session is None or _session._closed or _session.key != _params_key(params):
            phase('loading')
        session = _start(params)
        phase('computing')
        return session.request(
            {"cmd": "preview",
             "seed_masks": params.get("seed_masks"),
             "base_track": params.get("base_track"),
             "frame_idx": params.get("frame_idx", 0),
             "obj_id": params.get("obj_id", 1),
             "prompts": params.get("prompts"),
             "text_confidence": params.get("text_confidence", .5),
             "points": params.get("points") or [],
             "labels": params.get("labels") or [],
             "box": params.get("box") or [],
             "threshold": params.get("threshold", 0.0),
             "fill_hole": params.get("fill_hole", True),
             "precision": params.get("precision") or "bfloat16",
             "mask_path": params["mask_path"]},
            _PREVIEW_TIMEOUT, "当前帧预览")


def roto(params):
    """Roto 画笔当前帧预览：常驻会话 + 按帧特征缓存，返回编码/解码耗时。"""
    with _lock:
        def phase(name):
            if params.get('node_id'):
                _emit({'event': 'previewPhase', 'data': {
                    'node_id': params['node_id'],
                    'frame': params['frame_idx'], 'phase': name}})
        if _session is None or _session._closed or _session.key != _params_key(params):
            phase('loading')
        session = _start(params)
        phase('computing')
        return session.request(
            {"cmd": "roto",
             "frame_idx": params.get("frame_idx", 0),
             "obj_id": params.get("obj_id", 1),
             "points": params.get("points") or [],
             "labels": params.get("labels") or [],
             "threshold": params.get("threshold", 0.0),
             "fill_hole": params.get("fill_hole", True),
             "precision": params.get("precision") or "bfloat16",
             "mask_path": params["mask_path"]},
            _PREVIEW_TIMEOUT, "Roto 画笔预览")


def release():
    """把模型和帧放掉（整段跟踪前让出显存/内存），进程留着下次重载。"""
    global _session
    with _lock:
        if _session is None:
            return
        try:
            _session.request({"cmd": "release"}, 30.0, "释放预览会话")
        except BridgeError:
            _session.close()
            _session = None
        else:
            # 子进程还在，但权重和帧已经释放。下次必须重新 init。
            _session.key = None


def shutdown():
    global _session
    with _lock:
        if _session is not None:
            _session.close()
            _session = None


def _resolve_model(params):
    require_module("sam2")
    model, path = require_model(params.get("model") or "sam2.1_hiera_base_plus")
    return model, path


atexit.register(shutdown)

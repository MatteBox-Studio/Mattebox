# -*- coding: utf-8 -*-
"""CorridorKey 2.0 自动档具体值查询（面板显示用，2026-12-23）。

时间感知/低显存选「自动」时，面板要显示具体选的值
（自动（当前 8 帧）/自动（当前开启））。解析不在桥里另算
一套：直接调 modules/modelzoo/ck2_runner.resolve_ck2_auto，
runner 运行时也调同一函数定 hann_chunk/low_vram 并打日志，
面板显示与实际运行同源。桥只负责把素材首帧尺寸读出来
（PNG/JPG 走 PIL，EXR 只读头），其余参数原样转发。
"""
from __future__ import annotations

import importlib.util
import os

from common import MODULES_DIR, BridgeError

_ck2_module = None


def _load_ck2_runner():
    global _ck2_module
    if _ck2_module is None:
        path = os.path.join(MODULES_DIR, "modelzoo", "ck2_runner.py")
        spec = importlib.util.spec_from_file_location(
            "ck2_runner_auto", path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        _ck2_module = module
    return _ck2_module


def _first_frame_size(path):
    """素材首帧 (宽, 高)；读不了回 (None, None)，不编尺寸。"""
    if not path or not isinstance(path, str) or not os.path.isfile(path):
        return None, None
    if path.lower().endswith(".exr"):
        from exr_io import parse_exr_header
        info = parse_exr_header(path)
        if info and info.get("width") and info.get("height"):
            return int(info["width"]), int(info["height"])
        return None, None
    try:
        from PIL import Image
        with Image.open(path) as img:
            return int(img.size[0]), int(img.size[1])
    except Exception:
        return None, None


def do_corridor_key_auto(params):
    """corridorKeyAuto：自动档解析成具体值给面板显示。

    params: time_awareness / low_gpu_memory / internal_resolution
    （节点参数原样）、first_frame（上游素材首帧路径，可空）、
    frame_count（上游序列帧数）。budget_gb 只供测试注入，
    界面不传，按当前显存读。"""
    if not isinstance(params, dict):
        raise BridgeError("PARAM_INVALID", "自动档查询参数必须是对象。")
    width, height = _first_frame_size(params.get("first_frame"))
    if params.get("width") and params.get("height"):
        width, height = int(params["width"]), int(params["height"])
    try:
        frame_count = int(params.get("frame_count") or 0)
    except (TypeError, ValueError):
        raise BridgeError("PARAM_INVALID", "frame_count 必须是整数。")
    budget = params.get("budget_gb")
    try:
        result = _load_ck2_runner().resolve_ck2_auto(
            params.get("time_awareness", "auto"),
            params.get("low_gpu_memory", "auto"),
            width=width, height=height, frame_count=frame_count,
            internal_resolution=params.get("internal_resolution", "1"),
            budget_gb=float(budget) if budget is not None else None)
    except RuntimeError as e:
        raise BridgeError("PARAM_INVALID", str(e))
    result = dict(result)
    result["width"] = width
    result["height"] = height
    result["frame_count"] = frame_count
    return result

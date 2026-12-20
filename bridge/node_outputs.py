# -*- coding: utf-8 -*-
"""节点输出归一化：每个节点独立输出目录（out_dir 由 C++ 传），
桥回包统一带 outputs，让查看器/下游节点不用猜每个方法回什么字段。

outputs 形状（所有节点方法一致）：
  {"node_id": ..., "out_dir": ..., "frame_count": n,
   "image": {"dir":..., "pattern": "frame_%04d.png", "files": [...]},
   "mask": {...}, "alpha": {...}, "fg": {...}, "files": [...]}
只有真产出的路才出现；老字段（frame_dir/masks/fg/alpha/files 等）
原样保留，五页老界面不受影响。
"""
from __future__ import annotations

import os
import re

from common import BridgeError, _check_str, _expand_pattern


def require_out_dir(params, label="节点输出目录"):
    """节点方法的 out_dir 必填：每节点一个目录，互不覆盖。
    没给就中文报错，不偷偷写到素材旁边。"""
    out_dir = params.get("out_dir", "")
    _check_str(out_dir, label)
    if not out_dir:
        raise BridgeError(
            "PARAM_INVALID",
            "没给%s（out_dir）：每个节点要有自己的输出目录，"
            "界面会按工程目录自动分配，手动调用时请传 out_dir。" % label)
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as e:
        raise BridgeError(
            "PARAM_INVALID",
            "%s建不出来：%s\n%s\n检查这个路径是不是指向了一个"
            "文件，或上级目录能不能写，换一个文件夹再跑。"
            % (label, out_dir, e))
    if not os.path.isdir(out_dir):
        raise BridgeError(
            "PARAM_INVALID",
            "%s不是文件夹：%s\n换一个文件夹当节点输出目录再跑。"
            % (label, out_dir))
    return out_dir


# 节点专属输出目录的标记：第一次写帧时放下，之后清理旧帧只在
# 有标记（或旧版留下的、从 0 连续编号的帧序列）时才做。
NODE_OUTPUT_MARKER = ".mattebox-node-output"



def prepare_frame_out_dir(out_dir, input_files, frame_count):
    """节点写帧前清旧尾巴 + 防覆盖输入（B 组审计）。

    以前色彩/合成节点不清 out_dir：上次跑 5 帧、这次跑 3 帧，
    frame_0003/0004 还留在目录里，下游按 pattern 展开会把旧尾巴
    也算进去，帧数对不上还可能拿旧帧合成。Loader/导出早已清，
    这里统一。清之前先查：这次要写的 frame_%04d.png 若和任一
    输入文件同路径（out_dir 选回了上游目录），清旧帧/写新帧会
    把源文件删掉/覆盖——直接中文报错，换目录。清不掉也报错，
    不留旧尾巴假成功。"""
    inputs = {os.path.normcase(os.path.realpath(f))
              for f in (input_files or []) if f}
    for index in range(frame_count):
        dest = os.path.join(out_dir, "frame_%04d.png" % index)
        if os.path.normcase(os.path.realpath(dest)) in inputs:
            raise BridgeError(
                "PARAM_INVALID",
                "节点输出目录和输入素材在同一个文件夹里：%s\n"
                "写结果会覆盖/删掉输入帧。给这个节点换一个自己的"
                "输出目录再跑。" % out_dir)
    # 旧尾巴的范围比这次要写的还大：输入只要落在清理范围内
    # （frame_<数字>.png）也拦，不只看这次的输出名。
    try:
        names = os.listdir(out_dir)
    except OSError as e:
        raise BridgeError(
            "PARAM_INVALID",
            "节点输出目录读不了：%s\n%s\n换一个能写的文件夹再跑。"
            % (out_dir, e))
    frame_names = [n for n in names
                   if re.fullmatch(r"frame_\d+\.png", n)]
    if NODE_OUTPUT_MARKER not in names and frame_names:
        # 无标记又有帧文件：一律拒绝清理。从 0 连续编号也可能
        # 是用户自己的素材（out_dir 误选素材目录时实测被删），
        # 不能靠编号形状猜是不是节点结果。
        if True:
            raise BridgeError(
                "PARAM_INVALID",
                "节点输出目录里已有不像节点结果的帧文件（比如 %s），"
                "又没有 MatteBox 节点输出标记，怕误删你的素材，"
                "已拒绝清理：%s\n给这个节点换一个空的、专属的"
                "输出目录再跑；确认这些帧不要了，先手动移走。"
                % (frame_names[0], out_dir))
    if NODE_OUTPUT_MARKER not in names:
        try:
            with open(os.path.join(out_dir, NODE_OUTPUT_MARKER),
                      "w", encoding="utf-8") as handle:
                handle.write("MatteBox 节点输出目录：这里的 "
                             "frame_<数字>.png 是节点结果，"
                             "重跑时会被清理。\n")
        except OSError as e:
            raise BridgeError(
                "PARAM_INVALID",
                "节点输出目录写不进去（标记文件建不了）：%s\n%s\n"
                "换一个能写的文件夹再跑。" % (out_dir, e))
    for name in names:
        if not re.fullmatch(r"frame_\d+\.png", name):
            continue
        path = os.path.join(out_dir, name)
        if os.path.normcase(os.path.realpath(path)) in inputs:
            raise BridgeError(
                "PARAM_INVALID",
                "节点输出目录和输入素材在同一个文件夹里：%s\n"
                "清旧帧会删掉输入帧 %s。给这个节点换一个自己的"
                "输出目录再跑。" % (out_dir, name))
        try:
            os.remove(path)
        except OSError as e:
            raise BridgeError(
                "PARAM_INVALID",
                "清不掉输出目录里的旧帧：%s\n%s\n"
                "文件可能被别的程序占住了，关掉再跑；不清掉旧尾巴"
                "会混进这次结果。" % (path, e))


def sequence_entry(files):
    """一串帧文件 → {dir, pattern, files, frame_count}。pattern 用
    首帧文件名把帧号段换成 %04d，和老流水线 fg_%04d.png 口径一致。"""
    files = [str(f) for f in (files or [])]
    if not files:
        return None
    first = files[0]
    directory = os.path.dirname(first)
    stem, ext = os.path.splitext(os.path.basename(first))
    digits = ""
    for ch in reversed(stem):
        if ch.isdigit():
            digits = ch + digits
        else:
            break
    pattern = (stem[:len(stem) - len(digits)] + "%04d" + ext) if digits \
        else os.path.basename(first)
    return {"dir": directory, "pattern": pattern, "files": files,
            "frame_count": len(files)}


def build_outputs(node_id, out_dir, routes):
    """routes: {"image": [files...], "mask": [...], ...} → outputs dict。"""
    outputs = {"node_id": node_id or "", "out_dir": out_dir or ""}
    frame_count = 0
    for route, files in (routes or {}).items():
        entry = sequence_entry(files)
        if entry is not None:
            outputs[route] = entry
            frame_count = max(frame_count, entry["frame_count"])
    outputs["frame_count"] = frame_count
    return outputs


def normalize_result(result, params):
    """长任务回包归一化（mattebox_bridge 的 _run_task 调用）：
    params 带 node_id/out_dir 时，从老字段里认出各路产物补 outputs。
    不带 node_id 的老调用原样返回，零影响。"""
    if not isinstance(result, dict):
        return result
    node_id = params.get("node_id")
    if not node_id:
        return result
    if "outputs" in result:
        result["outputs"].setdefault("node_id", node_id)
        return result
    routes = {}
    if result.get("frame_dir"):
        routes["image"] = _expand_pattern(
            os.path.join(result["frame_dir"], "frame_%04d.png"))
    if result.get("masks"):
        routes["mask"] = result["masks"]
    if result.get("image"):
        routes["image"] = result["image"]
    if result.get("fg"):
        routes["fg"] = result["fg"]
    if result.get("alpha"):
        alpha = result["alpha"]
        routes["alpha"] = alpha if isinstance(alpha, list) else [alpha]
    if result.get("files"):
        routes["files"] = result["files"]
    if result.get("alpha_pattern"):
        routes.setdefault("alpha", _expand_pattern(result["alpha_pattern"]))
    if result.get("fg_pattern"):
        routes.setdefault("fg", _expand_pattern(result["fg_pattern"]))
    result["outputs"] = build_outputs(
        node_id, params.get("out_dir") or result.get("frame_dir") or "",
        routes)
    result["node_id"] = node_id
    return result

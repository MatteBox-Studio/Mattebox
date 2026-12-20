# -*- coding: utf-8 -*-
"""样本训练 / 样本推理节点（Nuke CopyCat / Inference 式）。

样本训练：Input 素材 + Ground Truth 标准 alpha，时间线标记
样本帧，现场训一个只懂这条片子的小网络，产物 .mbcat 模型
文件 + 三联预览图 + 训练记录。无图像输出口（照 Nuke）。
样本推理：选 .mbcat 模型逐帧出 alpha，fg 原图直通；
单帧预览走 nodePreview 通道自动算当前帧，模型常驻桥进程
不逐帧重载。v1 只学 RGB -> Alpha，去溢色走现有链路。

网络/训练/推理本体在 copycat_core.py；本文件只管桥参数
校验、序列进出、数据目录和记录文件。
"""
from __future__ import annotations

import json
import os
import re
import shutil
import time

import numpy as np

import copycat_core as core
from color_nodes import _merged_params, _read_frame, _write_frame
from common import (
    BridgeError, _as_bool, _as_int, _check_str, _expand_pattern,
    _frame_number_of, input_origin, route_window,
    unknown_node_params_warning)
from node_outputs import build_outputs, require_out_dir
from task_control import _check_stop, _set_partial, emit_progress

_LUMA = np.array([0.2126, 0.7152, 0.0722])
_SAFE_NAME = re.compile(r"[^0-9A-Za-z_\-\u4e00-\u9fff]+")


def _format_duration(seconds):
    """训练时间显示：1分12秒 / 1时02分03秒。"""
    total = max(0, int(round(seconds)))
    hours, rest = divmod(total, 3600)
    minutes, secs = divmod(rest, 60)
    if hours:
        return "%d时%02d分%02d秒" % (hours, minutes, secs)
    return "%d分%02d秒" % (minutes, secs)


def _training_time_text(elapsed, done_steps, remaining_steps):
    """状态栏训练时间：已用时 + 按平均速度估的预计剩余。

    本次刚跑几步时速度不稳，只显示已用时；跑满 20 步后
    再给预计剩余，免得一开跑估出个离谱数字。"""
    text = "已用 %s" % _format_duration(elapsed)
    if done_steps >= 20 and remaining_steps > 0 and elapsed > 0:
        eta = elapsed / done_steps * remaining_steps
        text += " · 预计还需 %s" % _format_duration(eta)
    return text


def _files(params, key, label, required=True):
    pattern = params.get(key) or ""
    _check_str(pattern, label)
    if not pattern:
        if required:
            raise BridgeError(
                "PARAM_INVALID",
                "%s没接上：把上游节点的输出接到这个口，跑完上游"
                "再来。" % label)
        return None
    files = _expand_pattern(pattern)
    if not files:
        raise BridgeError(
            "FILE_NOT_FOUND",
            "%s一帧都找不到：%s\n上游结果可能被删了，重新跑"
            "上游节点。" % (label, pattern))
    return files


def _alpha_of(rgb, alpha):
    # 上游把灰度 alpha 序列解成 RGBA 时 alpha 通道是全不透明的，
    # 真 alpha 在 RGB 灰度里；只有 alpha 通道真有变化才用它。
    if alpha is not None and alpha.min() < 0.99:
        return np.clip(alpha, 0.0, 1.0)
    return np.clip(rgb @ _LUMA, 0.0, 1.0)


def _sample_frames(params):
    raw = params.get("sample_frames")
    if raw is None:
        raw = []
    if not isinstance(raw, list) or any(
            isinstance(v, bool) or not isinstance(v, int) for v in raw):
        raise BridgeError(
            "PARAM_INVALID",
            "样本帧列表不对：应该是帧号列表（如 [0, 12, 25]），"
            "在时间线上标记样本帧会自动填。")
    frames = sorted(set(raw))
    if len(frames) < 2:
        raise BridgeError(
            "PARAM_INVALID",
            "样本太少：现在有 %d 帧，至少 2 帧才能训练"
            "（建议 6 帧起步，姿势极值/道具出现/遮挡/灯光变化"
            "各来一帧）。导入稀疏 alpha 样本接 Ground Truth "
            "会自动按实际帧号标记；连续 alpha 才需要手动标记"
            "代表帧。" % len(frames))
    return frames


def _file_map(params, port, files, pattern):
    """帧号 → 文件。稀疏序列只有实际存在的帧，绝不能按列表
    下标取（第 10 帧样本在列表里是第 2 个，按下标取会错位）。

    优先用界面发的 {port}_present_frames（时间线全局帧号，
    与 files 一一对应）；没有就按文件名帧号建表，取样时
    依次试全局帧号、相对起点帧号、相对起点+首帧号。"""
    present = params.get(port + "_present_frames")
    if isinstance(present, list) and present:
        if len(present) != len(files) or any(
                isinstance(v, bool) or not isinstance(v, int)
                for v in present):
            raise BridgeError(
                "PARAM_INVALID",
                "%s 的实际帧号列表和文件数对不上（%d 个帧号、"
                "%d 个文件）：重新导入这路素材再训练。"
                % (port, len(present), len(files)))
        return dict(zip(present, files)), True
    numbers = [_frame_number_of(path, pattern) for path in files]
    if all(n is not None for n in numbers) and \
            len(set(numbers)) == len(numbers):
        return dict(zip(numbers, files)), False
    return None, False


def _pick(file_map, exact, files, frame, origin, label):
    if file_map is not None:
        if frame in file_map:
            return file_map[frame]
        if not exact:
            for key in (frame - origin,
                        frame - origin + min(file_map)):
                if key in file_map:
                    return file_map[key]
        raise BridgeError(
            "PARAM_INVALID",
            "样本帧第 %d 帧没有%s：实际只有第 %s 帧。取消这帧"
            "的样本标记，或把这帧补进样本文件夹重新导入。"
            % (frame, label,
               "、".join(map(str, sorted(file_map)[:12]))))
    index = frame - origin
    if not (0 <= index < len(files)):
        raise BridgeError(
            "PARAM_INVALID",
            "样本帧第 %d 帧不在%s范围（第 %d–%d 帧）里："
            "取消这帧的样本标记，或检查接的是不是同一段。"
            % (frame, label, origin, origin + len(files) - 1))
    return files[index]


def _load_pairs(params, image_files, gt_files, sample_frames):
    image_origin = input_origin(params, "image")
    gt_origin = input_origin(params, "ground_truth")
    image_map, image_exact = _file_map(
        params, "image", image_files,
        params.get("image_pattern") or "")
    gt_map, gt_exact = _file_map(
        params, "ground_truth", gt_files,
        params.get("ground_truth_pattern") or "")
    pairs = []
    size = None
    for frame in sample_frames:
        image_file = _pick(image_map, image_exact, image_files,
                           frame, image_origin, "素材")
        gt_file = _pick(gt_map, gt_exact, gt_files, frame,
                        gt_origin, "正确答案 alpha")
        rgb, _ = _read_frame(image_file)
        gt_rgb, gt_alpha = _read_frame(gt_file)
        alpha = _alpha_of(gt_rgb, gt_alpha)
        if rgb.shape[:2] != alpha.shape:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "样本帧第 %d 帧素材是 %dx%d、正确答案 alpha 是 "
                "%dx%d，尺寸对不上。两路必须同尺寸同段，检查接线。"
                % (frame, rgb.shape[1], rgb.shape[0],
                   alpha.shape[1], alpha.shape[0]))
        if size is None:
            size = rgb.shape[:2]
        elif rgb.shape[:2] != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "样本帧第 %d 帧是 %dx%d，和前面样本的 %dx%d 对"
                "不上。样本必须同一尺寸。" % (
                    frame, rgb.shape[1], rgb.shape[0],
                    size[1], size[0]))
        if alpha.max() <= 0.01:
            raise BridgeError(
                "PARAM_INVALID",
                "样本帧第 %d 帧的正确答案 alpha 全黑：这一帧没有"
                "前景，学不到东西。换一帧有前景的，或先修好这帧 "
                "alpha。" % frame)
        if alpha.min() >= 0.99:
            raise BridgeError(
                "PARAM_INVALID",
                "样本帧第 %d 帧的正确答案 alpha 全白：整帧都是"
                "前景，学不到边缘。换一帧前景背景都有的，或先"
                "修好这帧 alpha。如果正确答案接的是导入节点的 "
                "Alpha 口，改接『图像』口——灰度 mask 的 alpha "
                "在 RGB 里，Alpha 口输出的是文件 A 通道。" % frame)
        pairs.append(((np.clip(rgb, 0, 1) * 255).astype(np.uint8),
                      alpha.astype(np.float32)))
    return pairs


def _data_dir(params, out_dir, node_name):
    raw = params.get("data_dir") or ""
    _check_str(raw, "数据目录（Data Directory）")
    if raw:
        data_dir = raw
    else:
        data_dir = os.path.join(out_dir, "copycat", node_name)
    try:
        os.makedirs(data_dir, exist_ok=True)
    except OSError as e:
        raise BridgeError(
            "PARAM_INVALID",
            "数据目录建不出来：%s\n%s\n检查这个路径是不是指向"
            "了一个文件，或上级目录能不能写，换一个文件夹。"
            % (data_dir, e))
    if not os.path.isdir(data_dir):
        raise BridgeError(
            "PARAM_INVALID",
            "数据目录不是文件夹：%s\n换一个文件夹当数据目录。"
            % data_dir)
    probe = os.path.join(data_dir, ".write_probe")
    try:
        with open(probe, "wb") as fh:
            fh.write(b"ok")
        os.remove(probe)
    except OSError as e:
        raise BridgeError(
            "PARAM_INVALID",
            "数据目录写不进去：%s\n%s\n换一个能写的文件夹，"
            "或检查磁盘空间。" % (data_dir, e))
    return data_dir


def _read_json(path, default):
    try:
        with open(path, encoding="utf-8") as fh:
            return json.load(fh)
    except (OSError, ValueError):
        return default


def _write_json(path, payload):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(payload, fh, ensure_ascii=False)
    os.replace(tmp, path)


def do_copycat_train(params):
    params = _merged_params(params)
    node_id = params.get("node_id", "")
    _check_str(node_id, "节点编号")
    node_name = _SAFE_NAME.sub(
        "_", str(params.get("node_name") or "样本训练")).strip("_") \
        or "样本训练"
    out_dir = require_out_dir(params)
    image_files = _files(params, "image_pattern", "Input 素材序列")
    gt_files = _files(params, "ground_truth_pattern",
                      "Ground Truth 正确答案 alpha 序列")
    preview_files = _files(params, "preview_pattern",
                           "Preview 预览序列", required=False)
    sample_frames = _sample_frames(params)
    pairs = _load_pairs(params, image_files, gt_files, sample_frames)
    preview_pair = None
    if preview_files:
        preview_map, preview_exact = _file_map(
            params, "preview", preview_files,
            params.get("preview_pattern") or "")
        middle = sample_frames[len(sample_frames) // 2]
        try:
            preview_file = _pick(
                preview_map, preview_exact, preview_files, middle,
                input_origin(params, "preview"), "预览")
        except BridgeError:
            preview_file = preview_files[0]
        rgb, _ = _read_frame(preview_file)
        if rgb.shape[:2] == pairs[0][1].shape:
            preview_pair = ((np.clip(rgb, 0, 1) * 255).astype(
                np.uint8), pairs[0][1])

    epochs = _as_int(params, "epochs", 10000, 1, 1000000,
                     "轮数（Epochs）")
    crop_size = _as_int(params, "crop_size", 256, 32, 2048,
                        "裁块大小（Crop Size）")
    checkpoint_interval = _as_int(
        params, "checkpoint_interval", 1000, 1, 1000000,
        "检查点间隔（Checkpoint Interval）")
    contact_interval = _as_int(
        params, "contact_sheet_interval", 100, 1, 1000000,
        "预览图间隔（Contact Sheet Interval）")
    model_size = params.get("model_size", "medium")
    if model_size not in core.MODEL_SIZES:
        raise BridgeError(
            "PARAM_INVALID",
            "模型大小（Model Size）只能是 small/medium/large，"
            "收到的是：%s" % model_size)
    use_gpu = _as_bool(params, "use_gpu", True,
                       "有 GPU 时使用（Use GPU if available）")
    multi_resolution = _as_bool(
        params, "multi_resolution", True,
        "多分辨率训练（Use Multi-Resolution Training）")
    keep_checkpoints = _as_bool(
        params, "keep_checkpoints", False, "保留检查点")
    batch_type = params.get("batch_size_type", "auto")
    if batch_type not in ("auto", "manual"):
        raise BridgeError(
            "PARAM_INVALID",
            "批大小方式只能是 auto/manual，收到的是：%s"
            % batch_type)
    if batch_type == "manual":
        batch_size = _as_int(params, "batch_size", 8, 4, 16,
                             "批大小（Batch Size）")
        if batch_size > len(pairs):
            raise BridgeError(
                "PARAM_INVALID",
                "批大小 %d 超过样本对数 %d：手动批大小要填 "
                "4 到 %d 之间，或改回自动（Auto），或多标记"
                "几帧样本。" % (batch_size, len(pairs), len(pairs)))
    else:
        batch_size = core.auto_batch_size(
            len(pairs), crop_size, model_size, use_gpu)
    data_dir = _data_dir(params, out_dir, node_name)
    total = core.total_steps(epochs, len(pairs), batch_size)

    resume = _as_bool(params, "resume_training", False, "继续训练")
    initial_weights = params.get("initial_weights", "none")
    if initial_weights not in ("none", "checkpoint"):
        raise BridgeError(
            "PARAM_INVALID",
            "初始权重（Initial Weights）只能是 none/checkpoint，"
            "收到的是：%s" % initial_weights)
    state_path = os.path.join(data_dir, "copycat_state.json")
    state = _read_json(state_path, {})
    initial_state = None
    start_step = 0
    loss_seed = []
    if resume:
        latest = state.get("latest_model_file") or ""
        if not latest or not os.path.isfile(latest):
            raise BridgeError(
                "FILE_NOT_FOUND",
                "数据目录里还没有可继续的检查点：%s\n先点开始"
                "训练训一次，之后补了样本帧再点继续训练。"
                % data_dir)
        ckpt_size, initial_state, meta = core.load_model_file(latest)
        if ckpt_size != model_size:
            raise BridgeError(
                "PARAM_INVALID",
                "检查点是 %s 模型，当前模型大小选的是 %s："
                "继续训练要把模型大小改回 %s，或点开始训练"
                "从头训。" % (ckpt_size, model_size, ckpt_size))
        start_step = int(meta.get("step") or state.get("step") or 0)
        loss_seed = list(meta.get("loss_history") or [])
    elif initial_weights == "checkpoint":
        checkpoint_file = params.get("checkpoint_file") or ""
        _check_str(checkpoint_file, "检查点文件（Checkpoint File）")
        ckpt_size, initial_state, _meta = core.load_model_file(
            checkpoint_file)
        if ckpt_size != model_size:
            raise BridgeError(
                "PARAM_INVALID",
                "检查点是 %s 模型，当前模型大小选的是 %s："
                "把模型大小改成 %s 再开始，或换检查点文件。"
                % (ckpt_size, model_size, ckpt_size))

    run_name = "%s_%s" % (node_name, time.strftime("%Y%m%d_%H%M%S"))
    latest_path = os.path.join(data_dir, "%s_latest.mbcat" % node_name)
    contact_path = os.path.join(data_dir, "contact_sheet.png")
    device = core.pick_device(use_gpu)
    meta_base = {
        "node_name": node_name,
        "sample_frames": sample_frames,
        "epochs": epochs,
        "batch_size": batch_size,
        "crop_size": crop_size,
        "multi_resolution": multi_resolution,
        "color_convention": "sRGB 8bit PNG 序列（与推理同约定）",
        "run_name": run_name,
    }
    saved = {"model_file": "", "step": start_step, "loss": None}
    # 本次训练生成的文件（清理只删这些，绝不扫目录乱删）：
    # 中间检查点 + 三联预览图。latest/日志不在名单里。
    generated = {"checkpoints": [], "contacts": []}

    def save_checkpoint(step, model, loss_history):
        meta = dict(meta_base)
        meta["step"] = step
        meta["total_steps"] = total
        meta["loss_history"] = (loss_seed + loss_history)[-2000:]
        path = os.path.join(data_dir, "%s_%06d.mbcat"
                            % (node_name, step))
        core.save_model(path, model, model_size, meta)
        core.save_model(latest_path, model, model_size, meta)
        if path not in generated["checkpoints"]:
            generated["checkpoints"].append(path)
        saved["model_file"] = path
        saved["step"] = step
        _write_json(state_path, {
            "latest_model_file": latest_path,
            "checkpoint_file": path,
            "step": step, "total_steps": total,
            "run_name": run_name,
            "sample_frames": sample_frames,
        })

    def save_contact(step, model):
        try:
            sheet = core.contact_sheet(
                model, [preview_pair] + pairs if preview_pair
                else pairs, device, crop_size)
            sheet.save(contact_path)
            step_contact = os.path.join(
                data_dir, "contact_%06d.png" % step)
            sheet.save(step_contact)
            for made in (contact_path, step_contact):
                if made not in generated["contacts"]:
                    generated["contacts"].append(made)
        except Exception:  # noqa: BLE001 - 预览图失败不拖垮训练
            pass

    train_started = time.monotonic()

    def progress(step, total_steps, loss):
        saved["loss"] = loss
        _set_partial(out_dir=data_dir, node_id=node_id,
                     written=step, total=total_steps,
                     latest_model_file=latest_path)
        emit_progress(
            "样本训练", step, total_steps, node_id,
            stage="样本训练 · 第 %d / %d 步 · Loss %.4f · %s"
                  % (step, total_steps, loss,
                     _training_time_text(
                         time.monotonic() - train_started,
                         step - start_step,
                         total_steps - step)),
            loss=round(loss, 6))

    try:
        model, loss_history, done_step, total = core.train(
            pairs, model_size=model_size, epochs=epochs,
            batch_size=batch_size, crop_size=crop_size,
            multi_resolution=multi_resolution, use_gpu=use_gpu,
            initial_state=initial_state, start_step=start_step,
            progress=progress, checkpoint=save_checkpoint,
            contact=save_contact,
            checkpoint_interval=checkpoint_interval,
            contact_interval=contact_interval,
            stop_check=lambda: _check_stop("样本训练"))
    except core.CopycatError as e:
        raise BridgeError(e.code, e.message)
    if not saved["model_file"]:
        save_checkpoint(done_step, model, loss_history)
    save_contact(done_step, model)
    # 训练成功才清理（失败/中断走异常，保留现场续训）。
    # 「保留检查点」关（默认）：只删本次生成的中间检查点和
    # 三联预览图，只留 latest + runs/state 日志。删除范围
    # 严格限定 data_dir 内、且不在保留名单里。
    cleanup = {"keep_checkpoints": keep_checkpoints,
               "deleted": [], "failed": []}
    if keep_checkpoints:
        cleanup["message"] = (
            "保留检查点开：中间检查点 %d 个、三联预览图 %d "
            "张全部保留在数据目录。"
            % (len(generated["checkpoints"]),
               len(generated["contacts"])))
    else:
        keep_paths = {
            os.path.normcase(os.path.abspath(p)) for p in
            (latest_path, state_path,
             os.path.join(data_dir, "runs.json"))}
        data_root = os.path.normcase(os.path.abspath(data_dir))
        for made in (generated["checkpoints"]
                     + generated["contacts"]):
            target = os.path.normcase(os.path.abspath(made))
            if target in keep_paths:
                continue
            if os.path.commonpath([data_root, target]) != data_root:
                cleanup["failed"].append(os.path.basename(made))
                continue
            try:
                os.remove(made)
                cleanup["deleted"].append(os.path.basename(made))
            except FileNotFoundError:
                pass
            except OSError:
                cleanup["failed"].append(os.path.basename(made))
        deleted_ckpt = sum(
            1 for name in cleanup["deleted"]
            if name.endswith(".mbcat"))
        deleted_contact = len(cleanup["deleted"]) - deleted_ckpt
        cleanup["message"] = (
            "已清理训练文件夹：删除中间检查点 %d 个、三联"
            "预览图 %d 张，只留 latest 模型和训练记录。"
            % (deleted_ckpt, deleted_contact))
        if cleanup["failed"]:
            cleanup["message"] += (
                "有 %d 个文件没删掉（可能被占用）：%s。"
                % (len(cleanup["failed"]),
                   "、".join(cleanup["failed"])))
        # state 里 checkpoint_file 指向已删检查点会误导续训
        # 判断，改指 latest（续训本来就读 latest）。
        state_now = _read_json(state_path, {})
        if isinstance(state_now, dict) and state_now:
            state_now["checkpoint_file"] = latest_path
            _write_json(state_path, state_now)
        saved["model_file"] = latest_path
    full_loss = loss_seed + loss_history
    # 训练记录（Progress 页签 Runs）：每次一行，loss 抽样存。
    runs_path = os.path.join(data_dir, "runs.json")
    runs = _read_json(runs_path, [])
    if not isinstance(runs, list):
        runs = []
    sampled = full_loss[::max(1, len(full_loss) // 500)] \
        if full_loss else []
    runs.append({
        "name": run_name, "model_file": saved["model_file"],
        "latest_model_file": latest_path,
        "step": done_step, "total_steps": total,
        "sample_frames": sample_frames,
        "loss": sampled,
        "finished_at": time.strftime("%Y-%m-%d %H:%M:%S"),
    })
    _write_json(runs_path, runs[-50:])
    outputs = build_outputs(
        node_id, out_dir,
        {"image": [contact_path]} if os.path.isfile(contact_path)
        else {})
    outputs["copycat"] = {
        "model_file": saved["model_file"],
        "latest_model_file": latest_path,
        "data_dir": data_dir,
        "contact_sheet": contact_path
        if os.path.isfile(contact_path) else "",
        "cleanup": cleanup,
        "step": done_step, "total_steps": total,
        "batch_size": batch_size,
        "sample_frames": sample_frames,
        "channels_in": core.CHANNELS_IN,
        "channels_out": core.CHANNELS_OUT,
        "gpu": core.gpu_info()["name"],
        "runs": runs[-50:],
        "loss": sampled,
    }
    outputs["frame_count"] = len(pairs)
    result = {
        "node_id": node_id, "out_dir": out_dir,
        "frames": len(pairs), "frame_count": len(pairs),
        "model_file": saved["model_file"],
        "latest_model_file": latest_path,
        "data_dir": data_dir,
        "step": done_step, "total_steps": total,
        "batch_size": batch_size,
        "final_loss": full_loss[-1][1] if full_loss else None,
        "outputs": outputs,
    }
    result["cleanup"] = cleanup
    result["message"] = cleanup["message"]
    warning = unknown_node_params_warning(params)
    if warning:
        result["warnings"] = [warning]
        result["message"] = cleanup["message"] + warning
    return result


# 推理模型常驻缓存：单帧预览连发不逐帧重载权重。
# key=(路径, 修改时间, 大小, use_gpu)；只留最近 2 个防显存堆积。
_MODEL_CACHE = {}


def _resident_model(model_file, use_gpu):
    try:
        stat = os.stat(model_file)
        key = (os.path.abspath(model_file), stat.st_mtime,
               stat.st_size, bool(use_gpu))
    except OSError:
        key = None
    if key is not None and key in _MODEL_CACHE:
        return _MODEL_CACHE[key]
    model_size, state, meta = core.load_model_file(model_file)
    device = core.pick_device(use_gpu)
    model = core.build_model(model_size)
    try:
        model.load_state_dict(state)
    except Exception as e:  # noqa: BLE001
        raise BridgeError(
            "MODEL_CORRUPT",
            "模型权重和网络结构对不上：%s\n%s\n重新训练一份。"
            % (model_file, e))
    model.to(device)
    model.eval()
    entry = (model, device, model_size, meta)
    if key is not None:
        _MODEL_CACHE[key] = entry
        while len(_MODEL_CACHE) > 2:
            _MODEL_CACHE.pop(next(iter(_MODEL_CACHE)))
    return entry


def do_copycat_inference(params):
    params = _merged_params(params)
    node_id = params.get("node_id", "")
    _check_str(node_id, "节点编号")
    model_file = params.get("model_file") or ""
    _check_str(model_file, "模型文件（Model File）")
    if not model_file:
        raise BridgeError(
            "PARAM_INVALID",
            "还没选模型文件：在参数里选样本训练产出的 .mbcat "
            "文件，或在样本训练节点点「创建推理节点」自动填。")
    use_gpu = _as_bool(params, "use_gpu", True,
                       "有 GPU 时使用（Use GPU if available）")
    optimize = _as_bool(
        params, "optimize_speed_memory", False,
        "速度与显存优化（Optimize for Speed and Memory）")
    image_files = _files(params, "image_pattern", "Input 素材序列")
    mask_files = _files(params, "effect_mask_pattern",
                        "效果蒙版序列", required=False)
    start, end = route_window(params, image_files, "image",
                              "Input 素材序列")
    image_files = image_files[start:end + 1]
    if mask_files is not None:
        m_start, m_end = route_window(params, mask_files,
                                      "effect_mask", "效果蒙版序列")
        mask_files = mask_files[m_start:m_end + 1]
        if len(mask_files) not in (1, len(image_files)):
            raise BridgeError(
                "PARAM_INVALID",
                "效果蒙版 %d 帧和素材 %d 帧对不上：效果蒙版要么"
                "单帧广播，要么和素材同帧数。"
                % (len(mask_files), len(image_files)))
    try:
        model, device, model_size, meta = _resident_model(
            model_file, use_gpu)
    except core.CopycatError as e:
        raise BridgeError(e.code, e.message)
    out_dir = require_out_dir(params)
    os.makedirs(out_dir, exist_ok=True)
    # 清旧尾巴：上次跑的 fg_/alpha_ 残留不能混进这次结果。
    input_set = {os.path.abspath(p) for p in image_files}
    for name in os.listdir(out_dir):
        if re.match(r"^(fg|alpha)_\d+\.png$", name):
            path = os.path.join(out_dir, name)
            if os.path.abspath(path) in input_set:
                raise BridgeError(
                    "PARAM_INVALID",
                    "输出目录里有和输入同名的文件（%s），覆盖会"
                    "毁掉上游结果。给这个节点换一个自己的输出"
                    "目录。" % name)
            os.remove(path)
    written = {"fg": [], "alpha": []}
    size = None
    _set_partial(out_dir=out_dir, node_id=node_id, written=0,
                 total=len(image_files))
    for index, path in enumerate(image_files):
        _check_stop("样本推理")
        rgb, input_alpha = _read_frame(path)
        if size is None:
            size = rgb.shape[:2]
        elif rgb.shape[:2] != size:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "素材第 %d 帧是 %dx%d，和第一帧 %dx%d 对不上。"
                "检查接的是不是同一段素材。"
                % (index, rgb.shape[1], rgb.shape[0],
                   size[1], size[0]))
        rgb_u8 = (np.clip(rgb, 0, 1) * 255).astype(np.uint8)
        try:
            alpha = core.predict_alpha(model, rgb_u8, device,
                                       fp16=optimize)
        except core.CopycatError as e:
            raise BridgeError(e.code, e.message)
        if mask_files is not None:
            mask_rgb, mask_alpha = _read_frame(
                mask_files[min(index, len(mask_files) - 1)])
            if mask_rgb.shape[:2] != size:
                raise BridgeError(
                    "SEQUENCE_FRAME_MISMATCH",
                    "效果蒙版是 %dx%d，素材是 %dx%d，尺寸对不上。"
                    % (mask_rgb.shape[1], mask_rgb.shape[0],
                       size[1], size[0]))
            weight = _alpha_of(mask_rgb, mask_alpha)
            base = input_alpha if input_alpha is not None \
                else np.zeros_like(alpha)
            alpha = base + weight * (alpha - base)
        fg_path = os.path.join(out_dir, "fg_%04d.png" % index)
        alpha_path = os.path.join(out_dir, "alpha_%04d.png" % index)
        _write_frame(fg_path, np.clip(rgb, 0, 1), alpha)
        gray = np.repeat(np.clip(alpha, 0, 1)[..., None], 3, axis=2)
        _write_frame(alpha_path, gray, None)
        written["fg"].append(fg_path)
        written["alpha"].append(alpha_path)
        _set_partial(out_dir=out_dir, node_id=node_id,
                     written=index + 1, total=len(image_files))
        emit_progress("样本推理", index + 1, len(image_files), node_id)
    outputs = build_outputs(node_id, out_dir, written)
    outputs["copycat"] = {
        "model_file": model_file, "model_size": model_size,
        "channels_in": core.CHANNELS_IN,
        "channels_out": core.CHANNELS_OUT,
        "gpu": core.gpu_info()["name"],
        "sample_frames": meta.get("sample_frames") or [],
    }
    result = {
        "node_id": node_id, "out_dir": out_dir,
        "frames": len(image_files),
        "frame_count": len(image_files),
        "first_frame": written["alpha"][0],
        "width": size[1], "height": size[0],
        "outputs": outputs,
    }
    warning = unknown_node_params_warning(params)
    if warning:
        result["warnings"] = [warning]
    return result


def do_copycat_info(params):
    """只读查询：本地 GPU + 模型文件元数据（参数面板显示用）。"""
    params = _merged_params(params)
    info = {"gpu": core.gpu_info(),
            "channels_in": core.CHANNELS_IN,
            "channels_out": core.CHANNELS_OUT}
    model_file = params.get("model_file") or ""
    _check_str(model_file, "模型文件（Model File）")
    if model_file:
        try:
            model_size, _state, meta = core.load_model_file(model_file)
            info["model"] = {"model_size": model_size, "meta": meta,
                             "model_file": model_file}
        except core.CopycatError as e:
            info["model_error"] = e.message
    data_dir = params.get("data_dir") or ""
    _check_str(data_dir, "数据目录（Data Directory）")
    if data_dir and os.path.isdir(data_dir):
        runs = _read_json(os.path.join(data_dir, "runs.json"), [])
        if isinstance(runs, list):
            info["runs"] = runs[-50:]
    return info

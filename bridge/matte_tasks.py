# -*- coding: utf-8 -*-
"""抠像流水线：SAM2 跟踪、MatAnyone2 抠像、ViTMatte 精修。

第 27 轮从 video_io.py 拆出来：video_io.py 只管视频进来、帧出来
（导入/解帧）；跑模型是另一件事，不该和解帧堆在一个文件里。
只管“调 runner 跑出 mask/alpha”，不管导出怎么写文件
（exporters.py / export_validation.py）、不管任务怎么停
（task_control.py）。
"""
from __future__ import annotations

import json
import os
import subprocess

from common import (
    BridgeError, _as_bool, _as_float, _as_int,
    _check_str, _expand_pattern, log, require_model, require_model_for_node,
    require_module, route_window,
)
from process_tools import _remove_quiet
from task_control import (
    _check_stop, _register_proc, _run_interruptible, _set_partial,
    _stop_requested, _unregister_proc, current_task, emit_progress,
    run_runner,
)
import sam2_live
import selection_tracking
from matte_input import (
    _matte_input_valid, _probe_video_frames, _synth_matte_input_video,
)


def _ignored_params_warning(params, specs):
    """桥接受但 runner 暂不生效的参数：非默认值时回 warning 明说，
    不让用户以为调了生效。specs=[(键, 默认值, 中文名)]。"""
    ignored = ["%s（%s=%r）" % (label, key, params[key])
               for key, default, label in specs
               if params.get(key) is not None and params[key] != default]
    if not ignored:
        return ""
    return ("注意：%s 目前暂不生效（runner 还没接通这个参数），"
            "这次按默认行为跑的；界面里置灰的就是这个原因。"
            % "、".join(ignored))


def _image_size(path):
    try:
        from PIL import Image
        with Image.open(path) as img:
            return img.size
    except Exception:
        return None


def _frame_size(frame_dir, frame_idx=0):
    """读一帧图的尺寸（校验打点/框坐标用）。Pillow 没有就回 None，
    调用方跳过尺寸校验（不猜、不拦错）。"""
    if isinstance(frame_dir, dict):
        return frame_dir['width'], frame_dir['height']
    try:
        from PIL import Image
        path = os.path.join(frame_dir, "frame_%04d.png" % frame_idx)
        if not os.path.isfile(path):
            return None
        with Image.open(path) as img:
            return img.size
    except Exception:
        return None


def _check_points_labels_box(params, frame_dir):
    """A-L10：points/labels 长度、点/框超画面、frame_idx 超总帧，
    都在进 runner 之前拦下来，别让 SAM2 炸英文 traceback。
    frame_idx 超总帧那道在 do_sam2_track 里按帧文件夹实际帧数拦，
    这里只拦点/框本身。"""
    points = params.get("points")
    labels = params.get("labels")
    box = params.get("box")
    size = _frame_size(frame_dir, params.get("frame_idx", 0) or 0)
    if points is not None:
        if not isinstance(points, list) or not points:
            raise BridgeError("PARAM_INVALID", "打点 points 必须是至少一个点的列表。")
        if labels is not None:
            if not isinstance(labels, list):
                raise BridgeError(
                    "PARAM_INVALID",
                    "labels 必须是 0/1 的列表（1=前景，0=背景），收到的是：%r。"
                    % (labels,))
            if len(labels) != len(points):
                raise BridgeError(
                    "PARAM_INVALID",
                    "打点 points 有 %d 个，labels 只有 %d 个，数量对不上："
                    "每个点都要配一个标签（1=前景，0=背景）。"
                    % (len(points), len(labels)))
            for i, lab in enumerate(labels):
                if isinstance(lab, bool) or lab not in (0, 1):
                    raise BridgeError(
                        "PARAM_INVALID",
                        "第 %d 个标签不对：%r，只能是 1（前景）或 0（背景）。"
                        % (i, lab))
        for i, pt in enumerate(points):
            if (not isinstance(pt, (list, tuple)) or len(pt) != 2
                    or isinstance(pt[0], bool) or isinstance(pt[1], bool)):
                raise BridgeError("PARAM_INVALID",
                                  "第 %d 个点不是 [x, y] 两个数字：%r。" % (i, pt))
            try:
                x, y = float(pt[0]), float(pt[1])
            except (TypeError, ValueError, OverflowError):
                raise BridgeError("PARAM_INVALID",
                                  "第 %d 个点不是数字：%r。" % (i, pt))
            if x != x or y != y or abs(x) == float("inf") or abs(y) == float("inf"):
                raise BridgeError("PARAM_INVALID",
                                  "第 %d 个点不是有限数字：%r，点要落在画面里。" % (i, pt))
            if size and not (0 <= x < size[0] and 0 <= y < size[1]):
                raise BridgeError(
                    "PARAM_INVALID",
                    "第 %d 个点 (%s, %s) 超出画面：这帧是 %dx%d，点要落在画面里。"
                    % (i, pt[0], pt[1], size[0], size[1]))
    if box is not None:
        if (not isinstance(box, (list, tuple)) or len(box) != 4
                or any(isinstance(v, bool) for v in box)):
            raise BridgeError("PARAM_INVALID",
                              "框选 box 必须是 [x1, y1, x2, y2] 四个数字：%r。" % (box,))
        try:
            x1, y1, x2, y2 = (float(v) for v in box)
        except (TypeError, ValueError, OverflowError):
            raise BridgeError("PARAM_INVALID", "框选 box 里有不是数字的：%r。" % (box,))
        if any(v != v or abs(v) == float("inf") for v in (x1, y1, x2, y2)):
            raise BridgeError("PARAM_INVALID",
                              "框选 box 里有不是有限数字的：%r，框要落在画面里。" % (box,))
        if not (x1 < x2 and y1 < y2):
            raise BridgeError("PARAM_INVALID",
                              "框选不对：x1 必须小于 x2、y1 必须小于 y2，收到的是 %r。" % (box,))
        if size and not (0 <= x1 < size[0] and 0 <= y1 < size[1]
                         and 0 < x2 <= size[0] and 0 < y2 <= size[1]):
            raise BridgeError(
                "PARAM_INVALID",
                "框选 %r 超出画面：这帧是 %dx%d，框要落在画面里。" % (box, size[0], size[1]))


def _check_prompts(params, frame_dir, total):
    """逐帧提示 prompts 校验，返回所有有提示的帧号（升序去重）。

    新格式每帧一条（补点修正）；老调用只有顶层 points/labels/box +
    frame_idx，折成一条，行为和老版本一样。点/框坐标复用
    _check_points_labels_box 的口径，报错带上是第几条/第几帧。
    """
    raw = params.get("prompts")
    frames = []
    if raw is not None and raw != []:
        if not isinstance(raw, list):
            raise BridgeError(
                "PARAM_INVALID",
                "提示 prompts 必须是列表（每帧一条），收到的是：%r。" % (raw,))
        for index, entry in enumerate(raw):
            where = "第 %d 条提示" % (index + 1)
            if not isinstance(entry, dict):
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s必须是对象（frame/points/labels/box），收到的是：%r。"
                    % (where, entry))
            _as_int(entry, "obj_id", params.get("obj_id", 1), 1, 10 ** 9,
                    where + "的目标编号")
            frame = entry.get("frame")
            if isinstance(frame, bool) or not isinstance(frame, int):
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s的 frame 必须是整数帧号，收到的是：%r。"
                    % (where, frame))
            if frame < 0 or frame >= total:
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s的帧号 %d 超出范围：这段片子只有 %d 帧（0 到 %d）。"
                    % (where, frame, total, total - 1))
            check = {"points": entry.get("points"),
                     "labels": entry.get("labels"),
                     "box": entry.get("box"), "frame_idx": frame}
            text = entry.get('text', '')
            if not isinstance(text, str) or len(text) > 256:
                raise BridgeError('PARAM_INVALID', '文字提示须为不超过 256 字的文本。')
            if text.strip():
                if params.get('model') not in ('sam3', 'sam3.1'):
                    raise BridgeError('PARAM_INVALID', '文字提示需要选择 SAM3 或 SAM3.1。')
                _as_float(params, 'text_confidence', .5, 0., 1., '识别置信度')
            if not check["points"] and not check["box"] and not text.strip():
                raise BridgeError(
                    "PARAM_INVALID",
                    "%s没给点也没给框：删掉这条多余的提示，或补一个点/框。"
                    % where)
            if check['points'] or check['box']:
                _check_points_labels_box(check, frame_dir)
            frames.append(frame)
    if not frames:
        frame = _as_int(params, "frame_idx", 0, 0, 10 ** 9, "起始帧号")
        if frame >= total:
            raise BridgeError(
                "PARAM_INVALID",
                "打点帧 %d 超出范围：这段片子只有 %d 帧（0 到 %d）。"
                % (frame, total, total - 1))
        if not params.get("points") and not params.get("box"):
            raise BridgeError(
                "PARAM_INVALID",
                "没给提示：至少要在打点帧点一个前景点，或拖一个框，"
                "再点跟踪。")
        _check_points_labels_box(
            {"points": params.get("points"), "labels": params.get("labels"),
             "box": params.get("box"), "frame_idx": frame}, frame_dir)
        frames.append(frame)
    return sorted(set(frames))



def _mematte_soften(params, image_files, mask_files, out_files):
    """MEMatte ViT-S 粗选软化：SAM 粗 mask 逐帧过 MEMatte 出软 alpha。"""
    require_module("vitmatte")
    _model, path = require_model("mematte_vits")
    batch = [{"image": image, "mask": mask, "out": out}
             for image, mask, out in zip(image_files, mask_files, out_files)]
    payload = {"model_path": path, "model_id": "mematte_vits",
               "model_family": "mematte", "batch": batch,
               "out_dir": params.get("out_dir", ""),
               "threshold": 0.5, "core_erode": 10, "outer_dilate": 10,
               "soft_fg": 0.95, "soft_bg": 0.05}
    return run_runner("vitmatte", payload, expected_frames=len(batch),
                      expected_size=_image_size(image_files[0]))


def _mematte_image_files(params, source, frame_dir, frames, scratch_dir):
    """给 MEMatte 软化解析素材帧文件，和 SAM 预览/跟踪同一套来源。

    顺序：image_pattern 序列 → frame_dir/frame_%04d.png →
    video_source（序列文件夹/原片视频，经 Reader 解码落盘）。
    fat_mis 这类序列素材走 video_source、frame_dir 为空，以前只拼
    frame_dir 就误报「先导入素材」。找不到时说清实际缺什么。
    """
    frames = list(frames)
    pattern = params.get("image_pattern") or ""
    if pattern:
        files = _expand_pattern(pattern)
        if files and max(frames) < len(files) and all(
                os.path.isfile(files[i]) for i in frames):
            return [files[i] for i in frames]
    if frame_dir:
        files = [os.path.join(frame_dir, "frame_%04d.png" % i)
                 for i in frames]
        if all(os.path.isfile(f) for f in files):
            return files
    if source:
        from source_video import Reader
        os.makedirs(scratch_dir, exist_ok=True)
        reader = Reader(source)
        try:
            files = []
            for i in frames:
                path = os.path.join(scratch_dir, "frame_%04d.png" % i)
                reader.image(i).convert("RGB").save(
                    path, compress_level=1)
                files.append(path)
            return files
        finally:
            reader.close()
    raise BridgeError(
        "PARAM_INVALID",
        "MEMatte ViT-S 需要第 %d 帧的素材图来软化，但粗选节点没拿到"
        "可用的素材来源（video_source / frame_dir / image_pattern "
        "都没有，frame_dir=%r）。素材已导入时这是上游没把素材来源"
        "传给粗选节点，检查导入节点到粗选的连线后重试。"
        % (frames[0] if frames else 0, frame_dir))


def do_sam2_track(params):
    # A-L9：video_width/height 负数/bool 在这里先拦——参数错要先报，
    # 别让“没有帧文件夹”“缺模型”把它盖住。
    # 原片尺寸严格验：小数以前 int() 静默截断、10 亿这种极值
    # 要等跟踪跑完放大 mask 时才爆（还可能吃光内存）。
    for _k, _label in (("video_width", "原片宽度"), ("video_height", "原片高度")):
        if params.get(_k) is not None:
            _as_int(params, _k, 0, 0, 32768, _label)
    if params.get("out_dir") is not None:
        _check_str(params.get("out_dir"), "mask 输出目录")
    if not params.get("points") and not params.get("box") \
            and not params.get("prompts"):
        raise BridgeError(
            "PARAM_INVALID",
            "没给提示：至少要在打点帧点一个前景点，或拖一个框，再点跟踪。")
    # 校验放前面：参数错了先报参数错，别让“缺模型”把它盖住。
    frame_dir = params.get("frame_dir", "")
    source = params.get('video_source')
    if not source and (not isinstance(frame_dir, str) or not frame_dir
                       or not os.path.isdir(frame_dir)):
        raise BridgeError(
            "NO_FRAME_DIR",
            "没有帧文件夹：先在导入页导入视频（导入时会把视频解成帧），"
            "再来跟踪。")
    frame_idx = _as_int(params, "frame_idx", 0, 0, 10 ** 9, "起始帧号")
    _as_int(params, "obj_id", 1, 1, 10 ** 9, "目标编号")
    _as_float(params, "threshold", 0.0, -10.0, 10.0, "mask 阈值")
    # fill_hole="banana" 以前不校验、进 runner 被当真值静默生效。
    if params.get("fill_hole") is not None:
        _as_bool(params, "fill_hole", True, "填洞开关")
    if params.get("non_overlap_masks") is not None:
        _as_bool(params, "non_overlap_masks", True, "多目标不重叠开关")
    direction = params.get("track_direction") or "both"
    if direction not in ("both", "forward", "backward"):
        raise BridgeError(
            "PARAM_INVALID",
            "跟踪方向只能是双向 / 只向前 / 只向后，收到的是：%r。"
            % (params.get("track_direction"),))
    # R13-1：打点帧超出范围在这里拦——以前直接进 runner，SAM2 在
    # add_new_points_or_box 里炸，报的是英文 traceback，用户看不懂。
    # 界面现在也会拦（粗选页 onTrackClicked），这里是最后一道。
    # R22：同上，别用裸 glob 数帧——混进来的备份文件会被多算一帧，
    # 打点帧的范围校验就松了（本来超范围的帧号也会放过去）。
    _frames = (range(source['frame_count']) if source else
               _expand_pattern(os.path.join(frame_dir, "frame_%04d.png")))
    if not _frames:
        raise BridgeError(
            "NO_FRAME_DIR",
            "帧文件夹里一帧都没有：%s\n先在导入页重新导入一次视频。" % frame_dir)
    if frame_idx >= len(_frames):
        raise BridgeError(
            "PARAM_INVALID",
            "打点帧 %d 超出范围：这段片子解出来只有 %d 帧（0 到 %d）。"
            % (frame_idx, len(_frames), len(_frames) - 1))
    prompt_frames = _check_prompts(params, source or frame_dir, len(_frames))
    if 'track_start' in params and params.get('node_id') and params.get('prompts'):
        return selection_tracking.track(params, len(_frames),
            lambda payload, frames: _track_interval(payload, frames, source, _frames))
    # 旧接口没有局部结果索引，只能返回完整序列。
    if direction == "forward" and prompt_frames[0] != 0:
        raise BridgeError(
            "PARAM_INVALID",
            "只向前跟踪会缺第 0 到 %d 帧的 mask，抠像会错位。\n"
            "要只向前，把最早的提示放到第 0 帧；要双向就把跟踪方向"
            "改回“双向”。" % (prompt_frames[0] - 1))
    if direction == "backward" and prompt_frames[-1] != len(_frames) - 1:
        raise BridgeError(
            "PARAM_INVALID",
            "只向后跟踪会缺第 %d 到 %d 帧的 mask，抠像会错位。\n"
            "要只向后，把最晚的提示放到最后一帧（第 %d 帧）；要双向就"
            "把跟踪方向改回“双向”。"
            % (prompt_frames[-1] + 1, len(_frames) - 1,
               len(_frames) - 1))
    return _track_interval(params, range(len(_frames)), source, _frames)


def _track_interval(params, frames, source, _frames):
    frame_dir = params.get('frame_dir', '')
    require_module("sam2")
    mematte = params.get('model') == 'mematte_vits'
    # MEMatte ViT-S 在粗选节点：SAM2.1 大模型跟踪出粗 mask，
    # 再逐帧 MEMatte 软化成软 alpha（不是假按钮，真跑两段）。
    track_model = 'sam2.1_hiera_large' if mematte else \
        params.get('model', 'sam2.1_hiera_base_plus')
    model, path = require_model(track_model)
    _set_partial(frame_dir=frame_dir, out_dir=params.get("out_dir", ""))
    payload = dict(params)
    payload["model_path"] = path
    payload["config"] = params.get("config", "")
    # 整段跟踪走常驻预览会话（2026-12-20）：同模型权重已在显存，
    # 不再释放会话+runner 重加载（点跑后静止期/回头加点的重加载
    # 都是它）。阶段和逐帧进度实时发界面，状态栏分阶段显示。
    total = len(frames)
    stage_text = {
        'loading': '正在加载模型…',
        'resident': '模型已在显存，直接跟踪…',
        'init_state': '正在准备整段帧…',
        'apply_prompts': '正在贴打点提示…',
        'propagating': '正在逐帧跟踪…',
    }

    def _phase(name):
        emit_progress('sam2', 0, total, stage=stage_text.get(name, name))

    def _event(message):
        if message.get('event') == 'phase':
            _phase(message.get('phase', ''))
        elif message.get('event') == 'progress':
            emit_progress('sam2', message['done'], message['total'],
                          source_frame=message['frame'],
                          reverse=message['reverse'],
                          mask=message['mask'])

    proc = sam2_live.session_proc()
    if proc is not None:
        _register_proc(proc)  # 暂停/停止能冻住/杀掉会话进程
    try:
        result = sam2_live.track(payload, on_event=_event,
                                 stop_check=_stop_requested,
                                 phase=_phase)
    except BridgeError as e:
        if e.code == 'TASK_STOPPED':
            raise
        # 会话路径失败（显存等）：释放会话走老 runner 重试一次，
        # 不让常驻复用变成单点故障。
        log('[sam2 跟踪] 常驻会话失败，回退 runner：%s' % e)
        sam2_live.release()
        result = run_runner("sam2", payload, expected_frames=len(frames),
                            expected_size=_frame_size(source) if source else _image_size(_frames[0]))
    finally:
        if proc is not None:
            _unregister_proc(proc)

    # 代理模式修掉（B6）：导入时若用了 1/2 或 1/4 代理，帧是半分辨率的，
    # SAM2 出的 mask 也是半分辨率的；直接拿去抠像，全分辨率视频 +
    # 半分辨率 mask 尺寸对不上。桥在这里把 mask 放大回原片尺寸
    #（最近邻，不模糊边缘），再交给抠像页。界面发 video_width /
    # video_height（导入时读到的原片尺寸）；没发就跳过，不猜。
    # A-L9：video_width/height 是原片尺寸，负数没有意义，别让它
    # 悄悄当成“没发”跳过放大。
    # 尺寸已在进 runner 前严格验过（见函数开头），这里直接用。
    target_w = int(params.get("video_width") or 0)
    target_h = int(params.get("video_height") or 0)
    # 每一帧的文件名须与请求的原片区间完全对应。
    _masks = result.get("masks") or []
    _expected_names = ["mask_%04d.png" % i for i in frames]
    if len(_masks) != len(frames) or (
            [os.path.basename(m) for m in _masks] != _expected_names):
        raise BridgeError(
            "RUNNER_FAILED",
            "SAM2 交出的 mask 不对：跟踪区间 %d 帧，收到了 %d 个 mask，"
            "第一项是 %s。请重新跟踪。"
            % (len(frames), len(_masks),
               os.path.basename(_masks[0]) if _masks else "没有"))
    if target_w and target_h and result.get("masks"):
        try:
            from PIL import Image
            with Image.open(result["masks"][0]) as first:
                first_size = first.size
            if first_size != (target_w, target_h):
                log("mask 是 %s，原片是 %dx%d，放大回原片尺寸"
                    % (first_size, target_w, target_h))
                paths = list(result["masks"])
                for folder in result.get("object_dirs", {}).values():
                    paths.extend(os.path.join(folder, name) for name in _expected_names)
                for mask_path in paths:
                    _check_stop("跟踪")
                    with Image.open(mask_path) as img:
                        if img.size != (target_w, target_h):
                            img.resize((target_w, target_h),
                                       Image.NEAREST).save(mask_path, compress_level=1)
        except BridgeError:
            raise  # 停止（TASK_STOPPED）原样上抛，别报成放大失败
        except Exception as e:  # noqa: BLE001 - 放大失败不能静默出半尺寸 mask
            raise BridgeError("RUNNER_FAILED",
                              "mask 放大回原片尺寸失败了：%s\n"
                              "重新导入时选“原片”代理再跟踪。" % e)
    if mematte:
        _check_stop("MEMatte 软化")
        image_files = _mematte_image_files(
            params, source, frame_dir, frames,
            os.path.join(params.get("out_dir", ""), "mematte_frames"))
        soft_dir = os.path.join(params.get("out_dir", ""), "mematte_soft")
        os.makedirs(soft_dir, exist_ok=True)
        soft_files = [os.path.join(soft_dir, os.path.basename(m))
                      for m in _masks]
        _mematte_soften(params, image_files, list(_masks), soft_files)
        import shutil as _shutil
        for soft, mask_path in zip(soft_files, _masks):
            _shutil.copyfile(soft, mask_path)
        result["message"] = ("MEMatte ViT-S 粗选完成：SAM2.1 大模型跟踪 "
                             "%d 帧 + MEMatte 逐帧软化成软 Alpha。"
                             % len(_masks))
    return result


def do_sam2_preview(params):
    """当前帧即时预览：贴这组点/框，只跑打点帧，出这张 mask。

    和整段跟踪走两个入口：这里进常驻的预览会话（模型和帧都在内存里，
    点一下零点几秒），不占长任务位、不发 taskProgress。参数校验口径
    和 do_sam2_track 一致，错误消息也一样，免得“能跟踪不能预览”。
    """
    model_id = params.get("model", "sam2.1_hiera_base_plus")
    # 预览要占 GPU：整段任务在跑时不插队，免得两份模型抢显存拖慢任务。
    running = current_task()
    if running is not None:
        raise BridgeError(
            "TASK_ALREADY_RUNNING",
            "有任务在跑（%s），预览等它跑完再点。" % running["method"])
    frame_dir = params.get("frame_dir", "")
    source = params.get('video_source')
    if not source and (not isinstance(frame_dir, str) or not frame_dir
                       or not os.path.isdir(frame_dir)):
        raise BridgeError(
            "NO_FRAME_DIR",
            "没有帧文件夹：先在导入节点导入视频（导入时会把视频解成帧），"
            "再来打点预览。")
    out_dir = params.get("out_dir")
    if not isinstance(out_dir, str) or not out_dir:
        raise BridgeError(
            "PARAM_INVALID",
            "没给预览输出目录：这个节点还没有自己的输出目录，先跑一次"
            "导入节点再打点。")
    frame_idx = _as_int(params, "frame_idx", 0, 0, 10 ** 9, "打点帧")
    _as_int(params, "obj_id", 1, 1, 10 ** 9, "目标编号")
    _as_float(params, "threshold", 0.0, -10.0, 10.0, "mask 阈值")
    if params.get("fill_hole") is not None:
        _as_bool(params, "fill_hole", True, "填洞开关")
    _frames = (range(source['frame_count']) if source else
               _expand_pattern(os.path.join(frame_dir, "frame_%04d.png")))
    if not _frames:
        raise BridgeError(
            "NO_FRAME_DIR",
            "帧文件夹里一帧都没有：%s\n先在导入节点重新导入一次视频。"
            % frame_dir)
    if frame_idx >= len(_frames):
        raise BridgeError(
            "PARAM_INVALID",
            "打点帧 %d 超出范围：这段片子只有 %d 帧（0 到 %d）。"
            % (frame_idx, len(_frames), len(_frames) - 1))
    if _check_prompts(params, source or frame_dir, len(_frames)) != [frame_idx]:
        raise BridgeError("PARAM_INVALID", "预览只接受当前帧的提示。")
    require_module("sam2")
    mematte = model_id == "mematte_vits"
    _model, model_path = require_model(
        "sam2.1_hiera_large" if mematte else model_id)
    mask_path = os.path.join(out_dir, "preview", "preview_mask.png")
    payload = dict(params)
    payload["model_path"] = model_path
    payload["config"] = params.get("config") or ""
    payload["mask_path"] = mask_path
    if params.get('prompts') and 'previous_track' in params:
        payload['seed_masks'] = selection_tracking.seeds(params)
        payload['base_track'] = selection_tracking.base_track(params, payload['seed_masks'])
    try:
        result = sam2_live.preview(payload)
    except BridgeError:
        raise
    except Exception as e:  # noqa: BLE001 - 桥不能因为预览崩掉
        raise BridgeError("PREVIEW_FAILED",
                          "当前帧预览失败了：%s\n第一次加载权重比较慢，"
                          "再点一次试试。" % e)
    if mematte:
        image_file = _mematte_image_files(
            params, source, frame_dir, [frame_idx],
            os.path.join(out_dir, "preview"))[0]
        soft_path = mask_path + ".soft.png"
        _mematte_soften(params, [image_file], [mask_path], [soft_path])
        import shutil as _shutil
        _shutil.copyfile(soft_path, mask_path)
    return {
        "mask": result.get("mask") or mask_path,
        "frame": result.get("frame", frame_idx),
        "coverage": result.get("coverage", 0.0),
        "ms": result.get("ms", 0),
        "session_resident": bool(result.get("session_resident")),
        "width": result.get("width", 0),
        "height": result.get("height", 0),
    }


def do_matanyone2_matte(params):
    model_id = params.get("model", "matanyone2")
    if not isinstance(model_id, str):
        raise BridgeError("MODEL_UNKNOWN", "不认识这个模型：%r" % (model_id,))
    if model_id.startswith("rvm_"):
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "RVM 在自动抠像节点里选（RVM MobileNetV3，只连素材就能跑），"
            "抠像节点选 MatAnyone / SAM2Matting / mam2近似。")
    # 参数校验放 require_model 前面：参数错了先报参数错。
    _as_int(params, "warmup", 10, 0, 60, "预热帧数")
    _as_int(params, "erode", 10, 0, 64, "腐蚀")
    _as_int(params, "dilate", 10, 0, 64, "膨胀")
    max_size = _as_int(params, "max_size", 1080, -1, 16384, "最大边")
    if max_size != -1 and not 64 <= max_size <= 16384:
        raise BridgeError("PARAM_INVALID",
                          "参数 最大边 超出范围：%d，只能是 -1（不限）或 64 到 16384 之间。"
                          % max_size)
    for _k, _label in (("video", "输入视频"), ("mask", "第一帧 mask"),
                       ("out_dir", "输出目录"), ("frame_dir", "帧文件夹")):
        if params.get(_k) is not None:
            _check_str(params.get(_k), _label)
    if params.get("temporal_smooth") is not None:
        _as_bool(params, "temporal_smooth", True, "时间平滑开关")
    if params.get("fps") is not None:
        _as_float(params, "fps", 25.0, 0.1, 240.0, "帧率")
    _as_float(params, "temporal_smooth_strength", 0.55, 0.0, 1.0, "时间平滑强度")
    # A-M4：start_frame/end_frame 不是数字就报 PARAM_INVALID——
    # 以前 try/except 吞掉当成整段（0/-1），用户截错了范围也不知道。
    # 校验放 require_model 前面：参数错先报，别让“缺模型”盖住。
    start_frame = _as_int(params, "start_frame", 0, 0, 10 ** 9, "起始帧")
    end_frame = _as_int(params, "end_frame", -1, -1, 10 ** 9, "结束帧")
    if end_frame >= 0 and end_frame < start_frame:
        raise BridgeError("PARAM_INVALID",
                          "帧范围不对：结束帧 %d 比起始帧 %d 还小。"
                          % (end_frame, start_frame))
    if model_id in ("matanyone_e", "sam2matting_tiny",
                    "sam2matting_base_plus", "sam2matting_sam3",
                    "mam2_approx", "mam2_original"):
        # 2026-12-18 新视频抠像模型走 modelzoo；素材帧从 image_pattern
        # 或 frame_dir 切时间线范围，首帧蒙版没连时自动生成。
        from model_nodes import run_modelzoo
        require_model_for_node(
            model_id, "matanyone2",
            "抠像节点只能选 MatAnyone / SAM2Matting / mam2近似 / MAM2原版。")
        image_pattern = params.get("image_pattern", "") or ""
        if image_pattern:
            image_files = _expand_pattern(image_pattern)
            if image_files:
                _s, _e = route_window(params, image_files, "image", "素材序列")
                image_files = image_files[_s:_e + 1]
        else:
            frame_dir = params.get("frame_dir", "") or ""
            all_files = _expand_pattern(
                os.path.join(frame_dir, "frame_%04d.png")) if frame_dir else []
            image_files = all_files[start_frame:(end_frame + 1)
                                    if end_frame >= 0 else None]
        mask_path = params.get("mask", "") or ""
        mask_files = [mask_path] if mask_path and os.path.isfile(mask_path) else []
        return run_modelzoo(params, model_id, image_files, mask_files, [],
                            params.get("out_dir", ""))
    # MatAnyone 1/2 也支持没连蒙版：自动生成首帧蒙版再走原路。
    if not (params.get("mask") and os.path.isfile(params.get("mask"))):
        from model_nodes import _auto_first_mask
        frame_dir = params.get("frame_dir", "") or ""
        all_files = _expand_pattern(
            os.path.join(frame_dir, "frame_%04d.png")) if frame_dir else []
        first = None
        if params.get("image_pattern"):
            files = _expand_pattern(params["image_pattern"])
            if files:
                _s, _e = route_window(params, files, "image", "素材序列")
                first = files[_s]
        elif all_files and start_frame < len(all_files):
            first = all_files[start_frame]
        if first:
            params = dict(params)
            params["mask"] = _auto_first_mask(
                first, params.get("out_dir", "") or ".")
            params["_auto_mask_warning"] = (
                "没连粗蒙版，已用 BiRefNet 自动生成首帧蒙版；"
                "主体选得不对时把粗选蒙版口接上再跑。")
    require_module("matanyone2")
    require_model_for_node(
        model_id, "matanyone2",
        "抠像节点只能选 MatAnyone 1/2/E、SAM2Matting、mam2近似、MAM2原版；"
        "CorridorKey 用 CorridorKey 抠像节点，ViTMatte 用精修节点。")
    model, path = require_model(model_id)
    # R13-2：导入截了范围（start_frame>0 或 end_frame>=0）时，抠像
    # 不能直接喂原片视频——mask 是截取段第一帧的，原片第一帧是另一帧。
    # 用解出的帧拼临时视频喂抠像；整段导入时仍用原片，不多一次转码。
    video = params.get("video", "")
    frame_dir = params.get("frame_dir", "")
    if not video and params.get("image_pattern"):
        # 节点图里素材是任意命名的帧序列（fat_mis%04d.png 这类），
        # 没有原片视频：把这段帧硬链接成 frame_%04d.png 再拼临时
        # 视频喂 MatAnyone，不然报"输入视频找不到"。
        _files = _expand_pattern(params["image_pattern"])
        if _files:
            _s, _e = route_window(params, _files, "image", "素材序列")
            _seg = _files[_s:_e + 1]
            _tmp_frames = os.path.join(
                params.get("out_dir", "") or ".", "_matte_frames")
            os.makedirs(_tmp_frames, exist_ok=True)
            for _i, _f in enumerate(_seg):
                _dst = os.path.join(_tmp_frames, "frame_%04d.png" % _i)
                try:
                    if os.path.exists(_dst):
                        os.remove(_dst)
                    os.link(_f, _dst)
                except OSError:
                    import shutil
                    shutil.copyfile(_f, _dst)
            frame_dir = _tmp_frames
            video = _synth_matte_input_video(
                frame_dir, "", params.get("fps") or 25, 0, -1)
            start_frame, end_frame = 0, -1
    if frame_dir and os.path.isdir(frame_dir) and (start_frame > 0 or end_frame >= 0):
        video = _synth_matte_input_video(frame_dir, video,
                                         params.get("fps") or 25,
                                         start_frame, end_frame)
    # 尺寸守门（B6 的后备）：mask 和视频第一帧尺寸必须一致，
    # 否则 MatAnyone2 轻则报错、重则错位出坏片。代理 mask 已在
    # sam2Track 里放大回原片尺寸，这里再拦一道，别让错配溜过去。
    # 截取段时用拼出来的临时视频比（它的第 0 帧就是截取段第 0 帧）。
    _video_size = _check_mask_video_size(video, params.get("mask", ""))
    # B-S2：重跑之前清掉上次的 fg_*/alpha_*——以前旧输出留在
    # out_dir 里，新跑出来的帧数如果比上次少，旧的多余帧会被当成
    # 这次的结果，导出帧数就对不上。
    # 清旧 fg/alpha 之前先确认输入还在：video/mask 不存在还清旧
    # 结果，跑必然失败、上次结果也没了。mask/video 若正好在
    # out_dir 里叫 fg_/alpha_ 帧名，也绝不能把自己输入删掉。
    if not video or not os.path.isfile(video):
        raise BridgeError(
            "FILE_NOT_FOUND",
            "输入视频找不到：%s\n先在导入页导入视频，再来抠像；"
            "旧结果没有动。" % (video or "（没给）"))
    _mask = params.get("mask", "")
    if not _mask or not os.path.isfile(_mask):
        raise BridgeError(
            "FILE_NOT_FOUND",
            "第一帧 mask 找不到：%s\n先在粗选页跟踪出 mask，"
            "再来抠像；旧结果没有动。" % (_mask or "（没给）"))
    _protected = {os.path.normcase(os.path.realpath(p))
                  for p in (video, _mask)}
    _out_dir = params.get("out_dir", "")
    if _out_dir:
        for _old in (_expand_pattern(os.path.join(_out_dir, "fg_%04d.png"))
                     + _expand_pattern(os.path.join(_out_dir, "alpha_%04d.png"))):
            if os.path.normcase(os.path.realpath(_old)) in _protected:
                continue
            try:
                os.remove(_old)
            except OSError as e:
                raise BridgeError(
                    "PARAM_INVALID",
                    "清不掉输出目录里的旧前景/alpha 帧：%s\n%s\n"
                    "文件可能被别的程序占住了，关掉再抠；不清掉旧"
                    "尾巴会混进这次结果。" % (_old, e))
    _set_partial(video=video, out_dir=params.get("out_dir", ""))
    payload = dict(params)
    payload["video"] = video
    payload["model_path"] = path
    payload["module"] = "matanyone2"
    # 期望帧数：有帧文件夹按截取段算；没有就 ffprobe 数视频帧数，
    # 数不出来不猜（None 只查 fg/alpha 彼此一致）。
    _expected_frames = None
    if frame_dir and os.path.isdir(frame_dir):
        _all = _expand_pattern(os.path.join(frame_dir, "frame_%04d.png"))
        if _all:
            _last = end_frame if end_frame >= 0 else len(_all) - 1
            _expected_frames = max(0, min(_last, len(_all) - 1)
                                   - start_frame + 1) or None
    if _expected_frames is None:
        _expected_frames = _probe_video_frames(video)
    # 期望尺寸：max_size 会降采样时输出本就比输入小，只在不降
    # 采样时才钉尺寸。
    _expected_size = None
    if (isinstance(_video_size, (tuple, list)) and len(_video_size) == 2
            and all(_video_size)
            and (max_size == -1 or max(_video_size) <= max_size)):
        _expected_size = _video_size
    result = run_runner("matanyone2", payload,
                        expected_frames=_expected_frames,
                        expected_size=_expected_size)
    _warn = _ignored_params_warning(params, [
        ("memory_frames", 8, "记忆帧数"),
        ("long_term_memory", True, "长期记忆"),
        ("anchor_every_n_frames", 48, "锚点间隔"),
        ("deflicker_radius", 1, "去闪烁半径")])
    if params.get("_auto_mask_warning"):
        _warn = (_warn + " " + params["_auto_mask_warning"]).strip()
    if _warn:
        result["warning"] = (result.get("warning", "") + " " + _warn).strip()
    return result


def _check_mask_video_size(video, mask):
    """mask 尺寸 vs 视频第一帧尺寸：不一样就报错，别硬跑。"""
    if not video or not mask:
        return
    try:
        from PIL import Image
        with Image.open(mask) as _mask_img:
            mw, mh = _mask_img.size
    except Exception:
        return  # mask 读不出来由 runner 去报，这里不抢
    vw = vh = 0
    try:
        import tempfile
        # A-L8：临时文件名加 PID，别让两个 MatteBox 互相盖；
        # 用完就删，不留陈旧图。
        tmp = os.path.join(
            tempfile.gettempdir(),
            "mattebox_size_check_%d.png" % os.getpid())
        proc = _run_interruptible(
            ["ffmpeg", "-y", "-v", "error", "-i", video,
             "-frames:v", "1", tmp],
            timeout=60, label="抠像")
        if proc.returncode == 0 and os.path.isfile(tmp):
            from PIL import Image as _Image
            with _Image.open(tmp) as _tmp_img:
                vw, vh = _tmp_img.size
        _remove_quiet(tmp)
    except BridgeError as e:
        _remove_quiet(tmp)
        if e.code == "TASK_STOPPED":
            raise
        # 校验帧抽取超时：下面走 cv2 兜底读第一帧。
    except (OSError, subprocess.SubprocessError):
        pass
    if not vw or not vh:
        # A-L8：没有 ffmpeg 就用 cv2 读视频第一帧——以前这里读不出来
        # 就静默跳过校验，尺寸错配的 mask 会直接溜进 MatAnyone2。
        # 两样都没有才报清楚，不让用户以为“校验过了”。
        try:
            import cv2
            cap = cv2.VideoCapture(video)
            if cap.isOpened():
                ok, frame = cap.read()
                if ok and frame is not None:
                    vh, vw = frame.shape[:2]
            cap.release()
        except ImportError:
            pass
        except Exception:
            pass
    if not vw or not vh:
        raise BridgeError(
            "NO_EXTRACT_TOOL",
            "校验 mask 尺寸需要 ffmpeg 或 OpenCV，但都没找到：\n"
            "装 ffmpeg（加进 PATH）或装 OpenCV 再试；不校验就抠，"
            "尺寸错配的 mask 会出坏片。")
    if vw and vh and (mw, mh) != (vw, vh):
        raise BridgeError(
            "MASK_VIDEO_SIZE_MISMATCH",
            "mask 是 %dx%d，视频是 %dx%d，尺寸对不上，不能抠。\n"
            "一般是导入时用了代理模式：重新导入时选“原片”再跟踪，"
            "或者检查第一帧 mask 是不是别的视频的。" % (mw, mh, vw, vh))
    return (vw, vh) if vw and vh else None



def _refine_sequence(params, model_id, model, path):
    """精修全序列逐帧跑（2026-12-20 修硬边根因）。

    以前精修只算关键帧再合并进蒙版序列，其余帧是硬边粗蒙版，
    换模型也只改一帧。现在 sequence 模式逐帧精修全部帧，
    模型只加载一次（runner batch），进度走 PROGRESS 行。"""
    image_pattern = params.get("image_pattern", "") or ""
    mask_pattern = params.get("mask_pattern", "") or ""
    out_dir = params.get("out_dir", "") or ""
    image_files = _expand_pattern(image_pattern) if image_pattern else []
    if not image_files:
        raise BridgeError(
            "EXPORT_NO_FRAMES",
            "精修全序列没找到素材序列：%s。先跑导入/上游节点。"
            % (image_pattern or "（没给）"))
    start, end = route_window(params, image_files, "image", "素材序列")
    image_files = image_files[start:end + 1]
    mask_files = _expand_pattern(mask_pattern) if mask_pattern else []
    if mask_files:
        if len(mask_files) == 1:
            mask_files = mask_files * len(image_files)
        else:
            ms, me = route_window(params, mask_files, "mask", "蒙版序列")
            mask_files = mask_files[ms:me + 1]
        if len(mask_files) != len(image_files):
            raise BridgeError(
                "PARAM_INVALID",
                "精修素材 %d 帧、蒙版 %d 帧对不上，检查上游结果范围。"
                % (len(image_files), len(mask_files)))
    refined_dir = os.path.join(out_dir, "refined")
    os.makedirs(refined_dir, exist_ok=True)
    if model_id in ("pixelmatte_prx7b", "pixelmatte_hidream8b"):
        from model_nodes import run_modelzoo
        result = run_modelzoo(params, model_id, image_files, mask_files,
                              [], refined_dir)
        alpha_files = result.get("alpha") or []
        if len(alpha_files) != len(image_files):
            raise BridgeError("RUNNER_BAD_OUTPUT",
                              "精修模型产出 %d 帧，期望 %d 帧。"
                              % (len(alpha_files), len(image_files)))
        message = "全序列精修完成：逐帧精修 %d 帧。" % len(alpha_files)
        if result.get("message"):
            message += " " + result["message"]
        out = {"ok": True, "alpha": alpha_files, "fg": image_files,
               "refined_frames": len(alpha_files),
               "refine_mode": "sequence", "message": message}
        if result.get("warning"):
            out["warning"] = result["warning"]
        if result.get("pixel_stats"):
            out["pixel_stats"] = result["pixel_stats"]
        return out
    require_module("vitmatte")
    batch = []
    for i, image in enumerate(image_files):
        batch.append({
            "image": image,
            "mask": mask_files[i] if mask_files else "",
            "out": os.path.join(refined_dir, "alpha_%04d.png" % (start + i)),
        })
    payload = dict(params)
    payload.update({"model_path": path, "model_id": model_id,
                    "model_family": model.get("family", ""),
                    "batch": batch, "out_dir": out_dir})
    if not mask_files:
        payload["_all_grey_trimap"] = True
    _set_partial(out_dir=out_dir)
    result = run_runner("vitmatte", payload,
                        expected_frames=len(image_files),
                        expected_size=_image_size(image_files[0]))
    alpha_files = result.get("alpha") or []
    if len(alpha_files) != len(image_files):
        raise BridgeError("RUNNER_BAD_OUTPUT",
                          "精修产出 %d 帧，期望 %d 帧。"
                          % (len(alpha_files), len(image_files)))
    modes = [r.get("mask_mode") for r in result.get("batch", [])]
    pockets = sum(int(r.get("pocket_px") or 0)
                  for r in result.get("batch", []))
    mode = "soft" if "soft" in modes else (modes[0] if modes else "hard")
    message = ("全序列精修完成：逐帧精修 %d 帧，蒙版按%s处理。"
               % (len(alpha_files),
                  "软边（灰度转 trimap）" if mode == "soft" else "硬边"))
    if pockets:
        message += " 幕布色窄缝口袋已强制背景 %d 像素。" % pockets
    return {"ok": True, "alpha": alpha_files, "fg": image_files,
            "refined_frames": len(alpha_files), "refine_mode": "sequence",
            "mask_mode": mode, "pocket_px": pockets, "message": message}


def do_vitmatte_refine(params):
    model_id = params.get("model", "vitmatte_base_hf")
    if not isinstance(model_id, str):
        raise BridgeError("MODEL_UNKNOWN", "不认识这个模型：%r" % (model_id,))
    # 参数校验放 require_model 前面：参数错了先报参数错。
    _as_float(params, "threshold", 0.5, 0.0, 1.0, "trimap 阈值")
    _as_int(params, "core_erode", 10, 0, 64, "核心腐蚀")
    _as_int(params, "outer_dilate", 10, 0, 64, "外扩")
    _as_int(params, "despill_strength", 50, 0, 100, "去溢色强度")
    _as_int(params, "feather", 0, 0, 64, "羽化")
    _as_int(params, "blur_radius", 0, 0, 64, "模糊半径")
    _as_int(params, "shrink_expand", 0, -64, 64, "收缩/扩张")
    _as_float(params, "soft_fg", 0.95, 0.0, 1.0, "软边前景阈值")
    _as_float(params, "soft_bg", 0.05, 0.0, 1.0, "软边背景阈值")
    for _k, _label in (("image", "关键帧图片"), ("mask", "粗 mask"),
                       ("out", "精修输出"), ("out_dir", "输出目录"),
                       ("trimap_overlay", "画笔遮罩")):
        if params.get(_k) is not None:
            _check_str(params.get(_k), _label)
    if params.get("despill") is not None:
        _as_bool(params, "despill", False, "去溢色开关")
    if params.get("pixel_subject_crop") is not None:
        _as_bool(params, "pixel_subject_crop", True, "PixelMatte 主体裁剪开关")
    # pixel_precision/pixel_int8 为旧工程参数：bf16/int8 档已移除，
    # runner 自动按 FP8 跑并回迁移警告，这里只做类型校验不拦。
    if params.get("pixel_int8") is not None:
        _as_bool(params, "pixel_int8", False, "PixelMatte int8 开关（旧）")
    if params.get("pixel_precision") is not None:
        _check_str(params.get("pixel_precision"),
                   "PixelMatte 精度档（旧）")
    if params.get("pixel_area_cap") is not None:
        _as_int(params, "pixel_area_cap", 2048, 512, 2560,
                "PixelMatte 输入面积封顶")
    _moved = {
        "birefnet": "BiRefNet 通用分割", "birefnet_hf": "BiRefNet 通用分割",
        "birefnet_hr_matting": "BiRefNet HR-Matting", "lucida": "Lucida",
        "auto_birefnet": "BiRefNet 通用分割",
        "auto_birefnet_hr": "BiRefNet HR-Matting", "auto_lucida": "Lucida",
    }
    if model_id in _moved:
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "%s 已从精修节点挪到「参考单帧抠图」节点：旧工程精修里"
            "选的这个模型不会被静默换掉。请新建参考单帧抠图节点选它，"
            "或在精修下拉改选 ViTMatte-B / PixelMatte。"
            % _moved[model_id])
    if model_id in ("sdmatte", "sdmatte_plus"):
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "这个旧工程精修里选的模型已从软件中移除（2026-12-21），"
            "不会被静默换掉。请在精修下拉改选 ViTMatte-B 或 "
            "PixelMatte 再跑。")
    if model_id == "mematte_vits":
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "MEMatte 已挪到粗选跟踪节点：旧工程精修里选的 MEMatte "
            "请改选 ViTMatte，或去粗选跟踪节点用 MEMatte ViT-S。")
    if model_id not in ("vitmatte_base_hf", "pixelmatte_prx7b",
                        "pixelmatte_hidream8b"):
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "精修节点现在有 ViTMatte-B、PixelMatte PRX-7B FP8 和 "
            "PixelMatte HiDream-8B FP8 三个模型，旧工程选的 %s "
            "不再提供，也不会被静默换掉。请在精修下拉改选。" % model_id)
    if params.get("refine_mode") == "sequence":
        _model, _path = require_model(model_id)
        return _refine_sequence(params, model_id, _model, _path)
    if model_id in ("pixelmatte_prx7b", "pixelmatte_hidream8b"):
        # 单关键帧精修走 modelzoo，alpha 写到 out 指定位置再回包。
        from model_nodes import run_modelzoo
        image = params.get("image", "") or ""
        mask = params.get("mask", "") or ""
        out = params.get("out", "") or ""
        if not image or not os.path.isfile(image):
            raise BridgeError("FILE_NOT_FOUND",
                              "关键帧图片找不到：%s" % (image or "（没给）"))
        if not out:
            raise BridgeError("PARAM_INVALID", "没给精修输出路径（out）。")
        tmp_dir = os.path.join(os.path.dirname(out) or ".",
                               "_modelzoo_refine")
        result = run_modelzoo(
            params, model_id, [image],
            [mask] if mask and os.path.isfile(mask) else [], [], tmp_dir)
        alpha_files = result.get("alpha") or []
        if not alpha_files or not os.path.isfile(alpha_files[0]):
            raise BridgeError("RUNNER_BAD_OUTPUT",
                              "精修模型没产出 alpha。")
        os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
        import shutil
        shutil.copyfile(alpha_files[0], out)
        return {"ok": True, "alpha": out,
                "warning": result.get("warning", ""),
                "message": result.get("message", ""),
                "pixel_stats": result.get("pixel_stats")}
    require_module("vitmatte")
    model, path = require_model(model_id)
    if not (params.get("mask") and os.path.isfile(params.get("mask"))):
        # 没连粗蒙版：ViTMatte-B 全灰 trimap（整图未知带）。
        params = dict(params)
        params["mask"] = ""
        params["_all_grey_trimap"] = True
    _set_partial(out_dir=params.get("out_dir", ""))
    payload = dict(params)
    payload["model_path"] = path
    # runner 按 model_id/family 选加载路径和报错文案（目录型 ViTMatte /
    # model_path 是目录时也能据此区分架构。
    payload["model_id"] = model_id
    payload["model_family"] = model.get("family", "")
    result = run_runner("vitmatte", payload, expected_frames=1,
                        expected_size=_image_size(params.get("image", "")))
    if params.get("_all_grey_trimap"):
        result["warning"] = (result.get("warning", "") +
                             " 没连粗蒙版，整图未知带精修，质量不如有"
                             "粗蒙版约束；连上粗选蒙版再跑更准。").strip()
    return result


def do_corridorkey_matte(params):
    """CorridorKey 抠像：素材序列 + 粗蒙版提示序列 → 前景 + Alpha。

    和 MatAnyone2 不同，这里逐帧吃两路序列（image_pattern /
    mask_pattern），粗蒙版就是官方说的 AlphaHint（粗糙即可）。
    输出语义（和官方原始输出不同，参数要真实生效）：fg 是已按
    despill_strength 去溢色的 straight 前景，alpha 是已 despeckle
    清理的 Alpha。时间线入/出点在这里切序列（start_frame /
    end_frame 是两路文件列表的下标），输出从 fg_0000 重新编号，
    和抠像节点截取段的口径一致，帧号不会错位。
    """
    model_id = params.get("model", "corridorkey_green")
    if not isinstance(model_id, str):
        raise BridgeError("MODEL_UNKNOWN", "不认识这个模型：%r" % (model_id,))
    # 参数校验放 require_module / require_model 前面：参数错先报参数错，
    # 别让“缺模块/缺模型”把它盖住（和其它抠像方法同一规矩）。
    despill_strength = _as_float(
        params, "despill_strength", 0.5, 0.0, 1.0, "去溢色强度")
    despeckle_size = _as_int(
        params, "despeckle_size", 400, 0, 1000000, "去小岛面积")
    auto_despeckle = _as_bool(params, "auto_despeckle", True, "自动去小岛开关") \
        if params.get("auto_despeckle") is not None else True
    input_is_linear = _as_bool(params, "input_is_linear", False, "输入是线性光开关") \
        if params.get("input_is_linear") is not None else False
    # image_size 在界面是枚举（字符串 "512"/"1024"/"2048"），桥也认整数；
    # 其它值直接报，别悄悄当 2048 跑（显存和画质都差很多）。
    _raw_size = params.get("image_size", 2048)
    if isinstance(_raw_size, str) and _raw_size.strip().isdigit():
        _raw_size = int(_raw_size.strip())
    if isinstance(_raw_size, bool) or _raw_size not in (512, 1024, 2048):
        raise BridgeError(
            "PARAM_INVALID",
            "参数 推理尺寸（image_size）只能是 512、1024、2048，"
            "收到的是：%r。" % (params.get("image_size"),))
    image_size = int(_raw_size)
    # ---- 2026-12-23 参数补全（默认值=补全前实际行为）----
    def _enum(key, default, allowed, label):
        value = params.get(key, default)
        if isinstance(value, (int, float)) and not isinstance(value, bool):
            value = ("%g" % value)
        if value not in allowed:
            raise BridgeError(
                "PARAM_INVALID",
                "参数 %s（%s）只能是 %s，收到的是：%r。"
                % (label, key, "/".join(allowed), params.get(key)))
        return value
    def _bool(key, default, label):
        return (_as_bool(params, key, default, label)
                if params.get(key) is not None else default)
    time_awareness = _enum(
        "time_awareness", "auto",
        ("auto", "1", "2", "4", "8", "24", "48", "80"), "时间感知帧数")
    low_gpu_memory = _enum(
        "low_gpu_memory", "auto", ("auto", "on", "off"), "低显存模式")
    internal_resolution = _enum(
        "internal_resolution", "1", ("1", "0.75", "0.5", "0.25"),
        "内部分辨率")
    use_alpha_hint = _bool("use_alpha_hint", True, "使用粗蒙版提示开关")
    hint_frames = _enum(
        "hint_frames", "all", ("all", "single"), "提示帧方式")
    hint_reference_frame = _as_int(
        params, "hint_reference_frame", 0, 0, 100000, "参考帧")
    hint_quality = _as_float(
        params, "hint_quality", 0.95, 0.0, 1.0, "Alpha提示强度")
    internal_hint_strength = _as_float(
        params, "internal_hint_strength", 0.95, 0.0, 1.0, "内部提示强度")
    carry_hint = _bool("carry_hint", True, "内部提示传递开关")
    despill_color = _enum(
        "despill_color", "auto", ("auto", "green", "blue"), "去溢色颜色")
    output_mode = _enum(
        "output_mode", "straight",
        ("straight", "premultiplied", "matte", "original"), "前景输出方式")
    linearize_output = _bool("linearize_output", False, "输出线性化开关")
    original_passthrough = _bool(
        "original_passthrough", False, "原图直通开关")
    # 规范化后的值写回 params，2.0 走 run_modelzoo 白名单透传。
    params.update({
        "time_awareness": time_awareness,
        "low_gpu_memory": low_gpu_memory,
        "internal_resolution": internal_resolution,
        "hint_quality": hint_quality,
        "internal_hint_strength": internal_hint_strength,
        "carry_hint": carry_hint, "despill_color": despill_color,
        "output_mode": output_mode,
        "linearize_output": linearize_output,
        "original_passthrough": original_passthrough,
        "input_is_linear": input_is_linear,
        "despill_strength": despill_strength,
        "auto_despeckle": auto_despeckle,
        "despeckle_size": despeckle_size,
    })
    for _k, _label in (("image_pattern", "素材序列"),
                       ("mask_pattern", "粗蒙版序列"),
                       ("out_dir", "输出目录")):
        if params.get(_k) is not None:
            _check_str(params.get(_k), _label)
    if params.get("effect_mask_pattern"):
        raise BridgeError(
            "PARAM_INVALID",
            "CorridorKey 节点的效果蒙版口暂时不支持：先断开这条线再跑，"
            "免得以为生效了其实没生效。")
    start_frame = _as_int(params, "start_frame", 0, 0, 10 ** 9, "起始帧")
    end_frame = _as_int(params, "end_frame", -1, -1, 10 ** 9, "结束帧")
    if end_frame >= 0 and end_frame < start_frame:
        raise BridgeError("PARAM_INVALID",
                          "帧范围不对：结束帧 %d 比起始帧 %d 还小。"
                          % (end_frame, start_frame))
    require_model_for_node(
        model_id, "corridorkey",
        "CorridorKey 节点只能选 1.0 绿幕/蓝幕或 2.0。")
    if model_id == "corridorkey_v2":
        # 2.0 走 modelzoo 官方推理包，hint 可选（没连也能跑）。
        from model_nodes import run_modelzoo
        image_pattern = params.get("image_pattern", "") or ""
        mask_pattern = params.get("mask_pattern", "") or ""
        image_files = _expand_pattern(image_pattern) if image_pattern else []
        if image_files:
            _s, _e = route_window(params, image_files, "image", "素材序列")
            image_files = image_files[_s:_e + 1]
        mask_files = _expand_pattern(mask_pattern) if mask_pattern else []
        if mask_files and len(mask_files) not in (1, len(image_files)):
            _s, _e = route_window(params, mask_files, "mask", "粗蒙版序列")
            mask_files = mask_files[_s:_e + 1]
        # Alpha Hint 选择：关=不用连线；单帧参考=只取参考帧一张。
        if not use_alpha_hint:
            mask_files = []
        elif hint_frames == "single":
            if not mask_files:
                raise BridgeError(
                    "PARAM_INVALID",
                    "提示帧方式选了单帧参考（Single），但没连粗蒙版："
                    "把粗蒙版口接上，或把提示帧方式改回全部帧。")
            if hint_reference_frame >= len(mask_files):
                raise BridgeError(
                    "PARAM_INVALID",
                    "参考帧 %d 超出粗蒙版序列（共 %d 帧，下标 0-%d）："
                    "把参考帧改小再跑。"
                    % (hint_reference_frame, len(mask_files),
                       len(mask_files) - 1))
            mask_files = [mask_files[hint_reference_frame]]
        result = run_modelzoo(params, model_id, image_files, mask_files, [],
                              params.get("out_dir", ""))
        _warn = []
        if image_size != 2048:
            _warn.append(
                "推理尺寸（image_size=%d）只对 1.0 生效，2.0 这次没用它；"
                "2.0 降内部尺寸用「内部分辨率」。" % image_size)
        if _warn:
            result["warning"] = (
                result.get("warning", "") + " " + " ".join(_warn)).strip()
        return result
    require_module("corridorkey")
    model, path = require_model(model_id)
    image_pattern = params.get("image_pattern", "")
    mask_pattern = params.get("mask_pattern", "")
    out_dir = params.get("out_dir", "")
    if not image_pattern:
        raise BridgeError(
            "PARAM_INVALID",
            "没给素材序列（image_pattern）：把导入/粗选上游的图像口"
            "接到 CorridorKey 的素材口，再点开始。")
    if not use_alpha_hint:
        mask_pattern = ""  # 关掉提示：和没连蒙版一样走自动 hint
    elif hint_frames == "single" and not mask_pattern:
        raise BridgeError(
            "PARAM_INVALID",
            "提示帧方式选了单帧参考（Single），但没连粗蒙版："
            "把粗蒙版口接上，或把提示帧方式改回全部帧。")
    _auto_hint = not mask_pattern
    if not out_dir:
        raise BridgeError("PARAM_INVALID", "没给输出目录（out_dir）。")
    if os.path.exists(out_dir) and not os.path.isdir(out_dir):
        raise BridgeError(
            "PARAM_INVALID",
            "输出目录（out_dir）指向的是一个文件，不是文件夹：%s\n"
            "换一个文件夹再跑。" % out_dir)
    image_files = _expand_pattern(image_pattern)
    mask_files = _expand_pattern(mask_pattern) if mask_pattern else []
    if not image_files:
        raise BridgeError(
            "FILE_NOT_FOUND",
            "素材序列一帧都找不到：%s\n先跑上游导入节点，再来抠像；"
            "旧结果没有动。" % image_pattern)
    if mask_pattern and not mask_files:
        raise BridgeError(
            "FILE_NOT_FOUND",
            "粗蒙版序列一帧都找不到：%s\n先跑粗选跟踪出粗蒙版，"
            "再来抠像；旧结果没有动。" % mask_pattern)
    legacy_window = params.get("timeline_in") is None \
        and params.get("timeline_out") is None and not _auto_hint
    if legacy_window:
        if len(image_files) != len(mask_files):
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "素材 %d 帧、粗蒙版 %d 帧，帧数对不上，不能逐帧配对抠像。\n"
                "检查两个口接的是不是同一段素材（Trim/Global 范围对齐）；"
                "旧结果没有动。" % (len(image_files), len(mask_files)))
        # 帧号也要对上：帧数一样但整体错位一帧（素材 0000-0002、
        # 蒙版 0001-0003）同样是错的，还不报错最坑。
        from common import _check_frame_numbers_match
        _check_frame_numbers_match([
            ("素材序列", image_files, image_pattern),
            ("粗蒙版序列", mask_files, mask_pattern)])
    # 时间线入/出点：素材和粗蒙版各按自己的 origin 切到同一段全局
    # 范围（粗选窗口化后蒙版是 0 起重新编号的，两路下标口径不同）。
    i_start, i_end = route_window(params, image_files, "image",
                                  "素材序列")
    image_files = image_files[i_start:i_end + 1]
    if mask_files:
        m_start, m_end = route_window(params, mask_files, "mask",
                                      "粗蒙版序列")
        mask_files = mask_files[m_start:m_end + 1]
    if mask_files and len(image_files) != len(mask_files):
        raise BridgeError(
            "SEQUENCE_FRAME_MISMATCH",
            "切到时间线范围后，素材 %d 帧、粗蒙版 %d 帧，帧数对不上，"
            "不能逐帧配对抠像。\n检查两个口接的是不是同一段素材"
            "（Trim/Global 范围对齐）；旧结果没有动。"
            % (len(image_files), len(mask_files)))
    if hint_frames == "single" and mask_files and not _auto_hint:
        # 1.0 逐帧吃 hint：单帧参考把那张粗蒙版广播到每一帧。
        if hint_reference_frame >= len(mask_files):
            raise BridgeError(
                "PARAM_INVALID",
                "参考帧 %d 超出粗蒙版序列（共 %d 帧，下标 0-%d）："
                "把参考帧改小再跑。"
                % (hint_reference_frame, len(mask_files),
                   len(mask_files) - 1))
        mask_files = [mask_files[hint_reference_frame]] * len(image_files)
    if _auto_hint:
        # 1.0 没连粗蒙版：BiRefNet 逐帧生成 AlphaHint（warning 明说）。
        from model_nodes import run_modelzoo
        hint_dir = os.path.join(out_dir, "_auto_hint")
        hint = run_modelzoo(params, "auto_birefnet", image_files, [], [],
                            hint_dir)
        mask_files = hint.get("alpha") or []
        if len(mask_files) != len(image_files):
            raise BridgeError("RUNNER_BAD_OUTPUT",
                              "自动生成粗蒙版提示帧数不对。")
    # 两路逐帧尺寸一致才跑：尺寸错配时模型拉伸到方形照样出图，
    # 但粗蒙版和素材对不齐，抠出来边缘全错还不报错。
    try:
        from PIL import Image
    except ImportError:
        Image = None
    if Image is not None:
        for i, (img_path, mask_path) in enumerate(
                zip(image_files, mask_files)):
            try:
                with Image.open(img_path) as _img:
                    img_size = _img.size
                with Image.open(mask_path) as _mask_img:
                    mask_size = _mask_img.size
            except Exception as e:  # noqa: BLE001 - 读不出要讲清哪帧
                raise BridgeError(
                    "FILE_NOT_FOUND",
                    "第 %d 帧读不出来（素材 %s / 粗蒙版 %s）：%s\n"
                    "先重跑上游节点把这一段补出来；旧结果没有动。"
                    % (i, img_path, mask_path, e))
            if img_size != mask_size:
                raise BridgeError(
                    "MASK_VIDEO_SIZE_MISMATCH",
                    "第 %d 帧尺寸对不上：素材 %dx%d，粗蒙版 %dx%d。\n"
                    "一般是导入用了代理模式或接错了序列；旧结果没有动。"
                    % (i, img_size[0], img_size[1],
                       mask_size[0], mask_size[1]))
    # 清旧 fg/alpha 之前先确认输入都在（上面已确认），且绝不删
    # 正好叫 fg_/alpha_ 帧名的输入文件（和 MatAnyone2 同一保护）。
    _protected = {os.path.normcase(os.path.realpath(p))
                  for p in image_files + mask_files}
    for _old in (_expand_pattern(os.path.join(out_dir, "fg_%04d.png"))
                 + _expand_pattern(os.path.join(out_dir, "alpha_%04d.png"))):
        if os.path.normcase(os.path.realpath(_old)) in _protected:
            continue
        try:
            os.remove(_old)
        except OSError as e:
            raise BridgeError(
                "PARAM_INVALID",
                "清不掉输出目录里的旧前景/alpha 帧：%s\n%s\n"
                "文件可能被别的程序占住了，关掉再抠；不清掉旧"
                "尾巴会混进这次结果。" % (_old, e))
    _set_partial(out_dir=out_dir)
    payload = dict(params)
    payload.update({
        "model": model_id,
        "model_path": path,
        "module": "corridorkey",
        # 幕色默认由所选模型决定（despill_color=auto）；手动选
        # 绿/蓝则覆盖（2026-12-23 Despill Color）。
        "screen_channel": (
            2 if despill_color == "blue" else
            1 if despill_color == "green" else
            2 if model_id == "corridorkey_blue" else 1),
        "output_mode": output_mode,
        "linearize_output": linearize_output,
        "original_passthrough": original_passthrough,
        "despill_strength": despill_strength,
        "auto_despeckle": auto_despeckle,
        "despeckle_size": despeckle_size,
        "image_size": image_size,
        "input_is_linear": input_is_linear,
        "image_files": image_files,
        "mask_files": mask_files,
        "out_dir": out_dir,
    })
    result = run_runner("corridorkey", payload,
                        expected_frames=len(image_files),
                        expected_size=_image_size(image_files[0]))
    _warn = []
    if _auto_hint:
        _warn.append("没连粗蒙版，已用 BiRefNet 自动生成"
                     " AlphaHint；连上粗选蒙版更准。")
    # 2.0 专属参数在 1.0 上非默认时明说没生效，不静默。
    for _key, _default, _label in (
            ("time_awareness", "auto", "时间感知帧数"),
            ("low_gpu_memory", "auto", "低显存模式"),
            ("internal_resolution", "1", "内部分辨率"),
            ("hint_quality", 0.95, "Alpha提示强度"),
            ("internal_hint_strength", 0.95, "内部提示强度"),
            ("carry_hint", True, "内部提示传递")):
        if params.get(_key) is not None and params[_key] != _default:
            _warn.append("%s（%s=%r）只对 2.0 生效，1.0 这次没用它。"
                         % (_label, _key, params[_key]))
    if _warn:
        result["warning"] = (
            result.get("warning", "") + " " + " ".join(_warn)).strip()
    return result

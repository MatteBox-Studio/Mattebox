# -*- coding: utf-8 -*-
"""SAM2 引擎：runner.py（一次性跟踪任务）和 session.py（点选即时预览）
共用的那一份，别各写一套。

管三件事：
  1. 权重/配置 → 建 predictor（官方构造项调完再按参数覆盖属性）；
  2. 帧目录 → 官方只认「纯数字名 .jpg」，在临时目录里把 frame_0000.png
     硬链接成 0.jpg、1.jpg……（跨卷才退回复制）；
  3. mask logits → 阈值二值化（可选填小洞）→ 写 PNG。

报错一律抛 EngineError，消息是中文人话；调用方（runner / session）
负责换成桥的回包格式，不在 engine 里 print。
"""
from __future__ import annotations

import contextlib
import os
import shutil
import sys
import tempfile

try:
    import numpy as np
except ImportError as _e:  # pragma: no cover - 环境缺少 numpy 时给出人话
    np = None
    _NP_ERROR = _e
else:
    _NP_ERROR = None


class EngineError(Exception):
    """引擎层失败：消息直接给用户看。"""


# 计算精度 → torch.autocast 的 dtype 名。off = 不开 autocast。
PRECISIONS = ("bfloat16", "float16", "off")

# 官方构造完之后可以安全覆盖的属性（都不改权重形状，加载检查不受影响）。
BOOL_OPTIONS = (
    "non_overlap_masks",
    "clear_non_cond_mem_around_input",
    "add_all_frames_to_correct_as_cond",
    "multimask_output_in_sam",
    "use_mask_input_as_output_without_sam",
)
INT_OPTIONS = (
    "max_cond_frames_in_attn",
    "memory_temporal_stride_for_eval",
    "multimask_max_pt_num",
)


def _option_bool(options, key, default):
    value = options.get(key, default)
    if not isinstance(value, bool):
        raise EngineError("%s 必须是开关（true/false），收到的是：%r"
                          % (key, value))
    return value


def _option_int(options, key, default, low, high):
    value = options.get(key, default)
    if isinstance(value, bool) or not isinstance(value, int):
        raise EngineError("%s 必须是整数，收到的是：%r" % (key, value))
    if value < low or value > high:
        raise EngineError("%s 超出范围：%d（允许 %d 到 %d）"
                          % (key, value, low, high))
    return value


def resolve_config(model_path, config=""):
    """权重文件名 → 官方配置名；四档各对一行，不按未知名字猜。"""
    if config:
        return config
    name = os.path.basename(model_path).lower()
    if name == 'efficienttam_s_512x512.pt':
        return "configs/efficienttam/efficienttam_s_512x512.yaml"
    if name in ('sam3.pt', 'sam3.1_multiplex.pt'):
        return name[:-3]
    size = ("t" if "tiny" in name else "s" if "small" in name else
            "l" if "large" in name else "b+" if "base_plus" in name else "")
    if not size:
        raise EngineError(
            "认不出这个权重的规格（文件名里要有 tiny / small / "
            "base_plus / large）：%s" % model_path)
    return "configs/sam2.1/sam2.1_hiera_%s.yaml" % size


# 界面参数键 → predictor 属性名（都是推理开关，不动权重）。
OPTION_ATTRS = {
    "non_overlap_masks": "non_overlap_masks",
    "clear_non_cond_mem": "clear_non_cond_mem_around_input",
    "add_all_frames_as_cond": "add_all_frames_to_correct_as_cond",
    "max_cond_frames_in_attn": "max_cond_frames_in_attn",
    "memory_temporal_stride": "memory_temporal_stride_for_eval",
    "multimask_on_first_click": "multimask_output_in_sam",
}


def options_from_payload(payload):
    """界面参数 → predictor 属性覆盖表（没传的不覆盖，用官方默认）。"""
    options = {}
    for key, attr in OPTION_ATTRS.items():
        if key in payload and payload[key] is not None:
            value = payload[key]
            if isinstance(value, bool) and attr == "fill_hole_area":
                raise EngineError("模型侧小洞填充面积要整数（px），"
                                  "收到的是开关：%r" % (value,))
            options[attr] = value
    return options


def init_options(payload):
    """init_state 的三个开关：帧/状态放内存、异步解帧。"""
    out = {}
    for key, attr in (("offload_video_to_cpu", "offload_video_to_cpu"),
                      ("offload_state_to_cpu", "offload_state_to_cpu"),
                      ("async_load_frames", "async_loading_frames")):
        if key in payload and payload[key] is not None:
            value = payload[key]
            if not isinstance(value, bool):
                raise EngineError("%s 必须是开关（true/false），收到的是：%r"
                                  % (key, value))
            out[attr] = value
    out.setdefault("offload_video_to_cpu", True)
    return out


def _require_torch():
    try:
        import torch
    except ImportError as e:
        raise EngineError(
            "SAM2 没装好：%s\n装法见 README「离线装 Python 环境」"
            "（torch + pip install sam2 源码）。" % e)
    return torch


def build_predictor(model_path, config, device, options):
    """建 predictor 并把参数里允许调的那几项覆盖上去。

    全部走属性覆盖、不走 hydra 改配置：官方 build 会追加自己的一套
    后处理开关（fill_hole_area=8 等），hydra 里再塞一遍容易被后加
    的盖掉，属性覆盖才是所见即所得。这些都只是推理开关，不动权重。
    """
    if not os.path.isfile(model_path):
        raise EngineError("SAM2 权重不存在：%s\n去模型管理里下载对应模型再试。"
                          % model_path)
    name = os.path.basename(model_path).lower()
    try:
        with contextlib.redirect_stdout(sys.stderr):
            if name in ('sam3.pt', 'sam3.1_multiplex.pt'):
                from sam3_adapter import Sam3Adapter
                predictor = Sam3Adapter(model_path, device, name == 'sam3.1_multiplex.pt')
                target = predictor.tracker
            elif name == 'efficienttam_s_512x512.pt':
                from efficient_track_anything.build_efficienttam import build_efficienttam_video_predictor
                predictor = target = build_efficienttam_video_predictor(
                    config, model_path, device=device,
                    hydra_overrides_extra=['++model.compile_image_encoder=False'])
            else:
                from sam2.build_sam import build_sam2_video_predictor
                predictor = target = build_sam2_video_predictor(config, model_path, device=device)
    except ImportError as exc:
        raise EngineError('粗选模型 %s 缺少依赖，请按 modules/sam2/README.md 安装。%s' % (name, exc)) from exc
    except Exception as e:  # noqa: BLE001 - 英文堆栈用户看不懂
        raise EngineError(
            "粗选模型 %s 加载失败：%s" % (name, e)) from e
    for key in BOOL_OPTIONS:
        if key in options:
            setattr(target, key, _option_bool(options, key, False))
    # 官方的小洞填充（fill_hole_area）要编译 _C 扩展，离线装的这包
    # 没编（每次推理还会打一条警告 + 跳过）：关掉它，填洞统一走
    # engine.mask_from_logits 的轮廓填洞，行为一样可见、不假报。
    target.fill_hole_area = 0
    ranges = {
        "max_cond_frames_in_attn": (-1, 256),
        "memory_temporal_stride_for_eval": (1, 128),
        "multimask_max_pt_num": (0, 64),
    }
    for key in INT_OPTIONS:
        if key in options:
            low, high = ranges[key]
            setattr(target, key, _option_int(options, key, 0, low, high))
    return predictor


def precision(name):
    if name not in PRECISIONS:
        raise EngineError("计算精度只能是 %s，收到的是：%r"
                          % (" / ".join(PRECISIONS), name))
    return name


@contextlib.contextmanager
def autocast(torch, device, name):
    """精度开关：off 时不套 autocast（等价 fp32）。"""
    if name == "off" or device != "cuda":
        with contextlib.nullcontext():
            yield
        return
    dtype = torch.bfloat16 if name == "bfloat16" else torch.float16
    with torch.autocast("cuda", dtype=dtype):
        yield


def _image_tensor(image, size):
    import torch
    from PIL import Image
    image = image.resize((size, size), Image.BILINEAR)
    pixels = torch.from_numpy(np.array(image)).permute(2, 0, 1).float().div_(255.)
    return pixels.sub_(torch.tensor([.485, .456, .406])[:, None, None]).div_(
        torch.tensor([.229, .224, .225])[:, None, None])


class VideoFrames:
    """SAM2 按帧号索引输入，直接从原片取图并按模型要求归一化。"""
    def __init__(self, source):
        import sys
        from pathlib import Path
        bridge = str(Path(__file__).resolve().parents[2] / 'bridge')
        if bridge not in sys.path:
            sys.path.insert(0, bridge)
        from source_video import Reader
        self.reader = Reader(source)

    def load(self, image_size, **kwargs):
        self.size = image_size
        source = self.reader.source
        return self, source['height'], source['width']

    def __len__(self):
        return len(self.reader.mapping)

    def __getitem__(self, index):
        return _image_tensor(self.reader.image(index, proxy=True).convert('RGB'), self.size)


class DetailFrames:
    """以原片分辨率读取跟随补选细节移动的窗口，保持模型输入尺寸不变。"""
    def __init__(self, frames, count, window):
        self.frames = frames
        self.count = count
        self.window = window

    def load(self, image_size, **kwargs):
        self.size = image_size
        return self, self.window.side, self.window.side

    def __len__(self):
        return self.count

    def __getitem__(self, index):
        import corrections
        image = corrections.source_image(self.frames, index)
        return _image_tensor(image.crop(self.window.box(index)), self.size)


def init_state(predictor, frames, options):
    if hasattr(predictor, 'init_frames'):
        return predictor.init_frames(frames, options)
    if isinstance(frames, (VideoFrames, DetailFrames)):
        # 每个 SAM2 会话是独立子进程，仅在初始化期间替换官方读盘入口。
        module = sys.modules[type(predictor).__module__]
        original = module.load_video_frames
        try:
            module.load_video_frames = frames.load
            path = frames.reader.source['path'] if isinstance(frames, VideoFrames) else 'detail'
            return predictor.init_state(video_path=path, **options)
        finally:
            module.load_video_frames = original
    return predictor.init_state(video_path=frames, **options)


def frame_sequence(frame_dir):
    if isinstance(frame_dir, dict):
        return frame_dir['frame_count']
    """帧目录里严格连续的 frame_0000.png 序列（最多到断号为止）。

    只认 frame_<数字>.png：混进来的 frame_0005_backup.png 不会被
    当成一帧，进度条总数和 mask 帧号才对得上。
    """
    if not isinstance(frame_dir, str) or not frame_dir:
        raise EngineError("没给帧文件夹（frame_dir）。")
    if not os.path.isdir(frame_dir):
        raise EngineError("帧文件夹不存在：%s\n先在导入节点重新导入素材。"
                          % frame_dir)
    total = 0
    while os.path.isfile(os.path.join(frame_dir, "frame_%04d.png" % total)):
        total += 1
    if total == 0:
        raise EngineError(
            "帧文件夹里一帧都没有（只认 frame_0000.png 这种命名）：%s\n"
            "先在导入节点重新导入一次素材。" % frame_dir)
    return total


@contextlib.contextmanager
def mapped_frames(frame_dir, total, scratch_dir):
    """官方读取器要「数字名 .jpg」：在 scratch 里映射原始 PNG。

    同卷直接硬链接（不占空间、不二次压缩），跨卷才退回拷贝。
    Pillow 按文件内容解码，链接到 PNG 不会被当坏 JPG。
    """
    if isinstance(frame_dir, dict):
        video = VideoFrames(frame_dir)
        try:
            yield video
        finally:
            video.reader.close()
        return
    os.makedirs(scratch_dir, exist_ok=True)
    frames = tempfile.mkdtemp(prefix="sam2_frames_", dir=scratch_dir)
    try:
        for i in range(total):
            src = os.path.join(frame_dir, "frame_%04d.png" % i)
            dst = os.path.join(frames, "%d.jpg" % i)
            if not os.path.isfile(src):
                raise EngineError(
                    "导入帧不连续，缺少第 %d 帧（%s），请重新导入素材。"
                    % (i, src))
            try:
                os.link(src, dst)
            except OSError:
                shutil.copyfile(src, dst)
        yield frames
    finally:
        shutil.rmtree(frames, ignore_errors=True)


def prompt_arrays(points, labels, box, frame_size):
    """校验提示点/框 → numpy 数组。frame_size 是 (宽, 高)，坐标是原图像素。"""
    if np is None:  # pragma: no cover
        raise EngineError("没装 NumPy：%s" % _NP_ERROR)
    pts = None
    labs = None
    if points:
        width, height = frame_size
        coords = []
        for index, point in enumerate(points):
            if (not isinstance(point, (list, tuple)) or len(point) != 2):
                raise EngineError("第 %d 个点格式不对：%r（要 [x, y]）"
                                  % (index, point))
            x, y = point
            if not (0 <= x < width and 0 <= y < height):
                raise EngineError(
                    "第 %d 个点 %r 超出画面：这帧是 %dx%d，点要落在画面里。"
                    % (index, point, width, height))
            coords.append([float(x), float(y)])
        pts = np.array(coords, dtype=np.float32)
        labs = np.array([int(v) for v in (labels or [1] * len(points))],
                        dtype=np.int32)
        if len(labs) != len(pts):
            raise EngineError("points 有 %d 个，labels 只有 %d 个，数量对不上。"
                              % (len(pts), len(labs)))
    box_arr = None
    if box:
        if len(box) != 4:
            raise EngineError("框选要 4 个数 [x1,y1,x2,y2]，收到的是：%r" % (box,))
        x1, y1, x2, y2 = (float(v) for v in box)
        width, height = frame_size
        if not (x1 < x2 and y1 < y2):
            raise EngineError("框选不对：要 x1<x2、y1<y2，收到的是：%r" % (box,))
        if not (0 <= x1 < width and 0 <= y1 < height
                and 0 < x2 <= width and 0 < y2 <= height):
            raise EngineError("框选超出画面：这帧是 %dx%d，收到的是：%r"
                              % (width, height, box))
        box_arr = np.array(box, dtype=np.float32)
    if pts is None and box_arr is None:
        raise EngineError("没给提示：至少要在打点帧点一个前景点，或拖一个框。")
    return pts, labs, box_arr


def prompt_sets(payload, total_frames=None, frame_size=None):
    """提示 → 按帧排好的 [{frame, points, labels, box}, ...]。

    新格式 prompts 每帧一条；老工程/老调用只有顶层 points/labels/box +
    frame_idx（一帧），在这里折成一条，两边同一个口径。frame_size 给了
    就把点/框都校验在画面内；不给（读不到尺寸）只校验类型。
    """
    size = frame_size or (2 ** 31, 2 ** 31)
    prompts = []

    def one(raw, where):
        if not isinstance(raw, dict):
            raise EngineError("%s必须是对象（frame/points/labels/box），收到：%r"
                              % (where, raw))
        frame = raw.get("frame", 0)
        if isinstance(frame, bool) or not isinstance(frame, (int, float)) \
                or not float(frame).is_integer():
            raise EngineError("%s的 frame 必须是整数帧号，收到的是：%r"
                              % (where, frame))
        frame = int(frame)
        if frame < 0:
            raise EngineError("%s的帧号不能是负数：%d" % (where, frame))
        if total_frames is not None and frame >= total_frames:
            raise EngineError("%s的帧号 %d 超出范围：这段片子只有 %d 帧"
                              "（0 到 %d）。"
                              % (where, frame, total_frames, total_frames - 1))
        points = raw.get("points") or None
        labels = raw.get("labels") or None
        box = raw.get("box") or None
        text = (raw.get('text') or '').strip()
        pts, labs, box_arr = (None, None, None) if text and not points and not box else prompt_arrays(points, labels, box, size)
        entry = {"frame": frame, "points": pts, "labels": labs, "box": box_arr}
        if text:
            entry.update(text=text, confidence=payload.get('text_confidence', .5))
        return entry

    raw_prompts = payload.get("prompts")
    if raw_prompts is not None and raw_prompts != []:
        if not isinstance(raw_prompts, list):
            raise EngineError("提示 prompts 必须是列表（每帧一条），收到的是：%r"
                              % (raw_prompts,))
        for index, raw in enumerate(raw_prompts):
            prompts.append(one(raw, "第 %d 条提示" % (index + 1)))
    if not prompts:
        prompts.append(one({
            "frame": payload.get("frame_idx", 0),
            "points": payload.get("points"),
            "labels": payload.get("labels"),
            "box": payload.get("box"),
        }, "打点帧的提示"))
    for entry, raw in zip(prompts, raw_prompts or [payload]):
        entry["obj_id"] = _option_int(raw, "obj_id", payload.get("obj_id", 1),
                                      1, 10 ** 9)
    prompts.sort(key=lambda entry: (entry["frame"], entry["obj_id"]))
    # 同帧重复（手改 JSON 容易撞）：合并成一条，点接着排、框以后写的为准，
    # 不让 SAM2 收到两次同帧覆盖提示。
    merged = []
    for entry in prompts:
        if (merged and merged[-1]["frame"] == entry["frame"]
                and merged[-1]["obj_id"] == entry["obj_id"]):
            target = merged[-1]
            if entry.get('text'):
                target.update(text=entry['text'], confidence=entry['confidence'])
            if entry["points"] is not None:
                import numpy as _np
                if target["points"] is None:
                    target["points"] = entry["points"]
                    target["labels"] = entry["labels"]
                else:
                    target["points"] = _np.concatenate(
                        [target["points"], entry["points"]])
                    target["labels"] = _np.concatenate(
                        [target["labels"], entry["labels"]])
            if entry["box"] is not None:
                target["box"] = entry["box"]
            continue
        merged.append(entry)
    return merged


def apply_prompts(predictor, state, prompts, seed_masks=None, *, frames=None, threshold=0.,
                  detail_only=False):
    # 上次跟踪结果先作为同帧输入，SAM2 会把它的 logits 用于补点。
    anchors = {}
    exact = {}
    edited = {s['obj_id'] for s in seed_masks or [] if s.get('add_points')}
    for seed in seed_masks or []:
        if detail_only and seed['obj_id'] in edited and not seed.get('add_points'):
            continue
        import corrections
        size = state['video_width'], state['video_height']
        mask = corrections.read_mask(seed['path'], size)
        key = seed['frame'], seed['obj_id']
        if 'add_points' in seed:
            previous = mask.copy() if detail_only and seed['add_points'] else None
            try:
                corrections.add_detail(predictor, state, frames, seed, mask, threshold)
            except ValueError as exc:
                raise EngineError(str(exc)) from exc
            exact[key] = mask
            if previous is not None:
                mask = mask & ~previous
        result = predictor.add_new_mask(state, seed['frame'], seed['obj_id'], mask)
        if key not in exact and mask.any():
            import cv2
            distance = cv2.distanceTransform(mask.astype(np.uint8), cv2.DIST_L2, 5)
            anchors[seed['frame'], seed['obj_id']] = cv2.minMaxLoc(distance)[3]
    for prompt in prompts:
        if ((prompt['frame'], prompt['obj_id']) in exact
                or (detail_only and prompt['obj_id'] in edited)):
            continue  # 重新提交原来的点会覆盖已修正的条件帧。
        if prompt.get('text'):
            if not hasattr(predictor, 'text_mask'):
                raise EngineError('文字提示需要选择 SAM3 或 SAM3.1。')
            mask = predictor.text_mask(state, prompt, threshold)
            result = predictor.add_new_mask(state, prompt['frame'], prompt['obj_id'], mask)
            continue
        points, labels = prompt['points'], prompt['labels']
        if prompt['box'] is None and labels is not None and not labels.any() and seed_masks:
            # 仅减选时用已有选区内部的点保持目标，避免负点被当作空目标。
            anchor = anchors.get((prompt['frame'], prompt['obj_id']))
            if anchor is None:
                raise EngineError('这一帧没有可减选的目标，请先补一个前景点。')
            points = np.concatenate([np.asarray([anchor], dtype=points.dtype), points])
            labels = np.concatenate([np.ones(1, dtype=labels.dtype), labels])
        result = predictor.add_new_points_or_box(
            inference_state=state, frame_idx=prompt["frame"],
            obj_id=prompt["obj_id"], points=points,
            labels=labels, box=prompt["box"])
    return result, exact


def object_masks(ids, logits, threshold, fill_hole, exclusive):
    """按 SAM 返回顺序匹配编号，填洞后再次排除重叠。"""
    if not ids or len(ids) != len(logits) or len(set(ids)) != len(ids):
        raise EngineError("模型返回的目标编号和遮罩数量对不上。")
    masks = {key: mask_from_logits(score, threshold, fill_hole)
             for key, score in zip(ids, logits)}
    if exclusive and fill_hole and len(ids) > 1:
        # 官方已按分数裁掉竞争区域。填洞不能占掉另一个目标原有的像素。
        occupied = (logits[:, 0] > threshold).any(dim=0).cpu().numpy()
        for key, score in zip(ids, logits):
            masks[key] &= ~occupied | (score[0] > threshold).cpu().numpy()
            occupied |= masks[key]
    return masks


def mask_from_logits(logits, threshold, fill_hole):
    """(1,H,W) logits → 二值 HxW（bool）；fill_hole 填轮廓内的小洞。"""
    if np is None:  # pragma: no cover
        raise EngineError("没装 NumPy：%s" % _NP_ERROR)
    mask = (logits[0] > threshold).cpu().numpy()
    if mask.dtype != np.bool_:
        mask = mask > 0
    if not fill_hole:
        return mask
    import cv2
    mask_u8 = (mask.astype(np.uint8)) * 255
    contours, hierarchy = cv2.findContours(mask_u8, cv2.RETR_CCOMP,
                                          cv2.CHAIN_APPROX_SIMPLE)
    # 只填内轮廓（洞）里面积小于整帧 0.1% 的：太大的是真空洞
    #（手臂和身体之间的缝），填了会糊掉边缘。
    parents = hierarchy[0][:, 3] if hierarchy is not None else [-1] * len(contours)
    for contour, parent in zip(contours, parents):
        if parent != -1 and cv2.contourArea(contour) < mask.size * 0.001:
            cv2.drawContours(mask_u8, [contour], -1, 255, -1)
    return mask_u8 > 0


def write_mask(path, mask):
    """二值 mask 写单通道 PNG（tofile 支持中文/空格路径）。"""
    import cv2
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    ok, encoded = cv2.imencode(".png", mask.astype(np.uint8) * 255)
    if not ok:
        raise EngineError("mask 编码失败：%s" % path)
    try:
        encoded.tofile(path)
    except OSError as e:
        raise EngineError("mask 写不进去：%s\n检查目录能不能写、磁盘满没满。\n%s"
                          % (path, e))


def model_name(model_path):
    return os.path.basename(model_path).lower()


def is_sam3_family(model_path):
    name = model_name(model_path)
    return "efficienttam" in name or "sam3" in name

# -*- coding: utf-8 -*-
"""SAM2Matting + MatAnyone-E 视频抠像 runner（modelzoo 节点用）。

接口：run(payload) -> {"fg": [...], "alpha": [...]}
payload:
  model_id    'sam2matting_tiny' | 'sam2matting_base_plus'
              | 'sam2matting_sam3' | 'matanyone_e'
  model_path  权重绝对路径
  models_dir  模型根目录（本 runner 不用，权重路径已给全）
  image_files 帧序列路径列表（按播放顺序）
  mask_files  粗蒙版帧列表，只用首帧作提示；空列表直接报错
  out_dir     输出目录，写 fg_%04d.png + alpha_%04d.png
  params      {warmup: 10, erode: 10, dilate: 10, max_size: 1080}
              warmup/erode/dilate/max_size 只对 MatAnyone-E 生效
              （口径对齐现有 MatAnyone 节点）；SAM2Matting 官方
              推理没有这几个参数，内部固定 1024/1008 输入、
              alpha 还原原尺寸，传了也忽略（stderr 会说明）。
fg 是原帧 RGB（不做去溢色/绿底合成），alpha 是单通道软蒙版，
两者同尺寸、同帧数。进度打 stderr 的 PROGRESS 行，失败抛中文
RuntimeError。

vendor 代码在同目录 sam2mat_vendor/ 与 matanyone_e_vendor/，
来源与改动见各自 README.md。SAM2/SAM3 本体用 pip 已装的
SAM-2==1.0 / sam3==0.1.0。
"""
from __future__ import annotations

import contextlib
import os
import shutil
import sys
import tempfile

_HERE = os.path.dirname(os.path.abspath(__file__))

_MODEL_IDS = (
    "sam2matting_tiny",
    "sam2matting_base_plus",
    "sam2matting_sam3",
    "matanyone_e",
)

_DEFAULT_PARAMS = {"warmup": 10, "erode": 10, "dilate": 10, "max_size": 1080}


def _log(message):
    print(message, file=sys.stderr, flush=True)


def _progress(done, total, model_id):
    print("PROGRESS %d %d %s" % (done, total, model_id),
          file=sys.stderr, flush=True)


def _ensure_vendor_path(*parts):
    path = os.path.join(_HERE, *parts)
    if path not in sys.path:
        sys.path.insert(0, path)
    return path


def _validate(payload):
    if not isinstance(payload, dict):
        raise RuntimeError("payload 必须是对象，收到的是：%s"
                           % type(payload).__name__)
    model_id = payload.get("model_id")
    if model_id not in _MODEL_IDS:
        raise RuntimeError("不认识的 model_id：%r（只能是 %s）"
                           % (model_id, " / ".join(_MODEL_IDS)))
    model_path = payload.get("model_path") or ""
    if not isinstance(model_path, str) or not os.path.isfile(model_path):
        raise RuntimeError("模型权重不存在：%s\n去模型管理里确认权重已下载。"
                           % (model_path,))
    image_files = payload.get("image_files") or []
    if not isinstance(image_files, (list, tuple)) or not image_files:
        raise RuntimeError("没有输入帧（image_files 为空），先连接导入/粗选节点。")
    for i, path in enumerate(image_files):
        if not isinstance(path, str) or not os.path.isfile(path):
            raise RuntimeError("第 %d 帧不存在：%s" % (i, path))
    mask_files = payload.get("mask_files") or []
    if not isinstance(mask_files, (list, tuple)) or not mask_files:
        raise RuntimeError(
            "没有粗蒙版：这个模型要用首帧粗蒙版作提示，"
            "请先连接粗选蒙版（粗选节点跟踪出的 mask）再运行。")
    first_mask = mask_files[0]
    if not isinstance(first_mask, str) or not os.path.isfile(first_mask):
        raise RuntimeError("首帧粗蒙版不存在：%s\n先在粗选节点跟踪出 mask。"
                           % (first_mask,))
    out_dir = payload.get("out_dir") or ""
    if not isinstance(out_dir, str) or not out_dir:
        raise RuntimeError("没给输出目录（out_dir）。")
    params = dict(_DEFAULT_PARAMS)
    raw_params = payload.get("params") or {}
    if not isinstance(raw_params, dict):
        raise RuntimeError("params 必须是对象，收到的是：%r" % (raw_params,))
    for key in _DEFAULT_PARAMS:
        if key in raw_params and raw_params[key] is not None:
            value = raw_params[key]
            if isinstance(value, bool) or not isinstance(value, (int, float)) \
                    or int(value) != value:
                raise RuntimeError("%s 必须是整数，收到的是：%r" % (key, value))
            params[key] = int(value)
    if not (0 <= params["warmup"] <= 60
            and 0 <= params["erode"] <= 64
            and 0 <= params["dilate"] <= 64):
        raise RuntimeError(
            "warmup 只能 0-60、erode/dilate 只能 0-64，收到的是 "
            "warmup=%d erode=%d dilate=%d。"
            % (params["warmup"], params["erode"], params["dilate"]))
    if params["max_size"] != -1 and not 64 <= params["max_size"] <= 16384:
        raise RuntimeError("max_size 只能是 -1（不限）或不小于 64，收到的是：%d"
                           % params["max_size"])
    return model_id, model_path, list(image_files), first_mask, out_dir, params


def _prepare_out_dir(out_dir, total):
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as e:
        raise RuntimeError("建不出输出目录：%s\n%s" % (out_dir, e)) from e
    # 清掉上次更长序列留下的尾巴，只动自己的 fg_/alpha_ 产物。
    for name in os.listdir(out_dir):
        for prefix in ("fg_", "alpha_"):
            if name.startswith(prefix) and name.endswith(".png"):
                digits = name[len(prefix):-4]
                if digits.isdigit() and int(digits) >= total:
                    try:
                        os.remove(os.path.join(out_dir, name))
                    except OSError:
                        pass


def _load_mask_array(path):
    """粗蒙版 → HxW uint8。RGBA 且 A 通道真有信息时用 A，否则用亮度。"""
    import numpy as np
    from PIL import Image

    with Image.open(path) as img:
        if img.mode in ("RGBA", "LA", "PA") or (
                img.mode == "P" and "transparency" in img.info):
            alpha = np.asarray(img.convert("RGBA"))[..., 3]
            if alpha.min() < 255:
                return alpha
        return np.asarray(img.convert("L"))


def _frame_size(path):
    from PIL import Image

    with Image.open(path) as img:
        return img.size  # (宽, 高)


def _write_pair(out_dir, index, image_file, alpha_u8, frame_size):
    """写一帧 fg（原帧 RGB）+ alpha（单通道），先写 .part 再改名。"""
    import numpy as np
    from PIL import Image

    width, height = frame_size
    if alpha_u8.shape != (height, width):
        raise RuntimeError(
            "第 %d 帧 alpha 尺寸对不上：alpha 是 %dx%d，帧是 %dx%d。"
            % (index, alpha_u8.shape[1], alpha_u8.shape[0], width, height))
    fg_path = os.path.join(out_dir, "fg_%04d.png" % index)
    alpha_path = os.path.join(out_dir, "alpha_%04d.png" % index)
    try:
        with Image.open(image_file) as img:
            if img.size != frame_size:
                raise RuntimeError(
                    "第 %d 帧尺寸和首帧不一样：这帧 %dx%d，首帧 %dx%d，"
                    "帧序列要同尺寸。" % (index, img.size[0], img.size[1],
                                          width, height))
            img.convert("RGB").save(fg_path + ".part", format="PNG")
        Image.fromarray(np.ascontiguousarray(alpha_u8)).save(
            alpha_path + ".part", format="PNG")
        os.replace(fg_path + ".part", fg_path)
        os.replace(alpha_path + ".part", alpha_path)
    except RuntimeError:
        raise
    except Exception as e:  # noqa: BLE001 - 包中文
        raise RuntimeError("第 %d 帧写不进去（%s）：检查目录能不能写、"
                           "磁盘满没满。\n%s" % (index, out_dir, e)) from e
    return fg_path, alpha_path


def _alpha_to_u8(alpha):
    """tensor / numpy alpha（0-1）→ HxW uint8。"""
    import numpy as np

    if hasattr(alpha, "detach"):
        alpha = alpha.detach().float().cpu().numpy()
    alpha = np.asarray(alpha, dtype=np.float32).squeeze()
    if alpha.ndim != 2:
        raise RuntimeError("模型输出的 alpha 形状不对：%s" % (alpha.shape,))
    return np.round(np.clip(alpha, 0.0, 1.0) * 255.0).astype(np.uint8)


def _import_torch(model_id):
    try:
        import torch
    except ImportError as e:
        raise RuntimeError("PyTorch 没装好，%s 跑不了：%s" % (model_id, e)) from e
    return torch


@contextlib.contextmanager
def _mapped_frames(image_files, scratch_dir):
    """SAM 官方读取器要「纯数字名图片」的文件夹：硬链接映射，跨卷复制。"""
    frames_dir = tempfile.mkdtemp(prefix="sam2mat_frames_", dir=scratch_dir)
    try:
        for i, src in enumerate(image_files):
            dst = os.path.join(frames_dir, "%d.jpg" % i)
            try:
                os.link(src, dst)
            except OSError:
                shutil.copyfile(src, dst)
        yield frames_dir
    finally:
        shutil.rmtree(frames_dir, ignore_errors=True)


class _Sam3Frames:
    """pip sam3 的 init_state 若不收 video_path，就按现有粗选
    sam3_adapter 的口径自己喂帧：resize 到 image_size、0.5 归一化
    （官方 sam3 load_video_frames 的 img_mean/img_std 都是 0.5）。"""

    def __init__(self, image_files, image_size):
        self.image_files = image_files
        self.image_size = image_size

    def __len__(self):
        return len(self.image_files)

    def __getitem__(self, index):
        import numpy as np
        import torch
        from PIL import Image

        with Image.open(self.image_files[index]) as img:
            img = img.convert("RGB").resize(
                (self.image_size, self.image_size), Image.BILINEAR)
            arr = np.asarray(img)
        tensor = torch.from_numpy(
            np.ascontiguousarray(arr)).permute(2, 0, 1).float() / 255.0
        return (tensor - 0.5) / 0.5


def _init_sam_state(predictor, model_id, image_files, frames_dir, frame_size):
    import inspect

    if "video_path" in inspect.signature(predictor.init_state).parameters:
        return predictor.init_state(
            video_path=frames_dir, offload_video_to_cpu=True)
    # 兜底：pip 版 init_state 只收尺寸/帧数，帧序列自己塞进 state。
    _log("%s 的 init_state 不收 video_path，改用帧序列直喂口径。" % model_id)
    state = predictor.init_state(
        video_height=frame_size[1], video_width=frame_size[0],
        num_frames=len(image_files), offload_video_to_cpu=True)
    state["images"] = _Sam3Frames(image_files, predictor.image_size)
    return state


def _run_sam2matting(model_id, model_path, image_files, first_mask,
                     out_dir, params):
    torch = _import_torch(model_id)
    device = "cuda" if torch.cuda.is_available() else "cpu"
    if model_id == "sam2matting_sam3" and device != "cuda":
        raise RuntimeError(
            "SAM2Matting-SAM3 需要可用的 NVIDIA 显卡和 CUDA 版 PyTorch，"
            "当前没检测到 CUDA。")
    if params != _DEFAULT_PARAMS:
        _log("SAM2Matting 官方推理没有 warmup/erode/dilate/max_size 参数，"
             "本次传入的 %s 已忽略。" % (params,))
    _ensure_vendor_path()  # modelzoo 目录，import sam2mat_vendor 用
    try:
        if model_id == "sam2matting_sam3":
            from sam2mat_vendor.sam3_predictor import \
                build_sam3matting_predictor as build
            build_args = (model_path,)
            mask_size = 288
        else:
            from sam2mat_vendor.sam2_predictor import \
                build_sam2matting_predictor as build
            variant = ("tiny" if model_id == "sam2matting_tiny"
                       else "base_plus")
            build_args = (variant, model_path)
            mask_size = 256
    except ImportError as e:
        raise RuntimeError(
            "SAM2Matting 依赖没装好（要 pip 的 sam2/sam3 包）：%s" % e) from e
    _log("加载 %s 权重：%s（设备 %s）" % (model_id, model_path, device))
    try:
        with contextlib.redirect_stdout(sys.stderr):
            predictor = build(*build_args, device=device)
    except RuntimeError:
        raise
    except Exception as e:  # noqa: BLE001 - 包中文
        raise RuntimeError(
            "%s 模型加载失败：%s\n权重可能下坏/下错规格，删掉重下一次；"
            "显存不够也会这样。" % (model_id, e)) from e

    frame_size = _frame_size(image_files[0])
    mask = _load_mask_array(first_mask)
    if mask.shape != (frame_size[1], frame_size[0]):
        raise RuntimeError(
            "首帧粗蒙版尺寸和帧对不上：蒙版 %dx%d，帧 %dx%d。"
            % (mask.shape[1], mask.shape[0], frame_size[0], frame_size[1]))
    if not (mask > 0).any():
        raise RuntimeError("首帧粗蒙版是空的（全黑），先在粗选节点选出目标。")

    # 官方 inference_video_sam2/sam3 的首帧 mask 喂法：二值化成 ±10
    # logits，缩到 256（SAM2）/ 288（SAM3）再 add_new_mask。
    import numpy as np

    m = (mask.astype(np.float32) / 255.0 > 0.005).astype(np.float32) * 20 - 10
    m = torch.from_numpy(m)[None, None]
    m = torch.nn.functional.interpolate(
        m, size=(mask_size, mask_size), mode="bilinear", align_corners=False)
    m = m[0, 0]  # add_new_mask 要 2D logits（实测 assert mask.dim()==2）

    total = len(image_files)
    fg_files, alpha_files = [], []
    autocast = (torch.autocast("cuda", dtype=torch.bfloat16)
                if device == "cuda" else contextlib.nullcontext())
    try:
        with _mapped_frames(image_files, out_dir) as frames_dir, \
                torch.inference_mode(), autocast:
            state = _init_sam_state(
                predictor, model_id, image_files, frames_dir, frame_size)
            predictor.reset_state(state)
            predictor.add_new_mask(
                inference_state=state, frame_idx=0, obj_id=1,
                mask=m.to(device))
            seen = set()
            for _item in predictor.propagate_in_video(state):
                # SAM2 版 yield 4 元组，SAM3 版 5 元组（多一个 None）
                out_idx, _obj_ids, _masks, alpha = _item[:4]
                if out_idx in seen or not 0 <= out_idx < total:
                    raise RuntimeError(
                        "模型返回的帧号不对：%r（共 %d 帧）" % (out_idx, total))
                seen.add(out_idx)
                fg_path, alpha_path = _write_pair(
                    out_dir, out_idx, image_files[out_idx],
                    _alpha_to_u8(alpha), frame_size)
                while len(fg_files) <= out_idx:
                    fg_files.append(None)
                    alpha_files.append(None)
                fg_files[out_idx] = fg_path
                alpha_files[out_idx] = alpha_path
                _progress(len(seen), total, model_id)
    except RuntimeError:
        raise
    except Exception as e:  # noqa: BLE001 - 包中文
        import traceback
        traceback.print_exc(file=sys.stderr)
        raise RuntimeError(
            "%s 抠像跑失败了：%s: %s\n常见原因：显存不够（换小一档模型/"
            "缩短片段）、素材或蒙版尺寸对不上。"
            % (model_id, type(e).__name__, e)) from e
    if len(seen) != total or any(p is None for p in fg_files):
        raise RuntimeError(
            "%s 只出了 %d 帧 alpha，这段有 %d 帧，缺帧会错位，请重跑。"
            % (model_id, len(seen), total))
    return fg_files, alpha_files


def _run_matanyone_e(model_path, image_files, first_mask, out_dir, params):
    torch = _import_torch("matanyone_e")
    device = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    if device.type != "cuda":
        _log("没检测到 CUDA，MatAnyone-E 在 CPU 上跑会很慢。")
    _ensure_vendor_path("matanyone_e_vendor")
    try:
        from matanyone_e.inference.inference_core import InferenceCore
        from matanyone_e.utils.get_default_model import \
            get_matanyone_e_model
        from matanyone_e.utils.inference_utils import gen_dilate, gen_erosion
    except ImportError as e:
        raise RuntimeError(
            "MatAnyone-E vendor 依赖没装好（要 torch/opencv/hydra-core/"
            "omegaconf）：%s" % e) from e
    _log("加载 MatAnyone-E 权重：%s（设备 %s）" % (model_path, device))
    try:
        with contextlib.redirect_stdout(sys.stderr):
            network = get_matanyone_e_model(model_path, device)
            processor = InferenceCore(network, cfg=network.cfg)
    except Exception as e:  # noqa: BLE001 - 包中文
        raise RuntimeError(
            "MatAnyone-E 模型加载失败：%s\n权重可能下坏了，删掉重下一次；"
            "显存不够也会这样。" % e) from e

    frame_size = _frame_size(image_files[0])
    width, height = frame_size
    mask = _load_mask_array(first_mask)
    if mask.shape != (height, width):
        raise RuntimeError(
            "首帧粗蒙版尺寸和帧对不上：蒙版 %dx%d，帧 %dx%d。"
            % (mask.shape[1], mask.shape[0], width, height))
    if not (mask > 0).any():
        raise RuntimeError("首帧粗蒙版是空的（全黑），先在粗选节点选出目标。")

    warmup = params["warmup"]
    erode = params["erode"]
    dilate = params["dilate"]
    max_size = params["max_size"]

    # max_size 口径对齐现有 MatAnyone 节点/官方：短边超过就等比降采样
    # 处理；alpha 再放大回原尺寸写出，fg/alpha 始终原尺寸成对。
    proc_h, proc_w = height, width
    if max_size > 0 and min(height, width) > max_size:
        proc_h = int(height / min(height, width) * max_size)
        proc_w = int(width / min(height, width) * max_size)
        _log("MatAnyone-E 降采样处理：%dx%d -> %dx%d"
             % (width, height, proc_w, proc_h))

    # 官方顺序：先 dilate 再 erode（核为椭圆，边长即参数值）。
    if dilate > 0:
        mask = gen_dilate(mask, dilate, dilate)
    if erode > 0:
        mask = gen_erosion(mask, erode, erode)
    mask_t = torch.from_numpy(mask).float().to(device)
    if (proc_h, proc_w) != (height, width):
        mask_t = torch.nn.functional.interpolate(
            mask_t[None, None], size=(proc_h, proc_w), mode="nearest")[0, 0]

    import numpy as np
    from PIL import Image

    def load_frame(index):
        with Image.open(image_files[index]) as img:
            if img.size != frame_size:
                raise RuntimeError(
                    "第 %d 帧尺寸和首帧不一样：这帧 %dx%d，首帧 %dx%d，"
                    "帧序列要同尺寸。" % (index, img.size[0], img.size[1],
                                          width, height))
            arr = np.asarray(img.convert("RGB"))
        tensor = torch.from_numpy(
            np.ascontiguousarray(arr)).permute(2, 0, 1).float()
        if (proc_h, proc_w) != (height, width):
            tensor = torch.nn.functional.interpolate(
                tensor[None], size=(proc_h, proc_w), mode="area")[0]
        return tensor.to(device) / 255.0

    total = len(image_files)
    fg_files, alpha_files = [], []
    # 官方不做 torch.compile 时走 eager（--no_compile）；Windows 上
    # compile 要 Triton 且首帧编译很久，这里固定 eager。
    autocast = (torch.autocast("cuda") if device.type == "cuda"
                else contextlib.nullcontext())
    try:
        with torch.inference_mode(), autocast:
            # 官方 warmup：首帧重复 warmup 次预热，预热帧不输出；
            # ti=0 编码 mask 后 first_frame_pred，ti<=warmup 反复
            # first_frame_pred，之后逐帧 step。流式读帧，不整段进内存。
            first = load_frame(0)
            for ti in range(warmup + total):
                if ti <= warmup:
                    image = first
                else:
                    image = load_frame(ti - warmup)
                if ti == 0:
                    output_prob = processor.step(
                        image, mask_t, objects=[1])
                    output_prob = processor.step(
                        image, first_frame_pred=True)
                elif ti <= warmup:
                    output_prob = processor.step(
                        image, first_frame_pred=True)
                else:
                    output_prob = processor.step(image)
                if ti < warmup:
                    continue
                out_idx = ti - warmup
                alpha = processor.output_prob_to_mask(output_prob)
                if (proc_h, proc_w) != (height, width):
                    alpha = torch.nn.functional.interpolate(
                        alpha[None, None].float(), size=(height, width),
                        mode="bilinear", align_corners=False)[0, 0]
                fg_path, alpha_path = _write_pair(
                    out_dir, out_idx, image_files[out_idx],
                    _alpha_to_u8(alpha), frame_size)
                fg_files.append(fg_path)
                alpha_files.append(alpha_path)
                _progress(out_idx + 1, total, "matanyone_e")
    except RuntimeError:
        raise
    except Exception as e:  # noqa: BLE001 - 包中文
        raise RuntimeError(
            "MatAnyone-E 抠像跑失败了：%s\n常见原因：显存不够"
            "（降 max_size 或缩短片段）、素材/mask 尺寸对不上。" % e) from e
    if len(fg_files) != total:
        raise RuntimeError(
            "MatAnyone-E 只出了 %d 帧，这段有 %d 帧，缺帧会错位，请重跑。"
            % (len(fg_files), total))
    return fg_files, alpha_files


def run(payload):
    """入口：见模块 docstring。返回 {"fg": [...], "alpha": [...]}。"""
    model_id, model_path, image_files, first_mask, out_dir, params = \
        _validate(payload)
    _prepare_out_dir(out_dir, len(image_files))
    _progress(0, len(image_files), model_id)
    if model_id == "matanyone_e":
        fg_files, alpha_files = _run_matanyone_e(
            model_path, image_files, first_mask, out_dir, params)
    else:
        fg_files, alpha_files = _run_sam2matting(
            model_id, model_path, image_files, first_mask, out_dir, params)
    _progress(len(image_files), len(image_files), model_id)
    return {"fg": fg_files, "alpha": alpha_files}

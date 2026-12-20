# -*- coding: utf-8 -*-
"""CorridorKey 2.0 抠像 runner：官方推理包的 MatteBox 适配层。

接口（与 modelzoo 主协调者约定）：
  run(payload: dict) -> {"fg": [路径...], "alpha": [路径...]}
  payload: model_id='corridorkey_v2'，model_path=主权重绝对路径
    （.../models/CorridorKey2.0/corridorkey_v2.safetensors），
    models_dir，image_files=[素材帧...]，
    mask_files=[粗蒙版帧...] 或 []（可选 hint，没有也能跑；
    只给 1 帧时作首帧 hint，与帧数相等时作全序列 hint），
    out_dir，params={despill_strength, auto_despeckle,
    despeckle_size, hint_quality}。
  输出 out_dir/fg_%04d.png（straight 去溢色前景 RGB）与
  alpha_%04d.png（灰度），失败抛 RuntimeError 中文说明，
  进度 print 到 stderr（PROGRESS <已跑> <总数> corridorkey_v2）。

实现：官方 corridorkey 包 + third_party/MoGe vendored 在同目录
ck2_vendor/（保留官方 LICENSE/THIRD_PARTY_NOTICES，不带
infer.py/run_interactive/scripts）。官方 runtime 期望 package_root
下 weights/、vfms/ 布局，MatteBox 权重在 models/CorridorKey2.0/
（含 foundations/ 三个基础模型），所以手动构造 RuntimePaths
逐项指向实际文件，package_root 指向 ck2_vendor（官方
prepare_runtime_environment 会把 package_root/third_party/MoGe
加进 sys.path，vendor 布局因此保持 third_party/MoGe）。

官方 run_inference 只出视频/EXR：monkeypatch
runtime.ThreadedVideoWriter 为 PNG 序列 writer，接 uint16 BGR
NHWC 批次逐帧落盘。注意官方 fg 输出本身不去溢色（despill 只
作用于 cutout/checker），MatteBox 的 fg 要写去溢色后的 straight
前景，所以 writer 里按官方同款亮度保持式公式（绿通道超出红蓝
平均的部分削掉、能量对半分给红蓝，与 modules/corridorkey/
corridorkey_post.despill 口径一致）对 fg 做 despill，
despill_strength 同时传给官方 InferenceConfig（进官方 settings
日志）。alpha 在 writer 里按 despeckle 参数做连通域去小岛
（复用 corridorkey_post.clean_matte_with_warning 口径）。

官方代码大量 print 到 stdout，runner 协议 stdout 最后一行是
JSON，所以官方调用全程把 stdout 重定向到 stderr。
"""
from __future__ import annotations

import contextlib
import importlib.util
import math
import os
import shutil
import sys
import tempfile
from pathlib import Path

_VENDOR_DIR = Path(__file__).resolve().parent / "ck2_vendor"
_FRAME_EXTS = (".png", ".jpg", ".jpeg")
_RVM_NAME = "pretrain_rvm_small16_256_204031069.npz"


def _progress(done, total):
    print("PROGRESS %d %d corridorkey_v2" % (done, total),
          file=sys.stderr, flush=True)


def _check_number(params, key, default, lo, hi, label):
    value = params.get(key, default)
    if isinstance(value, bool):
        raise RuntimeError("%s 不能是布尔值，收到的是：%r" % (key, value))
    try:
        value = float(value)
    except (TypeError, ValueError, OverflowError):
        raise RuntimeError("%s 不是数字：%r" % (key, params.get(key)))
    if not math.isfinite(value) or not lo <= value <= hi:
        raise RuntimeError(
            "%s 只能在 %s 到 %s 之间，收到的是：%s" % (label, lo, hi, value))
    return value


def _validate_payload(payload):
    if not isinstance(payload, dict):
        raise RuntimeError("payload 必须是字典，收到的是：%s"
                           % type(payload).__name__)
    model_id = payload.get("model_id", "corridorkey_v2")
    if model_id != "corridorkey_v2":
        raise RuntimeError("ck2_runner 只跑 corridorkey_v2，收到 model_id=%r"
                           % (model_id,))
    image_files = payload.get("image_files")
    if (not isinstance(image_files, list) or not image_files
            or not all(isinstance(f, str) for f in image_files)):
        raise RuntimeError("素材序列一帧都没有：检查上游节点跑完没有，"
                           "image_files 对不对。")
    for path in image_files:
        if not os.path.isfile(path):
            raise RuntimeError("素材帧文件不存在：%s\n先重跑上游节点补齐再抠。"
                               % path)
    mask_files = payload.get("mask_files") or []
    if (not isinstance(mask_files, list)
            or not all(isinstance(f, str) for f in mask_files)):
        raise RuntimeError("mask_files 必须是路径列表或空列表，收到的是：%r"
                           % (payload.get("mask_files"),))
    for path in mask_files:
        if not os.path.isfile(path):
            raise RuntimeError("粗蒙版帧文件不存在：%s\n先重跑上游节点补齐再抠。"
                               % path)
    if mask_files and len(mask_files) not in (1, len(image_files)):
        raise RuntimeError(
            "素材 %d 帧、粗蒙版 %d 帧：hint 要么不给、要么给 1 帧（首帧 "
            "hint）、要么和素材等帧数（全序列 hint），不能逐帧错位配对。"
            % (len(image_files), len(mask_files)))
    out_dir = payload.get("out_dir")
    if not out_dir or not isinstance(out_dir, str):
        raise RuntimeError("没给输出目录（out_dir）。")
    if os.path.exists(out_dir) and not os.path.isdir(out_dir):
        raise RuntimeError("输出目录（out_dir）指向的是一个文件，不是文件夹：%s\n"
                           "换一个文件夹再跑。" % out_dir)
    params = payload.get("params") or {}
    if not isinstance(params, dict):
        raise RuntimeError("params 必须是字典，收到的是：%r" % (params,))
    despill = _check_number(params, "despill_strength", 0.5, 0.0, 1.0,
                            "去溢色强度")
    hint_quality = _check_number(params, "hint_quality", 0.95, 0.0, 1.0,
                                 "hint 信任度")
    auto_despeckle = params.get("auto_despeckle", True)
    if not isinstance(auto_despeckle, bool):
        raise RuntimeError("auto_despeckle 必须是开/关（true/false），"
                           "收到的是：%r" % (auto_despeckle,))
    despeckle_size = params.get("despeckle_size", 400)
    if isinstance(despeckle_size, bool) or (
            isinstance(despeckle_size, float)
            and not despeckle_size.is_integer()):
        raise RuntimeError("despeckle_size 必须是整数，收到的是：%r"
                           % (despeckle_size,))
    try:
        despeckle_size = int(despeckle_size)
    except (TypeError, ValueError, OverflowError):
        raise RuntimeError("despeckle_size 不是数字：%r"
                           % (params.get("despeckle_size"),))
    if not 0 <= despeckle_size <= 1000000:
        raise RuntimeError("去小岛面积只能在 0 到 1000000 之间，收到的是：%d"
                           % despeckle_size)
    # 输出=输入目录且文件名撞上 fg_/alpha_ 时会边读边毁输入，先拒绝。
    inputs = {os.path.normcase(os.path.realpath(f))
              for f in image_files + mask_files}
    for i in range(len(image_files)):
        for name in ("fg_%04d.png" % i, "alpha_%04d.png" % i):
            dest = os.path.join(out_dir, name)
            if os.path.normcase(os.path.realpath(dest)) in inputs:
                raise RuntimeError(
                    "输出会覆盖输入帧：%s\n输出目录和素材/粗蒙版在同一个"
                    "文件夹、文件名又撞上（fg_/alpha_），换一个输出目录再跑。"
                    % dest)
    return {
        "image_files": image_files,
        "mask_files": mask_files,
        "out_dir": out_dir,
        "despill_strength": despill,
        "hint_quality": hint_quality,
        "auto_despeckle": auto_despeckle,
        "despeckle_size": despeckle_size,
    }


def _resolve_weight_paths(payload):
    """主权重 + foundations 三件套的实际路径，缺哪件中文报清。"""
    model_path = payload.get("model_path") or ""
    if not model_path or not os.path.isfile(model_path):
        models_dir = payload.get("models_dir") or ""
        candidate = os.path.join(models_dir, "CorridorKey2.0",
                                 "corridorkey_v2.safetensors")
        if models_dir and os.path.isfile(candidate):
            model_path = candidate
        else:
            raise RuntimeError(
                "CorridorKey 2.0 主权重不存在：%s\n权重应放在 "
                "models/CorridorKey2.0/corridorkey_v2.safetensors"
                "（约2.66GB），去模型管理里确认下载完整再试。"
                % (model_path or candidate))
    base = Path(model_path).resolve().parent
    stats = base / "foundation_stats.safetensors"
    if not stats.is_file() and (base / "foundation_stats.pt").is_file():
        stats = base / "foundation_stats.pt"
    paths = {
        "weights": Path(model_path).resolve(),
        "foundation_stats": stats,
        "cradio_dir": base / "foundations" / "cradio" / "C-RADIOv4-SO400M",
        "moge_checkpoint": base / "foundations" / "moge" / "model.pt",
        "rvm_ckpt": base / "foundations" / "rvm" / _RVM_NAME,
    }
    labels = {
        "foundation_stats": "基础模型统计 foundation_stats.safetensors",
        "cradio_dir": "C-RADIO 基础模型目录 foundations/cradio/"
                      "C-RADIOv4-SO400M",
        "moge_checkpoint": "MoGe 基础模型 foundations/moge/model.pt",
        "rvm_ckpt": "RVM 基础模型 foundations/rvm/" + _RVM_NAME,
    }
    missing = ["%s（%s）" % (labels[k], paths[k])
               for k in labels if not paths[k].exists()]
    if missing:
        raise RuntimeError(
            "CorridorKey 2.0 权重不全，缺：\n  " + "\n  ".join(missing)
            + "\n2.0 是主权重 + C-RADIO/MoGe/RVM 三个基础模型一起跑的，"
              "缺一不可；把 models/CorridorKey2.0 补齐再试。")
    return paths


def _check_vendor():
    needed = [
        _VENDOR_DIR / "corridorkey" / "runtime.py",
        _VENDOR_DIR / "third_party" / "MoGe" / "moge" / "model" / "v2.py",
        _VENDOR_DIR / "third_party" / "MoGe" / "utils3d" / "__init__.py",
    ]
    missing = [str(p) for p in needed if not p.is_file()]
    if missing:
        raise RuntimeError(
            "CorridorKey 2.0 官方推理代码没装好（vendored 代码缺失）：\n  "
            + "\n  ".join(missing)
            + "\n官方代码应 vendored 在 modules/modelzoo/ck2_vendor/"
              "（corridorkey 包 + third_party/MoGe），补齐模块文件再试。")


def _load_despeckle():
    """复用 modules/corridorkey/corridorkey_post 的去小岛口径。

    按文件路径加载，不依赖包结构；加载不到返回 None，writer 里
    退到 OpenCV 连通域（面积阈值同口径，安全区用膨胀+高斯近似）。
    """
    post_path = (Path(__file__).resolve().parent.parent
                 / "corridorkey" / "corridorkey_post.py")
    if not post_path.is_file():
        return None
    try:
        spec = importlib.util.spec_from_file_location(
            "_mattebox_corridorkey_post", str(post_path))
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module.clean_matte_with_warning
    except Exception:
        return None


def _despeckle_fallback(alpha, area_threshold):
    """无 corridorkey_post 时的 OpenCV 版去小岛，返回 (alpha, 警告)。"""
    import cv2
    import numpy as np
    if area_threshold <= 1:
        return alpha, ""
    binary = (alpha > 0.5).astype(np.uint8)
    if not binary.any():
        return alpha, ""
    count, labels, stats, _ = cv2.connectedComponentsWithStats(
        binary, connectivity=8)
    keep = [i for i in range(1, count)
            if stats[i, cv2.CC_STAT_AREA] >= area_threshold]
    if len(keep) == count - 1:
        return alpha, ""
    if not keep:
        biggest = int(stats[1:, cv2.CC_STAT_AREA].max()) if count > 1 else 0
        return np.zeros_like(alpha), (
            "去小岛把整幅主体都清掉了：这帧最大的连通块只有 %d 像素，"
            "小于去小岛面积阈值 %d，alpha 已全透明。把去小岛面积调小"
            "（或关掉自动去小岛）再跑。" % (biggest, area_threshold))
    keep_mask = np.isin(labels, keep).astype(np.float32)
    zone = cv2.dilate(keep_mask, np.ones((51, 51), np.uint8))
    zone = cv2.GaussianBlur(zone, (11, 11), 0)
    return alpha * np.clip(zone, 0.0, 1.0), ""


def _despill_green(rgb, strength):
    """亮度保持式去绿溢：官方 _despill_average_srgb 同款公式。

    rgb: HxWx3 float 0-1（sRGB）。绿超出红蓝平均的部分削掉，
    能量对半分给红蓝，总亮度不变；strength 0=不动，1=全去。
    """
    import numpy as np
    if strength <= 0.0:
        return rgb
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    spill = np.maximum(g - (r + b) * 0.5, 0.0)
    full = np.stack([r + spill * 0.5, g - spill, b + spill * 0.5], axis=-1)
    if strength >= 1.0:
        return full
    return rgb * (1.0 - strength) + full * strength


class _PngSequenceWriter:
    """顶替官方 ThreadedVideoWriter：uint16 BGR 批次逐帧写 PNG。

    官方按输出名拼路径（<clip>_alpha.mp4 / <clip>_fg.mp4）传进来，
    这里只从文件名认是哪一路，实际写到 out_dir 的
    fg_%04d.png / alpha_%04d.png。同步写盘（stage2 逐帧产出，
    PNG 压缩 level=1 不堵推理），release 时校验帧数。
    """

    def __init__(self, path, fps, size, cfg, *, channels=3, color_trc=None,
                 state, total):
        stem = os.path.splitext(os.path.basename(str(path)))[0].lower()
        if stem.endswith("_alpha"):
            self.kind = "alpha"
        elif stem.endswith("_fg"):
            self.kind = "fg"
        else:
            raise RuntimeError("CorridorKey 2.0 内部输出名认不出来：%s" % path)
        self.state = state
        self.total = total
        self.index = 0

    def write(self, frame):
        self.write_many(frame[None])

    def write_many(self, frames):
        import numpy as np
        from PIL import Image
        arr = np.asarray(frames)
        if arr.ndim != 4 or arr.shape[-1] != 3 or arr.dtype != np.uint16:
            raise RuntimeError(
                "CorridorKey 2.0 内部帧格式不对：期望 NHWC uint16 BGR，"
                "收到 shape=%s dtype=%s" % (arr.shape, arr.dtype))
        for frame in arr:
            i = self.index
            if i >= self.total:
                raise RuntimeError(
                    "CorridorKey 2.0 输出帧数超过素材帧数 %d，内部状态错乱，"
                    "重启软件再试。" % self.total)
            if self.kind == "alpha":
                # 官方 alpha 是灰度扩成 BGR 三通道，取任一通道转 8 位。
                alpha = frame[..., 0].astype(np.float32) / 65535.0
                if self.state["auto_despeckle"]:
                    clean = self.state["clean_matte"]
                    if clean is not None:
                        alpha, warning = clean(
                            alpha, self.state["despeckle_size"])
                    else:
                        alpha, warning = _despeckle_fallback(
                            alpha, self.state["despeckle_size"])
                    if warning:
                        note = "第 %d 帧：%s" % (i, warning)
                        if note not in self.state["warnings"]:
                            self.state["warnings"].append(note)
                out = np.clip(np.round(alpha * 255.0), 0, 255).astype(np.uint8)
                dest = os.path.join(self.state["out_dir"],
                                    "alpha_%04d.png" % i)
                Image.fromarray(out).save(dest, compress_level=1)
                self.state["alpha"][i] = dest
            else:
                # BGR -> RGB float，despill 后转 8 位 straight 前景。
                rgb = frame[..., ::-1].astype(np.float32) / 65535.0
                rgb = _despill_green(rgb, self.state["despill_strength"])
                out = np.clip(np.round(rgb * 255.0), 0, 255).astype(np.uint8)
                dest = os.path.join(self.state["out_dir"], "fg_%04d.png" % i)
                Image.fromarray(out).save(dest, compress_level=1)
                self.state["fg"][i] = dest
                _progress(i + 1, self.total)
            self.index += 1

    def release(self):
        # 不在这里抛帧数错误：官方在 finally 里 release，抛错会
        # 掩盖推理的原始错误。帧数由 run() 末尾统一校验。
        if self.index != self.total:
            print("corridorkey_v2: %s 写出 %d/%d 帧"
                  % (self.kind, self.index, self.total),
                  file=sys.stderr, flush=True)


def _stage_frames(files, dest_dir):
    """素材帧硬链接（跨盘退复制）到临时目录，按顺序 %06d 命名。

    官方 frame_paths 只认 *.exr/*.png/*.jpg/*.jpeg 且按文件名排序，
    %06d 前缀保证顺序与 image_files 一致（混合扩展名也不乱序）。
    """
    os.makedirs(dest_dir, exist_ok=True)
    for i, src in enumerate(files):
        ext = os.path.splitext(src)[1].lower()
        if ext not in _FRAME_EXTS:
            ext = ".png"  # 内容靠 cv2 嗅探，扩展名只为让官方 glob 到
        dest = os.path.join(dest_dir, "%06d%s" % (i, ext))
        try:
            os.link(src, dest)
        except OSError:
            shutil.copy2(src, dest)
    return dest_dir


def _stage_hint_frames(files, dest_dir):
    """hint 帧归一成 8 位灰度 PNG 再给官方 hint reader。

    官方 SequentialHintFrameDirWindowReader 对 3 通道图取 BGR 亮度：
    粗蒙版若存成 RGBA（前景在 alpha 通道、RGB 全黑）会被读成全黑
    hint。所以这里先按 MatteBox 既有口径取通道：RGBA/LA 且 alpha
    非全不透明取 alpha，否则取亮度；16 位按 /65535 缩放。
    """
    import numpy as np
    from PIL import Image
    os.makedirs(dest_dir, exist_ok=True)
    for i, src in enumerate(files):
        with Image.open(src) as img:
            if img.mode in ("RGBA", "LA"):
                rgba = np.asarray(img.convert("RGBA"))
                if int(rgba[..., 3].min()) < 255:
                    gray = rgba[..., 3]
                else:
                    gray = np.asarray(img.convert("L"))
            elif img.mode.startswith("I;16") or img.mode == "I":
                gray = np.clip(np.asarray(img, dtype=np.float32)
                               / 65535.0 * 255.0, 0, 255).astype(np.uint8)
            else:
                gray = np.asarray(img.convert("L"))
        Image.fromarray(gray).save(
            os.path.join(dest_dir, "%06d.png" % i), compress_level=1)
    return dest_dir


def _check_frame_sizes(image_files, mask_files):
    """逐帧验尺寸（只读文件头）：官方对尺寸不一的帧会静默拉伸，
    错配要在这里中文报清，别等抠完才发现变形。"""
    try:
        from PIL import Image
    except ImportError:
        return  # Pillow 没装下面统一报依赖
    size = None
    for i, path in enumerate(image_files):
        try:
            with Image.open(path) as img:
                frame_size = img.size
        except Exception as e:
            raise RuntimeError("第 %d 帧素材读不出来：%s（%s）\n"
                               "先重跑上游节点补齐再抠。" % (i, path, e))
        if size is None:
            size = frame_size
        elif frame_size != size:
            raise RuntimeError(
                "素材帧尺寸不一：第 0 帧 %dx%d，第 %d 帧 %dx%d。"
                "CorridorKey 2.0 是整段序列一起推理，先把序列尺寸统一再跑。"
                % (size[0], size[1], i, frame_size[0], frame_size[1]))
    for i, path in enumerate(mask_files):
        try:
            with Image.open(path) as img:
                mask_size = img.size
        except Exception as e:
            raise RuntimeError("第 %d 帧粗蒙版读不出来：%s（%s）"
                               % (i, path, e))
        if mask_size != size:
            raise RuntimeError(
                "第 %d 帧尺寸对不上：素材 %dx%d，粗蒙版 %dx%d。"
                % (i, size[0], size[1], mask_size[0], mask_size[1]))


def run(payload):
    """跑 CorridorKey 2.0，返回 {"fg": [...], "alpha": [...]}。

    失败抛 RuntimeError（中文说明缺什么、怎么修），不假装成功。
    """
    cfg_in = _validate_payload(payload)
    weight_paths = _resolve_weight_paths(payload)
    _check_vendor()
    image_files = cfg_in["image_files"]
    mask_files = cfg_in["mask_files"]
    out_dir = cfg_in["out_dir"]
    total = len(image_files)
    _check_frame_sizes(image_files, mask_files)
    try:
        import numpy  # noqa: F401 - 只验依赖
        import torch
        from PIL import Image  # noqa: F401
        import cv2  # noqa: F401
    except ImportError as e:
        raise RuntimeError(
            "CorridorKey 2.0 依赖没装好：%s\n需要 torch（CUDA 版）、"
            "torchvision、transformers、timm、numpy、opencv、"
            "safetensors、einops、scipy、pillow，装进 MatteBox 用的"
            "那个 Python 环境里再试。" % e)
    if not torch.cuda.is_available():
        raise RuntimeError(
            "CorridorKey 2.0 必须用 NVIDIA 显卡（CUDA）跑，这台机器没"
            "检测到可用 CUDA：检查显卡驱动和 torch 是否装的是 CUDA 版。")

    # vendor 路径置顶：corridorkey 包从 ck2_vendor 导入，MoGe 与
    # utils3d shim 从 third_party/MoGe 导入（官方
    # prepare_runtime_environment 也会加 MoGe 路径，这里提前加
    # 保证 import 顺序确定）。已导入的同名包若来自别处，宁可报错
    # 也不混用两套代码。
    for path in (str(_VENDOR_DIR / "third_party" / "MoGe"),
                 str(_VENDOR_DIR)):
        if path not in sys.path:
            sys.path.insert(0, path)
    loaded = sys.modules.get("corridorkey")
    if loaded is not None:
        loaded_file = getattr(loaded, "__file__", "") or ""
        if os.path.normcase(os.path.dirname(loaded_file)) != os.path.normcase(
                str(_VENDOR_DIR / "corridorkey")):
            raise RuntimeError(
                "corridorkey 包已被别处代码占用（%s），和 2.0 vendored "
                "代码冲突；重启软件再跑。" % loaded_file)
    os.environ.setdefault("HF_HUB_OFFLINE", "1")
    os.environ.setdefault("TRANSFORMERS_OFFLINE", "1")

    try:
        from corridorkey import runtime as ck_runtime
        from corridorkey.runtime import (InferenceConfig, RuntimePaths,
                                        load_model, run_inference)
        from corridorkey.video_io import WriterConfig
    except ImportError as e:
        raise RuntimeError(
            "CorridorKey 2.0 官方代码导入失败：%s\n多半是依赖版本对不上"
            "（transformers/timm/einops/scipy/huggingface-hub），"
            "按官方 requirements 核对 MatteBox 的 Python 环境。" % e)

    os.makedirs(out_dir, exist_ok=True)
    state = {
        "out_dir": out_dir,
        "despill_strength": cfg_in["despill_strength"],
        "auto_despeckle": cfg_in["auto_despeckle"],
        "despeckle_size": cfg_in["despeckle_size"],
        "clean_matte": (_load_despeckle()
                        if cfg_in["auto_despeckle"] else None),
        "fg": [None] * total,
        "alpha": [None] * total,
        "warnings": [],
    }
    if cfg_in["auto_despeckle"] and state["clean_matte"] is None:
        print("corridorkey_v2: 没找到 modules/corridorkey/"
              "corridorkey_post.py，去小岛退到 OpenCV 连通域实现。",
              file=sys.stderr, flush=True)

    def writer_factory(path, fps, size, writer_cfg, channels=3,
                       color_trc=None):
        return _PngSequenceWriter(path, fps, size, writer_cfg,
                                  channels=channels, color_trc=color_trc,
                                  state=state, total=total)

    paths = RuntimePaths(
        package_root=_VENDOR_DIR,
        weights=weight_paths["weights"],
        foundation_stats=weight_paths["foundation_stats"],
        rvm_ckpt=weight_paths["rvm_ckpt"],
        moge_checkpoint=weight_paths["moge_checkpoint"],
        cradio_dir=weight_paths["cradio_dir"],
    )
    # auto_vram：官方按空闲显存自动选 hann 窗口/low_vram（16GB
    # 显存 1080p 会落到 low_vram 大窗口，低显存模式是精确的、
    # 不是降画质）。outputs 只要 alpha+fg 两路。
    infer_cfg = InferenceConfig(
        auto_vram=True,
        outputs={"alpha", "fg"},
        despill_strength=cfg_in["despill_strength"],
        hint_quality=cfg_in["hint_quality"],
        frame_dir_fps=24.0,
    )

    _progress(0, total)
    model = None
    original_writer = ck_runtime.ThreadedVideoWriter
    try:
        # Python 3.10 的 TemporaryDirectory 没有 ignore_errors 参数
        with tempfile.TemporaryDirectory(prefix="mattebox_ck2_") as tmp:
            frames_dir = _stage_frames(
                image_files, os.path.join(tmp, "input_frames"))
            infer_cfg.temp_dir = Path(tmp) / "official_tmp"
            # 官方 output_dir 只作 settings 日志落点（视频路径被
            # writer 接管），指向临时目录免得污染 out_dir。
            official_out = os.path.join(tmp, "official_out")
            initial_hint_path = None
            hint_video_path = None
            if len(mask_files) == 1 and total > 1:
                hint_dir = _stage_hint_frames(
                    mask_files, os.path.join(tmp, "hint_first"))
                initial_hint_path = os.path.join(hint_dir, "000000.png")
            elif mask_files:
                hint_video_path = _stage_hint_frames(
                    mask_files, os.path.join(tmp, "hint_frames"))
            ck_runtime.ThreadedVideoWriter = writer_factory
            try:
                # 官方 print 全走 stdout，重定向到 stderr 保协议干净。
                with contextlib.redirect_stdout(sys.stderr):
                    model = load_model(paths, device="cuda")
                    run_inference(
                        model, frames_dir, official_out, infer_cfg,
                        WriterConfig(),
                        initial_hint_path=initial_hint_path,
                        hint_video_path=hint_video_path)
            finally:
                ck_runtime.ThreadedVideoWriter = original_writer
    except RuntimeError as e:
        message = str(e)
        if "out of memory" in message.lower():
            raise RuntimeError(
                "显存不够跑 CorridorKey 2.0：关掉占显存的软件/其他节点"
                "任务、重启 MatteBox 释放显存再试；素材分辨率越高越吃"
                "显存。原始错误：%s" % message[:500])
        # 我们自己抛的中文错误原样上抛，官方英文错误包一层中文。
        if any("\u4e00" <= ch <= "\u9fff" for ch in message):
            raise
        raise RuntimeError("CorridorKey 2.0 推理失败：%s" % message[:800])
    except Exception as e:
        raise RuntimeError("CorridorKey 2.0 推理失败：%s：%s"
                           % (type(e).__name__, str(e)[:800]))
    finally:
        if model is not None:
            del model
        try:
            torch.cuda.empty_cache()
        except Exception:
            pass

    if any(p is None for p in state["fg"] + state["alpha"]):
        raise RuntimeError(
            "CorridorKey 2.0 没写满 %d 帧 fg/alpha 就结束了，推理中途"
            "断了；看 stderr 日志定位，重启软件再试。" % total)
    result = {"fg": state["fg"], "alpha": state["alpha"]}
    if state["warnings"]:
        result["warning"] = " ".join(state["warnings"])
    return result

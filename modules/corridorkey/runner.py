# -*- coding: utf-8 -*-
"""CorridorKey 抠像模块 runner：桥的子进程。

输入（stdin 一行 JSON）：
  {"image_pattern": ".../frame_%04d.png",
   "mask_pattern": ".../mask_%04d.png",
   "image_files": [...], "mask_files": [...],   # 桥切好序列时给这个
   "model_path": ".../CorridorKey_v1.0.safetensors",
   "screen_channel": 1,          # 1=绿幕模型，2=蓝幕模型（桥按模型给）
   "despill_strength": 0.5, "auto_despeckle": true,
   "despeckle_size": 400, "image_size": 2048,
   "input_is_linear": false, "out_dir": "..."}
输出（stdout 最后一行 JSON）：
  {"ok": true, "fg": [".../fg_0000.png", ...],
   "alpha": [".../alpha_0000.png", ...]}
逐帧进度走 stderr：PROGRESS <已跑> <总数> corridorkey。

语义（和官方原始输出不同，参数要真实生效）：fg 写已按
despill_strength 去溢色的 straight 前景（sRGB），alpha 写已
despeckle 清理的 Alpha（线性）。素材按 sRGB/Rec709 色域读，
input_is_linear 打开时按线性光读（先在线性空间缩放再转 sRGB
喂模型，官方同款）；粗蒙版是 AlphaHint，粗糙即可。

推理是官方固定正方形：拉伸到 image_size×image_size 跑，
再缩放回原尺寸（无 tile）。依赖没装/权重下错下坏都中文
报错，绝不假装跑成功。CorridorKey 署名与许可证见
LICENSE-CorridorKey.md。
"""
from __future__ import annotations

import glob
import json
import os
import re
import sys

# stdio 钉 UTF-8：Windows 默认 cp936 时中文 NDJSON 请求会崩桥/
# 乱码（桥协议是 UTF-8）。入口处 reconfigure，不靠环境变量。
for _stream in (sys.stdin, sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

IMAGENET_MEAN = (0.485, 0.456, 0.406)
IMAGENET_STD = (0.229, 0.224, 0.225)


def fail(message):
    print(message, file=sys.stderr)
    sys.exit(1)


def _expand(pattern):
    """%04d 通配符展开成按帧号排序的文件列表（只认纯数字帧号）。"""
    if not pattern or "%" not in pattern:
        return [pattern] if pattern and os.path.isfile(pattern) else []
    directory, name = os.path.split(pattern)
    glob_pattern = os.path.join(
        glob.escape(directory), re.sub(r"%\d*d", "*", name))
    name_re = re.compile(
        "^" + re.sub(r"%\d*d", lambda m: r"(\d+)", re.escape(name)) + "$")
    files = [p for p in glob.glob(glob_pattern)
             if name_re.match(os.path.basename(p))]
    files.sort(key=lambda p: (
        int(name_re.match(os.path.basename(p)).group(1)), p))
    return files


def _check_params(payload):
    """参数先校验（加载模型之前），错了中文报清，不静默改值。"""
    for key in ("model_path", "image_pattern", "mask_pattern", "out_dir"):
        value = payload.get(key)
        if value is not None and not isinstance(value, str):
            fail("%s 必须是文字路径，收到的是：%r" % (key, value))
    despill = payload.get("despill_strength", 0.5)
    if isinstance(despill, bool):
        fail("despill_strength 不能是布尔值，收到的是：%r" % (despill,))
    try:
        despill = float(despill)
    except (TypeError, ValueError, OverflowError):
        fail("despill_strength 不是数字：%r" % (payload.get("despill_strength"),))
    if despill != despill or abs(despill) == float("inf") \
            or not 0.0 <= despill <= 1.0:
        fail("去溢色强度只能在 0 到 1 之间，收到的是：%s" % despill)
    despeckle_size = payload.get("despeckle_size", 400)
    if isinstance(despeckle_size, bool) \
            or (isinstance(despeckle_size, float)
                and not despeckle_size.is_integer()):
        fail("despeckle_size 必须是整数，收到的是：%r" % (despeckle_size,))
    try:
        despeckle_size = int(despeckle_size)
    except (TypeError, ValueError, OverflowError):
        fail("despeckle_size 不是数字：%r" % (payload.get("despeckle_size"),))
    if not 0 <= despeckle_size <= 1000000:
        fail("去小岛面积只能在 0 到 1000000 之间，收到的是：%d"
             % despeckle_size)
    image_size = payload.get("image_size", 2048)
    if isinstance(image_size, str) and image_size.strip().isdigit():
        image_size = int(image_size.strip())
    if isinstance(image_size, bool) or image_size not in (512, 1024, 2048):
        fail("推理尺寸（image_size）只能是 512、1024、2048，收到的是：%r"
             % (payload.get("image_size"),))
    screen_channel = payload.get("screen_channel", 1)
    if screen_channel not in (1, 2):
        fail("screen_channel 只能是 1（绿幕）或 2（蓝幕），收到的是：%r"
             % (screen_channel,))
    for key in ("auto_despeckle", "input_is_linear",
                "linearize_output", "original_passthrough"):
        value = payload.get(key)
        if value is not None and not isinstance(value, bool):
            fail("%s 必须是开/关（true/false），收到的是：%r" % (key, value))
    output_mode = payload.get("output_mode", "straight")
    if output_mode not in ("straight", "premultiplied", "matte",
                           "original"):
        fail("前景输出方式（output_mode）只能是 straight/premultiplied/"
             "matte/original，收到的是：%r" % (output_mode,))
    return {
        "despill_strength": despill,
        "despeckle_size": despeckle_size,
        "image_size": int(image_size),
        "screen_channel": int(screen_channel),
        "auto_despeckle": payload.get("auto_despeckle", True),
        "input_is_linear": payload.get("input_is_linear", False),
        "output_mode": output_mode,
        "linearize_output": payload.get("linearize_output", False),
        "original_passthrough": payload.get(
            "original_passthrough", False),
    }


def _frame_files(payload):
    """两路帧列表：桥给了 image_files/mask_files 就用它（已切好
    时间线范围），没给就按 pattern 展开。帧数/尺寸不一致报错。"""
    image_files = payload.get("image_files")
    mask_files = payload.get("mask_files")
    if image_files is None:
        image_files = _expand(payload.get("image_pattern", ""))
    if mask_files is None:
        mask_files = _expand(payload.get("mask_pattern", ""))
    for label, files in (("素材", image_files), ("粗蒙版", mask_files)):
        if not isinstance(files, list) or not files \
                or not all(isinstance(f, str) for f in files):
            fail("%s序列一帧都没有：检查上游节点跑完没有，"
                 "image_pattern/mask_pattern 对不对。" % label)
        for path in files:
            if not os.path.isfile(path):
                fail("%s帧文件不存在：%s\n先重跑上游节点补齐再抠。"
                     % (label, path))
    if len(image_files) != len(mask_files):
        fail("素材 %d 帧、粗蒙版 %d 帧，帧数对不上，不能逐帧配对抠像。"
             % (len(image_files), len(mask_files)))
    return image_files, mask_files


def _load_frame(image_path, mask_path, index):
    """读一帧素材 + 粗蒙版，返回 (HxWx3 float, HxW float, (w, h))。

    粗蒙版取法：RGBA/LA 且 alpha 不是全不透明时取 alpha 通道，
    否则取亮度（粗选 mask 是白前景黑背景的灰度/彩色图）。
    """
    import numpy as np
    from PIL import Image
    try:
        with Image.open(image_path) as img:
            size = img.size
            image = np.asarray(img.convert("RGB"), dtype=np.float32) / 255.0
        with Image.open(mask_path) as img:
            if img.size != size:
                fail("第 %d 帧尺寸对不上：素材 %dx%d，粗蒙版 %dx%d。"
                     % (index, size[0], size[1], img.size[0], img.size[1]))
            if img.mode in ("RGBA", "LA"):
                rgba = np.asarray(img.convert("RGBA"))
                if int(rgba[..., 3].min()) < 255:
                    hint = rgba[..., 3].astype(np.float32) / 255.0
                else:
                    hint = np.asarray(
                        img.convert("L"), dtype=np.float32) / 255.0
            elif img.mode.startswith("I;16") or img.mode == "I":
                hint = np.clip(
                    np.asarray(img, dtype=np.float32) / 65535.0, 0, 1)
            else:
                hint = np.asarray(
                    img.convert("L"), dtype=np.float32) / 255.0
    except SystemExit:
        raise
    except Exception as e:  # noqa: BLE001 - 读不出要讲清哪帧
        fail("第 %d 帧读不出来（素材 %s / 粗蒙版 %s）：%s"
             % (index, image_path, mask_path, e))
    return image, np.clip(hint, 0.0, 1.0), size


def _resize_float(array, size, resample):
    """float 数组按 (w, h) 缩放：走 Pillow 的 F 模式逐通道。"""
    import numpy as np
    from PIL import Image
    if array.ndim == 2:
        img = Image.fromarray(array.astype(np.float32), mode="F")
        return np.asarray(img.resize(size, resample), dtype=np.float32)
    channels = [
        np.asarray(
            Image.fromarray(array[..., c].astype(np.float32), mode="F")
            .resize(size, resample), dtype=np.float32)
        for c in range(array.shape[2])]
    return np.stack(channels, axis=-1)


def _load_model(model_path, image_size):
    """建模型 + 严格加载权重。下错/下坏/键对不上都明确报错，
    不像官方那样 strict=False 只打警告继续跑（跑出来是随机
    权重的结果，比报错还坑）。位置嵌入尺寸不同时按官方做法
    双三次插值到当前推理尺寸，再严格校验其余全部键。"""
    import math

    import torch
    import torch.nn.functional as F
    from corridorkey_model import build_greenformer

    device = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    try:
        model = build_greenformer(image_size)
    except Exception as e:  # noqa: BLE001 - timm 版本对不上等
        fail("CorridorKey 模型建不起来：%s\n"
             "多半是 timm 版本不对：按 modules/corridorkey/"
             "requirements.txt 装 timm==1.0.26 再试。" % e)
    try:
        if model_path.endswith(".safetensors"):
            from safetensors.torch import load_file
            state = load_file(model_path)
        else:
            checkpoint = torch.load(
                model_path, map_location="cpu", weights_only=True)
            state = checkpoint.get("state_dict", checkpoint) \
                if isinstance(checkpoint, dict) else checkpoint
    except Exception as e:  # noqa: BLE001 - 坏权重讲清怎么修
        fail("CorridorKey 权重读不出来：%s\n%s\n"
             "文件多半下坏了或下错了：删掉它，在模型管理里重新"
             "下载绿幕/蓝幕模型（约399MB）再试。" % (model_path, e))
    if not isinstance(state, dict) or not state:
        fail("CorridorKey 权重里没有参数：%s\n删掉它，在模型管理里"
             "重新下载再试。" % model_path)
    model_state = model.state_dict()
    cleaned = {}
    for key, value in state.items():
        if key.startswith("_orig_mod."):
            key = key[len("_orig_mod."):]
        if "pos_embed" in key and key in model_state \
                and hasattr(value, "shape") \
                and value.shape != model_state[key].shape:
            # 位置嵌入是方形网格：插值到当前推理尺寸的网格。
            try:
                src = int(math.sqrt(value.shape[1]))
                dst = int(math.sqrt(model_state[key].shape[1]))
                channels = value.shape[2]
                grid = value.permute(0, 2, 1).view(1, channels, src, src)
                grid = F.interpolate(
                    grid.float(), size=(dst, dst), mode="bicubic",
                    align_corners=False)
                value = grid.flatten(2).transpose(1, 2).to(value.dtype)
            except Exception as e:  # noqa: BLE001
                fail("CorridorKey 权重位置嵌入对不上（%s）：%s\n"
                     "权重可能不是官方绿/蓝幕模型，删掉重新下载。"
                     % (key, e))
        cleaned[key] = value
    try:
        model.load_state_dict(cleaned, strict=True)
    except Exception as e:  # noqa: BLE001 - 严格校验失败讲清
        fail("CorridorKey 权重和模型对不上（下错/下坏/版本不对）：\n%s\n"
             "删掉 %s，在模型管理里重新下载官方绿幕/蓝幕模型再试；"
             "不要拿别的模型的权重改名顶替。"
             % (str(e)[:800], model_path))
    model = model.to(device)
    model.eval()
    return model, device


def main():
    try:
        payload = json.load(sys.stdin)
    except ValueError:
        fail("输入不是合法 JSON。")
    if not isinstance(payload, dict):
        fail("输入必须是一个 JSON 对象，收到的是：%s"
             % type(payload).__name__)
    params = _check_params(payload)
    model_path = payload.get("model_path", "")
    if not model_path or not os.path.isfile(model_path):
        fail("CorridorKey 权重不存在：%s\n去模型管理里下载绿幕/蓝幕"
             "模型（约399MB，按幕布颜色选一个）再试。" % model_path)
    out_dir = payload.get("out_dir", "")
    if not out_dir:
        fail("没给输出目录（out_dir）。")
    if os.path.exists(out_dir) and not os.path.isdir(out_dir):
        fail("输出目录（out_dir）指向的是一个文件，不是文件夹：%s\n"
             "换一个文件夹再跑。" % out_dir)
    image_files, mask_files = _frame_files(payload)
    # 输出=源目录且输入名正好 fg_/alpha_ 时，写出会覆盖输入帧：
    # 加载模型之前就中文拒绝，绝不边读边毁输入。
    _inputs = {os.path.normcase(os.path.realpath(f))
               for f in image_files + mask_files}
    for _i in range(len(image_files)):
        for _name in ("fg_%04d.png" % _i, "alpha_%04d.png" % _i):
            _dest = os.path.join(out_dir, _name)
            if os.path.normcase(os.path.realpath(_dest)) in _inputs:
                fail("输出会覆盖输入帧：%s\n输出目录和素材/粗蒙版在"
                     "同一个文件夹、文件名又撞上（fg_/alpha_），"
                     "换一个输出目录再跑。" % _dest)
    # 先逐帧验尺寸再加载模型：尺寸错配别等模型加载完才报。
    # 只读文件头尺寸，不整帧解码（长序列别白读一遍）。
    try:
        from PIL import Image as _PilImage
        for i, (img_path, mask_path) in enumerate(
                zip(image_files, mask_files)):
            with _PilImage.open(img_path) as _img:
                img_size = _img.size
            with _PilImage.open(mask_path) as _mask:
                mask_size = _mask.size
            if img_size != mask_size:
                fail("第 %d 帧尺寸对不上：素材 %dx%d，粗蒙版 %dx%d。"
                     % (i, img_size[0], img_size[1],
                        mask_size[0], mask_size[1]))
    except SystemExit:
        raise
    except ImportError:
        pass  # Pillow 没装下面统一报依赖
    except Exception as e:  # noqa: BLE001
        fail("帧文件读不出来：%s\n先重跑上游节点补齐再抠。" % e)
    try:
        import numpy as np
        import torch
        from PIL import Image
        import timm  # noqa: F401 - 只验装没装，建模时再用
        import safetensors  # noqa: F401
    except ImportError as e:
        fail("CorridorKey 依赖没装好：%s\n"
             "装法：pip install -r modules/corridorkey/requirements.txt"
             "（torch 2.8 + CUDA 12.8、timm==1.0.26、safetensors、"
             "numpy、Pillow）。装进 MatteBox 用的"
             "那个 Python 环境里再试。" % e)
    from corridorkey_post import (clean_matte_with_warning, despill,
                                 linear_to_srgb)

    model, device = _load_model(model_path, params["image_size"])
    os.makedirs(out_dir, exist_ok=True)
    mean = torch.tensor(IMAGENET_MEAN, device=device).view(1, 3, 1, 1)
    std = torch.tensor(IMAGENET_STD, device=device).view(1, 3, 1, 1)
    size = params["image_size"]
    total = len(image_files)
    fg_files = []
    alpha_files = []
    warnings = []
    print("PROGRESS 0 %d corridorkey" % total, file=sys.stderr, flush=True)
    for i, (img_path, mask_path) in enumerate(
            zip(image_files, mask_files)):
        image, hint, (width, height) = _load_frame(img_path, mask_path, i)
        # 固定正方形推理：拉伸到 size×size（官方同款，无 tile）。
        # 线性输入先在线性空间缩放，再转 sRGB 喂模型。
        square = _resize_float(image, (size, size), Image.BILINEAR)
        if params["input_is_linear"]:
            square = linear_to_srgb(square).astype(np.float32)
        hint_square = _resize_float(hint, (size, size), Image.BILINEAR)
        tensor = torch.from_numpy(
            np.ascontiguousarray(square.transpose(2, 0, 1))
        ).unsqueeze(0).to(device)
        tensor = (tensor - mean) / std
        hint_tensor = torch.from_numpy(
            np.ascontiguousarray(hint_square)
        ).view(1, 1, size, size).to(device)
        inp = torch.cat([tensor, hint_tensor], dim=1)
        try:
            with torch.inference_mode():
                with torch.autocast(
                        device_type=device.type, dtype=torch.float16,
                        enabled=device.type == "cuda"):
                    prediction = model(inp)
        except RuntimeError as e:
            if "out of memory" in str(e).lower():
                fail("显存不够跑 CorridorKey（推理尺寸 %d）："
                     "把推理尺寸降到 1024 或 512 再试，画质略降、"
                     "显存省很多。原始错误：%s" % (size, e))
            fail("CorridorKey 推理失败（第 %d 帧）：%s" % (i, e))
        alpha = prediction["alpha"][0, 0].float().cpu().numpy()
        fg = prediction["fg"][0].float().cpu().numpy().transpose(1, 2, 0)
        del inp, tensor, hint_tensor, prediction
        # 缩放回原尺寸（Lanczos，官方 OpenCV 路径同款），再后处理：
        # fg 去溢色、alpha 去小岛，最后 clip 写 8 位 PNG。
        alpha = _resize_float(alpha, (width, height), Image.LANCZOS)
        fg = _resize_float(fg, (width, height), Image.LANCZOS)
        fg = despill(np.clip(fg, 0.0, 1.0), params["despill_strength"],
                     params["screen_channel"])
        alpha = np.clip(alpha, 0.0, 1.0)
        if params["auto_despeckle"]:
            alpha, _warn = clean_matte_with_warning(
                alpha, params["despeckle_size"])
            if _warn and _warn not in warnings:
                warnings.append("第 %d 帧：%s" % (i, _warn))
        # 2026-12-23 输出参数：原图直通 -> 输出方式 -> 线性化。
        # 默认 straight+关+关时与补全前逐像素一致。
        if params["original_passthrough"]:
            fg = np.where((alpha > 0.95)[..., None], image, fg)
        if params["output_mode"] == "premultiplied":
            fg = fg * alpha[..., None]
        elif params["output_mode"] == "matte":
            fg = np.repeat(alpha[..., None], 3, axis=-1)
        elif params["output_mode"] == "original":
            fg = image
        if params["linearize_output"]:
            _x = np.clip(fg, 0.0, 1.0)
            fg = np.where(_x <= 0.04045, _x / 12.92,
                          np.power((_x + 0.055) / 1.055, 2.4))
        fg_path = os.path.join(out_dir, "fg_%04d.png" % i)
        alpha_path = os.path.join(out_dir, "alpha_%04d.png" % i)
        Image.fromarray(
            np.clip(np.round(fg * 255.0), 0, 255).astype(np.uint8)
        ).save(fg_path, compress_level=1)
        Image.fromarray(
            np.clip(np.round(alpha * 255.0), 0, 255).astype(np.uint8)
        ).save(alpha_path, compress_level=1)
        fg_files.append(fg_path)
        alpha_files.append(alpha_path)
        print("PROGRESS %d %d corridorkey" % (i + 1, total),
              file=sys.stderr, flush=True)
    result = {"ok": True, "fg": fg_files, "alpha": alpha_files}
    if warnings:
        # 去小岛整幅清掉等警告必须回传界面可见，不能只留在日志里。
        result["warning"] = " ".join(warnings)
    print(json.dumps(result, ensure_ascii=False))


if __name__ == "__main__":
    main()

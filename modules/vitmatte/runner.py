# -*- coding: utf-8 -*-
"""精修模块（ViTMatte）runner：桥的子进程，只对关键帧用，不要全片跑。

输入（stdin 一行 JSON）：
  {"image": "关键帧图片", "mask": "粗 mask PNG",
   "model_path": "...", "threshold": 0.5,
   "core_erode": 10, "outer_dilate": 10, "out": ".../alpha.png"}
输出（stdout 最后一行 JSON）：
  {"ok": true, "alpha": ".../alpha.png", "trimap_band": 20}
trimap 做法：白=一定前景（mask 腐蚀 core_erode），黑=一定背景
（mask 膨胀 outer_dilate 之外），灰=不确定带，ViTMatte 只算灰带。
依赖：transformers（hustvl/vitmatte-small-composition-1k 或 base）。
没装就报清楚缺什么，不假装跑成功。
"""
from __future__ import annotations

import json
import os
import sys

# stdio 钉 UTF-8：Windows 默认 cp936 时中文 NDJSON 请求会崩桥/
# 乱码（桥协议是 UTF-8）。入口处 reconfigure，不靠环境变量。
for _stream in (sys.stdin, sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "..", "bridge"))


def fail(message):
    print(message, file=sys.stderr)
    sys.exit(1)


def main():
    try:
        payload = json.load(sys.stdin)
    except ValueError:
        fail("输入不是合法 JSON。")
    if not isinstance(payload, dict):
        fail("输入必须是一个 JSON 对象，收到的是：%s" % type(payload).__name__)
    for _k in ('model_path', 'image', 'mask', 'out', 'trimap_overlay'):
        if payload.get(_k) is not None and not isinstance(payload.get(_k), str):
            fail("%s 必须是文字路径，收到的是：%r" % (_k, payload.get(_k)))
    model_path = payload.get("model_path", "")
    if not os.path.isfile(model_path) and not os.path.isdir(model_path):
        fail("ViTMatte 权重不存在：%s\n去模型管理里下载对应模型再试。" % model_path)
    image = payload.get("image", "")
    mask = payload.get("mask", "")
    if not os.path.isfile(image) or not os.path.isfile(mask):
        fail("找不到关键帧图片或粗 mask：image=%s mask=%s" % (image, mask))
    out = payload.get("out", "")
    if not out:
        fail("没给输出路径（out）。")
    # 参数校验和 out 目录检查放推理之前：以前是跑完模型才发现没给 out，
    # 白白烧一次推理。out 的父目录现在就建好，建不出来（比如磁盘满了、
    # 路径不对）也在这里就报，不等到最后。
    for _k, _d in (("core_erode", 10), ("outer_dilate", 10),
                   ("despill_strength", 50), ("feather", 0),
                   ("blur_radius", 0), ("shrink_expand", 0)):
        _v = payload.get(_k, _d)
        if isinstance(_v, bool) or (isinstance(_v, float) and not _v.is_integer()):
            fail("%s 必须是整数，收到的是：%r" % (_k, _v))
    if isinstance(payload.get("threshold"), bool):
        fail("threshold 不能是布尔值。")
    try:
        threshold = float(payload.get("threshold", 0.5))
        core_erode = int(payload.get("core_erode", 10))
        outer_dilate = int(payload.get("outer_dilate", 10))
        despill_strength = int(payload.get("despill_strength", 50))
        feather = int(payload.get("feather", 0))
        blur_radius = int(payload.get("blur_radius", 0))
        shrink_expand = int(payload.get("shrink_expand", 0))
    except (TypeError, ValueError):
        fail("threshold / core_erode / outer_dilate / despill_strength / "
             "feather / blur_radius / shrink_expand 里有不是数字的。")
    if not 0.0 <= threshold <= 1.0:
        fail("trimap 阈值只能在 0 到 1 之间，收到的是：%s" % threshold)
    if not (0 <= core_erode <= 64 and 0 <= outer_dilate <= 64
            and 0 <= feather <= 64 and 0 <= blur_radius <= 64):
        fail("core_erode / outer_dilate / feather / blur_radius "
             "只能在 0 到 64 之间。")
    if not 0 <= despill_strength <= 100:
        fail("去溢色强度只能在 0 到 100 之间，收到的是：%d" % despill_strength)
    if not -64 <= shrink_expand <= 64:
        fail("收缩/扩张只能在 -64 到 64 之间，收到的是：%d" % shrink_expand)
    try:
        os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    except OSError as e:
        fail("建不出输出目录：%s\n%s" % (os.path.dirname(out), e))
    from trimap import apply_overlay, make_trimap, trimap_band_width
    try:
        import numpy as np
        from PIL import Image
        import torch
        from transformers import VitMatteImageProcessor, VitMatteForImageMatting
    except ImportError as e:
        fail("ViTMatte 没装好：%s\n装法：pip install transformers torch Pillow，"
             "再把 ViTMatte 装进 modules/vitmatte/ 的环境里。" % e)
    with Image.open(image) as _img:
        img = _img.convert("RGB")
    with Image.open(mask) as _mask_img:
        if _mask_img.size != img.size:
            fail("粗 mask 是 %dx%d，关键帧是 %dx%d，尺寸对不上，"
                 "trimap 会错位。检查 mask 是不是这帧的。"
                 % (_mask_img.size[0], _mask_img.size[1],
                    img.size[0], img.size[1]))
        mask_arr = np.asarray(_mask_img.convert("L"))
    trimap = make_trimap(mask_arr, threshold=threshold,
                         core_erode=core_erode, outer_dilate=outer_dilate)
    # 画笔画过的遮罩（trimap_overlay_%04d.png，白=前景、黑=背景、
    # 灰=未知带、透明=没画过）：有就叠到 trimap 上，画笔的判断优先于
    # 自动腐蚀/膨胀；没有（没画过）就按原样走。
    overlay_path = payload.get("trimap_overlay", "")
    if overlay_path:
        if not os.path.isfile(overlay_path):
            fail("画笔遮罩文件找不到：%s" % overlay_path)
        with Image.open(overlay_path) as _overlay_img:
            overlay_arr = np.asarray(_overlay_img.convert("RGBA"))
        try:
            trimap = apply_overlay(trimap, overlay_arr)
        except ValueError as e:
            fail(str(e))
    processor, model = _load_model(model_path)
    device = "cuda" if torch.cuda.is_available() else "cpu"
    model.to(device)
    inputs = processor(images=img, trimaps=Image.fromarray(trimap),
                       return_tensors="pt").to(device)
    with torch.no_grad():
        alpha = model(**inputs).alphas[0, 0].cpu().numpy()
    h, w = img.size[1], img.size[0]
    if alpha.shape[0] < h or alpha.shape[1] < w:
        fail("模型输出的 alpha 是 %dx%d，比关键帧 %dx%d 还小，"
             "精修结果不可信，检查关键帧/mask 后重跑。"
             % (alpha.shape[1], alpha.shape[0], w, h))
    alpha = alpha[:h, :w]
    # 模型输出的 alpha 理论上在 [0,1]，但浮点误差/异常值可能越界：
    # 不 clip 直接 *255 转 uint8 会溢出回绕（比如 1.01 变成 2），边缘全错。
    if not np.all(np.isfinite(alpha)):
        fail("模型输出的 alpha 里有 NaN/无穷大，精修结果不可信，"
             "检查关键帧/mask 后重跑。")
    alpha = np.clip(alpha, 0.0, 1.0)
    alpha = _post_process(alpha, feather=feather, blur_radius=blur_radius,
                          shrink_expand=shrink_expand)
    # 四舍五入量化：以前截断，alpha=0.999 存成 254、0.5 存成
    # 127，整幅系统性偏暗一档（第2轮数值核对）。
    Image.fromarray(
        np.clip(np.round(alpha * 255), 0, 255).astype(np.uint8)).save(out, compress_level=1)
    result = {
        "ok": True, "alpha": out,
        "trimap_band": trimap_band_width(core_erode, outer_dilate)}
    if payload.get("despill", False):
        # 去溢色改的是前景 RGB，不是 alpha：单独写一张去溢色后的关键帧，
        # 和 alpha 放一起，界面可以对照看。只改 RGB 不写文件等于没做。
        despilled_path = _despill_image(img, alpha, despill_strength, out)
        result["despilled_image"] = despilled_path
    print(json.dumps(result, ensure_ascii=False))


def _despill_image(img, alpha, strength_percent, alpha_out_path):
    """半透明区（0 < alpha < 1）压绿边，写到 alpha 旁边，
    文件名是 <alpha 文件名>_despilled.png。"""
    import numpy as np
    from PIL import Image
    rgb = np.asarray(img).astype(np.float32)
    strength = strength_percent / 100.0
    spill = np.maximum(0.0, rgb[:, :, 1] - np.minimum(rgb[:, :, 0], rgb[:, :, 2]))
    weight = np.clip(strength * alpha * (1.0 - alpha) * 4.0, 0, 1)
    rgb[:, :, 1] = np.clip(rgb[:, :, 1] - spill * weight, 0, 255)
    base, _ = os.path.splitext(alpha_out_path)
    path = base + "_despilled.png"
    Image.fromarray(
        np.clip(np.round(rgb), 0, 255).astype(np.uint8)).save(path, compress_level=1)
    return path


# 权重文件名 → Hugging Face 上的同款配置 id（只拿结构定义，不下权重）。
# 目录里下的 .pth 是纯 state dict，transformers 的 from_pretrained
# 只认目录或仓库 id，拿 .pth 文件路径直接传进去一定会失败——
# 以前就是这么写的，真实跑起来必炸。现在先按 id 建模型结构，
# 再把 .pth 的 state dict 装进去。
_PTH_TO_CONFIG = {
    "vitmatte_s_dis.pth": "hustvl/vitmatte-small-composition-1k",
    "vitmatte_b_dis.pth": "hustvl/vitmatte-base-composition-1k",
}


def _load_model(model_path):
    """返回 (processor, model)。model_path 是目录就直接加载，
    是 .pth 文件就按上表找配置 id 建结构再装权重。"""
    import torch
    from transformers import VitMatteImageProcessor, VitMatteForImageMatting
    if os.path.isdir(model_path):
        # B-M5：目录方式加载失败（缺 config.json、权重损坏）以前抛
        # 原生 traceback，用户看不懂。现在包进 fail() 说人话。
        try:
            processor = VitMatteImageProcessor.from_pretrained(model_path)
            model = VitMatteForImageMatting.from_pretrained(model_path)
        except Exception as e:  # noqa: BLE001 - 目录加载失败也要说人话
            fail("ViTMatte 模型目录加载失败：%s\n%s\n"
                 "目录里要有 config.json 和权重文件；手动拷的话，"
                 "按 ViTMatte_S_DIS.pth / ViTMatte_B_DIS.pth 的名字放。"
                 % (model_path, e))
        return processor, model
    name = os.path.basename(model_path).lower()
    config_id = _PTH_TO_CONFIG.get(name)
    if config_id is None:
        fail("不认识这个 ViTMatte 权重文件：%s\n"
             "只支持目录里的 ViTMatte_S_DIS.pth / ViTMatte_B_DIS.pth，"
             "别的权重请按这两个名字放。" % model_path)
    # 结构本地构造，绝不联网：以前 from_pretrained(config_id)
    # 会把整套权重从 HF 下载一遍再被本地 .pth 覆盖，离线机
    # 直接失败、在线机白下几百 MB，与“下载一次后全程离线”
    # 冲突。small 就是 VitMatteConfig 默认值；base 按官方
    # hustvl/vitmatte-base-composition-1k 的 config.json 写死
    # 差异项（hidden 768、backbone 覆盖项），其余走默认。
    try:
        from transformers import VitMatteConfig
        if "base" in config_id:
            config = VitMatteConfig(
                hidden_size=768,
                backbone_config={
                    "image_size": 512, "model_type": "vitdet",
                    "num_channels": 4, "out_features": ["stage12"],
                    "out_indices": [12],
                    "residual_block_indices": [2, 5, 8, 11],
                    "use_relative_position_embeddings": True,
                    "window_block_indices": [0, 1, 3, 4, 6, 7, 9, 10],
                    "window_size": 14,
                })
        else:
            config = VitMatteConfig()
        processor = VitMatteImageProcessor()
        model = VitMatteForImageMatting(config)
    except Exception as e:  # noqa: BLE001 - 结构构造失败也要说人话
        fail("ViTMatte 模型结构构造失败：%s\n%s" % (config_id, e))
    try:
        state = torch.load(model_path, map_location="cpu", weights_only=True)
    except Exception as e:  # noqa: BLE001 - 权重损坏也要说人话
        fail("读不懂这个权重文件：%s\n%s\n可能下坏了，删掉重下一次。"
             % (model_path, e))
    try:
        missing, unexpected = model.load_state_dict(state, strict=False)
    except Exception as e:  # noqa: BLE001 - 权重结构不对也要说人话，别抛堆栈
        fail("权重文件装不进模型结构：%s\n%s\n"
             "可能是下了个别的模型的权重（比如 S 的权重配了 B 的结构），"
             "删掉重下一次。" % (model_path, e))
    if missing or unexpected:
        fail("权重文件和模型结构对不上，缺了这些层：%s，多了这些层：%s\n"
             "可能下错了版本，删掉重下一次。"
             % (missing[:5], unexpected[:5]))
    return processor, model


def _post_process(alpha, feather=0, blur_radius=0, shrink_expand=0):
    """精修页的后处理，全部真实生效（以前界面传了这些参数，runner 全忽略）：
    收缩/扩张改 alpha 边界；羽化只柔化边缘带；模糊整张高斯。
    去溢色不在这里：它改的是前景 RGB，单独写文件（见 _despill_image）。
    B-L1：以前羽化和模糊合成一个高斯（取大的那个半径整张糊），
    羽化 5px 会把整张 alpha 都糊掉。现在分开：羽化只动边缘带，
    内部实心区和远处背景一点都不动。"""
    import numpy as np
    if shrink_expand != 0:
        alpha = _morph_alpha(alpha, shrink_expand)
    if feather > 0:
        alpha = _feather_alpha(alpha, feather)
    if blur_radius > 0:
        alpha = _blur_alpha(alpha, blur_radius)
    return alpha


def _feather_alpha(alpha, radius):
    """羽化：只柔化边缘带。边缘带 = 前景边界向内外各扩 radius 像素；
    带外（实心前景 alpha=1 的深处、远处背景 alpha=0）原样不动。
    先整张高斯糊一份，再只在边缘带里取糊过的、带外取原来的。"""
    import numpy as np
    blurred = _blur_alpha(alpha, radius)
    binary = (alpha > 0).astype(np.uint8)
    try:
        import cv2
        k = np.ones((radius * 2 + 1, radius * 2 + 1), np.uint8)
        outer = cv2.dilate(binary, k, borderType=cv2.BORDER_REPLICATE)
        inner = cv2.erode(binary, k, borderType=cv2.BORDER_REPLICATE)
        band = (outer - inner) > 0
    except ImportError:
        from PIL import Image
        from trimap import _pillow_morph_filter
        img = Image.fromarray(binary * 255)
        size = radius * 2 + 1
        outer = np.asarray(_pillow_morph_filter(img, size, erode=False)) > 0
        inner = np.asarray(_pillow_morph_filter(img, size, erode=True)) > 0
        band = outer & (~inner)
    return np.where(band, blurred, alpha)


def _morph_alpha(alpha, amount):
    """alpha 收缩/扩张：正数扩张前景，负数收缩。优先 cv2，没有用 PIL。"""
    import numpy as np
    u8 = np.clip(np.round(np.clip(alpha, 0, 1) * 255), 0, 255).astype(np.uint8)
    k = abs(amount) * 2 + 1
    try:
        import cv2
        kernel = np.ones((k, k), np.uint8)
        out = (cv2.dilate(u8, kernel, borderType=cv2.BORDER_REPLICATE)
               if amount > 0 else
               cv2.erode(u8, kernel, borderType=cv2.BORDER_REPLICATE))
        return out.astype(np.float32) / 255.0
    except ImportError:
        pass
    from PIL import Image, ImageFilter
    from trimap import _pillow_morph_filter
    img = Image.fromarray(u8)
    # 大核拆成多次 7 滤波近似：老版本 Pillow 的 Min/MaxFilter 只支持小核，
    # 直接传几十上百的核会报错；也不能拿同一个大核滤波器多滤几遍，
    # 那会把收缩/扩张做过头（见 bridge/trimap.py 的说明）。
    return np.asarray(_pillow_morph_filter(img, k, erode=(amount < 0))
                      ).astype(np.float32) / 255.0


def _blur_alpha(alpha, radius):
    """alpha 高斯模糊：羽化和模糊半径取大的那个。优先 cv2，没有用 PIL。"""
    import numpy as np
    u8 = np.clip(np.round(np.clip(alpha, 0, 1) * 255), 0, 255).astype(np.uint8)
    try:
        import cv2
        k = radius * 2 + 1
        out = cv2.GaussianBlur(u8, (k, k), 0)
        return out.astype(np.float32) / 255.0
    except ImportError:
        pass
    from PIL import Image, ImageFilter
    return np.asarray(
        Image.fromarray(u8).filter(ImageFilter.GaussianBlur(radius))
    ).astype(np.float32) / 255.0


if __name__ == "__main__":
    main()

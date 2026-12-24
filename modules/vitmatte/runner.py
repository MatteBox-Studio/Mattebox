# -*- coding: utf-8 -*-
"""精修模块（ViTMatte / MEMatte / BiRefNet 系）runner：桥的子进程，只对关键帧用。

输入（stdin 一行 JSON）：
  {"image": "关键帧图片", "mask": "粗 mask PNG",
   "model_path": "...", "model_id": "...", "model_family": "...",
   "threshold": 0.5, "core_erode": 10, "outer_dilate": 10,
   "out": ".../alpha.png"}
输出（stdout 最后一行 JSON）：
  {"ok": true, "alpha": ".../alpha.png", "trimap_band": 10}
批量模式（Roto 整段精修）：payload 带 "batch": [{"image","mask","out",
"trimap_overlay"}, ...]，模型只加载一次逐帧推理，输出
  {"ok": true, "batch": [{"alpha": ...}, ...], "load_ms": ..., 
   "infer_ms": [每帧毫秒], "model_loads": 1}
trimap 做法：白=一定前景（mask 腐蚀 core_erode），黑=一定背景
（mask 膨胀 outer_dilate 之外），灰=不确定带。ViTMatte / MEMatte 把
trimap 喂给模型只算不确定带；BiRefNet 系只看原图，trimap 用来约束
结果（核心区=前景、外扩外=背景、中间带取模型软 alpha）。
模型加载与推理分发在 model_backends.py（按权重路径/目录内容认架构）。
依赖：torch、transformers、torchvision、timm、Pillow、numpy。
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


def _common_params(payload):
    """校验并归一公共参数（单帧/批量共用），返回 dict。"""
    for _k in ('model_path', 'image', 'mask', 'out', 'trimap_overlay'):
        if payload.get(_k) is not None and not isinstance(payload.get(_k), str):
            fail("%s 必须是文字路径，收到的是：%r" % (_k, payload.get(_k)))
    model_path = payload.get("model_path", "")
    if not os.path.isfile(model_path) and not os.path.isdir(model_path):
        fail("ViTMatte 权重不存在：%s\n去模型管理里下载对应模型再试。" % model_path)
    for _k, _d in (("core_erode", 10), ("outer_dilate", 10),
                   ("despill_strength", 50), ("feather", 0),
                   ("blur_radius", 0), ("shrink_expand", 0)):
        _v = payload.get(_k, _d)
        if isinstance(_v, bool) or (isinstance(_v, float) and not _v.is_integer()):
            fail("%s 必须是整数，收到的是：%r" % (_k, _v))
    if isinstance(payload.get("threshold"), bool):
        fail("threshold 不能是布尔值。")
    try:
        params = {
            "model_path": model_path,
            "model_id": payload.get("model_id", ""),
            "model_family": payload.get("model_family", ""),
            "threshold": float(payload.get("threshold", 0.5)),
            "core_erode": int(payload.get("core_erode", 10)),
            "outer_dilate": int(payload.get("outer_dilate", 10)),
            "despill_strength": int(payload.get("despill_strength", 50)),
            "feather": int(payload.get("feather", 0)),
            "blur_radius": int(payload.get("blur_radius", 0)),
            "shrink_expand": int(payload.get("shrink_expand", 0)),
            "despill": bool(payload.get("despill", False)),
            "soft_fg": float(payload.get("soft_fg", 0.95)),
            "soft_bg": float(payload.get("soft_bg", 0.05)),
            "all_grey_trimap": bool(payload.get("_all_grey_trimap", False)),
        }
    except (TypeError, ValueError):
        fail("threshold / core_erode / outer_dilate / despill_strength / "
             "feather / blur_radius / shrink_expand 里有不是数字的。")
    if not 0.0 <= params["threshold"] <= 1.0:
        fail("trimap 阈值只能在 0 到 1 之间，收到的是：%s" % params["threshold"])
    if not 0.0 <= params["soft_bg"] < params["soft_fg"] <= 1.0:
        fail("软边阈值要满足 0 <= soft_bg < soft_fg <= 1。")
    if not (0 <= params["core_erode"] <= 64
            and 0 <= params["outer_dilate"] <= 64
            and 0 <= params["feather"] <= 64
            and 0 <= params["blur_radius"] <= 64):
        fail("core_erode / outer_dilate / feather / blur_radius "
             "只能在 0 到 64 之间。")
    if not 0 <= params["despill_strength"] <= 100:
        fail("去溢色强度只能在 0 到 100 之间，收到的是：%d"
             % params["despill_strength"])
    if not -64 <= params["shrink_expand"] <= 64:
        fail("收缩/扩张只能在 -64 到 64 之间，收到的是：%d"
             % params["shrink_expand"])
    return params


def _refine_one(session, params, item):
    """一帧：读图+粗 mask → trimap（叠画笔遮罩）→ 推理 → 后处理存盘。"""
    from trimap import apply_overlay, make_trimap_info, trimap_band_width
    import numpy as np
    from PIL import Image
    image = item.get("image", "")
    mask = item.get("mask", "")
    out = item.get("out", "")
    if not isinstance(image, str) or not isinstance(mask, str) \
            or not isinstance(out, str):
        fail("image / mask / out 必须是文字路径。")
    if not os.path.isfile(image):
        fail("找不到关键帧图片：image=%s" % image)
    if not params.get("all_grey_trimap") and not os.path.isfile(mask):
        fail("找不到粗 mask：mask=%s（没连蒙版时桥应传全灰 trimap 标记）" % mask)
    if not out:
        fail("没给输出路径（out）。")
    # out 目录检查放推理之前：跑完模型才发现写不进去是白烧推理。
    try:
        os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    except OSError as e:
        fail("建不出输出目录：%s\n%s" % (os.path.dirname(out), e))
    with Image.open(image) as _img:
        img = _img.convert("RGB")
    if params.get("all_grey_trimap"):
        # 没连粗蒙版：整图未知带，模型自己算全图 alpha（质量不如
        # 有粗蒙版约束，桥已回 warning 明说）。
        trimap = np.full((img.size[1], img.size[0]), 128, dtype=np.uint8)
        trimap_info = {"mode": "none", "grey_ratio": 0.0, "pocket_px": 0}
    else:
        with Image.open(mask) as _mask_img:
            if _mask_img.size != img.size:
                fail("粗 mask 是 %dx%d，关键帧是 %dx%d，尺寸对不上，"
                     "trimap 会错位。检查 mask 是不是这帧的。"
                     % (_mask_img.size[0], _mask_img.size[1],
                        img.size[0], img.size[1]))
            mask_arr = np.asarray(_mask_img.convert("L"))
        trimap, trimap_info = make_trimap_info(
            mask_arr, threshold=params["threshold"],
            core_erode=params["core_erode"],
            outer_dilate=params["outer_dilate"],
            soft_fg=params["soft_fg"], soft_bg=params["soft_bg"],
            rgb=np.asarray(img))
    # 画笔画过的遮罩（白=前景、黑=背景、灰=未知带、透明=没画过）：
    # 有就叠到 trimap 上，画笔的判断优先于自动腐蚀/膨胀。
    overlay_path = item.get("trimap_overlay", "") or ""
    if overlay_path:
        if not os.path.isfile(overlay_path):
            fail("画笔遮罩文件找不到：%s" % overlay_path)
        with Image.open(overlay_path) as _overlay_img:
            overlay_arr = np.asarray(_overlay_img.convert("RGBA"))
        try:
            trimap = apply_overlay(trimap, overlay_arr)
        except ValueError as e:
            fail(str(e))
    from model_backends import ModelError
    try:
        alpha = session.predict(img, trimap)
    except ModelError as e:
        fail(str(e))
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
    alpha = _post_process(alpha, feather=params["feather"],
                          blur_radius=params["blur_radius"],
                          shrink_expand=params["shrink_expand"])
    # 四舍五入量化：截断会让整幅系统性偏暗一档。
    Image.fromarray(
        np.clip(np.round(alpha * 255), 0, 255).astype(np.uint8)).save(
            out, compress_level=1)
    result = {"ok": True, "alpha": out,
              "trimap_band": trimap_band_width(params["core_erode"],
                                               params["outer_dilate"]),
              "infer_ms": round(session.last_infer_ms, 1),
              "mask_mode": trimap_info["mode"],
              "pocket_px": trimap_info["pocket_px"]}
    if params["despill"]:
        # 去溢色改的是前景 RGB，不是 alpha：单独写一张去溢色后的
        # 关键帧，和 alpha 放一起，界面可以对照看。
        result["despilled_image"] = _despill_image(
            img, alpha, params["despill_strength"], out)
    return result


def main():
    try:
        payload = json.load(sys.stdin)
    except ValueError:
        fail("输入不是合法 JSON。")
    if not isinstance(payload, dict):
        fail("输入必须是一个 JSON 对象，收到的是：%s" % type(payload).__name__)
    params = _common_params(payload)
    try:
        import numpy  # noqa: F401
        from PIL import Image  # noqa: F401
    except ImportError as e:
        fail("精修模块依赖没装好：%s\n装法：pip install -r "
             "modules/vitmatte/requirements.txt，把包装进 modules/vitmatte/ "
             "的环境里。" % e)
    batch = payload.get("batch")
    if batch is not None and not isinstance(batch, list):
        fail("batch 必须是列表，收到的是：%s" % type(batch).__name__)
    items = batch if batch else [payload]
    for item in items:
        if not isinstance(item, dict):
            fail("batch 每一项必须是对象，收到的是：%s" % type(item).__name__)
        # 先全量校验路径再加载模型，免得跑到一半才发现某帧文件缺失。
        if not os.path.isfile(item.get("image", "") or ""):
            fail("找不到关键帧图片：image=%s" % item.get("image", ""))
        if not params.get("all_grey_trimap") and not os.path.isfile(
                item.get("mask", "") or ""):
            fail("找不到粗 mask：mask=%s" % item.get("mask", ""))
        if not item.get("out"):
            fail("没给输出路径（out）。")
    from model_backends import ModelError, RefineSession
    try:
        session = RefineSession(params["model_path"], params["model_id"],
                                params["model_family"])
    except ModelError as e:
        fail(str(e))
    results = []
    for _i, item in enumerate(items):
        results.append(_refine_one(session, params, item))
        # 桥靠 stderr 的 PROGRESS 行转 taskProgress（状态栏百分比）。
        print("PROGRESS %d %d refine" % (_i + 1, len(items)),
              file=sys.stderr, flush=True)
    if batch:
        print(json.dumps({
            "ok": True, "batch": results,
            "alpha": [r["alpha"] for r in results],
            "load_ms": round(session.load_ms, 1),
            "infer_ms": [r["infer_ms"] for r in results],
            "model_loads": 1,
        }, ensure_ascii=False))
    else:
        result = results[0]
        result["load_ms"] = round(session.load_ms, 1)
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

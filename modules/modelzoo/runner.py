# -*- coding: utf-8 -*-
"""modelzoo 通用 runner：桥的子进程，按 model_id 分发到各模型实现。

输入 stdin 一行 JSON（桥 bridge/model_nodes.py 组装）：
  {model_id, model_path, models_dir, image_files[], mask_files[],
   background_files[], out_dir, params{}}
输出 stdout 最后一行 JSON：{"ok": true, "fg": [...], "alpha": [...]}
或擦除类 {"ok": true, "image": [...]}。进度走 stderr PROGRESS 行。
各模型实现住同目录子模块（ck2_runner / rvm_bmv2 / lama_powerpaint /
pixelmatte / sam2mat_matanyone_e / mam2_approx），BiRefNet 系自动去背
复用 modules/vitmatte/model_backends（全灰 trimap = 不约束整图软 alpha）。
"""
from __future__ import annotations

import json
import os
import sys

for _stream in (sys.stdin, sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.join(_HERE, "..", "..", "bridge"))


def fail(message):
    print(message, file=sys.stderr, flush=True)
    sys.exit(1)


def _run_birefnet_auto(payload):
    """BiRefNet/HR/Lucida 自动去背：只看原图，全灰 trimap 不约束。"""
    import numpy as np
    from PIL import Image
    vitmatte_dir = os.path.join(_HERE, "..", "vitmatte")
    sys.path.insert(0, os.path.abspath(vitmatte_dir))
    from model_backends import ModelError, RefineSession
    image_files = payload.get("image_files") or []
    out_dir = payload.get("out_dir") or ""
    if not image_files:
        fail("自动抠像没给素材帧（image_files）。")
    if not out_dir:
        fail("自动抠像没给输出目录（out_dir）。")
    os.makedirs(out_dir, exist_ok=True)
    try:
        session = RefineSession(payload.get("model_path", ""),
                                payload.get("model_id", ""), "birefnet")
    except ModelError as e:
        fail(str(e))
    fg_files, alpha_files = [], []
    total = len(image_files)
    for i, path in enumerate(image_files):
        if not os.path.isfile(path):
            fail("第 %d 帧素材找不到：%s" % (i, path))
        with Image.open(path) as _img:
            img = _img.convert("RGB")
        trimap = np.full((img.size[1], img.size[0]), 128, dtype=np.uint8)
        try:
            alpha = session.predict(img, trimap)
        except ModelError as e:
            fail(str(e))
        alpha = np.clip(alpha[:img.size[1], :img.size[0]], 0.0, 1.0)
        if not np.all(np.isfinite(alpha)):
            fail("模型输出的 alpha 里有 NaN/无穷大，结果不可信。")
        fg_path = os.path.join(out_dir, "fg_%04d.png" % i)
        alpha_path = os.path.join(out_dir, "alpha_%04d.png" % i)
        img.save(fg_path, compress_level=1)
        Image.fromarray(np.clip(np.round(alpha * 255), 0, 255)
                        .astype(np.uint8)).save(alpha_path, compress_level=1)
        fg_files.append(fg_path)
        alpha_files.append(alpha_path)
        print("PROGRESS %d %d %s" % (i + 1, total, payload.get("model_id")),
              file=sys.stderr, flush=True)
    return {"fg": fg_files, "alpha": alpha_files}


_DISPATCH = {
    "corridorkey_v2": ("ck2_runner", "run"),
    "auto_rvm": ("rvm_bmv2", "run"),
    "rvm_mobilenetv3": ("rvm_bmv2", "run"),
    "bmv2_mobilenetv2": ("rvm_bmv2", "run"),
    "bmv2_resnet50": ("rvm_bmv2", "run"),
    "lama": ("lama_powerpaint", "run"),
    "powerpaint_v2_1": ("lama_powerpaint", "run"),
    "pixelmatte_prx7b": ("pixelmatte", "run"),
    "pixelmatte_hidream8b": ("pixelmatte", "run"),
    "matanyone_e": ("sam2mat_matanyone_e", "run"),
    "sam2matting_tiny": ("sam2mat_matanyone_e", "run"),
    "sam2matting_base_plus": ("sam2mat_matanyone_e", "run"),
    "sam2matting_sam3": ("sam2mat_matanyone_e", "run"),
    "mam2_approx": ("mam2_approx", "run"),
    "mam2_original": ("mam2_original", "run"),
}
_BIREFNET_AUTO = {"auto_birefnet", "auto_birefnet_hr", "auto_lucida",
                  "birefnet_hf", "birefnet_hr_matting", "lucida"}


def main():
    try:
        payload = json.load(sys.stdin)
    except ValueError:
        fail("输入不是合法 JSON。")
    if not isinstance(payload, dict):
        fail("输入必须是一个 JSON 对象。")
    model_id = payload.get("model_id", "")
    try:
        if model_id in _BIREFNET_AUTO:
            result = _run_birefnet_auto(payload)
        elif model_id in _DISPATCH:
            module_name, func_name = _DISPATCH[model_id]
            try:
                module = __import__(module_name)
            except ImportError as e:
                fail("模型 %s 的实现模块 %s 加载不了：%s" % (model_id, module_name, e))
            result = getattr(module, func_name)(payload)
        elif model_id == "inspyrenet":
            fail("InSPyReNet 没有权重文件（models/InSPyReNet/ 里只有下载地址文本），"
                 "接不了。下到权重放进该文件夹后再接。")
        else:
            fail("modelzoo 不认识这个模型：%r" % (model_id,))
    except RuntimeError as e:
        fail(str(e))
    if not isinstance(result, dict) or not (
            result.get("fg") or result.get("alpha") or result.get("image")):
        fail("模型 %s 没产出任何帧，结果不可信。" % model_id)
    result = dict(result)
    result["ok"] = True
    print(json.dumps(result, ensure_ascii=False))


if __name__ == "__main__":
    main()

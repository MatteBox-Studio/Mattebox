# -*- coding: utf-8 -*-
"""MAM2 原版（Matting Anything 2）：官方权重 + 官方驱动。

驱动为官方源码 vendored 副本：github.com/ChenyiZhang007/Matting-Anything-2
commit 6b60ac0280fa0607df13509f5bd78e9d005f787c，Apache-2.0，
位于同目录 mam2_official_vendor/（含 LICENSE/THIRD_PARTY_NOTICES.md）。
权重 mam2_main.pt + mam2_matter.pth 为官方实验权重，本地路径直读，
不走 Hugging Face 下载。官方推理管线 MattingAnything2 原样使用：
PDD 同步出 mask+trimap、MSS 记忆隔离、MEMatte 出软 alpha。

接口同 mam2_approx：run(payload) -> {"fg": [...], "alpha": [...]}
payload: model_path=mam2_main.pt, models_dir, image_files[],
  mask_files[]（首帧蒙版）, out_dir,
  params{matter_max_size, matter_resolution_h/w, fill_hole_area,
         save_masks, save_trimaps, unknown_band(旧参数，官方驱动忽略)}
"""
from __future__ import annotations

import os
import shutil
import sys
import tempfile

_HERE = os.path.dirname(os.path.abspath(__file__))
_VENDOR = os.path.join(_HERE, "mam2_official_vendor")


def run(payload):
    image_files = payload.get("image_files") or []
    mask_files = payload.get("mask_files") or []
    out_dir = payload.get("out_dir") or ""
    models_dir = payload.get("models_dir") or ""
    params = payload.get("params") or {}
    if not image_files:
        raise RuntimeError("MAM2 原版没给素材帧。")
    if not mask_files or not os.path.isfile(mask_files[0]):
        raise RuntimeError(
            "MAM2 原版需要首帧蒙版：把粗选跟踪的蒙版口接到抠像节点"
            "的蒙版口，或断开蒙版口让它自动生成首帧蒙版再跑。")
    if not out_dir:
        raise RuntimeError("MAM2 原版没给输出目录。")
    main_weights = payload.get("model_path") or os.path.join(
        models_dir, "mam2", "mam2_main.pt")
    matter_weights = os.path.join(models_dir, "mam2", "mam2_matter.pth")
    for label, path in (("mam2_main.pt", main_weights),
                        ("mam2_matter.pth", matter_weights)):
        if not os.path.isfile(path):
            raise RuntimeError("MAM2 原版缺 %s 权重：%s" % (label, path))
    if not os.path.isdir(_VENDOR):
        raise RuntimeError("MAM2 原版缺官方驱动目录：%s" % _VENDOR)
    os.makedirs(out_dir, exist_ok=True)
    try:
        from PIL import Image
    except ImportError as e:
        raise RuntimeError("MAM2 原版缺依赖：%s" % e)

    # 官方 vendored 代码优先：其 sam2 为改版，须遮蔽 site-packages 的 sam2。
    # 本模块跑在 modelzoo 子进程里，不影响其他模型。
    if _VENDOR not in sys.path:
        sys.path.insert(0, _VENDOR)
    for _mod in [m for m in list(sys.modules)
                 if m == "sam2" or m.startswith("sam2.")
                 or m == "mam2" or m.startswith("mam2.")]:
        del sys.modules[_mod]
    try:
        from mam2.config import load_config
        from mam2.inference import MattingAnything2
    except ImportError as e:
        raise RuntimeError("MAM2 原版官方驱动缺依赖：%s" % e)

    config = load_config(os.path.join(_VENDOR, "configs", "inference.yaml"))
    config.checkpoints.main = os.path.abspath(main_weights)
    config.checkpoints.matter = os.path.abspath(matter_weights)
    config.runtime.show_progress = False
    # 界面参数真执行（官方配置项）：
    max_size = int(params.get("matter_max_size") or 0)
    config.inference.matter_max_size = max_size if max_size > 0 else None
    res_h = int(params.get("matter_resolution_h") or 1080)
    res_w = int(params.get("matter_resolution_w") or 1920)
    config.inference.matter_resolution = [res_h, res_w]
    config.model.fill_hole_area = int(params.get("fill_hole_area") or 0)
    config.output.save_masks = bool(params.get("save_masks"))
    config.output.save_trimaps = bool(params.get("save_trimaps"))

    tmp = tempfile.mkdtemp(prefix="mattebox_mam2orig_")
    try:
        frame_dir = os.path.join(tmp, "frames")
        os.makedirs(frame_dir)
        for i, path in enumerate(image_files):
            if not os.path.isfile(path):
                raise RuntimeError("第 %d 帧素材找不到：%s" % (i, path))
            dest = os.path.join(frame_dir, "%05d.jpg" % i)
            try:
                os.link(path, dest)
            except OSError:
                with Image.open(path) as img:
                    img.convert("RGB").save(dest, quality=95)
        # 首帧蒙版：官方 mask prompt 要求与素材同尺寸
        with Image.open(image_files[0]) as _img:
            size = _img.size
        mask_path = os.path.join(tmp, "seed_mask.png")
        with Image.open(mask_files[0]) as _m:
            seed = _m.convert("L")
            if seed.size != size:
                seed = seed.resize(size, Image.NEAREST)
            seed.point(lambda v: 255 if v >= 128 else 0).save(mask_path)

        total = len(image_files)

        def _progress(done, _total):
            print("PROGRESS %d %d mam2_original" % (done, total),
                  file=sys.stderr, flush=True)

        pipeline = MattingAnything2(config)
        run_out = os.path.join(tmp, "out")
        pipeline.run(frame_dir, run_out,
                     [{"object_id": 1, "frame_index": 0, "mask": mask_path}],
                     progress=_progress, show_progress=False)
        fg_files, alpha_files = [], []
        for i, path in enumerate(image_files):
            alpha_src = os.path.join(run_out, "pha", "%05d.png" % i)
            if not os.path.isfile(alpha_src):
                raise RuntimeError("MAM2 原版第 %d 帧没出 alpha。" % i)
            fg_path = os.path.join(out_dir, "fg_%04d.png" % i)
            alpha_path = os.path.join(out_dir, "alpha_%04d.png" % i)
            with Image.open(path) as _img:
                _img.convert("RGB").save(fg_path, compress_level=1)
            shutil.copyfile(alpha_src, alpha_path)
            fg_files.append(fg_path)
            alpha_files.append(alpha_path)
        return {"fg": fg_files, "alpha": alpha_files}
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

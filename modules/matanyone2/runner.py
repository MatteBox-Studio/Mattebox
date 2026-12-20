# -*- coding: utf-8 -*-
"""抠像模块（MatAnyone 1 / MatAnyone 2）runner：桥的子进程。

输入（stdin 一行 JSON）：
  {"video": "...", "mask": "第一帧 mask PNG", "model_path": "...",
   "warmup": 10, "erode": 10, "dilate": 10, "max_size": 1080,
   "temporal_smooth": true, "temporal_smooth_strength": 0.55,
   "out_dir": "...", "save_image": true}
输出（stdout 最后一行 JSON）：
  {"ok": true, "fg": [".../fg_0000.png", ...], "alpha": [".../alpha_0000.png", ...]}
参数含义（官方 CLI 同名参数）：
  warmup 预热帧数（默认 10）、erode 腐蚀（默认 10）、dilate 膨胀（默认 10）、
  max_size 处理尺寸（短边超过就降采样，-1 不限，1080p 建议 1080，4K 代理 1280）。
  temporal_smooth 时间平滑：对 alpha 做相邻帧加权平均压闪烁，强度 0-1。
依赖：matanyone2（pip install -e .，见 MatAnyone2 官方仓库）。
MatAnyone 1 和 MatAnyone 2 的网络结构与权重键名一致，共用同一套 runner，
只按 models/matanyone2/ 里的权重文件名区分（matanyone.pth / matanyone2.pth）。
RVM / VideoMaMa 不走这个文件：RVM 桥在 rvm_ 模型上直接拦下（Phase 2 未接通），
VideoMaMa 在模型目录里标成不支持，下拉不会列出来。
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
    for _k in ('model_path', 'video', 'mask', 'out_dir'):
        if payload.get(_k) is not None and not isinstance(payload.get(_k), str):
            fail("%s 必须是文字路径，收到的是：%r" % (_k, payload.get(_k)))
    model_path = payload.get("model_path", "")
    if not os.path.isfile(model_path):
        fail("抠像权重不存在：%s\n去模型管理里下载对应模型再试。" % model_path)
    video = payload.get("video", "")
    mask = payload.get("mask", "")
    if not video or not os.path.isfile(video):
        fail("找不到输入视频：%s" % video)
    if not mask or not os.path.isfile(mask):
        fail("找不到第一帧 mask：%s\n先在粗选页跟踪出 mask，再来抠像。" % mask)
    module = payload.get("module", "matanyone2")
    out_dir = payload.get("out_dir", "")
    if not out_dir:
        fail("没给输出目录（out_dir）。")
    os.makedirs(out_dir, exist_ok=True)
    # 参数校验放加载模型之前：数字写错了先拦下来，别等模型加载完才炸。
    # A-L3：bool 和非整数浮点不再静默截断（True 当 1、10.9 当 10）。
    for _k in ("warmup", "erode", "dilate", "max_size"):
        _v = payload.get(_k, 10 if _k != "max_size" else -1)
        if isinstance(_v, bool) or (isinstance(_v, float) and not _v.is_integer()):
            fail("%s 必须是整数，收到的是：%r" % (_k, _v))
    if isinstance(payload.get("temporal_smooth_strength"), bool):
        fail("temporal_smooth_strength 不能是布尔值。")
    try:
        warmup = int(payload.get("warmup", 10))
        erode = int(payload.get("erode", 10))
        dilate = int(payload.get("dilate", 10))
        max_size = int(payload.get("max_size", -1))
        smooth_strength = float(payload.get("temporal_smooth_strength", 0.55))
    except (TypeError, ValueError):
        fail("warmup / erode / dilate / max_size / temporal_smooth_strength 里有"
             "不是数字的：warmup=%r erode=%r dilate=%r max_size=%r"
             % (payload.get("warmup"), payload.get("erode"),
                payload.get("dilate"), payload.get("max_size")))
    if not (0 <= warmup <= 60 and 0 <= erode <= 64 and 0 <= dilate <= 64):
        fail("warmup 只能 0-60、erode/dilate 只能 0-64，收到的是 "
             "warmup=%d erode=%d dilate=%d。" % (warmup, erode, dilate))
    if max_size != -1 and not 64 <= max_size <= 16384:
        fail("max_size 只能是 -1（不限）或不小于 64，收到的是：%d" % max_size)
    if (smooth_strength != smooth_strength
            or abs(smooth_strength) == float("inf")
            or smooth_strength < 0 or smooth_strength > 1):
        fail("时间平滑强度只能在 0 到 1 之间，收到的是：%s" % smooth_strength)
    try:
        import torch
        from hydra import compose, initialize_config_module
        from matanyone2 import InferenceCore, MatAnyone2
        from matanyone2.utils.device import get_default_device
        from contextlib import redirect_stdout
    except ImportError as e:
        fail("MatAnyone2 没装好：%s\n装法：git clone https://github.com/pq-yang/MatAnyone2，"
             "进目录 pip install -e .，再把 matanyone2 装进 modules/matanyone2/ 的环境里。" % e)
    try:
        device = get_default_device()
        with redirect_stdout(sys.stderr):
            # 官方完整权重已含两个编码器，初始化时禁止另行下载 ResNet。
            with initialize_config_module(config_module="matanyone2.config", version_base="1.3"):
                cfg = compose(config_name="eval_matanyone_config",
                              overrides=["++model.pretrained_resnet=false"])
            # MatAnyone 1 / 2 权重键与结构一致，统一用 MatAnyone2 类严格加载；
            # 权重不对（下坏/下错模型）会在这里明确报错，不静默跳键。
            network = MatAnyone2(cfg, single_object=True)
            network.load_state_dict(torch.load(model_path, map_location="cpu", weights_only=True))
            processor = InferenceCore(network, device=device)
    except Exception as e:  # noqa: BLE001 - 英文堆栈用户看不懂，包中文
        fail("MatAnyone 模型加载失败：%s\n权重可能下坏了，删掉重下一次；"
             "显存不够也会这样。" % e)
    # process_video 是黑盒，一帧一帧的进度拿不到：只发开始和结束，
    # 界面显示“正在抠像…”不定进度，别假装有逐帧进度。
    print("PROGRESS 0 1 matanyone2", file=sys.stderr, flush=True)
    import tempfile
    from pathlib import Path
    os.makedirs(out_dir, exist_ok=True)
    scratch = tempfile.TemporaryDirectory(dir=out_dir)
    try:
        with redirect_stdout(sys.stderr):
            fg_path, alpha_path = processor.process_video(
                input_path=video, mask_path=mask, output_path=scratch.name,
                n_warmup=warmup, r_erode=erode, r_dilate=dilate,
                save_image=True, max_size=max_size,
            )
    except Exception as e:  # noqa: BLE001 - 英文堆栈用户看不懂，包中文
        fail("MatAnyone2 抠像跑失败了：%s\n常见原因：显存不够"
             "（降 max_size 或换短一点的段）、素材/mask 尺寸对不上。" % e)
    # 官方版将帧写到同名视频目录下的 fgr 和 pha，按实际返回的路径定位。
    frames = Path(fg_path).with_name(Path(fg_path).stem.removesuffix("_fgr"))

    def _collect(folder):
        files = [p for p in (frames / folder).glob("*.png") if p.stem.isdecimal()]
        return [str(p) for p in sorted(files, key=lambda p: int(p.stem))]

    fg = _collect("fgr")
    alpha = _collect("pha")
    if not fg or not alpha:
        fail("MatAnyone2 跑完了，但没产出前景/alpha 图片（输出目录 %s 里没找到 "
             "fgr / pha 图片序列），请查看日志。" % out_dir)
    if len(fg) != len(alpha):
        fail("前景和 alpha 帧数不一样：前景 %d 帧，alpha %d 帧，先检查输出。"
             % (len(fg), len(alpha)))
    _fg_nums = [int(Path(p).stem) for p in fg]
    _al_nums = [int(Path(p).stem) for p in alpha]
    if _fg_nums != _al_nums or _fg_nums != list(range(len(fg))):
        fail("前景和 alpha 帧号对不上：前景 %s…%s，alpha %s…%s，"
             "逐帧配对会错位，先检查输出。"
             % (_fg_nums[:1], _fg_nums[-1:], _al_nums[:1], _al_nums[-1:]))
    # 时间平滑（界面上的开关）：对 alpha 做相邻帧加权平均，压闪烁。
    # 强度 0 = 不动，1 = 完全取前后帧平均。只动 alpha，不动前景。
    if payload.get("temporal_smooth", True) and smooth_strength > 0:
        _temporal_smooth(alpha, smooth_strength)
    # 从最终帧生成预览视频，避免官方默认按 16 像素对齐改变尺寸。
    import imageio.v2 as imageio
    import av
    with av.open(video) as stream:
        fps = float(stream.streams.video[0].average_rate)

    def publish(files, prefix, movie):
        target = Path(out_dir) / Path(movie).name
        first = imageio.imread(files[0])
        fmt = 'yuv444p' if any(n % 2 for n in first.shape[:2]) else 'yuv420p'
        with imageio.get_writer(movie, fps=fps, macro_block_size=1, pixelformat=fmt) as writer:
            for i, path in enumerate(files):
                writer.append_data(imageio.imread(path))
                dest = Path(out_dir) / f'{prefix}_{i:04d}.png'
                os.replace(path, dest)
                files[i] = str(dest)
        os.replace(movie, target)
        return str(target)

    fg_path = publish(fg, 'fg', fg_path)
    alpha_path = publish(alpha, 'alpha', alpha_path)
    scratch.cleanup()
    print("PROGRESS 1 1 matanyone2", file=sys.stderr, flush=True)
    print(json.dumps({"ok": True, "fg": fg, "alpha": alpha,
                      "fg_video": fg_path, "alpha_video": alpha_path},
                     ensure_ascii=False))


def _temporal_smooth(alpha_files, strength):
    """alpha 序列相邻帧加权平均。首尾帧只和邻居平均，中间帧取前后平均。
    只动 alpha，不动前景。
    注意：以前是把全片 alpha 一次读进内存再算（10 秒 1080p 就要
    2GB 以上 float32，4K/长片直接爆内存——跟第 5 轮第 20 条修掉的
    导出内存问题是同一个毛病）。现在只留前后 3 帧在内存里滑动，
    算完一帧立刻写回磁盘。"""
    import numpy as np
    from PIL import Image
    n = len(alpha_files)
    if n < 2:
        return

    def load(i):
        with Image.open(alpha_files[i]) as img:
            # RGBA/LA 的 alpha 在 A 通道：convert("L") 拿的是
            # RGB 亮度，平滑完写回灰度会把 alpha 全换掉。
            if img.mode in ("RGBA", "LA", "PA") or (
                    img.mode == "P" and "transparency" in img.info):
                return np.asarray(
                    img.convert("RGBA"))[..., 3].astype(np.float32)
            if img.mode.startswith("I;16") or img.mode == "I":
                return np.clip(
                    np.asarray(img, dtype=np.float32) / 257.0, 0, 255)
            return np.asarray(img.convert("L")).astype(np.float32)

    def blend(cur, neighbours):
        avg = sum(neighbours) / len(neighbours)
        # 四舍五入：截断会让平滑后的 alpha 系统性偏暗一档。
        return np.clip(np.round(
            (1 - strength) * cur + strength * avg), 0, 255).astype(np.uint8)

    # 先写临时文件、最后统一改名：以前是原地覆盖，中途崩了（断电、
    # 磁盘满）会留下一半平滑一半没平滑的序列，还分不清哪些算过。
    # 现在算完才换，崩了原文件还在，下次重跑就行。
    import os
    tmp_files = [p + ".smooth_tmp" for p in alpha_files]
    try:
        prev = load(0)
        cur = load(1)
        # 首尾帧：和唯一的邻居取平均——把自己也放进平均里，
        # (自己+邻居)/2，跟中间帧 (前+后)/2 是一样的算法。
        Image.fromarray(blend(prev, [prev, cur])).save(tmp_files[0], format="PNG", compress_level=1)
        for i in range(1, n - 1):
            nxt = load(i + 1)
            Image.fromarray(blend(cur, [prev, nxt])).save(tmp_files[i], format="PNG", compress_level=1)
            prev, cur = cur, nxt
        Image.fromarray(blend(cur, [prev, cur])).save(tmp_files[n - 1], format="PNG", compress_level=1)
        for tmp, dst in zip(tmp_files, alpha_files):
            os.replace(tmp, dst)
    finally:
        for tmp in tmp_files:
            if os.path.exists(tmp):
                try:
                    os.remove(tmp)
                except OSError:
                    pass


if __name__ == "__main__":
    try:
        main()
    except SystemExit:
        raise
    except Exception as e:  # noqa: BLE001 - 英文堆栈用户看不懂，包中文
        fail("MatAnyone2 抠像跑失败了：%s\n常见原因：显存不够（换小一档模型/"
             "降分辨率）、权重下坏了（删掉重下）。" % e)

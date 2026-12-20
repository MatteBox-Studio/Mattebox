# -*- coding: utf-8 -*-
"""CopyCat 式样本学习核心：小网络 + 随机裁块训练 + 逐帧推理。

照 Nuke CopyCat 的思路自研等价物（不依赖 Foundry 专有实现）：
给几帧原图 + 修好的 alpha，现场训一个只懂这条片子的小网络
（编码器-解码器 + 残差块 + 跳跃连接），故意过拟合本片，
再逐帧推理整段。v1 只学 RGB -> Alpha。

本文件只管网络/训练/推理/模型文件格式，不管桥参数校验和
文件序列进出（那是 copycat_nodes.py）。torch 延迟导入：
桥启动不背 torch 的导入时间和显存，缺 torch 时由调用方
报 MODULE_NOT_INSTALLED 中文错。
"""
from __future__ import annotations

import math
import os
import random
import time

import numpy as np

# 模型三档（照 Nuke Small/Medium/Large）：base 通道数决定容量。
# medium 对标 CopyCat 默认约 700 万权重。
MODEL_SIZES = {"small": 18, "medium": 33, "large": 48}
MODEL_FORMAT = "mattebox-copycat"
MODEL_VERSION = 1
CHANNELS_IN = "RGB"
CHANNELS_OUT = "Alpha"


class CopycatError(Exception):
    """核心层错误：code 给桥原样透传，message 中文人话。"""

    def __init__(self, code, message):
        super().__init__(message)
        self.code = code
        self.message = message


def _torch():
    try:
        import torch
        return torch
    except Exception as e:  # noqa: BLE001
        raise CopycatError(
            "MODULE_NOT_INSTALLED",
            "样本学习要用 PyTorch，现在这个 Python 环境里导入不了"
            "（%s）。用 MatteBox 自带的 Python 环境启动，或先装 "
            "PyTorch 再跑这个节点。" % e)


def gpu_info():
    """本地 GPU 信息（参数面板只读显示用）。没 torch 也能回。"""
    try:
        torch = _torch()
    except CopycatError:
        return {"available": False, "name": "不可用（缺 PyTorch）",
                "free_bytes": 0, "total_bytes": 0}
    if not torch.cuda.is_available():
        return {"available": False, "name": "不可用（没检测到 CUDA GPU）",
                "free_bytes": 0, "total_bytes": 0}
    try:
        free, total = torch.cuda.mem_get_info(0)
    except Exception:  # noqa: BLE001
        free, total = 0, 0
    return {"available": True,
            "name": torch.cuda.get_device_name(0),
            "free_bytes": int(free), "total_bytes": int(total)}


def pick_device(use_gpu=True):
    torch = _torch()
    if use_gpu and torch.cuda.is_available():
        return torch.device("cuda:0")
    return torch.device("cpu")


def total_steps(epochs, pair_count, batch_size):
    """总步数 = Epochs x 样本对数 / Batch Size（照 Nuke 公式）。"""
    if batch_size <= 0:
        raise CopycatError("PARAM_INVALID", "批大小必须大于 0。")
    return max(1, int(round(epochs * pair_count / batch_size)))


def auto_batch_size(pair_count, crop_size, model_size, use_gpu=True):
    """Batch Auto：按空闲显存估（照 Nuke 按可用显存算）。

    粗估每样本激活显存：裁块像素 x base 通道 x 系数。
    估不准没关系，钳到 4..16 且不超过样本对数（样本少于
    4 时批大小就是样本数，Nuke 手动下限 4 只管手动）。"""
    base = MODEL_SIZES.get(model_size, MODEL_SIZES["medium"])
    info = gpu_info() if use_gpu else {"available": False,
                                       "free_bytes": 0}
    if not info["available"]:
        return max(1, min(4, pair_count))
    per_sample = crop_size * crop_size * base * 220  # 字节，经验系数
    budget = max(0, info["free_bytes"] - 512 * 1024 * 1024)
    batch = int(budget // max(1, per_sample)) if per_sample else 4
    return max(1, min(16, pair_count, max(4, batch)))


def build_model(model_size):
    """编码器-解码器 + 残差 + 跳跃连接，输入 RGB 输出 alpha logits。"""
    torch = _torch()
    nn = torch.nn
    if model_size not in MODEL_SIZES:
        raise CopycatError(
            "PARAM_INVALID",
            "模型大小只能是 small/medium/large，收到的是：%s"
            % model_size)
    base = MODEL_SIZES[model_size]

    def norm(channels):
        groups = 8
        while channels % groups:
            groups //= 2
        return nn.GroupNorm(groups, channels)

    class ResBlock(nn.Module):
        def __init__(self, channels):
            super().__init__()
            self.body = nn.Sequential(
                norm(channels), nn.SiLU(),
                nn.Conv2d(channels, channels, 3, padding=1),
                norm(channels), nn.SiLU(),
                nn.Conv2d(channels, channels, 3, padding=1))

        def forward(self, x):
            return x + self.body(x)

    class Down(nn.Module):
        def __init__(self, cin, cout):
            super().__init__()
            self.conv = nn.Conv2d(cin, cout, 3, stride=2, padding=1)
            self.blocks = nn.Sequential(ResBlock(cout), ResBlock(cout))

        def forward(self, x):
            return self.blocks(self.conv(x))

    class Up(nn.Module):
        def __init__(self, cin, cskip, cout):
            super().__init__()
            self.reduce = nn.Conv2d(cin + cskip, cout, 1)
            self.blocks = nn.Sequential(ResBlock(cout), ResBlock(cout))

        def forward(self, x, skip):
            x = torch.nn.functional.interpolate(
                x, size=skip.shape[-2:], mode="bilinear",
                align_corners=False)
            return self.blocks(self.reduce(torch.cat([x, skip], 1)))

    class CopycatNet(nn.Module):
        def __init__(self):
            super().__init__()
            c = base
            self.stem = nn.Sequential(
                nn.Conv2d(3, c, 3, padding=1), ResBlock(c))
            self.down1 = Down(c, c * 2)
            self.down2 = Down(c * 2, c * 4)
            self.down3 = Down(c * 4, c * 8)
            self.mid = nn.Sequential(ResBlock(c * 8), ResBlock(c * 8))
            self.up2 = Up(c * 8, c * 4, c * 4)
            self.up1 = Up(c * 4, c * 2, c * 2)
            self.up0 = Up(c * 2, c, c)
            self.head = nn.Sequential(
                norm(c), nn.SiLU(), nn.Conv2d(c, 1, 3, padding=1))

        def forward(self, x):
            s0 = self.stem(x)
            s1 = self.down1(s0)
            s2 = self.down2(s1)
            s3 = self.mid(self.down3(s2))
            y = self.up2(s3, s2)
            y = self.up1(y, s1)
            y = self.up0(y, s0)
            return self.head(y)

    return CopycatNet()


def count_parameters(model):
    return sum(p.numel() for p in model.parameters())


def save_model(path, model, model_size, meta):
    """存 .mbcat：权重 + 元数据（通道/样本帧/步数/色彩约定/版本）。"""
    torch = _torch()
    payload = {
        "format": MODEL_FORMAT,
        "version": MODEL_VERSION,
        "model_size": model_size,
        "channels_in": CHANNELS_IN,
        "channels_out": CHANNELS_OUT,
        "state_dict": {k: v.detach().cpu()
                       for k, v in model.state_dict().items()},
        "meta": dict(meta or {}),
        "saved_at": time.strftime("%Y-%m-%d %H:%M:%S"),
    }
    tmp = path + ".tmp"
    try:
        torch.save(payload, tmp)
        os.replace(tmp, path)
    except OSError as e:
        raise CopycatError(
            "DISK_FULL",
            "模型文件写不进去：%s\n%s\n检查数据目录能不能写、"
            "磁盘还有没有空间。" % (path, e))
    return path


def load_model_file(path):
    """读 .mbcat 并校验，返回 (model_size, state_dict, meta)。

    文件不存在/损坏/通道不对都中文报错，不出黑图冒充。"""
    torch = _torch()
    if not path or not os.path.isfile(path):
        raise CopycatError(
            "FILE_NOT_FOUND",
            "模型文件找不到：%s\n先在样本训练节点训一个，或在"
            "参数里重新选 .mbcat 模型文件。" % (path or "（没填）"))
    try:
        payload = torch.load(path, map_location="cpu",
                             weights_only=False)
    except Exception as e:  # noqa: BLE001
        raise CopycatError(
            "MODEL_CORRUPT",
            "模型文件读不出来（可能损坏或不是 .mbcat）：%s\n%s\n"
            "重新训练一份，或换一个检查点文件。" % (path, e))
    if not isinstance(payload, dict) \
            or payload.get("format") != MODEL_FORMAT:
        raise CopycatError(
            "MODEL_CORRUPT",
            "这不是 MatteBox 样本学习模型文件（.mbcat）：%s\n"
            "在参数里选样本训练节点产出的 .mbcat 文件。" % path)
    if payload.get("channels_in") != CHANNELS_IN \
            or payload.get("channels_out") != CHANNELS_OUT:
        raise CopycatError(
            "PARAM_INVALID",
            "模型通道对不上：这个模型是 %s -> %s，样本推理 v1 "
            "只吃 RGB -> Alpha。换一个 v1 训的模型。"
            % (payload.get("channels_in"),
               payload.get("channels_out")))
    model_size = payload.get("model_size")
    if model_size not in MODEL_SIZES:
        raise CopycatError(
            "MODEL_CORRUPT",
            "模型文件里的模型大小不认识：%s（%s）。重新训练一份。"
            % (model_size, path))
    state = payload.get("state_dict")
    if not isinstance(state, dict) or not state:
        raise CopycatError(
            "MODEL_CORRUPT",
            "模型文件里没有权重：%s。重新训练一份。" % path)
    meta = payload.get("meta") or {}
    if not isinstance(meta, dict):
        meta = {}
    return model_size, state, meta


def _alpha_loss(torch, logits, target):
    """alpha 专用损失：BCE + Dice + 边缘加权 L1（实现细节，不暴露参数）。"""
    fn = torch.nn.functional
    bce = fn.binary_cross_entropy_with_logits(logits, target)
    prob = torch.sigmoid(logits)
    inter = (prob * target).sum(dim=(1, 2, 3))
    union = prob.sum(dim=(1, 2, 3)) + target.sum(dim=(1, 2, 3))
    dice = 1.0 - ((2.0 * inter + 1.0) / (union + 1.0)).mean()
    # 边缘带：GT 梯度大的地方权重拉高，发丝半透明区单独照顾。
    gx = torch.zeros_like(target)
    gy = torch.zeros_like(target)
    gx[:, :, :, 1:] = (target[:, :, :, 1:] - target[:, :, :, :-1]).abs()
    gy[:, :, 1:, :] = (target[:, :, 1:, :] - target[:, :, :-1, :]).abs()
    edge = torch.clamp((gx + gy) * 4.0, 0.0, 1.0)
    edge = fn.max_pool2d(edge, 5, stride=1, padding=2)
    weight = 1.0 + 4.0 * edge
    l1 = (weight * (prob - target).abs()).sum() / weight.sum()
    return bce + dice + 2.0 * l1


def _random_crop(rng, rgb, alpha, crop):
    """从一对样本里随机裁 crop x crop（图比裁块小就反射填充）。"""
    h, w = alpha.shape
    pad_h = max(0, crop - h)
    pad_w = max(0, crop - w)
    if pad_h or pad_w:
        rgb = np.pad(rgb, ((0, pad_h), (0, pad_w), (0, 0)),
                     mode="reflect")
        alpha = np.pad(alpha, ((0, pad_h), (0, pad_w)), mode="reflect")
        h, w = alpha.shape
    y = rng.randint(0, h - crop)
    x = rng.randint(0, w - crop)
    return (rgb[y:y + crop, x:x + crop],
            alpha[y:y + crop, x:x + crop])


def train(pairs, *, model_size="medium", epochs=10000, batch_size=8,
          crop_size=256, multi_resolution=True, use_gpu=True,
          initial_state=None, start_step=0, seed=1234,
          progress=None, checkpoint=None, contact=None,
          checkpoint_interval=1000, contact_interval=100,
          stop_check=None):
    """训练主循环。pairs=[(rgb uint8 HxWx3, alpha float32 HxW), ...]。

    progress(step, total, loss) 每步回调；checkpoint(step, model,
    loss_history) 到间隔回调；contact(step, model) 到预览间隔回调；
    stop_check() 每步调用，抛异常即停（桥的 TASK_STOPPED）。
    返回 (model, loss_history, done_step, total)。
    """
    torch = _torch()
    if len(pairs) < 2:
        raise CopycatError(
            "PARAM_INVALID",
            "样本太少：至少标记 2 帧样本才能训练（建议 6 帧起步，"
            "姿势极值/道具出现/遮挡各来一帧）。")
    total = total_steps(epochs, len(pairs), batch_size)
    if start_step >= total:
        raise CopycatError(
            "PARAM_INVALID",
            "已经训到第 %d 步，总步数只有 %d 步（轮数 %d x 样本 "
            "%d / 批大小 %d）。想接着训就把轮数加大，或点开始"
            "训练从头训。" % (start_step, total, epochs,
                              len(pairs), batch_size))
    device = pick_device(use_gpu)
    model = build_model(model_size).to(device)
    if initial_state is not None:
        try:
            model.load_state_dict(initial_state)
        except Exception as e:  # noqa: BLE001
            raise CopycatError(
                "MODEL_CORRUPT",
                "初始权重和当前模型大小对不上（%s）。初始权重选"
                "检查点时，模型大小要和那个检查点一致。" % e)
    optimizer = torch.optim.AdamW(model.parameters(), lr=1.5e-3,
                                  weight_decay=1e-4)
    rng = random.Random(seed + start_step)
    loss_history = []
    model.train()
    step = start_step
    while step < total:
        if stop_check is not None:
            stop_check()
        step += 1
        # 多分辨率三阶段（照 Nuke）：1/4 -> 1/2 -> 全分辨率。
        if multi_resolution:
            frac = step / total
            scale = 0.25 if frac <= 0.4 else 0.5 if frac <= 0.7 else 1.0
        else:
            scale = 1.0
        batch_rgb = []
        batch_alpha = []
        for _ in range(batch_size):
            rgb, alpha = pairs[rng.randrange(len(pairs))]
            crop_rgb, crop_alpha = _random_crop(
                rng, rgb, alpha, crop_size)
            if rng.random() < 0.5:  # 水平翻转，内部增强不暴露开关
                crop_rgb = crop_rgb[:, ::-1]
                crop_alpha = crop_alpha[:, ::-1]
            batch_rgb.append(np.ascontiguousarray(crop_rgb))
            batch_alpha.append(np.ascontiguousarray(crop_alpha))
        x = torch.from_numpy(np.stack(batch_rgb)).to(device)
        x = x.permute(0, 3, 1, 2).float() / 255.0
        y = torch.from_numpy(np.stack(batch_alpha)).to(device)
        y = y.unsqueeze(1).float()
        if scale < 1.0:
            size = max(16, int(crop_size * scale))
            x = torch.nn.functional.interpolate(
                x, size=(size, size), mode="bilinear",
                align_corners=False)
            y = torch.nn.functional.interpolate(
                y, size=(size, size), mode="bilinear",
                align_corners=False)
        # 学习率余弦衰减到 10%。
        lr = 1.5e-3 * (0.1 + 0.9 * 0.5
                       * (1 + math.cos(math.pi * step / total)))
        for group in optimizer.param_groups:
            group["lr"] = lr
        optimizer.zero_grad(set_to_none=True)
        logits = model(x)
        loss = _alpha_loss(torch, logits, y)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(model.parameters(), 5.0)
        optimizer.step()
        loss_value = float(loss.detach().cpu())
        loss_history.append([step, loss_value])
        if progress is not None:
            progress(step, total, loss_value)
        if contact is not None and contact_interval > 0 \
                and (step % contact_interval == 0 or step == total):
            model.eval()
            try:
                contact(step, model)
            finally:
                model.train()
        if checkpoint is not None and checkpoint_interval > 0 \
                and (step % checkpoint_interval == 0 or step == total):
            checkpoint(step, model, loss_history)
    return model, loss_history, step, total


PREDICT_TILE = 448
PREDICT_OVERLAP = 112


def _tile_starts(dim, tile=PREDICT_TILE, overlap=PREDICT_OVERLAP):
    """分块起点：最后一块贴齐边缘，保证每块都是完整 tile 大小
    （边缘小块会改变网络看到的尺度，alpha 明显漂移）。"""
    if dim <= tile:
        return [0]
    starts = list(range(0, dim - tile + 1, tile - overlap))
    if starts[-1] != dim - tile:
        starts.append(dim - tile)
    return starts


def predict_alpha(model, rgb, device, fp16=False):
    """单帧推理：rgb uint8 HxWx3 -> alpha float32 HxW（0..1）。

    分块推理（448 块 + 112 重叠羽化拼接）。块大小不能图大：
    网络在 256 裁块上训练，GroupNorm 统计随块内前景占比漂移，
    2026-12-19 fat_mis 真实样本实测 1024 块会把人物右半身
    吃掉（与 Roto 基线 IoU 约 0.77），448 块 IoU 约 0.98。
    整帧直推同样不可靠，一律分块。"""
    torch = _torch()
    model.eval()
    h, w = rgb.shape[:2]
    tile = PREDICT_TILE
    overlap = PREDICT_OVERLAP
    if h <= tile and w <= tile:
        return _predict_tile(torch, model, rgb, device, fp16)
    out = np.zeros((h, w), dtype=np.float64)
    weight = np.zeros((h, w), dtype=np.float64)
    ys = _tile_starts(h, tile, overlap)
    xs = _tile_starts(w, tile, overlap)
    for y0 in ys:
        for x0 in xs:
            y1, x1 = min(h, y0 + tile), min(w, x0 + tile)
            patch = rgb[y0:y1, x0:x1]
            alpha = _predict_tile(torch, model, patch, device, fp16)
            wy = np.ones(y1 - y0)
            wx = np.ones(x1 - x0)
            ramp = np.linspace(0.05, 1.0, overlap)
            if y0 > 0:
                wy[:overlap] = np.minimum(wy[:overlap], ramp)
            if y1 < h:
                wy[-overlap:] = np.minimum(wy[-overlap:], ramp[::-1])
            if x0 > 0:
                wx[:overlap] = np.minimum(wx[:overlap], ramp)
            if x1 < w:
                wx[-overlap:] = np.minimum(wx[-overlap:], ramp[::-1])
            wgt = np.outer(wy, wx)
            out[y0:y1, x0:x1] += alpha * wgt
            weight[y0:y1, x0:x1] += wgt
    return np.clip(out / np.maximum(weight, 1e-6), 0, 1).astype(
        np.float32)


def _predict_tile(torch, model, rgb, device, fp16):
    x = torch.from_numpy(np.ascontiguousarray(rgb)).to(device)
    x = x.permute(2, 0, 1).unsqueeze(0).float() / 255.0
    # 网络下采样 8 倍：补到 8 的倍数，推理完裁回来。
    h, w = rgb.shape[:2]
    pad_h = (8 - h % 8) % 8
    pad_w = (8 - w % 8) % 8
    if pad_h or pad_w:
        x = torch.nn.functional.pad(x, (0, pad_w, 0, pad_h),
                                    mode="reflect")
    with torch.no_grad():
        if fp16 and device.type == "cuda":
            with torch.autocast("cuda", dtype=torch.float16):
                logits = model(x)
        else:
            logits = model(x)
        alpha = torch.sigmoid(logits.float())[0, 0]
    return alpha[:h, :w].cpu().numpy().astype(np.float32)


def contact_sheet(model, pairs, device, crop_size=256, seed=7):
    """三联预览图（照 Nuke contact sheet）：三行随机裁块，
    每行 输入 / 正确答案 / 当前输出。返回 PIL Image。"""
    from PIL import Image, ImageDraw
    rng = random.Random(seed)
    rows = []
    cell = min(crop_size, 256)
    for _ in range(3):
        rgb, alpha = pairs[rng.randrange(len(pairs))]
        crop_rgb, crop_alpha = _random_crop(rng, rgb, alpha, cell)
        pred = predict_alpha(model, crop_rgb, device)
        gt = np.repeat((np.clip(crop_alpha, 0, 1) * 255)
                       .astype(np.uint8)[..., None], 3, axis=2)
        out = np.repeat((np.clip(pred, 0, 1) * 255)
                        .astype(np.uint8)[..., None], 3, axis=2)
        rows.append(np.concatenate([crop_rgb, gt, out], axis=1))
    sheet = np.concatenate(rows, axis=0)
    image = Image.fromarray(sheet)
    draw = ImageDraw.Draw(image)
    for i, label in enumerate(("Input", "Ground Truth", "Output")):
        draw.rectangle([i * cell, 0, i * cell + 118, 18],
                       fill=(0, 0, 0))
        draw.text((i * cell + 4, 3), label, fill=(255, 220, 120))
    return image

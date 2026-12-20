# 精修模块（ViTMatte / MEMatte / BiRefNet 系）

- 环境：Python 3.10+，torch、transformers、torchvision、timm、Pillow、numpy
  （`pip install -r modules/vitmatte/requirements.txt`）。
- 权重：放 `models/vitmatte/` 里，不放这里。
- 入口：`runner.py`，只对关键帧用，不要全片跑。
- 缺这个文件夹：精修节点置灰。

## 支持的权重形态（runner 按权重路径/目录内容自动认架构）

| 权重 | 位置 | 架构 | 说明 |
|---|---|---|---|
| `ViTMatte_S_DIS.pth` / `ViTMatte_B_DIS.pth` | `models/vitmatte/` | ViTMatte | 单文件 state dict，按文件名本地构建结构（不联网） |
| `ViTMatte-B/` | `models/vitmatte/` | ViTMatte | Hugging Face 目录（`config.json`、`preprocessor_config.json`、`pytorch_model.bin`） |
| `mam2_matter.pth` | `models/vitmatte/` | MEMatte ViT-S | 键是 `{"model": {backbone.*, decoder.*}}`；网络定义内置在 `mematte/` |
| `BiRefNet/` | `models/vitmatte/` | BiRefNet | 目录里带 `config.json`、`birefnet.py`、`BiRefNet_config.py`、`model.safetensors`；1024 输入 |
| `BiRefNet_HR-matting/` | `models/vitmatte/` | BiRefNet | 同上目录结构；2048 输入，发丝抠图 |
| `Lucida/` | `models/vitmatte/` | BiRefNet | 同上目录结构（基于 BiRefNet_HR 微调）；2048 输入 |

参数语义：ViTMatte / MEMatte 把 trimap 喂给模型只算不确定带；BiRefNet 系
只看原图（整图重抠），trimap 用来约束结果——核心区（腐蚀后）强制前景、
外扩范围外强制背景、中间带取模型软 alpha，所以 `threshold`、`core_erode`、
`outer_dilate` 对各架构都真实生效。去溢色、羽化、模糊、收缩/扩张统一在
`runner.py` 的后处理里生效。

## 第三方代码

`mematte/` 目录里的网络定义来自
[Matting-Anything-2](https://github.com/ChenyiZhang007/Matting-Anything-2)
（commit `6b60ac0280fa0607df13509f5bd78e9d005f787c`，Apache-2.0，许可证见
`mematte/LICENSE`），为离线推理做了最小适配（去掉了训练期 fairscale 依赖，
`sam2` 的 `LayerNorm2d` 改为本地实现，`timm.models.layers` 改为 `timm.layers`）。
`BiRefNet` 系的 `birefnet.py`、`BiRefNet_config.py` 来自权重目录自带的
Hugging Face 自定义代码（MIT）。

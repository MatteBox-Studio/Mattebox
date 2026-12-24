# 来源与许可（pixelmatte_vendor）

本目录是 PixelMatte 官方推理实现的本地适配版，只保留 MatteBox
用到的推理路径，结构与权重键名与官方一致，代码按本机环境
（Python 3.10 / torch 2.9 / RTX 5060 Ti 16GB）改写了显存与
兼容性相关的部分，改动点写在各文件头。

## PixelMatte（prx_model.py）

- 官方仓库：https://github.com/White-YC/pixelmatte
  （Baihan Yang 等，High-Fidelity Image Matting with
  Pixel-Space Diffusion Transformers）
- 许可：Apache License 2.0
  （https://www.apache.org/licenses/LICENSE-2.0）
- 只适配 PRX-7B 骨干路径（官方 `pixelmatte/prx.py` +
  `refiner.py` + `trimap.py` 的口径，LayerShift 从
  `hidream.py` 单独抽出）；HiDream-8B 及其 third_party
  代码没有带进来。PRX 骨干本身源自 Photoroom PRX /
  diffusers 的 PRXTransformer2DModel（Apache-2.0）。

## 权重

权重不在本目录：PixelMatte PRX-7B 在
`models/PixelMatte-PRX-7B/`（Apache-2.0）。本模块不联网下载权重。

## PixelMatte HiDream-8B（hidream_model.py + hidream_vendor/）

- 2026-12-22 加入。官方 `pixelmatte/hidream.py`（Apache-2.0）
  适配为 hidream_model.py；骨干代码
  `pixelmatte/third_party/hidream/`（HiDream-O1，MIT）原样
  放 hidream_vendor/，其 LICENSE 在该目录内。
- 权重：1038lab/PixelMatte 的 FP8 单文件
  `pixelmatte_hidream_8b_fp8.safetensors`（Apache-2.0），在
  `models/PixelMatte-HiDream-8B-FP8/`，LICENSE 文件随目录。

- 本地改动（2026-12-22 实测后）：`hidream_vendor/qwen3_vl_transformers.py`
  三处 `@check_model_inputs` 改 `@check_model_inputs()`。本机
  transformers 4.57.3 里它是装饰器工厂，裸用会把 forward 函数本身
  当参数吞掉、调用时报 unexpected keyword 'input_ids'；其余与官方
  逐字一致。

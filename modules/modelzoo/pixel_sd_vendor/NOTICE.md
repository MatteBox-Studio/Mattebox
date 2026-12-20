# 来源与许可（pixel_sd_vendor）

本目录是两个官方推理实现的本地适配版，只保留 MatteBox 用到的
推理路径，结构与权重键名与官方一致，代码按本机环境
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

## SDMatte（sdmatte_model.py）

- 官方仓库：https://github.com/vivoCameraResearch/SDMatte
  （Longfei Huang 等，Grafting Diffusion Models for
  Interactive Matting，ICCV 2025）
- 许可：MIT License
- 只适配 SDMatte / SDMatte+ 的模型本体
  （官方 `modeling/SDMatte/meta_arch.py` +
  `utils/replace.py` 的 CustomUNet 改动 +
  `utils/utils.py` 的 conv_in/aux_conv_in 口径）。
  官方的 detectron2 只用于配置实例化、checkpoint 加载、
  数据与评估管线，本适配版全部绕开，不依赖 detectron2。
  底座是 Stable Diffusion 2 的 UNet/VAE/CLIP 文本编码器
  结构（经 diffusers/transformers 构造），权重来自官方
  SDMatte.pth / SDMatte_plus.pth。

## 权重

权重不在本目录：PixelMatte PRX-7B 在
`models/PixelMatte-PRX-7B/`（Apache-2.0），SDMatte 在
`models/SDMatte/`（MIT）。本模块不联网下载权重。

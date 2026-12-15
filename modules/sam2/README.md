# 粗选模块（SAM2 / SAM3 / EfficientTAM）

- 环境：Python 3.10+，torch（CUDA 12.8+，5060 Ti 需新版 torch），
  `pip install git+https://github.com/facebookresearch/sam2.git`
- 没网：仓库根 `依赖\offline_wheels` 里是全套 wheels（cu128 / cp310），
  `依赖\sam2-main.zip` 是官方源码；装法见根 README 的
  「离线装 Python 环境」。
- 权重：放 `models/sam2/` 里，不放这里。文件名见 `bridge/models_catalog.py`。
- 入口：`runner.py`（桥用子进程调它，stdin 传 JSON，stdout 最后一行回 JSON）。
- 缺这个文件夹：粗选页置灰，软件照常打开，不影响其他页。

## 其他粗选模型

以下版本在 Windows、Python 3.10、torch 2.9.1+cu128、torchvision 0.24.1+cu128 环境验证。使用应用自带 Python 执行安装命令。

- SAM3 和 SAM3.1 分别读取 `sam3.pt` 和 `sam3.1_multiplex.pt`。在 Hugging Face 获得官方授权后手动下载。需要 NVIDIA 显卡。安装 `python -m pip install -r modules/sam2/requirements-sam3.txt`，再安装 [SAM3 官方源码](https://github.com/facebookresearch/sam3/tree/e5c4f025d249bee7882e25251e6c331f3830d101) `python -m pip install --no-deps --no-build-isolation ./sam3-main`。分词词表随源码安装。
- EfficientTAM S 512 使用 `efficienttam_s_512x512.pt`。使用 [官方源码](https://github.com/yformer/EfficientTAM/tree/abcd061ebd3cc6e7527d152d75b890126aaa53f6)，在源码根目录的 `MANIFEST.in` 加入 `recursive-include efficient_track_anything/configs *.yaml`，确保打包配置文件。在已装 SAM2 的环境中设置 PowerShell 环境变量 `$env:Efficient_Track_Anything_BUILD_CUDA='0'` 后执行 `python -m pip install --no-build-isolation --no-deps ./EfficientTAM-main`。

## 帧格式（改过，别退回去）

官方 `init_state(video_path=文件夹)` 只枚举「纯数字名 + .jpg/.jpeg」
的文件，且用 `int(文件名)` 排序——流水线的 `frame_0000.png` 一个都读不到。
runner 现在在 `out_dir` 下建一个同卷临时目录，把 PNG 硬链接成
`0.jpg`、`1.jpg`…（跨卷才退回复制），同步读完马上删。Pillow 按文件
内容解码，所以链接到 PNG 不会被当坏 JPG，也不需要二次压缩。

内部帧号就是文件名，所以 `frame_idx`、打点坐标和 `mask_####.png` 的
帧号一直是同一套，不用换算。

顺带一个已知开销：SAM2 视频预测器会把整段帧缓存在内存里（统一缩放到
1024×1024 后每帧约 12MB），所以 300 帧的 4K 片段大约要吃 3.5GB 内存，
更长的片段要先切段。显存这边已经用 `offload_video_to_cpu=True` 让帧
留在内存、不进显存。

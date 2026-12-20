# matanyone_e_vendor

MatAnyone-E 官方推理代码的 vendor。MatAnyone-E 没有 pip 包可用
（pyproject 依赖一长串且 torch==2.13.0 与 PC 的 2.9.1 对不上），
所以整包搬 matanyone_e/（约 240KB），只删两个用不到的文件、
打四处离线补丁。

## 来源与许可证

- 上游：https://github.com/Shuyun-Wang/MatAnyone-E（本地克隆 repos/MatAnyone-E）
- 许可证：S-Lab License 1.0，见 LICENSE。非商业使用，分发保留声明。

## vendor 范围

搬了：matanyone_e/ 全包（model / inference / utils / config），
含 config 的 eval_matanyone_config.yaml、model/base.yaml 与
hydra/job_logging 两份 yaml（compose 时要）。

没搬：cli.py（要 typer，本项目不用命令行）、
utils/download_util.py（在线下载权重，本地权重已就位）、
evaluation/、inference_matanyone_e.py（其逐帧逻辑已改写进
../sam2mat_matanyone_e.py 的帧序列口径）。

## 与官方的差异（四处补丁，均在文件内注释）

1. model/matanyone_e.py：去掉 huggingface_hub 的
   PyTorchModelHubMixin（只服务 from_pretrained 在线下载）。
   inference/inference_core.py 里按字符串建网的分支改为明确报错。
2. inference/inference_core.py：tqdm / imageio 改可选导入
   （只在 process_video 里用，本项目逐帧 step 不走它）。
3. utils/inference_utils.py：av 改可选导入（只在读视频文件时用，
   runner 传帧序列）。gen_dilate / gen_erosion 原样保留。
4. utils/get_default_model.py 重写：initialize_config_module 指向
   包内 config（可重复调用）；强制 model.pretrained_resnet=False
   禁止建网时联网下载 ResNet 预训练（完整权重已含编码器，官方
   默认 True 是离线坑）；weights_only=True + strict=True 加载。

## 依赖（PC 环境核对）

真用到的：torch / torchvision / numpy / opencv / Pillow /
hydra-core / omegaconf，均已装。pyproject 里其余
（cython、thinplate、hickle、tensorboard、pycocotools、gradio、
gdown、PySide6、netifaces、cchardet、easydict、pyqtdarktheme、
xlsxwriter、gitpython、charset-normalizer 等）是训练/GUI/评测
依赖，推理路径不 import，不用装。torch 版本官方钉 2.13.0，
PC 是 2.9.1+cu128，推理代码没用到新 API 的迹象，但未实测。

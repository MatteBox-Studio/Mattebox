# powerpaint_vendor

PowerPaint v2-1（BrushNet_CA 版）的模型定义，vendored 官方代码。
`lama_powerpaint.py` 的 PowerPaint 路径从这里 import
`BrushNetModel` 与 `UNet2DConditionModel`。

## 来源与许可证

- 官方仓库：https://github.com/open-mmlab/PowerPaint
- 钉住的 commit：`5b4c3d52291709fcec2a1870d987da693fd3549c`
  （2024-08-29，本地克隆 `work/repos/PowerPaint` 的 HEAD；
  本目录文件从该 commit 的官方 raw 文件取得，sha256 与本地克隆逐一一致）
- 许可证：MIT License（Copyright (c) 2024 OpenMMLab），见 `LICENSE`。
  其中 `unet_2d_condition.py` / `unet_2d_blocks.py` 本身是官方从
  diffusers fork 的文件，文件头保留 HuggingFace 的 Apache-2.0 声明。

| 本目录文件 | 官方路径 | 说明 |
|---|---|---|
| `BrushNet_CA.py` | `powerpaint/models/BrushNet_CA.py` | BrushNet_CA 本体（保留交叉注意力吃任务提示），除文件头注外未改 |
| `unet_2d_condition.py` | `powerpaint/models/unet_2d_condition.py` | fork 版 UNet，除文件头注外未改 |
| `unet_2d_blocks.py` | `powerpaint/models/unet_2d_blocks.py` | fork 版 UNet blocks，另有一处兼容垫片（见下） |
| `__init__.py` | `powerpaint/models/__init__.py` | 导出与官方一致，docstring 为本目录补的来源说明 |
| `LICENSE` | `LICENSE` | MIT 原文，未改 |

权重不在本目录：`models/PowerPaint-v2-1/`（BrushNet safetensors +
pytorch_model.bin + realisticVisionV60B1_v51VAE 底模）。本模块不联网下载。

## 为什么连 UNet / blocks 一起 vendor（不能只 vendor BrushNet）

主线 diffusers 没有 BrushNet：实测 PC 的 diffusers 0.35.2 里没有
`BrushNetModel`（BrushNet 只在 TencentARC/BrushNet 的 diffusers fork 里）。
更关键的是注入接口主线也没有——已对 diffusers 0.35.2 源码逐项核过：

- 主线 `UNet2DConditionModel.forward` 只有 ControlNet/T2I 的
  `down_block_additional_residuals` / `mid_block_additional_residual` /
  `down_intrablock_additional_residuals`，没有 BrushNet 的
  `down_block_add_samples` / `mid_block_add_sample` /
  `up_block_add_samples`。两者语义不同：ControlNet 残差加在跳连上，
  BrushNet 残差逐层加进 down/up block 内部（每个 resnet/attention
  之后和 down/up sampler 之后各一份），不能用主线参数冒充。
- 主线 up blocks 的 forward 没有 `return_res_samples`，
  BrushNet 前向靠它收集逐层残差再过 `brushnet_up_blocks`。

所以官方 app.py 用的就是这套 fork UNet + blocks，这里原样 vendor。
runner 里 UNet 也必须用 vendor 版（底模权重键名与主线一致，
`from_pretrained` 照常吃 realisticVision 的 unet 目录）；
VAE / 调度器 / 文本编码器仍用主线 diffusers / transformers。

## 与主线 diffusers 0.35.2 的兼容核查（离线静态核查）

官方钉的是 diffusers 0.27.0；PC 是 0.35.2。已下载 0.35.2 wheel
逐项核对（未在 PC 真跑）：

- 三个文件 import 的全部 diffusers 名字在 0.35.2 都存在且路径未变：
  `configuration_utils`、`models.attention_processor`、
  `models.embeddings`、`models.modeling_utils`、`models.activations`、
  `models.normalization`、`models.resnet`（含 Downsample2D/Upsample2D
  等 re-export）、`models.transformers.transformer_2d` /
  `dual_transformer_2d`、`loaders`（PeftAdapterMixin /
  UNet2DConditionLoadersMixin）、`utils`（USE_PEFT_BACKEND / BaseOutput /
  deprecate / scale_lora_layers 等）、`utils.torch_utils.apply_freeu`。
  即 fork 特有模块只有上面 vendor 的两个文件，其余全部走主线等价模块，
  无需替换 import。
- vendor 代码传给主线类的全部 kwargs（Transformer2DModel、
  ResnetBlock2D、Downsample2D/Upsample2D、各类 embedding 等）
  用 AST 对 0.35.2 签名核过，无已删除参数；位置参数顺序未变。
- `Attention.get_processor(return_deprecated_lora=True)`、
  `set_attention_slice`、`sliceable_head_dim` 在 0.35.2 仍在
  （runner 的 attention slicing 另有 try/except 兜底）。
- `ModelMixin.from_pretrained(torch_dtype=..., subfolder=...,
  local_files_only=True)` 在 0.35.2 仍支持；config 里多余的键
  会被 load_config 过滤为 unused_kwargs，不会让 vendor UNet 构造报错。
  注意 vendor UNet 与主线一样：config 的 `num_attention_heads`
  非 null 时直接报错（SD1.5 系 config 该项为 null，
  realisticVision 的实际 config 未在离线侧见过，真跑时确认）。

### 唯一的代码垫片

`unet_2d_blocks.py` 里调用主线 ResnetBlock2D / Downsample2D /
Upsample2D 时去掉了 `scale=...` 传参（共 47 处）：主线 0.35.2
已弃用该参数，传了只发 FutureWarning 并忽略、1.0.0 移除；
去掉不改变计算（LoRA scale 本来就不走这条路）。
vendor 块自身的 `scale` 形参和 `unet_2d_condition.py` 里
传给 vendor DownBlock2D/UpBlock2D 的 `scale=lora_scale` 保留原样。

## 接口（与 lama_powerpaint.py 现有调用对齐）

- `BrushNetModel(**kwargs)`：runner 传的全部参数
  （in_channels / conditioning_channels=5 / down_block_types /
  mid_block_type / up_block_types / block_out_channels /
  cross_attention_dim / attention_head_dim / num_attention_heads 等）
  与官方 `__init__` 签名逐一对得上；`down_blocks[0].has_cross_attention`
  为 True；权重 `load_state_dict(strict=True)` 吃
  `diffusion_pytorch_model.safetensors`（键名即官方结构：
  conv_in_condition / brushnet_down_blocks / brushnet_mid_block /
  brushnet_up_blocks / down_blocks / mid_block / up_blocks）。
- `brushnet(sample, timestep, encoder_hidden_states=..., brushnet_cond=...,
  conditioning_scale=1.0, guess_mode=False, return_dict=False)`
  返回 `(down_res_list, mid_res, up_res_list)`。
- `UNet2DConditionModel.from_pretrained(base, subfolder="unet", ...)`；
  forward 接受 `down_block_add_samples=list(...)` /
  `mid_block_add_sample=...` / `up_block_add_samples=list(...)`。
  注意官方 forward 会 `pop(0)` 消费传入的 list，runner 每步传新 list。

## 未验证

离线只做了 py_compile 与上面的静态签名核查。真跑（权重 strict 加载、
from_pretrained、fp16 前向、显存）由协调者在 PC 上做：
python3.10 / torch2.9.1+cu128 / diffusers0.35.2 /
accelerate1.15.0 / transformers4.57.3。

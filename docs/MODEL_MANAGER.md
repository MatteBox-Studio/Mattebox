# 模型管理

打开：菜单「模型管理 → 打开模型管理」（参数面板模型下拉旁也有入口）。

## 列表

全部 23 个模型，每个名字后面有一行备注，备注里写了大小 + 速度/画质
（行上没有单独的大小列），
例如：`mobilenetv3：16MB，超轻，速度最快，画质差一点`。
版本是在各节点的模型下拉里选的（粗选节点选 SAM2 档、抠像节点选 MatAnyone 1/2、
CorridorKey 节点选绿/蓝幕、精修节点选 ViTMatte / MEMatte / BiRefNet 系），
不是在模型管理列表里下拉选版本。
RVM、VideoMaMa 和旧单文件版 BiRefNet 还没接通，不会出现在节点下拉里（模型管理里仍可查看/下载）。

| 模块 | 模型 | 备注 |
|---|---|---|
| 粗选 sam2 | sam2.1_hiera_tiny | 约156MB，超轻，速度最快，画质最差，只适合快速试 |
|  | sam2.1_hiera_small | 约184MB，轻，速度快，日常够用 |
|  | sam2.1_hiera_base_plus | 约324MB，平衡，画质和速度都好，5060 Ti 推荐 |
|  | sam2.1_hiera_large | 约898MB，最重，画质最好，慢很多 |
|  | EfficientTAM_s_512 | 约136MB，轻量跟踪备选，速度快，边缘差一点 |
|  | SAM3 | 约3.45GB，文字/概念提示分割，门控：HF 申请权限后手动下载，应用内下不了 |
|  | SAM3.1 | 多目标复用，门控：HF 申请权限后手动下载，应用内下不了 |
| 抠像 matanyone2 | MatAnyone 1 | 141MB，老版，速度快一点，复杂背景容易认错 |
|  | MatAnyone 2 | 约141MB，新版，头发和复杂背景稳很多，5060 Ti 推荐 |
|  | VideoMaMa | 扩散模型，另需 SVD 基础模型约 20GB，UNet 约 3GB，合计约 23GB，下载时预留 25GB 磁盘，显存要求很高，5060 Ti 未验证，备选 |
| 抠像 rvm | RVM mobilenetv3 | 16MB，超轻，速度最快，画质差一点 |
|  | RVM resnet50 | 约108MB，比 mobilenet 画质好，备选 |
| 抠像 corridorkey | CorridorKey 绿幕 | 约399MB，绿幕专用，素材+粗蒙版提示出前景+Alpha，非商用 |
|  | CorridorKey 蓝幕 | 约399MB，蓝幕专用，素材+粗蒙版提示出前景+Alpha，非商用 |
| 精修 vitmatte | vitmatte-small | 103MB，小版，快，修一般边缘够用 |
|  | vitmatte-base | 387MB，大版，慢一点，头发丝更细，推荐 |
|  | MEMatte ViT-S | 约117MB，S 版快，高分辨率备选（mam2_matter.pth，已接入） |
|  | MEMatte ViT-B | B 版细，高分辨率备选，官方只在 Google Drive 提供，需手动放 |
|  | BiRefNet（单文件 .pth） | 旧单文件版，暂未接入 runner，需手动下载 .pth 放到 models/vitmatte/ |
|  | ViTMatte-B（目录版） | 约387MB，Hugging Face 目录（config.json + preprocessor_config.json + pytorch_model.bin），离线直接加载 |
|  | BiRefNet 通用分割（目录版） | 约444MB，整图重抠 + 粗蒙版约束，1024 输入，MIT 协议 |
|  | BiRefNet HR-Matting（目录版） | 约444MB，发丝级抠图，2048 输入，整图重抠 + 粗蒙版约束，MIT 协议 |
|  | Lucida（目录版） | 约885MB，BiRefNet_HR 微调的发丝抠图模型，2048 输入，整图重抠 + 粗蒙版约束，MIT 协议 |

目录型权重（`dir=True` 的四行）没有单文件直链：把整个目录（如 `ViTMatte-B/`）
拷到 `models/vitmatte/` 里即可，目录里要有 `config.json`、模型代码和权重文件；
缺文件/权重损坏/大小不对会中文报错说明缺什么。本机归档
`F:\MatteBox\archive\models\` 已备好这四份。精修节点里 ViTMatte / MEMatte 用
trimap 只算不确定带；BiRefNet 系只用原图预测软 alpha，再用 trimap 约束
（核心区=前景、外扩外=背景、中间带取模型 alpha），三个 trimap 参数都真实生效。

每行显示：名字、备注、已安装 / 未安装（没直接下载链接的写“需手动下载”）、
进度条。大小、版本、来源、协议在模型目录（`bridge/models_catalog.py`）里查，
列表行上不显示。

## 下载

- 每行独立进度条：百分比、速度（MB/s）；总大小未知时显示已下多少 MB。
  没有剩余时间显示。
- 支持同时下多个，默认并行 3 个（写死在桥里，界面上改不了，Phase 2 再加设置）。
  超过 3 个会排队，等有空位再自动启动。
- 断点续传：断了接着下，不用从头来。暂停/继续/取消都已接通
  （下了一半的 `.part` 留着，下次接着下）。
- 下完校验：EfficientTAM、BiRefNet、CorridorKey 绿/蓝有 SHA256
  校验值，下完对 SHA256，对不上就报错、删掉重下，不直接用坏
  文件；其余模型没有 SHA256，
  按大小校验（容差 max(256KB, 1%)），差太多也报错重下。
  下到网页（仓库主页当下载地址时）会直接报错，不会把网页存成权重文件。
- 下载源：先走国外直链（GitHub / Hugging Face 官方），不通自动换国内镜像
  （HF Mirror）。界面上不能手动切源。
- 下载只进 `models/<模块>/` 子文件夹，环境和代码不混进去。

## 离线下载流程

1. 只拷 `MatteBox.exe` + `core/` 去联网电脑。
2. 打开软件 → 模型管理，下载要的模型。
3. 把 `models/` 文件夹拷回离线电脑，软件一扫就认出来。
4. 缺 `modules/<模块>/`（模块代码）或只缺权重时软件照常打开，
   跑到那个节点中文报错；模型管理里显示“未下载”。

## 门控模型

SAM3 / SAM3.1 是门控仓库：应用内下不了（下载器不带登录/token，
点了也是 401）。先在 Hugging Face 网页上申请权限，批了之后在浏览器里
手动下载权重文件，都放到 `models/sam2/` 里（SAM3 和 SAM3.1 都放 sam2 模块目录），
软件一扫就认出来。没批就下载会报 401/403，模型管理里会写清原因。

## 大小更正

SAM2 tiny 约 156MB（38.9M 参数），不是约 40MB。规格书初稿写错过，
这里已按下载大小更正。

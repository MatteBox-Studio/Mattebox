# MatteBox

**影视抠像软件：一句话，SAM2 粗选跟踪 + MatAnyone 2 时间抠像 / CorridorKey 绿幕蓝幕抠像 + ViTMatte 精修，出前景和 alpha，进 Resolve / Nuke / AE 合成。**

- 离线用：模型下载一次，之后全程离线。
- 显卡：RTX 5060 Ti（16GB 推荐，8GB 把分辨率降一档）。
- 非商业：MatAnyone 2 是 NTU S-Lab 1.0、CorridorKey 是 CORRIDOR KEY LICENCE 1.0 协议，只能公益、YouTube 不开广告用（见下面“协议警告”）。

> 当前版本：**0.1.0（节点版，2026-12-12 起无左导航）**。Linux 上 Qt 6.8.2
> 编译、节点图/画布自检、Python 测试已跑（见 docs/TEST_REPORT.md）；
> Windows 11 已通过 Qt 6.11.1、MSVC 2022 的 SDK 构建。RTX 5060 Ti 16GB 上已用 480×406 的 12 帧片段跑通 SAM2.1、MatAnyone2 和 ViTMatte-B 单帧精修。长片和高分辨率画质仍需单独验收。

Windows 便携包解压后运行根目录的 `MatteBox.exe`。包内带 Python 和 CUDA 运行库。权重按模型分目录存放在 `runtime/models/`，可从模型管理下载，也可以把已有的 `models` 整目录复制到 `runtime/` 下。分发程序时排除 `runtime/models/`。

## 界面

> 截图：节点版实拍在 `docs/screenshots/node-*.png`（Linux Xvfb 实拍，
> 不是假图）；Windows 实机观感待实测。

节点流程（无左导航）：查看器 + 右侧参数面板（横向分隔条拖宽度
240–560dp、双击恢复默认 300dp、记住上次宽度）+ 查看器下方节点面板
（分隔条调高度）+ 时间线。默认图连好主线，色彩/合成/遮罩
节点从节点面板添加：

| 节点 | 干嘛的 |
|---|---|
| 导入素材 | 拖入视频/图片序列，Trim/Hold/Loop/Reverse/Global 等帧映射 |
| 粗选跟踪 | SAM2.1、EfficientTAM、SAM3 系列支持点选、框选和跟踪，SAM3 系列还支持文字提示 |
| 抠像 | MatAnyone 2 时间抠像：warmup / erode / dilate / max-size 等全能调 |
| CorridorKey 抠像 | 绿幕/蓝幕神经网络抠像：素材 + 粗蒙版提示，去溢色 + 去小岛 |
| 精修 | ViTMatte / MEMatte / BiRefNet 系，只修有问题的关键帧：trimap、去溢色、羽化、模糊、收缩/扩张 |
| 调色 / OCIO 色彩转换 / 色域 / 通道模型 / 合成 | Fusion 式色彩与合成节点 |
| Polygon / Ellipse / Rectangle | 查看器内绘制多边形并编辑顶点，或参数化椭圆/矩形蒙版序列；支持效果蒙版组合 |
| Clean Plate | 绿/蓝幕取样与参考底板修补，支持垃圾蒙版与效果蒙版 |
| 导出 | PNG 序列 / EXR 序列 / ProRes 4444 / MP4 预览 |
| 模板演示 | 不是节点：菜单「窗口 → 模板演示」打开，模板原样文件浏览器，只隐藏不删除 |

界面全部中文。参数名用中文做主标签，英文放括号里小字（例如“预热帧数（warmup）”）；
每个参数都有提示，写清是干嘛的、调大调小会怎样、范围是多少。
默认值按 5060 Ti 推荐值选好，不改也能跑出能用的结果；所有参数都能调，
预设套完还能再单项改。快捷键：Ctrl+N/O/S 新建/打开/保存工程，Ctrl+R 运行选中节点，F4 全屏查看，F5 节点面板，F10 参数面板（编辑菜单可改键）。

选中多边形蒙版后，可在左侧工具条切换 Fusion 常用形状工具：Click 逐点绘制、
Draw Append 拖画轮廓、Insert and Modify 插点并拖点、Modify Only 只改现有点、
选择顶点和 Done 锁定。选择模式可拖框选择多个点，也可按 Ctrl 增减选择；
选中顶点后按 Delete 删除，绘制中按退格撤掉最后一个点。工具还包括闭合形状、
全选、形状框缩放与移动、控制点显示、减少控制点及删除全部点。
顶点坐标会自动保存到工程；Polygon 没有素材输入时仍可在空画布绘制，
有已导入素材时会尽量叠加底图。新建且还没画点的 Polygon 画布会自动对齐素材尺寸，
运行时蒙版输出帧数自动补到时间线长度，避免下游合成报尺寸或帧数对不上。

### 粗选跟踪

默认使用 SAM2.1 Base Plus。选择 SAM3 或 SAM3.1 后，可在「当前帧文字提示」输入 `person`（人）并回车，也可留空直接点选。识别置信度默认 0.5，远处小目标误选时可试 0.85。安装和权重文件名见 [粗选模块说明](modules/sam2/README.md)。

在已有跟踪结果的帧上只追加前景点时，软件会放大补点附近的原片，保留原来的选区。已有整段结果时，只跟踪点中的新增区域，再逐帧合入原遮罩。单个目标在起始帧补选很细的区域时，会在放大的局部画面中跟踪。需要去掉误选时用背景点。多人需要分别控制时，给每个人分配不同的目标编号。

在片尾补点后，点「向后跟踪」跟到片头。点时间线上的黄色标记可回看补点帧，绿色标记可回看参考帧。标记与入点或出点重合时，单击跳转，拖动调整范围。绿点只显示在打点的那一帧。

选中粗选节点后，查看器默认显示单窗口原片。缩放值左侧的「蒙版叠加」开关只影响原片，颜色和透明度在粗选参数底部调整。重启后保留这些显示设置。前景点工具下左键加选、右键减选，点按已有点可选中，拖动移点，Delete 删除。

查看器下方从当前帧开始跟踪。向后到片头，向前到片尾，−1 帧和 +1 帧只跟到相邻帧。跟踪时拖时间针可停在指定帧回看，停止后可在已跟踪帧继续。绿色标记参考帧，黄色标记补点帧，蓝色表示已跟踪，橙色提示待更新。单向重跟保留区间外的结果，覆盖全片后可接下游。清空点会同时清除该节点的框选和跟踪结果，可撤销恢复。

## 特性

- **C++ 界面 + Python 后台**：界面用 C++（CRoundedFrame 模板，已有的效果和共享控件），
  业务用 Python，QProcess + NDJSON 桥接。Python 崩了界面不跟着闪退。
- **模块化**：每个模型的环境和权重各放一个文件夹，公用环境另放一个文件夹；
  缺哪个软件照常打开，跑到那个节点时中文报错说清缺什么、去哪下，不假成功。
- **模型管理**：列表显示全部 23 个模型，每个名字带一行备注（大小 + 速度/画质），
  版本在各页的模型下拉里选；下载有进度条、速度、百分比，支持同时下多个，
  断点续传，下完校验（EfficientTAM / BiRefNet / CorridorKey 绿蓝有 SHA256，其余按大小校验）；
  先走国外直链，不通自动换国内镜像。Hugging Face 目录型权重（ViTMatte-B、BiRefNet、
  BiRefNet_HR-matting、Lucida）是整目录拷进 `models/vitmatte/`，没有单文件直链。
- **导出全**：EXR 10 种压缩全有（ZIP/ZIPS/PIZ/RLE/PXR24/DWAA/DWAB/B44/B44A/None），
  默认 ZIP；有颗粒用 PIZ；DWAA/DWAB 有质量滑杆（默认 45）。
- **不造假**：模型没装、显存不够、下载失败，都报中文人话，写清怎么修；
  没接通的按钮置灰并写清为什么，不做点了没反应的假按钮。

## 快速开始

1. 装好 Windows 构建环境（见下面“安装步骤”），编出 MatteBox.exe。
2. 打开软件，菜单「模型管理 → 打开模型管理」，下载模型（默认推荐：SAM2 base_plus + MatAnyone 2 + ViTMatte 大版）。
3. 选中导入素材节点，拖入一段 5-10 秒的视频，当前帧自动预览，不用点开始。
4. 选中粗选跟踪节点，在时间线上选帧。左键加前景点，右键加背景点，也可拖框。当前帧会自动预览。跟丢时切到对应帧补点，多人用不同目标编号。点节点上的开始，按所有提示跟踪整段。
   查看器支持滚轮缩放和中键拖动。A/B 对比线中间的箭头用于移动，两端圆柄用于旋转。
5. 抠像节点调参数就能实时看当前帧效果；确认后点开始跑整段。
6. 精修节点只修有问题的帧，调参自动算当前帧。
7. 导出节点选格式点开始，进 Resolve / Nuke / AE 合成。工程随时 Ctrl+S 保存。

详细用法见 [docs/USAGE.md](docs/USAGE.md)，节点参数见 [docs/NODE_DESIGN.md](docs/NODE_DESIGN.md) 和 [docs/SPEC-界面与模型.md](docs/SPEC-界面与模型.md)。

## 安装步骤

### Windows（正式用）

1. 装 Qt 6.11 + MSVC 2022（模板要求，见模板 README 的构建说明）。
2. 装 Python 3.10/3.12（64 位）。
3. 克隆本仓库：`git clone https://github.com/cc-silence/Aikey.git`，进目录。
4. 从本地模板仓库复制 `dev/third_party` 的二进制（7zip 的 7z.dll/7z.exe）和
   `ui_runtime/resources` 的图标，否则 CMake 配置会失败。
5. 构建：`dev\tools\build_windows.cmd`（不要直接调 `cmake --build`，会跳过
   MSVC 环境初始化和编译器依赖检查）。
6. 打包：`dev\tools\package_windows.cmd`，最终包在 `dist/`，解压后只有两项：
   启动器 + `runtime/` 目录。

### 本机预览（不打包，开发调试用）

编译完 `build/sdk/MatteBox.exe` 后，双击 `code\run_mattebox_preview.cmd`
启动。脚本会：把 `bridge/ modules/ models/` 链接到 `build/sdk/`、把
`build\python310\python.exe` 设为 `MATTEBOX_PYTHON_EXE`、把
`依赖\ffmpeg\bin` 加进 PATH，再启动主程序。软件已经在跑时重复双击不会开第二个。

**规矩：每次改完代码都要更新预览入口的“本次改动”，别让人猜最新版在哪。**
顺序固定三步：

1. 编译：`dev\tools\build_windows.cmd --sdk-qt --target MatteBox --target FrameLauncher`
2. 改 `dev\tools\preview_status.py` 顶部的 `LATEST_BUILD`（编译时间）和
   `LATEST_CHANGE`（这次改了什么）
3. 双击 `run_mattebox_preview.cmd`

双击时先打印程序位置、本次改动、编译时间，再启动：

```
  MatteBox 本机预览

    程序位置：…\build\sdk\MatteBox.exe
    本次改动：2026-12-16 09:50  界面字号统一 12 设计像素……
    编译时间：2026-12-16 09:50
    源码和 exe 同步：这就是最新版。
```

脚本还会自己核对源码和 exe 的修改时间：源码比 exe 新（改了没编译）时报警，
并打印编译命令，避免对着旧界面调效果。

`run_mattebox_preview.cmd` 本身保持纯 ASCII：cmd.exe 解析 UTF-8 批处理会把
中文读串行（报“不是内部或外部命令”），所以中文提示一律由
`dev\tools\preview_status.py` 打到控制台。

只有 `build\sdk\MatteBox.exe` 是最新预览版。`build\` 下其他目录
（`sdk-font-size\`、`sdk_tracking\`、`sdk-amate-*\` 等）都是以前隔离构建留下的
历史产物，不是最新版，别拿去验收界面。

### 离线装 Python 环境（没有网络时）

`依赖\` 目录备了整套东西，不用联网：

```bat
rem 1. Python 3.10（离线安装包）
依赖\python-3.10.11-amd64.exe /quiet TargetDir=C:\path\to\python310 Include_launcher=0
rem 2. torch / torchvision / numpy / opencv 等（离线 wheels）
python -m pip install --no-index --find-links 依赖\offline_wheels ^
    torch torchvision numpy opencv-python pillow tqdm hydra-core iopath
rem 3. SAM2 源码（先解压，再本地安装，不联网）
7z x 依赖\sam2-main.zip -o临时目录
python -m pip install --no-index --no-build-isolation 临时目录\sam2-main
```

`offline_wheels` 里的 torch/torchvision 是 cu128 版（Python 3.10 专用），
装完 `python -c "import torch;print(torch.cuda.is_available())"` 应为 `True`。

### Linux（开发/验证用）

Linux 上 Qt 6.8.2 已编译通过并实拍验证（节点版，见
docs/TEST_REPORT.md）；正式交付仍是 Windows 版。Python 测试：
`python3 tests/run_tests.py`（桥协议、节点、trimap、导出、下载器等）。

### Python 环境（公用 + 各模块）

```bat
pip install -r runtime/common/requirements-common.txt
pip install -r modules/sam2/requirements.txt
pip install -r modules/matanyone2/requirements.txt
pip install -r modules/corridorkey/requirements.txt
pip install -r modules/vitmatte/requirements.txt
```

SAM2 另需：`pip install git+https://github.com/facebookresearch/sam2.git`
MatAnyone2 另需：`git clone https://github.com/pq-yang/MatAnyone2` 后 `pip install -e .`

## 模块化下载流程（离线用户必读）

```
MatteBox.exe                    启动器
core/                           基础内核（小，可拷去联网电脑）
runtime/common/                 公用环境：Python、PyTorch、CUDA、OpenCV、ffmpeg
modules/sam2/                   粗选模块的环境和代码
modules/matanyone2/             抠像模块的环境和代码
modules/corridorkey/            CorridorKey 绿幕/蓝幕抠像模块（本体）
modules/vitmatte/               精修模块的环境和代码
modules/rvm/                    备用抠像模块（RVM）
models/                         下载的模型，单独一个文件夹
  sam2/                           sam2.1_hiera_*.pt
  matanyone2/                     matanyone2.pth
  corridorkey/                    CorridorKey*_1.0.safetensors（绿/蓝）
  vitmatte/                       ViTMatte_*.pth、mam2_matter.pth、ViTMatte-B/、BiRefNet*/、Lucida/
  rvm/                            rvm_*.torchscript
```

去联网电脑下载时，只拷 `MatteBox.exe` + `core/`，打开软件 → 模型管理，
每个模型一行，点下载。下载先走国外直链（GitHub / Hugging Face 官方），
不通自动换国内镜像（HF Mirror）。下完把 `models/` 文件夹拷回离线电脑，
软件一扫就认出来。缺 `modules/<模块>/`（模块代码）或只缺权重时软件照常打开、节点照常
显示，跑到那个节点时中文报错说清缺什么；参数面板模型下拉只列已下载的。

模型清单、大小、备注、下载地址、协议，见 [docs/MODEL_MANAGER.md](docs/MODEL_MANAGER.md)
和 `bridge/models_catalog.py`（目录的数据来源）。

## 模型管理用法

- 打开：菜单「模型管理 → 打开模型管理」（参数面板模型下拉旁也有入口）。
- 列表：全部 23 个模型，每个名字后面有备注，例如：
  `mobilenetv3：16MB，超轻，速度最快，画质差一点`。
  注意：各节点的模型下拉选的是该节点能用的模型，不是“每个模型行里下拉选版本”。
- 状态：每行显示名字、备注、已安装 / 未安装（没直接下载链接的会写“需手动下载”）。
- 下载：每行一个进度条，显示百分比和速度（MB/s）；总大小未知时显示已下多少 MB。
  默认并行 3 个（写死在桥里，界面上改不了）；断点续传，下完校验
  （EfficientTAM / BiRefNet / CorridorKey 绿蓝有 SHA256，其余按大小校验）。
  暂停/继续/取消下载都已接通（.part 留着能断点续传）。
- SAM3 / SAM3.1 是门控仓库，应用内下不了：先在 Hugging Face 网页上申请权限，
  批了之后在浏览器里手动下载权重文件，都放到 `models/sam2/` 里（SAM3 和 SAM3.1 都放 sam2 模块目录）。

## 每个节点怎么用

见 [docs/USAGE.md](docs/USAGE.md)。一句话流程：

导入素材（拖视频）→ 粗选跟踪（点人、跟踪）→ 抠像 / CorridorKey 抠像（绿幕蓝幕）→ 精修（只修坏帧）→ 导出（选格式），中间可插调色/合成等节点。

## 导出格式

| 格式 | 给谁用 |
|---|---|
| PNG 序列（前景 + alpha） | Nuke / AE 通用 |
| EXR 序列（16f/32f，10 种压缩） | Nuke 推荐；默认 ZIP，有颗粒用 PIZ，小文件看效果用 DWAA（质量 45） |
| ProRes 4444 MOV（带 alpha） | Resolve / AE 直接拖 |
| MP4 合成预览 | 只看效果，不当正式输出 |

Resolve 里：MOV/序列放 V2，背景放 V1。Nuke 里：Read 前景 + Read alpha → Shuffle → Merge over 背景。

## 测试清单

能测的都测了，见 [docs/TESTING.md](docs/TESTING.md) 和 `tests/`：

- 通过（Linux 本机）：Python 测试 323 项（3 跳过；下载时序竞态偶发
  1 项失败、单跑通过，见 TEST_REPORT）、NDJSON 桥往返、模块/模型缺失
  中文报错、下载器、trimap、PNG/EXR 导出、导入解帧、节点图/画布自检、
  Qt 6.8.2 编译与界面实拍。
- 待 Windows 实测：真暂停、长片稳定性、复杂素材边缘质量。
- 测试报告：`docs/TEST_REPORT.md`（每次跑完测试更新）。

## 协议警告（重要）

- **MatteBox 自己的代码：MIT 协议**（见 LICENSE）。
- **模板部分（CRoundedFrame）**：沿用模板原仓库的协议；本仓库的模板文件里没有附带
  LICENSE 文件，模板部分的协议以原仓库 `cc-silence/CRoundedFrame-cc` 为准。
- **模型权重：各自有协议，不跟代码一起发布，模型权重不进仓库。**
  - MatAnyone / MatAnyone 2：**NTU S-Lab 1.0，非商业才能用**。公益、YouTube 不开广告符合；
    一旦开广告、接单、接赞助，就不能用，要换商用安全组合（RVM + SAM2 + ViTMatte + BiRefNet）。
  - CorridorKey：**CORRIDOR KEY LICENCE 1.0（CC BY-NC-SA 4.0+附加），非商业、保留 CorridorKey 名称与署名**，权重用户自己下载不随包分发。
  - SAM2：Apache-2.0；ViTMatte：MIT；BiRefNet：MIT；RVM：GPL-3.0；
    SAM3：SAM License（门控）；VideoMaMa：Stability AI Community License。
- 本软件不做任何商业担保；用之前看一眼你要用的那个模型的协议。

## 目录结构

```
Aikey/
  README.md  LICENSE  CONTRIBUTING.md  CODE_OF_CONDUCT.md  CHANGELOG.md
  AGENTS.md  config.yaml
  bridge/              Python 桥（NDJSON）+ 模型目录 + 下载器 + trimap + 导出
  core/                基础内核说明（小，可拷去联网电脑）
  runtime/common/      公用环境说明 + requirements
  modules/             各模型的环境、代码、runner
  models/              权重（不进仓库，.gitkeep 占位）
  ui_runtime/          C++ 界面（CRoundedFrame 模板 + MatteBox 节点/窗口/桥客户端）
  dev/                 模板工具、测试、配置
  docs/                规格、安装、模型管理、用法、导出、测试、架构
  tests/               Python 测试
```

## 贡献方式

见 [CONTRIBUTING.md](CONTRIBUTING.md)。提 Issue 先写清楚：哪一步、什么视频、
什么报错（贴中文报错全文）、显卡和驱动版本。提 PR 前先读 `AGENTS.md` 的代码规矩。

## 致谢

- 模板：CRoundedFrame（`cc-silence/CRoundedFrame-cc`）
- 桥接思路：Win_box 混合版（C++ 界面 + Python 业务，QProcess + NDJSON）
- 模型：SAM2（Meta）、MatAnyone 2（NTU S-Lab）、CorridorKey（Corridor Digital）、ViTMatte（HUST-VL）、RVM、BiRefNet

## Roto画笔节点（2026-12-17）

类似 AE Roto Brush：在任意帧画绿色前景笔（Alt 画红色背景笔剔除），松手出分割预览，
点运行前后传播整段；中途补修正笔只重算其后段；精修笔沿头发等半透明边缘画，
区域带到每一帧走 ViTMatte 软 alpha；冻结后播放/导出直读磁盘缓存。
笔触存工程文件，保存重开不丢。模型可选 SAM2.1 / SAM3.1 / MatAnyone。
精修采用窄带合并（参数「精修窄带宽度」默认 6px，fat_mis 复测扫参 4/6/8/12 后定）：只在基础轮廓边缘带与
轮廓外用 ViTMatte 软 alpha，深内部保留基础 Alpha 不发灰，飞发丝仍可找回。
去溢色默认开（强度 85、半径 12px，边缘距离权重 + 颜色延伸），绿色前景
被误压时可调低/关；旧工程已保存的参数值优先于新默认值。
精修笔松手即出当前帧单帧精修预览（软 alpha + 棋盘格前景，状态栏报耗时/软像素），
与整段精修共用缓存，整段跑时该帧命中缓存；整段精修一次批量调用、模型只加载一次。
传播帧上只画 Alt 背景笔也可作修正锚点（以已有传播结果为种子，只重算其后段）。
同帧提示点全局限额（前景 ≤8、背景 ≤3，背景点保留离主体远且摊开的），
多画背景笔不再把主体打斑驳，触发限额或覆盖骤降时状态栏中文警告。

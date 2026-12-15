# 更新日志

## 未发布（2026-12-12）— CorridorKey 抠像节点

- 新增「CorridorKey 抠像」节点（抠像分类）：绿幕/蓝幕神经网络
  抠像本体，素材 + 粗蒙版提示（AlphaHint）→ 已去溢色前景 +
  已去小岛 Alpha。参数：模型（绿/蓝，幕色由模型决定）、推理
  尺寸 512/1024/2048、输入是线性光、去溢色强度、自动去小岛
  + 面积。时间线入/出点生效（桥切序列、输出重编号）。
- 模型管理新增 CorridorKey 绿幕/蓝幕两行（各约399MB，
  实测 398,849,256 字节，带 SHA256 校验，国外 HF 官方源 +
  国内 hf-mirror 镜像）；模型总数 17 → 19。非商用
  （CORRIDOR KEY LICENCE 1.0），权重用户自己下载。
- 新增模块 modules/corridorkey/ + models/corridorkey/；
  缺模块/缺权重节点照常可见、中文报错，不假成功。

## 0.1.0（2026-12-10）— Phase 1 首版

### 有什么

- 主窗口：左导航 6 页（导入 / 粗选 / 抠像 / 精修 / 导出 / 模板演示），
  模板演示页是模板原样的文件浏览器。
- C++ 界面 + Python 桥（QProcess + NDJSON），桥崩了界面不跟着闪退，
  最多重启一次。
- 模型管理窗口：全部 17 个模型下拉选择，带一行备注（大小 + 速度/画质）；
  下载有进度条、速度、百分比，支持同时下多个，断点续传，下完校验 SHA256；
  国外直链优先，不通自动换国内镜像。
- 模块化目录：`MatteBox.exe + core/ + runtime/common/ + modules/<模型>/ +
  models/<模型>/`，缺哪个只灰掉那一页。
- 导出：PNG 序列、EXR 序列（16f/32f，10 种压缩全有，默认 ZIP，DWAA 质量滑杆默认 45）、
  ProRes 4444、MP4 预览。
- 每页参数全能调（warmup / erode / dilate / max-size / trimap / 去溢色等），
  默认值按 5060 Ti 推荐值，改了自动保存；预设 4 个（1080p 快速 / 1080p 画质 /
  4K 代理 / 存档）。
- 界面全部中文，参数名中文做主标签，英文放括号里小字；每个参数有提示。
- 测试：Python 桥、trimap、导出、下载器在 Linux 上跑过（见 docs/TEST_REPORT.md）。

### 已知限制

- Windows C++ 编译、Qt 6.11 MSVC 2022 构建、界面、5060 Ti 真实推理、
  真实素材抠像质量，均未在本机验证，需在 Windows 上按 docs/TESTING.md 实测。
- RVM 分支的视频读写尚未接通（Phase 2），跑起来会报清楚，不假装出结果。
- 取消正在跑的抠像尚未接通（Phase 2），按钮置灰并写清原因。
- 模型权重不随代码发布，需在模型管理里另行下载。
- SAM2 tiny 的大小在规格书初稿里写错过（写成约 40MB），已按下载大小更正为约 156MB。

### 更正记录

- 2026-12-10：SAM2 tiny 约 150MB（38.9M 参数），不是约 40MB。
- 2026-12-10（三轮核对）：SAM2.1 large 856MB→898MB、base_plus 316MB→324MB、tiny 150MB→156MB（HF 文件页实测）；MatAnyone2 400MB→141MB，下载地址改成 GitHub release v1.0.0（HF 官方仓库只有 model.safetensors，格式不同）；MatAnyone v1 下载地址改成 not-lain/matanyone-files 的 matanyone.pth；删除重复副本 config/models.json（被 /config/ 忽略，新克隆拿不到），models_catalog.py 是唯一事实来源；测试 36→38 个。
- 2026-12-10：CC 是手动抠像大师，tooltip 只写参数作用和范围，不科普基础概念。

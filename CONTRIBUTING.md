# 贡献指南

## 提 Issue

先写清楚这几样，不然没法复现：

1. 哪一步出的问题（导入 / 粗选 / 抠像 / 精修 / 导出 / 模型管理）
2. 什么视频（分辨率、帧率、时长、格式）
3. 报错全文（贴中文报错，不要只贴“失败了”）
4. 显卡和驱动版本（比如 RTX 5060 Ti 16GB，驱动版本）
5. 模型装了哪个（模型管理里截图或贴列表）

## 提 PR

1. 先读 `AGENTS.md`：模板规矩、桥协议、技术债规矩。
2. 改动范围只改 Issue 里说的那部分，不要顺手改别的。
3. 代码规矩：
   - 界面、按钮、菜单、提示、报错全部中文；参数名中文做主标签，英文放括号里小字。
   - 菜单用 AppMenu，按钮用 ActionButton，输出区用 MarkdownView；
     直接 new QPushButton / QTextEdit / QMenu 是构建错误。
   - 单个手写文件别超 1500 行，超 2000 行构建失败。
   - 不写临时代码、不复制粘贴、不写死数字、不留死代码、不假装成功。
   - Python 改完跑 `py_compile`；C++ 改完按 README 的 Windows 步骤构建。
4. 文档跟着改：改了参数，`docs/SPEC-界面与模型.md` 和 `docs/USAGE.md` 一起改；
   改了模型，`bridge/models_catalog.py` 和 `docs/MODEL_MANAGER.md` 一起改。
5. 不要把模型权重、build/、dist/、config/ 里的用户数据推进仓库
   （`.gitignore` 已经排除了）。

## 代码规范

- C++：跟模板已有的风格走，不自己写 QSS，不自己起窗口壳，不自己起桥进程。
- Python：PEP8，函数名、变量名统一，关键地方写中文注释。
- 报错：中文人话，写清缺什么、怎么修，不要只写英文报错。
- 没测过的功能不要写“已支持”，写“待 Windows 实测”。

## 行为准则

见 [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md)。

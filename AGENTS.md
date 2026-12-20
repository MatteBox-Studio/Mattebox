# MatteBox 开发入口

MatteBox = 影视抠像软件：C++ 界面（CRoundedFrame 模板）+ Python 业务，
QProcess + NDJSON 桥接。业务不改 C++，界面不绕开桥直接碰业务。

开始改代码前，先读：
- 本仓库 `docs/SPEC-界面与模型.md`（页面参数、模型目录、导出格式）
- `docs/ARCHITECTURE.md`（桥协议、模块化目录、目录结构）
- 模板的 `dev/docs/performance_contract.md`、
  `dev/docs/window_migration_matrix.md`（模板规矩，见下）
- `README.md`（构建和验证入口）

## 产品与范围（CC 已定，勿擅自扩大）

- 用途：影视抠像，复杂环境，离线用，RTX 5060 Ti。非商业：
  MatAnyone 2 是 NTU S-Lab 1.0，只能公益、YouTube 不开广告用。
- 流程：SAM2/SAM3 粗选跟踪 → trimap → ViTMatte 软 alpha →
  MatAnyone 2 时间抠像 → Resolve / Nuke / AE。
- 界面用 C++，业务还用 Python。业务逻辑不重写 C++；需要新能力时先接
  桥方法（`bridge/mattebox_bridge.py`），不要在 C++ 里另写一份业务。
- 布局、功能按钮、按钮行为 = `docs/SPEC-界面与模型.md`；样式/主题 =
  模板已写好的 Theme 系统。页面不自己写 QSS、不自己起窗口壳、
  不自己起桥进程。
- 节点界面（2026-12-12 第三阶段起）：无左导航，查看器+右侧参数栏（横向分隔条调宽度 240–560dp，记住宽度，双击恢复默认）+节点面板（分隔条调高度）+时间线；导入/粗选/抠像/精修/导出是节点，模板演示只隐藏不删（窗口菜单打开）。
- 模块化：`MatteBox.exe + core/ + runtime/common/ + modules/<模型>/ +
  models/<模型>/`。缺哪个文件夹，只影响用到它的节点（模型下拉提示去模型管理下载），软件照常打开。
- 任务进行中不允许改图（CC 2026-12-10 决定，原左导航锁页）：画布锁编辑、参数栏锁定，等任务
  跑完 / 失败 / 超时自动解开，锁的状态唯一来源是桥的
  `taskRunningChanged` 信号。想中途停就点节点悬浮小面板的暂停/取消按钮
  （CC 同日 15:02 决定：加真实的停止按钮；之前的“不做取消协议”
  是 14:25 的决定，15:02 已改成“加”），关窗口也能停桥
  （closeEvent 会停桥）。停止协议见 `docs/ARCHITECTURE.md`。
- 缺模块不藏功能（CC 2026-12-10 决定）：节点和参数一直可见，
  没装的模型在下拉里提示并给打开模型管理的入口，不假装能跑。
- 范围：主窗口壳 + 桥 + 节点流程（导入/粗选/抠像/精修/导出/
  调色/色彩/合成）+ 模型管理 + 导出。
  没接通的按钮必须置灰 + tooltip 写明原因，标 TODO，
  不做点了没反应的假按钮。
- 直接推 main（CC 的选择）。仓库：MatteBox-Studio/Mattebox。
- 本机已有模型权重、离线安装包或可复用开发依赖时，优先检查
  `F:\MatteBox` 下对应的 `code/models/`、`archive/models/`、
  `依赖/` 和 `test_assets/`，复用前核对模型/依赖名称、版本和完整性，
  避免重复下载。此路径是本机归档备份，不是其他合作者的必备路径；
  路径不存在或内容不匹配时，使用项目正常的下载/安装流程。

## CC 是抠像大师，不是抠像初学者（2026-12-10 更正）

- trimap、alpha、去溢色、边缘精修、时间平滑这些他都懂：
  tooltip 只写参数作用和范围，不从头科普。
- 给他专业级、高级控制：所有参数都能调，默认值合理，但不要藏起来、
  不要只给“一键傻瓜”模式。界面要高效：预设、快捷键、批量。
- 他英文不好：界面、按钮、菜单、提示、报错、README、docs 全部中文；
  绕不开的英文（模型名、格式名、参数名）第一次出现加中文解释，
  参数名用中文做主标签，英文放括号里小字。

## 模板规矩（沿用 CRoundedFrame，构建契约会强制执行）

- 共享控件、窗口服务、度量、资源生命周期各有唯一公开 owner；
  修 owner，不要在页面里加绕路。菜单用 AppMenu，按钮用 ActionButton
  （QAction 驱动），输出/展示文本用 MarkdownView；直接 new QPushButton /
  QTextEdit / QMenu 是构建错误。
- 独立窗口用 ChildWindowHost + layout factory；不要另造窗口壳。
  关闭销毁内容，不缓存隐藏的 widget 树。
- 新控件先查 component_catalog.json 和已有共享 API；没有现成 owner
  才允许新组件，并按要求登记复用评审与验收矩阵。
- 手写源码超 1500 行要在 dev/config/source_ownership.json 里做
  hash 钉住的责任审计；超 2000 行构建失败。不要靠压缩行数、抬上限、
  机械拆文件来绕过。
- Windows 构建用 `dev/tools/build_windows.cmd`，不要直接调 `cmake --build`。
- **改动后必须更新预览入口**（CC 2026-12-16 定）：编译 →
  改 `dev/tools/preview_status.py` 的 `LATEST_BUILD` / `LATEST_CHANGE`
  （编到几点、这次改了什么）→ 告诉用户双击 `run_mattebox_preview.cmd` 看。
  预览脚本只认 `build/sdk/MatteBox.exe`；“最新版在哪、这次改了什么”永远由它
  打印，不要让用户去猜构建目录。批处理保持纯 ASCII，中文提示在
  `preview_status.py` 里打（cmd.exe 解析 UTF-8 批处理会读串行）。
- 构建中间产物放根目录 `build/`，最终发行包放 `dist/`；
  每个解压后的发行包根目录只能有 2 项：原生启动器 + `runtime/`。
  用户数据只在启动后生成于根目录 `config/`。
- 发布说明的唯一 owner 是 `ui_runtime/config/ChangeLog.md`，
  首个发布条目必须与 application.json 的产品名/版本一致。

## Python 业务（bridge/、modules/）

- 桥（`bridge/mattebox_bridge.py`）只做“收请求 → 调业务 → 回 JSON”，
  是薄入口，不堆业务逻辑；业务按职责分在 `bridge/` 其他文件里
  （任务控制 `task_control.py`、错误日志 `error_log.py`、视频进出
  `video_io.py`、导出校验 `export_validation.py`，分工见
  `docs/ARCHITECTURE.md` 文件分工表）。
  协议：NDJSON，每行一个 JSON，日志走 stderr。
  回包要么 `{"ok": true, "result": ...}`，要么
  `{"ok": false, "error": {"code": ..., "message": ...}}`；
  message 是中文人话，写清缺什么、怎么修。
- 模型/模块没装时返回 MODULE_NOT_INSTALLED / MODEL_NOT_INSTALLED，
  绝不假装跑成功了。
- 每个模块的环境和代码放 `modules/<模型>/`，权重放 `models/<模型>/`，
  两边分开。模块的 runner.py 是桥的子进程入口。
- Python 改完跑 `py_compile`，文件一律 UTF-8。

## 技术债规矩（CC 已定）

- 不写“先这样，以后再说”的临时代码；不复制粘贴；不写死数字、死路径；
  不留死代码；不假装成功。
- 分文件：一个文件只干一件事，一个页面一个文件，一个模型一个 runner。
  行数超了先拆文件，别等（CC 2026-12-10 定：1809 行的桥就是这么堆
  出来的，hash 审计不是修法）；桥有 1000 行回归测试钉着
  （`tests/test_bridge.py` 的 `test_no_bridge_file_over_1000_lines`），
  超了测试就失败。
- 分文件夹：按模块/分层分，不堆在一起。

## 已知的未验证项（不要谎称已验证）

- 本机 Linux（Qt 6.8.2 在 ~/Qt/6.8.2/gcc_64）：C++ 能编译、
  Xvfb 1920×1080 能真跑截图、桥能真调（无模型权重时推理
  路径走不到）。Windows 编译/真暂停仍未验证，Windows 是
  最终平台，Linux 跑通不等于 Windows 没问题。
- 5060 Ti 真实推理速度、显存、真实素材抠像质量：只能在 CC 的 Windows 上测。
- 构建前要从本地模板仓库复制 dev/third_party 的二进制
  （7zip 的 7z.dll/7z.exe）和 ui_runtime/resources 的图标，
  否则 CMake 配置会失败（见模板 README）。

## Git 备份

- 需要备份时在当前分支做普通本地提交；只有明确要求才另开分支。
  发布推 main（CC 已定）。

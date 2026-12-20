# 架构

## 一句话

C++ 界面（CRoundedFrame 模板，节点版无左导航）+ Python 业务，QProcess + NDJSON 桥接。
C++ 管窗口、节点图/画布、主题、进程生命周期、超时；Python 管全部业务状态。
界面不绕开桥直接碰业务；业务不碰界面。

## 目录

```
MatteBox.exe
core/                    基础内核（小，可拷去联网电脑）
runtime/common/          公用环境：Python、PyTorch、CUDA、OpenCV、ffmpeg
modules/sam2/            粗选模块的环境和代码
modules/matanyone2/      抠像模块的环境和代码
modules/corridorkey/     CorridorKey 绿幕/蓝幕抠像模块（本体）
modules/vitmatte/        精修模块的环境和代码
modules/rvm/             备用抠像模块（RVM）
models/                  权重，只放权重，子文件夹按模块分
  sam2/  matanyone2/  corridorkey/  vitmatte/  rvm/
bridge/                  桥 + 模型目录 + 下载器 + trimap + 导出（见下“文件分工表”，
                       2026-12-10 已按职责拆开，不再是一个 1809 行的大文件）
ui_runtime/              C++ 界面
  cpp/main.cpp           入口：找 Python、起桥、开主窗口
  cpp/ui/windows/        MatteBoxMainWindow（菜单/工程/全屏/模板演示）
                         + mattebox_main_window_project（工程存读/自动保存）
                         + 模型管理 + 快捷键设置
  cpp/ui/nodes/          节点版核心：注册表 node_types.h、图模型
                         graph_model、画布 node_canvas*、参数面板
                         node_param_panel（横向分隔条调宽 240–560dp、
                         双击恢复 300dp、记住宽度）、执行器 node_runner、
                         工作区 node_workspace*（查看器/节点面板/时间线）
  cpp/ui/pages/          共享件：compare_viewer / timeline_bar /
                         tool_bar / param_card / page_utils /
                         model_select + 模板演示 FilesPage 等模板页
  cpp/runtime/           MatteBoxBridgeClient（唯一的桥 owner）+
                         错误日志 + RuntimePaths（设置/用户数据路径）
docs/  tests/  dev/

## 文件分工表（2026-12-10 拆分后，维护照着这张表找文件）

规矩（CC 2026-12-10 定）：一个文件只干一件事，一个页面一个文件，
一个模型一个 runner。行数超了先拆文件，别等——不要拿
`dev/config/source_ownership.json` 的 hash 审计当凑数的办法：
1809 行的 `bridge/mattebox_bridge.py` 就是这么堆出来的，审计只是
workaround，不是修法。桥的回归测试（`tests/test_bridge.py` 里的
`test_no_bridge_file_over_1000_lines`）钉死了：桥里任何文件超
1000 行测试就失败；模板上限是 1500 行，这里收得更紧。
行数不在表里钉死（改一次漂一次）；桥文件 1000 行回归测试钉着，
C++ 文件以模板 1500 行上限为准，超了先拆。

### Python 桥（bridge/，NDJSON 协议 + 全部业务状态）

| 文件 | 只干什么事 |
|---|---|
| `mattebox_bridge.py` | NDJSON 协议：读请求、按方法名分发、回 JSON；长任务工作线程、短请求保序/只读通道 |
| `common.py` | 共用小东西：版本、默认参数、预设、模型目录查询、模块检测、参数类型/范围校验、日志、`_emit`、`_expand_pattern` |
| `process_tools.py` | 进程小工具：进程存活、删文件不报错 |
| `win_process.py` | Windows 进程树暂停/恢复/终止（真暂停靠它，待 Windows 实测） |
| `task_control.py` | 长任务状态机：开始/停止/暂停/超时、runner 和 ffmpeg 子进程跟踪、进度事件带 node_id |
| `error_log.py` | 按窗口分的错误日志：记错、读错、截尾、打不开和空文件分开报 |
| `video_io.py` | 视频进出：ffprobe 读信息、抽帧、首帧预览 |
| `loader_nodes.py` | 导入节点：序列/视频帧映射 Trim/Hold/Loop/Reverse/Global/缺帧策略/Alpha/去曲线，总帧数上限 |
| `source_sequence.py` | 图片序列识别、原始帧号缺口、等待补帧、文件变化检查和原位深解码 |
| `source_video.py` | 视频和序列按需读取、代理缩放、效果蒙版与图像/Alpha 输出、下游序列接口适配 |
| `matte_tasks.py` | 跑模型：SAM2 跟踪、MatAnyone2 抠像、CorridorKey 抠像、ViTMatte 精修 |
| `selection_tracking.py` | 粗选区间、提示帧初始蒙版、结果版本、停止后的可回看范围和下游发布条件 |
| `color_nodes.py` + `color_math.py` | 调色/OCIO/色域/通道模型节点 + 色彩纯数学（曲线/原色矩阵/ACES 近似） |
| `merge_nodes.py` | 合成节点（前景 over 背景等算子、效果蒙版） |
| `node_outputs.py` | 每节点 outputs 回包归一化（dir/pattern/files/frame_count） |
| `project_io.py` | 工程保存/打开：结构+语义校验（成环/假端口/重复输入口）、原子写、结果存在性检查 |
| `export_validation.py` | 导出参数校验 + 错误码 + 帧号连续性校验 |
| `apply_refined.py` | 精修合并：精修 alpha 盖进序列、去溢色前景合并、过期精修判失效 |
| `exporters.py` | 真正写文件：PNG/EXR 序列、ProRes、MP4 预览、EXR 压缩列表 |
| `models_catalog.py` | 模型目录：23 个模型的大小、地址、门控、能不能跑（含目录型权重 `dir`） |
| `download_manager.py` | 模型下载：并行、断点续传、暂停/取消、进度事件、镜像重试 |
| `trimap.py` | trimap 生成：阈值、腐蚀/膨胀、Pillow/numpy 兜底 |

### 模型 runner（modules/，一个模型一个 runner，桥的子进程入口）

| 文件 | 只干什么事 |
|---|---|
| `modules/sam2/runner.py` | SAM2 跟踪：打点 → 第一帧 mask |
| `modules/matanyone2/runner.py` | MatAnyone 1 / 2 时间抠像：视频 + 首帧 mask → 前景 + alpha（两份权重网络结构与键名一致，共用 runner） |
| `modules/corridorkey/runner.py` | CorridorKey 绿幕/蓝幕抠像：素材序列 + 粗蒙版提示序列 → 已去溢色前景 + 已清理 alpha（架构/后处理在同目录 corridorkey_model.py / corridorkey_post.py） |
| `modules/vitmatte/runner.py` + `model_backends.py` + `mematte/` | 精修：关键帧 + mask → 细 alpha；按权重认架构（ViTMatte `.pth`/目录、MEMatte `mam2_matter.pth`、BiRefNet 系 HF 目录），BiRefNet 系用 trimap 约束模型软 alpha |
| `modules/rvm/runner.py` | RVM 占位：Phase 2 未接通，直接报 RVM_NOT_IMPLEMENTED |

### C++ 界面（ui_runtime/cpp/，节点版）

| 文件 | 只干什么事 |
|---|---|
| `ui/nodes/node_types.h` | 节点注册表：11 种节点类型/端口（顺序规矩）/参数 schema 唯一来源 |
| `ui/nodes/graph_model.h/.cpp` | 图模型：节点/连线/框/校验/脏标记/撤销快照/JSON 往返 |
| `ui/nodes/node_geometry.*` | 节点尺寸/端口位置/连线路径/框包围盒 |
| `ui/nodes/node_canvas.*` + `_paint/_input/_ops/_menus` | 节点画布：绘制、命中/拖动/快捷键、放置/插入/桥接/复制、菜单/悬浮栏 |
| `ui/nodes/node_param_panel.*` | 参数面板：注册表 schema 驱动、Fusion 式页签、模型下拉只列已下载、改参标脏 |
| `ui/nodes/node_runner.*` | 执行器：上游校验、outputs→下游 params 映射、开始/暂停/取消、结果完整性校验 |
| `ui/nodes/node_workspace.*` + `_tools` | 工作区：查看器/节点面板/时间线/参数面板布局（含参数宽分隔条）、工具栏、打点/画笔/拖放 |
| `ui/pages/mattebox_compare_viewer.*` | 大画面查看器：A/B 擦除、预览切换、缩放、竖工具栏挂载、画布工具模式 |
| `ui/pages/mattebox_timeline_bar.*` | Fusion 式时间线：标尺+范围、播放控制、入/出点（无开始主按钮） |
| `ui/pages/mattebox_tool_bar.*` | 竖工具栏公用组件：各节点只传工具列表，组件按列表渲染（精修 10 工具两列） |
| `ui/pages/mattebox_param_card.*` / `mattebox_page_utils.*` / `mattebox_model_select.*` | 参数卡片/滑条行、共用助手、模型下拉 |
| `ui/windows/mattebox_main_window.*` | 主窗口壳：菜单、全屏、模板演示开关、关窗确认 |
| `ui/windows/mattebox_main_window_project.cpp` | 工程新建/打开/保存/另存为、未保存确认、.autosave 自动保存、运行中换工程拦截 |
| `ui/windows/mattebox_model_manager.*` | 模型管理窗口：列表/备注、下载/暂停/取消、进度、导出日志 |
| `ui/windows/mattebox_shortcuts.*` | 快捷键登记表 + 设置窗口（Fusion 9.0.2 键位为准） |
| `runtime/mattebox_bridge_client.*` | 桥的唯一 owner：起桥、发请求、回包/事件、超时、重启 |
| `runtime/mattebox_error_log.*` | 界面侧错误日志读写（桥侧对应 bridge/error_log.py，日志键统一） |
| `runtime/runtime_paths.*` | 设置/用户数据路径唯一入口（节点代码用 RuntimePaths::settings()） |

### 测试（tests/）

| 文件 | 只干什么事 |
|---|---|
| `tests/test_bridge.py` 等 test_*.py | 桥协议/节点/色彩/导入工程/导出/下载/停止/暂停/trimap/CorridorKey + 异常路径轮次回归（test_round2/3、test_audit_fix_group1 等）+ 1000 行回归断言；全量 `python3 tests/run_tests.py` |


### 模板原样的文件（列出来，不动它们）

这些是上游 CRoundedFrame 模板原样带过来的，拆了会跟模板对不上，
所以只列、不拆。超 1500 行的模板文件由模板自己的
`dev/config/source_ownership.json` 钉住（15 条，都是模板的，
MatteBox 自己的桥那条已在拆分后删掉）：

- `dev/tests/` 里的 12 个测试文件（1500–1718 行）：模板自己的回归测试，
  每个都是一个共享 fixture 带一整组场景，拆开会散掉 fixture。
- `ui_runtime/cpp/ui/windows/window_folder_tabs.cpp`（1539 行）、
  `ui_runtime/cpp/ui/controls/file_browser.cpp`（1522 行）：模板的
  文件浏览器和标签页逻辑，MatteBox 的“模板演示”（窗口菜单打开）直接用它。
- `ui_runtime/cpp/windowing/imported/external_shadow_controller.cpp`
  （1647 行）：模板从外部引入的阴影控制器，原样保留。
- `dev/third_party/` 里的厂商代码（OpenEXR / IMath / zstd / OpenJPH 等，
  14 个文件超 1500 行，最大的 7094 行）：第三方库原样带过来，
  一个字都不能改。
- 其余模板文件（`dev/`、`ui_runtime/cpp/windowing/`、
  `ui_runtime/cpp/runtime/imported/`）行数都在限内，也不动。
```

## 桥协议（NDJSON）

每行一个 JSON。日志走 stderr，不走 stdout（stdout 只走 JSON）。

请求：
```json
{"id": 12, "method": "listModules", "params": {}}
```

成功回包：
```json
{"id": 12, "ok": true, "result": {...}}
```

失败回包：
```json
{"id": 12, "ok": false, "error": {"code": "MODULE_NOT_INSTALLED", "message": "抠像模块还没装：去模型管理下载 MatAnyone 2"}}
```

事件（没 id，桥主动推）：
```json
{"event": "downloadProgress", "data": {"model_id": "matanyone2", "status": "downloading", "downloaded": 123456, "total": 400000000, "percent": 12.3, "speed_bps": 1234567}}
```

方法一览：ping、listModules、getModelStatus、getDefaults、listExrCompressions、
importVideo、loaderNode、sam2Track、matanyone2Matte、corridorKeyMatte、
vitmatteRefine、
applyRefined、export、colorCorrector、ocioColorSpace、gamut、colorSpace、
merge、saveProject、loadProject、downloadModel、getDownloadStatus、
pauseDownload、cancelDownload、stopTask、pauseTask、resumeTask、getErrorLog。

事件一览（桥主动推）：downloadProgress（下载进度/完成/失败）、
taskProgress（任务进度：SAM2 / CorridorKey 逐帧报，MatAnyone2 只报开始/结束）。

注意：`listModules` 只看模块文件夹在不在（`installed`），不看权重；
权重状态是 `getModelStatus` 的事（`installed`/`supported`/`path`）。

流程关键点：`importVideo` 不只读视频信息，还会把视频解成帧
（`frame_dir`，视频旁边的 `<视频名>_frames` 文件夹），`sam2Track`
必须传这个 `frame_dir`；`vitmatteRefine` 要传 `image`（关键帧图）/
`mask`（这帧的粗 mask）/`out`（输出 alpha），不是 `frame_dir`。
帧号是截取段里的相对帧号：`frame_0000.png` 是原片第 `start_frame` 帧，
粗选/精修节点的帧号都从 0 开始数截取段；`sam2Track` 会校验打点帧
有没有超出解出的帧数。

`sam2Preview` 通过 `bridge/sam2_live.py` 复用预览进程，提交当前帧所有目标的提示，只返回当前目标的遮罩。切帧、换目标和连续编辑时，界面合并待发请求并丢弃过期回包。整段跟踪开始前释放预览会话。

`sam2Preview` 和 `sam2Track` 共用粗选入口。SAM3 系列通过 `prompts[].text` 接收可选的逐帧描述，顶层 `text_confidence` 控制识别置信度。`modules/sam2/sam3_adapter.py` 共享检测器和跟踪器的视觉编码器，将文字匹配、点框修正转成条件帧遮罩。EfficientTAM 走独立预测器和 512 配置。切换模型或识别置信度后，旧跟踪结果不再作为种子。

工程参数 `prompts` 按 `(frame, obj_id)` 保存 `points`、`labels` 和 `box`。旧工程的顶层单帧提示在编辑时迁移。`sam2Track` 使用所有帧的提示，多目标结果分别写到 `objects/<obj_id>/mask_####.png`，输出目录顶层的同名遮罩是各目标并集，交给下游节点。

节点通过 `track_start` 指定起点，`track_direction` 指定方向，`track_step` 限定单步。`previous_track` 传入同一素材上一版的 `outputs.tracking`，供补点预览、续跟和区间外复用。每次跟踪写独立目录，合并图发布后 `taskProgress` 才报告原片帧号 `source_frame`、方向 `reverse` 和路径 `mask`。进度中的 `frame` 是本次已处理数量。

`outputs.tracking.frames` 是可回看的原片帧号。停止时从 `error.partial.outputs` 恢复，`pending` 标记本轮尚未覆盖的旧帧。只在完成全片、无待更新帧时发布 `outputs.mask`。`sam2Preview` 的 `previewPhase` 区分加载和计算，跟踪释放权重后首次预览重新初始化。

`selection_tracking` 比较同一素材的提示和模型设置。仅追加前景点且有对应旧遮罩时，`modules/sam2/corrections.py` 从原片局部提取新增连通域。`tracking.additions` 记录本轮新增点和增选前的遮罩路径，供续跟和重复运行使用。若跟踪区间已有完整遮罩，模型单独传播新增区域。单目标在起始帧的细小补选使用随目标移动的局部画面，输出时映射回原片坐标。打点帧直接使用原分辨率补选结果，其余帧逐帧合并旧遮罩。
导入截了范围时（`start_frame > 0` 或 `end_frame >= 0`），`matanyone2Matte`
不能直接喂原片视频——mask 是截取段第一帧的，原片第一帧是另一帧。
桥会先用解出的帧拼一段临时视频（`<视频名>_matte_input.mp4`，libx264
CRF 16 + yuv444p，接近无损，奇数分辨率也能编），帧没变过就不重拼；
整段导入时仍用原片，不多一次转码。

错误码（以 bridge/ 各文件的实际实现为准，见上“文件分工表”）：
MODULE_NOT_INSTALLED（模块文件夹缺失）、MODEL_NOT_INSTALLED（权重缺失）、
MODEL_UNKNOWN（不认识这个模型）、MODEL_GATED（门控仓库，先申请权限）、
FILE_NOT_FOUND（视频文件不存在）、METHOD_UNKNOWN（没有这个方法）、
PARAM_INVALID（参数不是数字或超出范围）、NO_FRAME_DIR（没有帧文件夹，
先跑导入节点）、RVM_NOT_IMPLEMENTED（RVM 还是 Phase 2）、
RUNNER_FAILED（模块跑失败了）、RUNNER_BAD_OUTPUT（模块输出不是合法 JSON）、
RUNNER_EMPTY_RESULT（模块说跑完了但没产出文件）、
VIDEO_EXTRACT_FAILED（解帧失败）、NO_EXTRACT_TOOL（没有 ffmpeg 也没有 OpenCV）、
EXPORT_NO_INPUT（导出没有输入）、EXPORT_NO_FRAMES（没找到序列文件）、
EXPORT_FRAME_MISMATCH（前景和 alpha 帧数不一样）、
EXPORT_UNKNOWN_FORMAT（不支持的导出格式）、EXPORT_NO_OUT_DIR（没给导出目录）、
EXPORT_BAD_PREFIX（文件名前缀不能用）、EXPORT_NOTHING_SELECTED（前景和
alpha 都没勾）、EXPORT_NEEDS_BOTH（EXR/ProRes 必须同时有前景和 alpha）、
MASK_VIDEO_SIZE_MISMATCH（代理 mask 尺寸和原片对不上）、
TASK_STOPPED（任务被用户点了停止，没跑完，不算成功；回包里带 partial，
写清半成品在哪、为什么不能当正式结果用）、
TASK_ALREADY_RUNNING（已经有一个长任务在跑，等它跑完或点停止再开始）、
MODEL_UNSUPPORTED（模型在 Phase 1 跑不了，如 MEMatte / BiRefNet）、
VIDEO_UNREADABLE（视频读不到信息）、NO_PROBE_TOOL（既没有 ffprobe
也没有 OpenCV，读不到视频信息）、BRIDGE_GONE（桥退出了，C++ 侧）、
INTERNAL_ERROR（内部错误，看桥日志）、BAD_JSON（请求不是合法 JSON）。
NO_VIDEO_STREAM（文件里没有视频画面，只有音频或根本不是视频）、
MODEL_CORRUPT（权重文件是网页或空文件，删掉重下）、DISK_FULL（磁盘满了）、
RUNNER_STILL_RUNNING（上一次的 runner 还在跑）、IMPORT_IN_PROGRESS
（另一个 MatteBox 正在导入同一个视频）。
注意：EXPORT_NO_PILLOW 不存在——桥不发这个错码（Pillow 缺失时
trimap 的 erode/dilate 0 会报错 PARAM_INVALID，见 bridge 实现）。

## 进程管理

- C++ 只起一个桥进程（MatteBoxBridgeClient 是唯一的 owner），
  节点/页面不自己起桥进程。
- 退出时先关 stdin，等 2 秒，再 terminate，超时才 kill。
- 桥意外退出：一次崩溃最多重启一次，再崩就报清楚错，不死循环；
  但上次启动后活了超过 10 秒才崩，计数归零、还能再重启一次
  （R23：以前计数永不归零，一次重启之后整个会话里再崩就不重启了）。
- 单个请求默认超时 30 秒：只判这个请求失败，不杀桥。跟踪/抠像的超时是
  60 分钟，精修/导出是 10 分钟（调用方传 timeoutMs，报错里写的是实际秒数）。
- 同一时间只发一个长任务请求：第二个会立刻报错“上一个请求还没回”，
  不静默丢掉。短查询（模型状态/工程存读/下载控制）走并发查询通道；
  stopTask/pauseTask/resumeTask 插队：长任务跑着的时候 m_pendingId
  已经被它占了，停止必须能插队发出去（见下面的停止协议），不然永远停不了。
- 防两个 MatteBox 抢同一份东西（锁文件里写 PID，进程死了算陈旧锁，
  删掉接着用）：下载同一模型抢 `.part` 用 `<模型>.lock`；导入同一视频
  抢帧文件夹用 `<视频名>_frames/.lock`；runner 在输出目录留 `.runner.pid`，
  桥被任务管理器杀掉后孤儿 runner 还在写文件时，下一次跑会先拦下来
  （RUNNER_STILL_RUNNING），不会两个 runner 交错写同一批文件。
  锁文件跑完就删，不留垃圾。
- 任务进行中不允许改图（节点版，CC 2026-12-10 决定沿用）：
  画布锁编辑、参数栏锁定、查看器打点/框选/画笔/拖放拦截、
  新建/打开工程拦截；选中、暂停、取消仍可用。改参标脏有
  dirtyWhileRunning 保险：运行中被改过的节点跑完标脏不标 Done。
  锁状态来源是执行器运行状态 + 桥 `taskRunningChanged`；
  回包 / 超时 / 桥退出 / 停止都会解开，不会永久卡死。
- 停止（CC 2026-12-10 15:02 决定：加真实的“停止”按钮；之前的
  “不做取消协议”是同一天 14:25 的决定，15:02 已改成“加”）：
  运行控制在节点悬浮小面板（开始/暂停/取消，Ctrl+R 运行选中节点），
  工具栏不再重复放运行按钮。
  点下去的流程：C++ 发 `stopTask`（插队，不占 m_pendingId，15 秒
  超时）→ 桥置停止标志、杀 runner/ffmpeg 子进程（先 terminate，
  3 秒不死再 kill）、等工作线程收尾（最多 10 秒）→ 被停的任务回
  `TASK_STOPPED`（不算成功，带 partial：半成品在哪、写了几帧），
  再回 stop 结果（stopped/state/task/partial/message）。
  长任务在工作线程里跑，主循环继续读 stdin，stop 请求才能在任务
  跑着的时候进来——以前长任务直接在主循环里跑，stop 请求排在
  stdin 里要等任务自己跑完（最长 1 小时）才轮到，根本停不了。
  半成品怎么处理：PNG/EXR 序列留在输出目录，但比总数少，回包写清
  “不完整，不能当正式结果用”，界面也不会把它当完成来显示；
  ProRes/MP4 是单个文件，停了就删掉半截文件，不留假的“完成品”；
  原片和输入文件永远不删。没任务时点停止回 stopped:false +
  state:idle，不算错；10 秒内没停下来回 state:stopping，也不假装
  停了。停止超时 / 桥退出时 C++ 侧有 failsafe 解锁：把超时的
  任务 id 记成 m_timedOutId，晚到的回包按超时旧任务丢掉，编辑锁
  一定解开。超时后点停止也能发出去（第 19 轮修的：`stopCurrentTask`
  以前要求 `m_pendingId != -1`，超时后它已经是 -1，发不出去，
  超时后桥里还在跑的任务只能关窗口停；现在认 `m_timedOutId`，
  超时后也能停它）。桥退出时 `m_timedOutId` 必须清掉（第 19 轮修的：
  旧任务跟着桥一起死了，再也不会回包，不清的话桥重启后
  `sendRequest` 会一直拒掉新请求，只能重启软件）。
  下载不走 stopTask：下载是后台线程，模型管理窗口里
  有自己的“停止下载”按钮，调 `cancelDownload`，下了一半的
  `.part` 留着，下次断点续传。
  短请求（读模型列表、读预设、读压缩列表、工程存读）和 downloadModel
  不锁编辑：短请求几秒就回；downloadModel 立刻回“started”，
  下载本身在模型管理窗口里后台跑，关掉模型管理不中断下载。

## 按窗口分的错误日志

每个窗口一个文件：`logs/<窗口>.log`（导入素材 / 粗选跟踪 / 抠像 / CorridorKey抠像 / 精修 /
导出 / 色彩合成节点 / 模板演示 / 模型管理，键由 MatteBoxErrorLog::windowName(typeId) 统一），和桥写的是同一个目录、同一个格式：
`[2026-12-10 15:00:00] [抠像] [开始抠像] 错码=RUNNER_FAILED | 原因=……`
只记出错的（error / 失败 / 出错相关的警告），成功的 info 不记，
文件小，好发给别人看。桥和 runner 的错按调它的窗口归类：界面发
请求时带 `params["window"]`（如“抠像”），桥按它分文件；界面本地
的校验错（比如没选视频就点开始）由界面自己记进来。用户点的停止
也记一条（错码 TASK_STOPPED）：任务没完成，留着以后能查到为什么
半成品不完整。每个窗口的“导出日志”按钮只导这个窗口的
出错日志：一条都没有就提示“这个窗口没有出错日志”，不导出空文件；
文件名带窗口名 + 日期时间，如“抠像_错误日志_20261210_150000.log”。
日志文件被别的程序占住打不开时，导出会直说“打不开”，不假装
“这个窗口没有出错日志”；文件在、能打开、就是空的，也算
“没有出错日志”（第 19 轮修的：以前只要文件在就报“打不开”，
空文件也会误报）。写导出文件时中途写失败（比如磁盘满了）也会
直说文件不完整，不谎称“已导出 N 条”。单个窗口的日志超过 1MB
时截到最后 1000 行，免得跑得久的任务把日志目录撑满。
实现：桥侧 `bridge/error_log.py`
的 `_log_error` / `getErrorLog`，界面侧
`ui_runtime/cpp/runtime/mattebox_error_log.{h,cpp}`。

## 模型检测

节点版没有左导航、没有缺模块置灰页：软件照常打开，节点照常显示。
参数面板模型下拉只列已下载的模型（没装的给打开模型管理的入口）；
点开始时桥查模块/权重，缺了报 MODULE_NOT_INSTALLED /
MODEL_NOT_INSTALLED 中文错说清去哪下，绝不假成功。
`listModules` 只看模块文件夹在不在，权重状态由 `getModelStatus` 查，
模型管理窗口按模型显示“已安装/未安装/需手动下载”。

## 模板规矩

见 `AGENTS.md`。要点：菜单用 AppMenu，按钮用 ActionButton，
输出区用 MarkdownView；独立窗口用 ChildWindowHost；
手写文件超 1500 行要责任审计，超 2000 行构建失败。
MatteBox 自己的规矩比模板更紧：一个文件只干一件事，行数超了
先拆文件，别等（CC 2026-12-10）；桥有 1000 行回归测试钉着。

## Roto画笔节点（rotoBrush，2026-12-17）

- 桥方法：`rotoBrushPreview`（只读查询，单帧分割预览）、`rotoBrush`（传播）、
  `rotoBrushFreeze`（冻结长任务）、`rotoBrushUnfreeze`（解冻查询）。
- Python：`bridge/roto_strokes.py`（笔触校验/采样/分段规划）、
  `bridge/roto_nodes.py`（预览/传播/精修/冻结）、`bridge/roto_post.py`（后处理）。
  笔触采样限点（前景≤8、背景≤2），SAM 点太多反而打碎 mask（fat_mis 实测）。
- 分段传播：带笔触帧为锚点，段缓存 `out_dir/roto/segments/` 带指纹，
  补修正笔只重算受影响段；精修笔区域光流搬移到每一帧走 ViTMatte 软 alpha；
  冻结复制到 `out_dir/frozen/` + `manifest.json`，改笔触/参数自动失效。
- C++：`node_workspace_roto.cpp`（工作区逻辑）、`mattebox_roto_brush.h`（画布混入）。

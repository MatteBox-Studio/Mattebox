# 2026-11-22 已知问题根因交接（仅分析，未实施修复）

## 范围与工作状态

本文只记录对以下五类现场问题的只读分析：

1. 切换目录或 Tab 时，树视图已展开分支偶发在首帧缺失、随后补齐或跳变；
2. Tab/地址等目录显示名在大写英文路径下短暂变成小写再恢复；
3. Windows 11 系统阴影路线拖大窗口时，新暴露区域的暂态填充色错误地使用边线合成色；
4. 关闭窗口未表现为系统原生关闭过渡；
5. Windows Shell 右键菜单的扩展图标、动态子菜单和空白区域菜单在重复打开时不完整或不稳定。

截至本文写入时，工作区在分析开始前为干净基线 `3920653`；没有修改任何 C++、测试、配置或界面代码。本文不是修复声明，也不构成 Windows 原生桌面验收。

## 已遵循的排查顺序

按项目约束，已先后检查：最后已知正常历史版本、当前共享 owner/API、项目内等价线路、迁移矩阵及运行日志。没有按特定第三方软件名、路径名或菜单文案进行特判；也没有提出以延时器、重试定时器或隐藏绘制来掩盖争抢。

参考目录 `A:\Arke` 仅可用于观察其“状态准备完成后再提交”的设计取向，不能复制其 Rust/GPUI 实现，且其 AGPL-3.0 许可不允许直接移植到本项目。

---

## 一、路径大小写闪烁

### 结论：根因已确认

`LocalFiles::pathIdentity` 等身份键在 Windows 上执行 case-fold 是正确契约，不能改变。闪烁来自**显示拼写**混入了身份/请求路径，而不是身份键本身错误。

完整链路如下：

1. `ui_runtime/cpp/ui/models/local_files.cpp` 的监控和刷新线路可用 case-fold 路径排重；这是身份用途。
2. 原生目录请求经 `FileShellCommands::readDirectory()` 发往目录 helper。它对网络线路发送 `presentationMetadata=false`：
   `ui_runtime/cpp/runtime/file_shell_commands.cpp:805-824`。
3. `FileDirectorySnapshot::read()` 中只有 `presentationMetadata=true` 才使用 `FindFirstFileW` 逐段取回文件系统真实拼写；`false` 时把调用方原请求的拼写原样写进 receipt：
   `ui_runtime/cpp/runtime/file_directory_snapshot.cpp:172-213`。
4. `FileDirectoryModel::applyDirectory()` 用 receipt 的 `path` 重新锚定/重写节点路径；随后 `FileBrowser` 状态与 `WindowFolderTabs` 标题从该显示路径派生。
5. 所以一个小写请求可以先覆盖显示文本，后续本地元数据或已保存快照再带回真实大写拼写，造成“小写 → 原名”的闪烁。

运行日志中同一位置出现 `B:/` 与 `b:/`、`Z:/` 与 `z:/` 的请求/回执，支持上述链路。日志中的中文乱码不得据此作删除或语义推断。

### 正确修复边界（尚未实施）

应在**原生目录 receipt 的公共显示路径出口**对所有 Windows 目录线路统一取得实际拼写，网络/本地、前台/协调/推测均一致；身份比较仍保留 case-fold。不能在 Tab 标题、地址栏或某个页面补大小写，也不能改变 `pathIdentity`、`directoryIdentity`、`volumeKey` 等身份规则。

### 需要补的回归

扩展 `ApplicationBehaviorTests::browserLaunchChannelAcceptsNativePathCase` 或同属路径显示的公共测试，覆盖：首次导航、tab 往返、目录监控 reload、网络/映射盘 receipt（可由可控 backend 模拟），并断言任一已提交帧的显示路径不退回请求拼写。

---

## 二、树视图首帧缺少已展开子级

### 结论：事务合同缺口已确认

现有合同已覆盖“切换已准备 Tab”和“历史导航”时的树展开/锚点首帧，但没有完整覆盖**同一活动视图内切换目录**的复用路径。

关键线路：

- `FileBrowser::restoreNavigationPresentation()` 设定 `m_pendingRestoration` 后复用 view：
  `ui_runtime/cpp/ui/controls/file_browser_tabs.cpp:255-257`；
- `FileBrowser::createView()` 在部分已加载/部分未加载时可沿 reuse route 提交 view：
  `file_browser.cpp:904-964`；
- `FileBrowser::settleRestoration()` 对已保存 expanded 分支逐个请求数据；若子级尚未加载，仅将 `pending=true` 并返回 `false`：
  `file_browser.cpp:670-725`；
- `directoryReady` 后才再次调用 `settleRestoration()`：
  `file_browser.cpp:1052-1063`。

这意味着在“根目录/部分父节点已提交、已保存子节点仍等待 native receipt”的期间，reuse view 仍可能有机会绘制。现有 `liveTabSwitchNeverPaintsCollapsedSavedTree` 和 `historyNavigationAdmitsExpandedTreeAndAnchorBeforeItsFirstPaint` 未覆盖此同-tab 目录转换的中间提交，因此缓存存在并不等于该路线没有事务裂缝。

### 正确修复边界（尚未实施）

应把同-tab 目录切换纳入与 tab 激活、历史导航一致的“结构准备完成后一次提交”公共事务：根、已保存展开家族和锚点在允许目标视图首帧可见前都必须达到可提交状态，失败分支按既有失败契约收敛。不能使用 `QTimer`、额外隐藏 widget tree、绘制遮罩或在 paint 中等待；也不能让缩略图/图标装饰重新阻塞结构提交。

### 需要补的回归

在 `dev/tests/field_raster_test.cpp` 新增基于 `PaintProfiler` 的同-tab 目录切换测试：目标树含多级已保存 expanded、其中一个子级在切换前被 `releaseUnreferencedDirectories()` 释放；捕获切换后的每个 viewport paint，任何一帧缺根、缺子级、分支未展开或锚点漂移均失败。该测试应与现有 tab/历史测试共用断言逻辑而非复制另一套恢复机制。

---

## 三、系统阴影扩窗暂态填充色错误

### 结论：死入口与合同/实现不一致已确认

Windows 11 系统阴影路线中，DWM 的 `DWMWA_BORDER_COLOR` 是单一颜色；现场表现说明 Qt 新 backing-store 帧尚未提交时，扩张出的可见区域会受该 native 路线颜色影响。项目合同要求“内容首个真实像素负责暂态填充，合成边线色只负责最外轮廓”：

- `dev/docs/performance_contract.md:108-115`。

当前实现已算出两种颜色：

- `nativeWindowContentColor()`：内容首个真实像素；
- `nativeWindowBorderColor()`：作者边线与内容色的合成。

位置为 `ui_runtime/cpp/windowing/frameless_window.cpp:51-60`。`ensureNativeWindow()` 以及主题变更也会调用 `NativeWidgetHostAgent::setShellBackgroundColor()`。

但 host 内唯一真正执行 `FillRect` 的 `fillHostWindowBackground()` 没有调用点：

- 写入颜色：`native_widget_host_agent.cpp:466-476`；
- 未消费的填充函数：`native_widget_host_agent.cpp:656-679`；
- 原生消息过滤器不处理任何背景擦除/暂态暴露消息：`native_widget_host_agent.cpp:681-752`。

历史提交 `060e9ef` 之前曾把 DWM 边线直接设为内容色，因此扩窗底色更接近内容但丢失作者边线；该提交改为合成边线色并加入 `setShellBackgroundColor()`，却没有接通填充入口。因此目前处于“边线对、暴露区仍错”的半完成状态。

### 正确修复边界（尚未实施）

需在 `NativeWidgetHostAgent` 这一唯一 Windows native host owner 中，将已有内容色接入实际的、不会与 Qt backing-store 竞争的 native 暂态背景路径；DWM border 继续使用合成轮廓色。实施前必须以本地原生探针确认应处理的消息和绘制时机，不能仅凭注释或猜测把 `FillRect` 塞进任意 `WM_PAINT`，否则会覆盖 Qt 绘制、扩大闪烁或形成重入。

这涉及系统阴影视觉路径；尽管目标是恢复既有合同而非改变设计，实施前仍应先说明原生探针结果与可能的视觉取舍，再改动。

### 需要补的回归与验收

- 扩展 `dev/tests/window_shell_test.cpp:94-110`，分别验证内容采样、边线合成、host 已接收内容色以及原生暴露处理的可观测行为；
- 仅编译/离屏测试不能宣称 Windows DWM 像素正确，必须保留“本机 Windows 11 系统阴影、拖拽扩窗”的独立原生验收；
- 资源不应新增缓存、native handle、worker 或 timer；只使用当前 per-window 颜色字段。

---

## 四、关闭窗口没有系统关闭动画

### 结论：高可信生命周期缺口，尚需原生消息探针完成定论

最小化路线与关闭路线不对称：

- 最小化先 `prepareSuspension()`，再经 `showMinimizedNative()`/`ShowWindow` 让系统拥有状态转换：
  `frameless_window.cpp:552-572`；
- `prepareSuspension()` 会先退休独立外部阴影并 `DwmFlush`：
  `frameless_window.cpp:552-565`；
- 关闭路线在 `FramelessWindow::closeEvent()` 中也先 `prepareSuspension()`，随后立即 `destroyNativeShadow()`，再调用 `QWidget::closeEvent()`：
  `frameless_window.cpp:929-934`。

外部阴影的提前退休本身是为避免 sibling layer 在系统过渡中残留，符合资源合同；但 close 事件发生时 QWidget/Qt 的隐藏与销毁顺序可能直接走 `DestroyWindow` 或快速 unmap，未明确通过一个保持 native 可见性、由 USER/DWM 主导的系统关闭状态转换。`ApplicationWindowPolicy` 的 Exit 路线还可能在 exit barrier 中先 `hide()`：

- `application_window_policy.cpp:143-170`。

因此当前证据支持“关闭可见性/销毁的 owner 没有像最小化一样明确采用 native 系统过渡契约”。但还不能在没有 native 消息序列证据时断言某一个 API 漏掉，也不能贸然以手工淡出替代系统动画。

### 后续取证（先于实施）

用项目既有 Windows 原生手势/状态日志能力，对标题关闭按钮、`WM_SYSCOMMAND/SC_CLOSE`、任务栏关闭以及退出策略分别记录：`WM_CLOSE`、`WM_SHOWWINDOW`、`WM_WINDOWPOS*`、`WM_DESTROY/WM_NCDESTROY`、Qt `Hide/Close`、外部 shadow HWND 的退休顺序。将结果与最小化的 `SC_MINIMIZE → ShowWindow` 路线比较。

### 可能的修复原则（尚未实施）

如果探针证实 native 销毁绕过系统关闭过渡，应在 `FramelessWindow`/`ApplicationWindowPolicy` 的共享关闭 owner 建立单一“关闭前呈现退休—系统接管 close—最终销毁”路线；不能在业务页或每个 child window 加动画，不能以固定时长 timer 延后析构，也不能保留已关闭内容树等待动画。外部 shadow 仍须在 body 的 native 关闭过渡前退休，避免残影。

---

## 五、Shell 右键菜单：图标缺失、子菜单延迟/不出、空白处条目忽隐忽现

### 结论：存在两个已确认的共享并发/生命周期问题，图标提取还需单独核验

#### 5.1 helper 被中途销毁（已确认）

用户日志 `A:\CRoundedFrame-logs-20261122\logs\runtime-2026-11-22.log` 多次记录：

- `QProcess: Destroyed while process (...) is still running`；
- `shell-helper-finished operation "list" ... cancelled true cleanup-ms≈6000`；
- 连续打开同一菜单时 `root-ready` 在 `true/false` 间变化。

`FileShellCommands::call()` 在 worker 栈上创建 `QProcess child`，取消或超时直接从循环返回，由 scope guard 调用 `BackgroundProcess::retire()`：

- `file_shell_commands.cpp:178-260`；
- `background_process.cpp:77-86`。

该路径的终止/等待没有形成“进程已停后对象才析构”的强保证；在 Shell 扩展阻塞时，`QProcess` 可带着仍运行的子进程析构，正与日志吻合。每次取消还会丢弃同一 native menu 构建现场；一些扩展仅在 `WM_INITMENUPOPUP` 初始化子菜单，所以中断会直接造成子级永远未生成，反复重开才偶然成功。

正确方向不是提高 8 秒超时或忽略日志，而是收口 disposable helper 的取消/退休协议：已启动 helper 必须由其 owner 在析构前完成可证明的 native 退休；晚到 receipt 只由 generation/owner 抑制，不得靠销毁运行中的 `QProcess` 达成取消。

#### 5.2 speculative submenu 单槽会直接丢请求（已确认）

`FileShellCommands::resolveSubmenu()` 对 speculative 请求使用仅一个线程的 pool，并在 busy 时直接 `return {}`：

```cpp
auto *pool=speculative?submenuSpeculation():workers();
if(speculative&&pool->activeThreadCount()>0)return {};
```

位置：`file_shell_commands.cpp:736-745`。

`FilesPage::configureSystemCommand()` 只有在 `resolveSubmenu()` 返回非空时才给目标菜单写 `nativeSubmenuRequested`；一次 speculative 被拒后，随后真实 `aboutToShow` 是否重新提交取决于 Qt 菜单时序与属性状态：

- `files_page_shell.cpp:197-228`。

现有测试 `submenuSpeculationHasOneSlotAndDoesNotBlockForeground` 明确把“busy 时返回空”当作预期；这解释了“预取被抢占后，点击子菜单有时仍不出”的请求丢失。该行为与项目“忙时要显式 busy 而非静默丢弃”的通用资源原则冲突，但修复不能把推测请求排到无限队列，更不能占用前台 worker。

正确方向是让每个 popup/子菜单 owner 保留至多一个可取消的、以 context+group 为键的请求意图；推测通道忙时，保留该意图供真实 `aboutToShow` 升级到 foreground 通道，或明确显示已有 pending 状态。它不能共享 foreground 网络 lane，不能延迟文件操作反馈，关闭 popup 必须取消并释放。现有 resource contract 中“推测池一槽且不排队”需要在实施时同步修订为实际的新归属/预算，不能偷偷改变代码而不更新合同。

#### 5.3 图标缺失（部分根因已定位，尚未定论）

图标来源有三条：

1. 根菜单 early phase 从 `MENUITEMINFO::hbmpItem` 调用 `menuBitmap()`；
2. 完整 walk 也从 `hbmpItem` 编码；
3. 文件关联 handler 可从 `IAssocHandler::GetIconLocation()` 提取，并按标题回填。

对应 `file_shell_host.cpp:110-184、290-405`。目前存在以下风险点：

- 早期根发布只对潜在可见 root 请求 artwork，扩展项若在完整 walk 才填充，第一次 popup 可能无图；
- 有些 Shell 扩展的 icon 是 callback/dynamic owner，不保证 `hbmpItem` 在 early 或 submenu 初始化前已经存在；
- helper 中途取消会让 `WM_INITMENUPOPUP` 与后续 bitmap 读取根本未发生；
- `Icons::nativeMenuIcon` 的 2 MiB `QCache` 是解码缓存，不应先假定它是缺图根因；须检查其 key、空图缓存和淘汰是否会固化一次失败。

因此不能对“内网通”或任何单一扩展硬编码 icon。应先在可控注册 Shell 测试扩展和实际问题扩展上记录每个 row 的来源（bitmap、association、callback、空），并验证早期/完整/子菜单阶段图标是否一致。项目已有 `nativeAssociationArtworkAgreesWithFullMenu`、`folderExplorerArtworkIsCompleteAtEveryQueryPhase` 等基础合同，可扩展到动态子菜单和 callback icon。

#### 5.4 空白区域重复右键菜单条目忽隐忽现（已确认关联，完整因果待回归测试）

空白菜单使用 `paths={}`，其 context identity 应稳定。当前 `FilesPage::showMenu()`/`showPreparedMenu()` 会对同一 context 多次 `setContext()`，同时旧 query 被取消、新 query 入队；`setContext()` 为新 context 立即清空 `m_rows/m_rootReady`，缓存命中与未命中的 ready 状态又不同：

- `files_page.cpp:447-589`；
- `file_shell_commands.cpp:475-604`。

当旧 helper 被取消/析构不完整、root stage 和 terminal stage 对同一 generation 的行替换交错时，`chosenRows()` 的 saved/pending/admitted 分支会产生不同的根组集合。这与日志中相同打开序列 `root-ready true/false` 的抖动一致。需要通过 A/B/A 相同空白 context 的受控 backend 测试，区分“Shell 本来因位置不同而不适用”与“本项目同一 identity 下丢失已 admitted 行”；目前不能把所有差异都判为 Shell 错误。

### 正确修复边界（尚未实施）

菜单问题的公共 owner 是 `FileShellCommands`（请求、generation、helper 退休、root/association/terminal snapshot）和 `FilesPage` 的 popup-owned resolver（显示中的单一子菜单 intent）。修复必须同时保证：

- 同一 context 的 root snapshot 一旦对可见 popup 发布，不被晚到/旧 generation 撤销；
- 真实打开子菜单优先于推测；推测不阻塞前台，也不静默丢真实需求；
- popup 关闭、上下文更换、owner 析构都会取消请求并回收 callback/进程；
- icon 以 native row 的实际来源为准，不按软件名或标题猜测；
- 不新增常驻 helper、无界队列、timer 或未声明缓存。

---

## 资源、性能与视觉边界

任何后续实施前，必须在 `dev/config/resource_contracts.json` 中逐项审核是否改变了以下现有资源：

- Shell list helper 的存活/取消/等待；
- speculative submenu 的一槽预算和 popup-owned intent；
- tab restoration 的临时结构状态；
- system-shadow native paint 的颜色/绘制资源。

不得用强制 global cache 清理、working-set trim、增加常驻 worker 或固定 timer 作为修复。菜单、树和窗口线路均需分别覆盖冷启动、单窗口反复操作、混合多窗口、工作取消峰值以及退出/再次进入；配额说明不能替代真实进程内存测量。

本轮目标是修正现有行为，不应改变界面视觉设计。系统阴影暴露区路线例外：在接通 native fill 前，须先给出本机探针证据并说明边线/内容色的视觉风险，再由用户确认实施。

## 建议的实施前验证顺序

1. **先修/测目录显示拼写的公共 receipt**：低视觉风险、根因闭环，先补本地和模拟网络/映射盘回归。
2. **建立同-tab 目录切换的逐帧树回归**：先让测试精确暴露事务裂缝，再收口到已有 restoration transaction。
3. **修 Shell helper 退休协议与 submenu intent**：先把 `Destroyed while process is still running` 变为可重复的生命周期测试，再改取消协议；随后替换“busy 即丢”的推测策略，并更新资源合同。
4. **以阶段化图标诊断验证 native menu artwork**：确认缺图来自早期阶段、动态 callback、取消，还是 GUI 图标缓存，之后再改唯一来源。
5. **运行关闭路径原生消息探针**：确认关闭动画断点后再设计共享 native close route。
6. **最后执行系统阴影扩窗本机探针**：确认可安全接入的 native 填充点后再改 host owner。

## 后续验证入口（实施后，而非当前已完成）

先运行并审阅计划：

```text
python dev/tools/validate_frame.py --plan ...
```

Windows 构建只允许：

```text
dev/tools/build_windows.cmd
```

不得直接调用 `cmake --build`。选择器应至少覆盖受影响 owner 的 `field_raster`、`application_behavior`、`file_shell_pipeline`、`runtime_policy`、`window_shell`、popup lifetime，以及必要的 single/workspace memory contracts；实施后把实际通过/未通过状态同步到 `dev/docs/window_migration_matrix.md`。Windows 原生关闭动画、DWM 系统阴影像素和第三方 Shell 扩展表现必须作为独立真实桌面验收记录，不能由离屏或编译通过替代。

## 明确未做事项

- 未修改任何产品代码；
- 未修改任何测试、资源合同、矩阵或配置；
- 未运行构建、测试、网络访问或下载；
- 未声称任一问题已修复；
- 未对“内网通”或其他具体 Shell 扩展写特判；
- 未引入 timer、轮询、额外缓存、隐藏 widget tree 或常驻 helper。

---

## 六、给后续实施者：从局部修补收口为统一流水线

### 6.1 本轮对体系现状的准确判断

CRF **不是没有流水线、没有共享 owner 或没有矩阵约束**。现有 `LocalFiles`、`FileBrowser`、`WindowFolderTabs`、`FileShellCommands`、`FramelessWindow`、`NativeWidgetHostAgent` 等已有不少正确且必要的公共入口；矩阵也已记录大量已复现问题的资源、首帧、取消和原生验收边界。

但从本轮五类现象可确认：这些约束尚未完全提升为“任一等价入口均不能绕过”的全局不变量。历史修复常是“某一已复现的 Tab/历史/菜单场景必须满足某项合同”，而不是把所有会改变同一可见状态的入口都收敛到一个提交事务。因此同类状态可分别从激活、历史、同 Tab 导航、预取、真实 popup 打开、取消、替换、关闭等线路进入；其中任一线路遗漏 generation、presentation gate、retirement 或显示元数据规则，就会重新制造偶发竞争。

应将问题表述为：**公共 owner 已存在但部分状态转换仍散写；矩阵已有场景覆盖但跨入口不变量和对抗性组合覆盖不足。** 不能据此推翻已有 owner、另造平行架构，或将责任下沉到页面/控件。修复目标是把遗漏线路接回已有公共 owner。

### 6.2 可借鉴 Arke 的原则（仅设计参考，不复制代码）

`A:\Arke` 为 AGPL-3.0 项目，禁止复制其 Rust、GPUI 或 Shell 实现。可吸收的是以下与语言和 GUI 框架无关的稳定性原则：

1. **UI 状态单写入者。** 文件系统和 Shell I/O 不得直接变更可视控件；后台只产生不可变 receipt/event，UI owner 是唯一可以提交 model、树、菜单和窗口呈现状态的一方。
2. **每项异步工作都有身份。** 目录、展开节点、菜单、子菜单、图标、窗口关闭/恢复等请求都必须携带 owner identity、generation/revision 和 context key。回执只有同时匹配当前 owner 与当前意图时才能提交；旧回执不是“尽量合并”，而是必须无副作用地退休。
3. **可见首帧只能来自完整提交态或明确加载态。** 不得把“已经有根、但已保存子级尚未准备”的中间结构直接绘制为目标已恢复状态。等待不是隐藏的失败；它必须由既有稳定旧态或真实 loading/pending 状态表达，不能靠 timer、遮罩或 paint 内等待。
4. **菜单是一次会话，不是多次无关联查询。** 每次 popup 有唯一 session；root、association、terminal、lazy submenu 和图标结果都绑定该 session/context。菜单关闭、选择改变、owner 析构会统一取消；busy 时必须保留一个有界 intent、升级到正确前台通道，或显示明确 pending，绝不静默丢掉已经接受的真实请求。
5. **取消不等于析构运行中的原生资源。** 已启动 helper/进程必须有 owner 可证明的停止和退休协议；对象析构前应完成其可等待的原生退休。generation 只负责禁止晚到结果写回，不能代替进程、句柄、回调和 COM/Shell 现场的实际清理。
6. **身份与展示分离。** Windows case-fold、稳定 command identity、目录 identity 等用于比较和去重；文件系统/原生 Shell 回执中的真实显示名称、图标来源和菜单行则用于 presentation。请求文本、缓存 key 或软件标题不得反向污染展示。

Arke 本身也有网络目录、延迟子菜单、第三方 Shell 扩展和后台任务；其稳定性并非“不等待”，而是等待、过期、取消和完成都有可观察的状态及唯一归属。CRF 应达到同样的语义，不应模仿其技术栈。

### 6.3 实施时必须先声明的公共状态模型

任何后续改动开始前，应在设计/PR 说明与 `resource_contracts.json` 的对应条目中写清以下内容；缺任一项不得直接编码：

| 域 | 唯一公共 owner | 身份/提交键 | 允许提交的状态 | 取消与退休 |
| --- | --- | --- | --- | --- |
| 目录显示、Tab 恢复、树展开 | `LocalFiles` + `FileBrowser` + `WindowFolderTabs` 的既有恢复事务 | tab/browser identity、导航 generation、目录 identity、树 revision、snapshot signature | 根、保存的展开家族、锚点均达到该次事务可提交条件；或既有失败/加载语义 | 新导航、用户 viewport intent、view/tab retirement、owner destruction 统一作废；释放临时结构和 callback |
| 路径显示拼写 | 原生 directory receipt 的公共 presentation metadata 出口 | directory identity，不以请求拼写作显示 key | 仅真实原生/受信 snapshot 的 presentation spelling 可更新 UI | receipt 过期或 identity 不符即丢弃；不改 case-fold identity |
| Shell 根菜单、动态子菜单、图标 | `FileShellCommands` 请求/receipt owner + `FilesPage` popup owner | popup session、QueryContext、group/selection key、request generation、native row identity | 当前 session 的 root 已发布后只能单调补充其确认子项；当前 submenu 的结果只替换自己的 pending 内容 | popup close/context replacement/owner destruction 取消 intent、回收 callback、等待 helper 退休；晚到结果不得影响下一次 popup |
| Windows 窗口关闭/阴影表面 | `FramelessWindow`、`ApplicationWindowPolicy`、`NativeWidgetHostAgent` | HWND/native lifecycle generation、surface state | 只由共享 native owner 改变 close/visible/surface 状态 | shadow、host paint、native handle 按已证实顺序退休；不由页面动画或固定延时接管 |

上表不是要求新建四套框架，而是作为检查表：现有 owner 已能覆盖的字段必须归回现有 owner；确有缺字段时，优先在该 owner 增加最小状态，禁止在 `FilesPage`、Tab 标题、单个 delegate、业务页或某个第三方菜单名称旁复制 generation 判断。

### 6.4 统一提交规则与禁止模式

后续实现和 code review 必须以以下规则判断是否真正修复：

1. **一个可见状态只能有一个提交函数。** 例如目录恢复的结构提交、路径 presentation 更新、菜单行合并、submenu 填充、native close transition 各有唯一公共入口；任何 producer 只能提交 receipt，不可直接修改 widget/property/model 的可见部分。
2. **先验证身份，后触碰可见状态。** 验证必须在更新 model、清空菜单行、改标题、触发 repaint 之前执行；不能先清空再发现回执过期。
3. **已发布内容单调稳定。** 同 popup/session 的已验证 root 行、同恢复事务的完整树结构，不能被旧 generation 或不完整阶段撤销。允许用当前 generation 的明确失败状态替换，但必须保留既有合同定义的失败语义。
4. **推测与前台完全隔离。** 推测工作可以取消和让位，但不得占用前台目录/文件操作/真实 submenu 的 lane，也不得因 busy 而让真实请求消失。至多保留合同声明的一个 keyed intent，不能建立无界队列。
5. **所有退出路径对称。** success、failure、cancel、supersede、popup close、tab/view retire、window close、application shutdown 必须经过同一 retirement owner，并能验证 callback、helper、native handle、临时模型和 intent 均释放。
6. **禁止以时序猜测补洞。** 禁止新增 `QTimer` 重试、固定延时、重复打开菜单、额外隐藏 widget tree、paint 等待、强制全局缓存清理、按第三方软件名/菜单文案判断。若某设计依赖“等一会儿通常会好”，即说明身份或提交所有权仍未收口。

### 6.5 矩阵必须补成“不变量 + 入口笛卡尔积”

`window_migration_matrix.md` 不能只追加“某个现场复现已修复”的一句话。每个新公共 owner 必须同时增加：行为不变量、所有等价入口、取消/替换组合、资源归属、真实桌面验收边界。建议新增或改写以下矩阵行，并将实际测试名、平台、日期及未覆盖边界在实施后填实：

| 不变量 | 必须覆盖的入口组合 | 断言/证据 |
| --- | --- | --- |
| 任一恢复目标的第一可见帧不得为部分保存树 | 冷恢复、Tab 激活、历史前进后退、**同 Tab 目录切换复用 view**、离线/延迟子目录、快速连续切换、view retirement | 每个 viewport paint 断言根/展开家族/锚点同时满足，或呈现既有 loading/failure；不接受“最终正确” |
| 同一目录 identity 的显示拼写不回退到请求拼写 | 首次导航、reload、监控回执、Tab 往返、映射盘/模拟网络、snapshot rebinding | 每个已提交帧的地址/Tab/breadcrumb 一致；case-fold identity 仍相等 |
| 菜单 session 的 root 与 child 结果不串、不丢、不倒退 | 空白/文件/多选 context，A/B/A 相同 context，预取 busy 后真实打开，关闭再开，延迟 submenu，取消、helper stall、owner destroy | 根行一经当前 session 发布不被旧回执清空；真实 submenu 要么 pending 后完成，要么报告明确失败，不能无声缺失；无运行中 `QProcess` 析构 |
| Shell 图标与 native row 来源一致 | early/root、association、terminal、动态 submenu；bitmap/association/callback/空来源；缓存命中/失效/取消 | 记录来源与阶段，禁止按标题猜图标；空结果不能错误固化为成功缓存 |
| native window close/surface transition 有单一生命周期 | 标题关闭、系统菜单、任务栏、应用 Exit、最小化/恢复对照、mixed windows | 原生消息序列、Qt visibility、shadow HWND 退休顺序；不将离屏结果冒充系统动画验收 |
| system-shadow 暂态暴露色与作者边线职责分离 | 缩放、拖大、主题变化、backing-store 延迟、system/external shadow fallback | 本机 Win11 像素/消息探针；内容采样用于 host 暂态填充，DWM border 仍为合成轮廓色 |

矩阵中的测试名称不是验收替代品。对树和菜单尤其应加入**对抗性测试**：控制一个旧请求晚于新请求、控制 helper 在 submenu 初始化期间取消、控制相同 context A/B/A 重入、控制缓存命中与未命中交错；验证每一帧/每一次行合并，而不只验证最终 UI。资源矩阵还必须覆盖冷进入、单窗口 churn、混合多窗口、work/cancel peak、退出/再进入以及 single/workspace process memory。

### 6.6 推荐实施批次与完成判定

为降低交叉回归，实施应分为可独立验证的公共 owner 批次，而不是一次性重写文件浏览器：

1. **presentation metadata 批次：** 收口目录真实拼写 receipt，并完成跨入口显示不变量。
2. **navigation/restoration 批次：** 先写逐帧同 Tab 复现，再让 tab 激活、历史和同 Tab 导航共享同一结构提交 gate。
3. **Shell session/retirement 批次：** 先建立 helper 已真正退休的生命周期证据，再实现 popup-owned bounded intent 与 foreground upgrade；同步修订推测池资源合同和矩阵。
4. **Shell artwork 批次：** 在前三项稳定后，以 row 来源诊断确定唯一图标线路；不得把不稳定 helper 的现象误修为图标缓存策略。
5. **native close 与 system-shadow 批次：** 先取得 Windows 本机消息/像素探针；向用户说明可能视觉取舍并获确认后，只修改共享 native owner。

只有同时满足以下条件，才可宣称“根源修复”而非“本次复现消失”：所有等价入口已接入相同 owner；旧结果不能改变新状态；取消后资源真正退休；矩阵含对应对抗性回归；`resource_contracts.json` 与实际资源一致；按受影响 owner 运行 `validate_frame.py --plan` 后的 Windows/Linux 选择器、`build_windows.cmd`、性能/内存证据和独立 Windows 原生桌面验收均已记录。任何一项缺失，应在矩阵标为明确开放边界，而不是写成已完成。

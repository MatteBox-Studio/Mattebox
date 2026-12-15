# CRF 后续公共修复 → PSH 补齐交接（2026-11-06）

## 授权、范围和完成口径

用户明确要求：把 CRF 后续发现并修复的公共 bug 完整交接给 PSH 会话，由其补齐并通过对应矩阵，特别包括更新 tip、菜单重叠、拖动外层启动器阻塞；不要让用户逐个补漏。

目标会话：PSH，01a1684c-3185-7900-945c-ca40cccaa797；工作区 C:/project/PSH/PSH。
参考源：C:/project/CRoundedFrame；本轮发布备份 main 51ba94546330408df86c5b5b50b82eb523627c0c。
CRF 所选 Windows/隔离 Linux 综合验收：build/012-final-quality-frozen.log，源码快照 ab00186f45e03a481629b2f73b71f829096589d0ecfcbb3d4ce6fcee7cae414d。
之后仅增加 verify_installed_browser.py 的限量失败日志保存，发行包运行时代码未改；真实解包入口与线上回读另外有记录。

明确排除：HDR/EXR 功能和解码实现；离线包导入、导出功能及其配置布局暂不迁移。
不能借此排除公共更新状态、失败恢复、取消、重试、进度、tip 的一致性问题；离线失败场景可作参考，但不得替 PSH 新增离线业务。
不要给 PSH 加入文件管理器接管注册、星空登录页、文件浏览器专属新功能或 CRF 产品配置。仅按实际调用关系迁移公共修复。没有对应入口的项目必须记录“不适用”及源码理由。
保留 PSH 正在做的旧版服务/业务迁移，不用 CRF 的页面、产品名、密钥、远端资源、路径替换它。先遵守 PSH 自己的 AGENTS 和迁移约束。

下表每个 ID 在 PSH 建立落地记录：适用入口 → PSH 公共 owner → 差异/修复 → 成功/失败/取消/重试/重入矩阵 → Windows/Linux 当前源码证据 → 结论。
结论只能是已验收、待实现、待验收、阻塞或有理由不适用。CRF 绿灯不是 PSH 绿灯；CRF 矩阵中的历史 pending 文字也不能冒充当前验收。
要求另从 PSH 模板复制/同步基线追踪到当前 CRF 的公共 owner 差异，补出表外遗漏；不能把本表当固定白名单。

## U：更新、提示、原生启动器、发布

| ID | 需要补齐的 bug/不变量 | CRF 参考 owner / 验收入口 |
| --- | --- | --- |
| U01 | 启动时侧栏已隐藏/折叠，关于页变红但新版 tip 不显示；提示早于/晚于 host 创建、可见紧凑侧栏、隐藏侧栏都走相同策略 | update_attention、update_presentation、NoticeTip；UpdateAttentionTests::startupUpdateNoticeWithHiddenSidebar、cachedStartupDoesNotSuppressLaterUpdateNotices |
| U02 | 启动缓存校验被误算为实际下载，锁住 download-session suppression，压掉后续提示/自动检查；缓存有效、失效、恢复先后顺序都需覆盖 | UpdatePresentationTests::cachedVerificationIsNotADownloadSession；update_attention_contract |
| U03 | 任一准备/验证失败或取消不能留下“已下载/待重启”假状态、停止自动检查或压掉已有新版提示；重试应保留正确已验证状态，不能只换一行文案算修复 | UpdateController、UpdateUiTests::failedImportThenRestartOffersAndDownloadsTheNewOnlinePackage 是状态链参考；PSH 仅覆盖其实际在线路径 |
| U04 | “重启更新”必须真正查询线上、比较更高优先版本、弹出替换选择、执行优先下载并验证替换；检查文案必须对应真实阶段，不得通过改文案回避底层状态错误 | update_client_contract、update_ui_contract；对应最新包替换完整流程 |
| U05 | 同一可见版本号的新签名 release identity 也应被发现；下载/重启再检查使用安装身份，拒绝降级和过期写者 | UpdateClientTests::sameVersionPackagedIdentitySurvivesCheckDownloadAndRestartRefresh；update worker 同版本替换/ETag 用例 |
| U06 | 更新同安装目录多个实例、独立窗口、托盘关闭策略时，正常退出并等待确切进程释放；不能继续最小化到托盘、残留 runtime 占用、二次下载；不能误关另一安装目录的进程 | FileManagerChannel/退出策略/进程屏障；ApplicationBehaviorTests::installationExitAndTerminalCollectionRespectOwnedRuntimeLifetimes、updateExitBypassesTrayMinimization；process_barrier_contract |
| U07 | 拖动原生外层启动器不应阻断安装、父进程退出、授权、替换，尤其不能卡在 100% 等松鼠标才重启；必须同时证明落盘提交、运行时重启和 worker 退出 | runtime/update/launcher_service.cpp::presentedOperation；update_handoff_contract、update_retail_handoff_contract、launcher_ui_contract；build/launcher-completion-old-red.txt 与 build/launcher-completion-after.log |
| U08 | U07 根因是原生标题栏嵌套移动消息循环；仅证明后台写文件成功不够。完成时向自有 progress HWND 发一次 WM_CANCELMODE 解开嵌套分发，普通进度不能取消拖动；不要新增 timer、人工松鼠标或 SuspendThread 假造通过 | dev/tests/helpers/launcher_move_loop.py、test_update_handoff.py；测试须在清理 move loop 前观察真实重启和 worker 退出 |
| U09 | 原生更新失败须中文、准确终态和关闭动作；不能仍说“正在更新”、只给“知道了”、暴露英文底层错误；重启/重试按钮需符合真实状态 | LauncherUiTests::nativeFailureMessagesAreChineseAndDescribeFailure；launcher_ui_contract；AppToast/LocalizedText |
| U10 | 首次显示前发布任务栏身份和图标，覆盖冷启动/外层启动器/独立窗口，不能靠显示后再补图标 | ApplicationWindowPolicy/应用身份；verify_windows_application_icon.py、verify_package_entry.py |
| U11 | 更新 jobs、transaction、downloads、终态 payload 和旧 runtime 副本按安装锁、活动任务、回退保留策略清理；不能因不相关活实例保留所有终态垃圾，也不能删活任务 | update_transaction_contract、installationExitAndTerminalCollectionRespectOwnedRuntimeLifetimes；runtime/update 清理 owner |
| U12 | 回退界面显示版本和日期，不向用户显示不可理解的短 hash；用户保留/固定的历史不能被临时任务清理误删 | UpdateUiTests::historyMenuUsesRealInventoryAndOneRecycledEditor、回退清单 owner |
| U13 | 发行流水线同时执行本地 dist 和远端旧对象清理，回读验证、签名、两个根条目、禁止本地用户数据入包；正常 Git 备份 main，不擅建备份分支；使用 PSH 自己的产品命名/CF 配置 | publish_update.py、local_release_cleanup.py、release_git_backup.py、package_release.py、update_storage.key；不要复制 CRF 凭据或资源名 |

## M：菜单、输入、焦点和事件

| ID | 需要补齐的 bug/不变量 | CRF 参考 owner / 验收入口 |
| --- | --- | --- |
| M01 | 动态菜单选项重叠、按钮互压、排序后中间几何曝光：先配置 QAction 元数据/图标/子菜单/可见性再 admission；嵌套修改和排序一次提交最终布局，不能 timer/adjustSize 补丁 | AppMenu、QWidgetAction；TitleMenuTests 的 immediate/late/reorder geometry 用例；PopupLifetimeTests::visibleCommandReorderDoesNotPublishIntermediateMenuSizes；title_menu_contract |
| M02 | 已知适用命令应在菜单首帧存在，不能菜单出来后 Disconnect 等命令再跳入；真正异步发现的可选命令仍需在统一事务中更新，不能阻塞 Show | FileShellCommands/AppMenu；RuntimePolicyTests::nativeNetworkCommandsStayAvailableWithoutEnablingThirdPartyExtensions；TitleMenuTests::lateCommandRowsKeepTheirNativeActionGeometry；仅迁移 PSH 实际有的命令 |
| M03 | 原生发现慢/断网/失效路径时菜单先正常显示；异步回执需校验选中上下文、生命周期和 applicability，关闭后不复活条目/子菜单、不保留连接；缺失命令隐藏、不可用命令不错误开启 | PopupLifetimeTests::nativeMenuOpensBeforeExtensionDiscoveryInEveryView、sharedCommandVisibilityFollowsItsAction；不得把 CRF 文件浏览器所有命令照搬 |
| M04 | 点击输入框继续编辑、右键文本菜单、尾部按钮开关菜单，不能崩溃、丢编辑、吞下一次普通点击；禁止把收藏菜单特定防误触全局应用 | AppMenu/TextInput/ActionButton；addressEditorContextMenuRetainsItsEditorAcrossRepeatedPopupSessions、embeddedAddressToggleKeepsEditingThroughWindowPointerDelivery |
| M05 | 鼠标不再移动也必须立即出现文本光标、按钮按下反馈和菜单；地址栏与筛选框用同一尾部 action/popup toggle owner，菜单外按下关闭而不重新回放进新弹窗 | PopupLifetimeTests::addressPopupPublishesTheTextCursorBeforeAnotherPointerMove、inputAccessoriesRetireAfterTheirCurrentPointerDelivery、inputMenuTogglesDoNotRequirePointerMotion |
| M06 | 弹出位置、阴影、首帧自然尺寸、内边距、无图标列、行高/分割线，跨明暗主题与 100/125/150/200% 缩放一致；内置 glyph 与系统图标的可见尺寸分别适配；已隐藏/删除 action 不得延迟复活 | AppMenu/PopupSurface/Theme；title_menu_contract、popup_lifetime_contract；不能改 PSH 视觉设计或页面私有样式绕公共 owner |
| M07 | 原生滚动条不显示右键菜单，同时保留拖动、键盘、范围、wheel 和生命周期；公共 SmoothScroll 配置不能在第一帧回放旧终点引发先到底再到顶的大跳 | ScrollMotion/SmoothScroll；ControlLifetimeTests::programmaticScrollDoesNotReplayOldAnimationEndpoints；原失败 5203→目标60，三种输入共用配置规则 |
| M08 | 鼠标停住时，点击、展开折叠、滚轮、模型布局变化也更新悬停命中；不能旧行残留按钮、等下一次移动才恢复、单击闪一下；行内按钮按下越过同一拖拽阈值需转交正常框选，不抢事件 | FileDelegate/FileHit/SelectionBand/WindowServices；PSH 同类列表、服务行、菜单组适用；缺少相应交互则记录 N/A |
| M09 | 程序状态改变、鼠标释放、键盘、排序等 dirty 同步统一进 WindowServices，不靠下一次鼠标事件；不强制整窗重绘、不加循环 timer；普通 Qt 顶层和无边框 host 都覆盖 | shared dirty submission；dev/artifacts/shared-dirty-submission-20261104.txt 仅历史 Windows 分项，PSH 需自身两端和成本证据，不能借用成全平台绿灯 |

## W：窗口、恢复和原生选择器

| ID | 需要补齐的 bug/不变量 | CRF 参考 owner / 验收入口 |
| --- | --- | --- |
| W01 | 系统文件/多文件/保存/目录选择只限制发起窗口，其他独立窗口可操作；统一 AppDialog::selectPaths，禁止静态 application-modal QFileDialog getter 散写 | app_dialog.cpp、file_shell_dialog.cpp、FileShellCommands::selectPaths；PopupLifetimeTests::nativeFileSelectionOnlyBlocksItsOwningIndependentWindow；check_control_contract.py 及对抗用例 |
| W02 | Windows Qt 原生 helper 不支持 nonmodal，不能简单设 NonModal 偷换成 Qt 文件 UI，也不能 QWidget::setEnabled 把页面变灰；原生 IFileDialog 在自有可销毁 helper 内，owner HWND 输入隔离、无隐藏代理；退出/取消/发起者销毁只回收自有 helper/Job | BackgroundProcess::prepareNativeDialog、FileSelectionLease；完成回调前同步撤销输入拦截，避免第一下点击被吞；Linux 保留实际平台 picker，不能假报编译等于原生验收 |
| W03 | 独立窗口所有入口共享 ChildWindowHost 和同一初始尺寸；关闭只销毁自己，不串关兄弟；live 激活复用、关闭销毁内容，不缓存隐藏 widget 树 | child_window_host、ApplicationWindowPolicy；popup unrelatedChildWindowsCannotRetireAnotherDialog；window/application_behavior/workspace contracts |
| W04 | 子窗口尺寸/覆盖阈值与主窗口点击激活规则统一；任务栏、托盘、切页、隐藏恢复共享生命周期；首次恢复不得先阴影后内容或擅加淡入/遮挡层 | WindowServices/FramelessWindow/ApplicationWindowPolicy；按 PSH 实际规则保留视觉，不复制 CRF 特定业务参数 |
| W05 | 列表/树状/平铺等实际存在的视图恢复统一位置、展开、折叠、选中与稳定 identity；用户新折叠优先于迟到恢复，快速展开取消后还能再次展开，旧回执不能占用新请求 | LocalFiles/FileBrowser；retainedTreeUserCollapseSupersedesBackgroundRestoration、cancelledBranchAdmissionCanBeExpandedAgainWithoutAcceptingOldReplies、rapidHoveredFolderClicksKeepTheButtonAndChildrenUsable |
| W06 | 启动/切页/目录提交不能先清空一帧再重建；保存的首屏只能作明确的 partial preview，父目录访问仍须完整枚举；后台自动核实不弹“刷新成功”，仅手工刷新反馈 | FileStartupSnapshot/LocalFiles；persistedFirstScreenRevalidatesWithoutReplacingTheView、pageReentryDoesNotPaintAnIncompleteTree；PSH 的服务/账号列表同类数据状态要审查，不强装文件目录快照 |
| W07 | 所有路径显示入口共用一个显示名 owner，不能先 C:/ 再本地磁盘(C:)；系统卷/快捷位置不是个人收藏，不应自动黄星；收藏组展开按钮按下释放后不用移动即可见 | FileLocations/FileVolumes/FileBookmarks；FileHitTests::systemLocationsDoNotCountAsPersonalBookmarks、bookmarkGroupSingleClicksToggleWithoutStartingRename；无相关模块时 N/A |

## F：文件、网络路径、后台任务和反馈

| ID | 需要补齐的 bug/不变量 | CRF 参考 owner / 验收入口 |
| --- | --- | --- |
| F01 | 断开网络盘、UNC 服务器根、慢目录、系统图标/原生 shell 扩展查询、右键/双击/拖入均不能同步卡住 GUI；支持 // 与反斜线 UNC 归一化；不能强制三秒拒绝正常慢网络 | FileLocations/FilePathRequest/FileDirectorySnapshot/FileShellCommands；元数据/图标/路径 worker 与取消 owner；PSH 的日志选择、导入路径等适用入口均审查 |
| F02 | 此电脑卷、网络映射分类不靠开卷探测；断开的网络驱动器图标/命令、大小未知值不能用文档图标或 -1字节冒充；不把访问历史当系统卷 | DOS namespace lookup、TransferPaths、nativeNetworkCommands...；只在 PSH 有对应模块时迁移 |
| F03 | 复制/移动/删除真实完成却报失败：canonical 根、重复别名、父子目录统一计数；递归子回执不冒充独立根；成功、取消、跳过、部分失败需区分 | NativeFileOperations::Sink/MoveProof；deletionCountsCanonicalRootsAndCoveredDescendants、transfersCountCanonicalRootsAndCoveredDescendants；native_file_operations_contract |
| F04 | 映射源/目标先在 worker 的原用户会话解析为 UNC 交给 Shell broker，UI/刷新保留原路径；避免提权后丢映射；不能猜 ACL、强杀第三方或强改权限来“强制成功” | TransferPaths::shellPath；mappedTransferCopiesAndMovesFromLocalStorage：真实非提权共享盘+父子多选；本机 fixture 绿不等于用户另一电脑已验证 |
| F05 | 延迟 elevation 回执、原生目录 NOT_HANDLED、原子移动、删除缺根回执：在最终 engine 结果/取消状态/明确源消失及 alias 边界后统一核实；不同证据的兜底条件不能混用 | native_file_move_proof.h、native_file_operations.cpp；必须保留失败、取消、仍存在、重解析祖先等负例；build/mapped-transfer-after.log |
| F06 | 移动/复制期间原生进度、冲突与取消不能阻塞 GUI；不要应用层确认一次又系统确认一次。用户已确认永久删除后仅抑制重复确认，真正权限/错误仍显示 | NativeFileOperations/FileOperations/AppDialog；已有 PSH 业务不应随意迁移为另一种撤销策略或删掉业务确认 |
| F07 | 重命名被自家 watcher 子目录句柄挡住、批量操作后卡住高 CPU/内存：公共 mutation owner 异步退订/取消并释放真实句柄，不在 GUI join；不把“错误5”直接断言 ACL | DirectoryMonitor/DirectoryEvents/FileOperations；prepareMutation、根观察源共享、cross-process ancestor rename；check_file_mutation_contract.py |
| F08 | 文件保存后日期/大小不刷新、重命名后整图跳变、多个窗口刷新不同步：增量稳定行 identity 更新，不 reset 整图；旧 reload/pending 槽与取消请求同时退休 | FileDirectoryModel/LocalFiles/FileOperations；externalContentWritesRefreshSizeAndModifiedTimeWithoutReset、renameRetainsViewportAndExpandedDescendants、ownedOperationsReachEveryIndependentWindowWithoutAWatcher |
| F09 | 新增/移动/粘贴/替换完成后的定位与两次注意闪烁应在排序和同步提交后执行；不先滚底再滚顶；滚轮后拖放保留用户锚点 | ItemAttention/SmoothScroll/变更回执；FileSynchronizationTests::wheelThenMoveDropPreservesTheScrolledViewport，三种视图 |
| F10 | 导出日志/普通后台导出关闭页面不得 join worker、取消不能留临时输出；后台日志写盘不能在 GUI/ admission mutex 下阻塞 | RuntimeLog 256KiB 限量队列、FileOperations value-owned export；runtime_log/log_export 相关合同；退出/致命错误耐久落盘可有明确同步边界 |
| F11 | 所有用户 toast/失败说明中文、简明；内部进程、错误码、路径诊断进日志，不堆给普通用户；成功/失败以真实终态为准，取消不报业务失败 | LocalizedText/AppToast/Native launcher error mapping；审查 PSH 所有入口，不能仅替换已截图的英文 |
| F12 | 内部诊断日志保留最近三个日期文件，不误改成严格三个自然日；崩溃转储及临时残留按各自规则清理，保留活动任务与有用证据 | RuntimeLog/RuntimePaths/诊断清理；以最终源码策略为准，不能照早期聊天错误解释实现 |
| F13 | 日志导出后的打开位置/选中使用正确系统接口，遵守用户已有默认文件管理器；不要让 PSH 注册成文件管理器，更不能接管控制面板等虚拟 shell 位置 | CRF RuntimePolicyTests::packagedFolderLauncherUsesRealEntryAndExistingWindow 仅参考外部调用语义；PSH 要走自身日志导出真实入口 |

## R：内存、CPU、缓存和绘制生命周期

| ID | 需要补齐的 bug/不变量 | CRF 参考 owner / 验收入口 |
| --- | --- | --- |
| R01 | 关闭“自动清理热内存”后，切页、缩放、子窗口、启动、压力等所有主动整理入口都受开关约束；取消已排队整理；正常 QObject 销毁不受影响 | PerformancePolicy；RuntimePolicyTests 的顺序、false迁移、busy/settled、取消与平台度量 |
| R02 | 内存/CPU采样复用一个有界 worker，失败不显示假零、无 0→1→2…动画式累计；格式化值未变不重复布局/绘制/无障碍更新；测量主进程+助手总量，不能用热清理掩盖增长 | ResourceMonitor/TitleStatus；periodicSamplesReuseOneBoundedWorker；single_window_memory_contract、workspace_memory_contract |
| R03 | 公共字体、glyph、材质、阴影资源有共享 key、失效和容量；不同尺寸窗口不能只靠整张同尺寸位图共享；关闭/取消动画/最后消费者退出立即退还；不擅自改视觉 | PixelPaint/RasterIcons/ShadowCache/WindowServices；混尺寸多窗口、阴影淡入关闭、nested shadow stride/scratch、idle零容量；保留各平台与物理DWM证据边界 |
| R04 | 系统图标独立持久缓存，不挤图片数量；缓存预读在首帧前、首屏按实际 geometry/anchor，重启/切页不先闪兜底；关联/主题/源身份变化使缓存失效 | SystemIcons/FileImageCacheStore；普通图标持久缓存/启动冷进程用例；PSH 无图片预览也应审查自己的图标缓存 |
| R05 | 缓存 admission 与 owner 同算像素、路径、条目开销；满容量不能把首张挤掉反复读；晚到小预览不得覆盖同代大预览，源变化和损坏允许替换 | FileThumbnailCache::entryCostKiB、FileImageCacheStore::write 原子事务；visibleBudgetDoesNotThrashWhenCapacityIsExceeded、lateSmallPreviewCannotReplaceAnAlreadyPersistedLargerPreview；不引入 HDR 业务 |
| R06 | 隐藏/关闭页和菜单释放无用信号、组件、任务；多窗口资源不重复持有；后台取消/过时代次回执不得复活 UI 或缓存；不把销毁后仍驻留的 allocator 页直接叫泄漏 | performance_contract、resource_contracts、control/popup生命周期；冷入、单窗持续操作、混尺寸并发、工作/取消峰值、退出重入分别测 |
| R07 | resize/动态布局后框选遍历必须用真实可见几何，不把无效 gridSize 当一像素步长导致死循环/高CPU；绘制、hit test、可见集、框选、滚动、辅助功能共享几何规则 | FileTiles/SelectionBand；10k-row可见集压力与a11y拓扑；PSH 自身服务/账号列表如有自定义布局同类覆盖 |
| R08 | 属性弹窗异步字段先预留自然布局，更新值不突然变高；统一大小单位；多选相同属性显示一致值，异值有明确表达；元数据只读头，不为查询加载整图/服务大对象 | AppDialog/FeatureControls/FileProperties/FileStatistics；PSH 实际属性/统计弹窗复用原则，不增加图片尺寸业务 |

## 必须继承的流程和证据约束

1. 先查 PSH 模板分叉基线、现有本地补丁和工作树。按公共 owner 迁移，不整目录覆盖，不运行时生成 imported 源；保留 PSH 业务和依赖 pin。
2. 每类覆盖入口与状态矩阵：成功、失败、取消、重试、重入；初始显示前后、隐藏/折叠、并发窗口、异步回执；明暗主题与受影响 DPI。
3. 更新 tip 不能只测 About 红色；原生拖动不能只测安装文件；文件操作不能只测单个普通文件；菜单不能只看最终几何；不能用 offscreen/编译代替实际原生入口。
4. 公共 owner 修改必须同步 PSH 自己的 component、interaction、resource、mutation、迁移矩阵及对抗门禁。只审查受影响项，不能自动刷新资源清单、抬预算或放宽断言来绿灯。
5. 禁止 timer 补丁、强制整窗 repaint、等用户再移动鼠标、隐藏/遮挡内容掩盖首帧、全局清 cache/working set 掩盖泄漏。不得擅改视觉或另建私有 widget/shell owner。
6. 资源声明包含所有权、active/idle预算、共享键、失效、取消、退休。内存样本要含主进程与助手、驻留与提交、峰值与回落；按具体负载比较，不承诺任意窗口数都低于某绝对 MB。
7. validate_frame.py 先 --plan，再按 owner 选 Windows 和隔离 Linux 测试。Windows 非输入原生合同、Linux 输入隔离合同、物理用户桌面/Wayland分别说明；受控 fixture 不等于用户远端机器。
8. Linux 原生传输需真实桌面 provider。CRF 验收环境通过用户授权安装 Thunar 4.18.4-1；isolated_linux_desktop.py 为命令创建同 mount namespace 的私有 D-Bus，并回收其进程组。PSH 不得连接用户 bus 来伪造隔离验收。
9. 保留旧红/新绿、失败日志、源码/包指纹；冻结后修改使相关证据失效。CRF 最近真实 Windows 外部定位探测有过间歇超时，同包复测通过，不能把这写成“所有真实接管线路完全稳定”。PSH 要保留自己的失败和边界。
10. 本交接不授权额外发布、停止其他安装实例、改全局默认应用或下载依赖。沿用用户对 PSH 已有授权与发布安排；发现需要新增授权时按 PSH 规则处理，但先完成独立可做的工作。

## 接收方回执要求

请在 PSH 的 dev/docs 下保留本表 ID 对应的补齐台账，先回执台账路径、条目覆盖数、缺口和验证计划；持续完成适用项，不仅回复“已收到”。
最终逐项给已验收或有源码理由不适用，附当前 Windows/Linux/真实入口和资源证据；有阻塞不能报“已全部对齐”。
源范围仍需从模板分叉后的 CRF 公共代码/测试/门禁差异反查一次，以补出这份文字清单以外的修复。

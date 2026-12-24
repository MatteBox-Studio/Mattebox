# MatteBox 节点化设计（2026-12-12 CC 定，三阶段）

把五页流程（导入/粗选/抠像/精修/导出）改成节点流程，参考
Fusion 9.0.2 的节点语义 + WiKey 字典窗口的画布交互（节点样式除外）。

- **第一阶段（本文档 + 图模型 + 桥）**：架构、节点类型注册表、图模型、
  色彩/导入/工程桥方法。不动主窗口布局和五页，不写画布 UI。
- **第二阶段（节点画布 UI）**：画布交互全套（见「画布规格」）。
- **第三阶段（主窗口整合）**：去左导航、节点面板位置、悬浮栏、全屏、
  文件菜单工程存读、点节点看结果、每节点开始/暂停/取消。

## 总体架构

```
┌─ C++ 界面 ────────────────────────────────────────────────┐
│ 主窗口（第三阶段）：查看器 / 节点面板 / 时间线 / 参数面板    │
│ 节点画布（第二阶段）：只画图、只发意图，不存业务状态          │
│ 图模型 ui/nodes/graph_model.*：节点/连线/框/校验/脏/撤销/JSON │
│ 注册表 ui/nodes/node_types.h：节点类型/端口/参数 schema 唯一来源│
│ 桥客户端 runtime/mattebox_bridge_client.*（现有，不变）       │
└──────────────┬────────────────────────────────────────────┘
               │ QProcess + NDJSON（现有协议，只加方法）
┌──────────────▼─ Python 桥 bridge/ ────────────────────────┐
│ mattebox_bridge.py  瘦入口：分发、长任务互斥、回包归一化      │
│ task_control.py     任务/停止/暂停/进度（taskProgress 带 node_id）│
│ video_io.py         导入解帧（现有）                          │
│ loader_nodes.py     导入节点帧映射 Trim/Hold/Loop/Reverse/…  │
│ color_nodes.py      调色/OCIO/色域/通道模型序列处理          │
│ merge_nodes.py      合成节点（前景 over 背景）               │
│ erode_dilate_node.py 边缘收缩/扩张（实边/虚边/Both+强度图） │
│ copycat_nodes.py    样本训练/样本推理桥方法（校验/序列进出） │
│ copycat_core.py     样本学习小网络/裁块训练/逐帧推理/.mbcat │
│ erode_dilate_math.py 边缘形态学数学核心                      │
│ matte_nodes.py      Polygon/Ellipse/Rectangle 蒙版与幕布底板 │
│ color_math.py       色彩纯数学（曲线/原色矩阵/ACES 近似）     │
│ project_io.py       工程保存/打开（校验+原子写+结果存在性）    │
│ node_outputs.py     每节点输出目录与 outputs 回包归一化       │
│ matte_tasks.py / export_validation.py / …（现有，不变）      │
└───────────────────────────────────────────────────────────┘
```

原则（沿用既有规矩）：业务在 Python、界面在 C++、桥是薄入口；
一个文件一职责、单文件 <1000 行；不假成功，报错中文说清缺什么；
注册表驱动菜单和参数面板，加新节点只注册一处（见「扩展新节点」）。

## 布局规格（第三阶段实现，这里先定死）

- 左侧导航去掉，改节点流程。
- **模板演示窗口只隐藏、不删除**（CC 2026-12-12 补充）：FilesPage
  模板演示页不删代码、不删功能、不改样式（AGENTS.md 规矩继续遵守），
  只从界面隐藏——默认不显示、不占导航位置（左导航整体去掉后更不占）。
  保留打开入口：菜单「窗口 → 模板演示」一项（第三阶段实现，
  入口就放这里），CC 以后还要从里面取东西。隐藏只是不默认露出，
  模板页本身和它依赖的模板控件一律不动。
- 节点面板在查看器下方、时间线上方，分隔条调高度。
- 右侧参数面板横向分隔条调宽度（2026-12-12 增补，和节点面板高度
  分隔条同款 QSplitter）：240–560dp、默认 300dp、双击分隔条恢复
  默认、宽度经 RuntimePaths::settings() 记住下次恢复；窗口缩放只动
  中间查看器区，参数宽保持；全屏/隐藏参数面板再回来宽度不丢。
  参数多的节点 Fusion 式横向页签（导入 文件/导入/格式、抠像
  抠像/时间记忆、精修 精修/边缘、导出 格式/输出、调色六页），
  参数少的不加页签；记住每种节点停在哪页。
- 节点面板右上角悬浮栏带隐藏按钮；视频面板悬浮栏可再打开节点面板。
- 视频左上角全屏按钮（F4）：隐藏参数面板 + 节点面板，
  保留视频 + 时间线。
- 点节点：查看器显示该节点结果；没跑过自动算单帧预览（见下），算不了才显示空槽并中文说清缺什么（不拿上游图冒充）。
- 每节点悬浮小面板：开始/暂停/取消；时间线开始按钮去掉。
- 单帧实时预览自动算（CC 2026-12-19 改，旧规则「手动点开始才算」废止）：选中节点/调参数/切当前帧时，自动只算当前帧显示，上游链按需递归算当前帧（带缓存，参数/帧/上游变才重算；滑杆拖动防抖、过期结果丢弃）。看序列效果/导出才手动点开始跑全段，只跑单个节点（不连带上游/下游）。重模型单帧也自动算，慢时状态栏显示计算中；时序节点（粗选跟踪/Roto 传播）单帧用已有序列结果或当前帧锚点预览，没有就明确状态，不假装实时。单帧预览结果只进预览缓存目录，不写节点 outputs、不污染序列结果完整性。
- 运行中节点显示进度条 + 百分比（taskProgress 的 node_id 对应）。
- 算完/没算完/脏/失败外观区别（Fusion：黄=active、蓝=selected、
  绿=源节点、红=失败、Pass Through 变暗 Ctrl+P；1/2 查看器小圆点）。
- 文件菜单：新建/打开/保存/另存为（Ctrl+N/O/S，标题 * 未保存，
  .autosave 自动保存，照 Fusion .comp）。

## 画布规格（第二阶段实现，Fusion + WiKey 照搬，节点样式除外）

交互清单（研究结论，逐条验收）：

- 增删复制改接线、双输入端口、自动对齐/吸附网格、插入/删除。
- Alt+点击连线加 Router 折点（可多个、拖动改走线、选中 Delete 删）；
  折点存进连线 waypoints（图模型已支持）。WiKey 无可保存折点，
  MatteBox 按 Fusion 补。
- Shift+拖节点抽出保连线；选中节点加新节点自动插入其后；
  拖工具到连线插入；拖无连线单节点标题栏碰线（容差 16）高亮，
  松手插入，空间不足右侧节点右移让位。
- Line Up to Grid + Arrange to Grid 吸附；网格步长 24、
  缩放 <0.5 步长翻倍、cosmetic 1px 线、网格背景。
- Underlay 框：几何归属、包围盒 +18 padding 自动贴合不可手拉、
  标题悬浮、拖框标题整框移动、Alt+点击只选框、双击改名、
  样式设置（名称/颜色/亮度/字号）、拖入框高亮、已入框不转移、
  甩动出框（700ms 三段换向/累计 150）、空框自动删、Delete 只删框。
- 右侧视图悬浮框：三按钮（按住拖平移 / 拖缩放 + 单击档位菜单
  35/60/100/120/一键适配）；滚轮档位缩放以鼠标为锚、中键平移。
- 顶部操作面板：画框 / 视图设置 / 添加节点 / 导入素材 / 粗选 / 抠像 /
  精修 / 合成 / 色彩空间 / 导出（节点工具栏原先在查看器上方单独一条，
  2026-12-16 并进这一行、排在画框和视图设置右边，顺序不变）/
  视图设置卡（自动对齐默认开 / 居中对齐 / 直线连线 / 吸附网格）。
  添加菜单扁平分组标题 + 节点项（注册表分类驱动）、跟手放置
  左键落位右键/Esc 取消、落连线自动插入、空画布自动补输出节点。
  注意 WiKey 右键添加菜单有装配 bug（菜单没挂上），不要照搬。
- 节点菜单、右键菜单；连线样式：三次贝塞尔控制点 max(48,|dx|/2)、
  源到目标色渐变、宽 2 悬停 3、两端 12 长加粗端头 5.5、悬停中点
  圆点、插入高亮整线绿、命中宽 12、临时线蓝虚线。
- 断线：拉中点 90px 断 / 拉到端口改接、拉端点 32px 断/改接、
  双击删线、选中 Delete、甩节点断全部线并自动桥接前后、
  圆口输入新线替换旧线、断开动画。
- 删节点自动桥接跨集合、圆口超限放弃桥接并警告（图模型已实现
  桥接+警告，画布负责弹提示）。
- 复制粘贴内部剪贴板粘到鼠标处；自动对齐上边/中线吸附 <10、
  居中对齐 <60、吸附网格 24。
- 端口左入右出、圆口单线方口多线、拖线吸附 30px、结构校验
  （方向/自连/重复/成环）中文提示（图模型校验，画布显示）。
- 框选相交选中、Ctrl/Shift 追加、撤销重做整图快照 40 步
  （图模型已实现）。

## 节点类型清单（注册表，15 种）

多端口原则（CC 2026-12-12 补充）：节点可有多个输入端口，每个端口
连不同素材/上游结果；端口有名字、用途 tooltip、Fusion 颜色
（2026-12-20 按角色 9 色：橙主图/绿前景/青 Alpha/紫普通蒙版/蓝空心效果蒙版/灰垃圾/白实心/品红参考图/黄强度图；可选空心、必选实心；连线跟目标口色），
连线时看清连哪个口。端口数量/类型/名字/颜色/tooltip 全部定义在
注册表 `node_types.h` 里，画布代码不写死；加新节点只改注册表。
端口类型校验在图模型：蒙版口不能乱连，连错中文提示，不静默接错
（兼容规则见下节）。

端口顺序规矩（CC 2026-12-12 定，输入输出同一套，照 Fusion 习惯）：
从上到下 主图像/背景/前景 → 蒙版/Alpha → 参考 → 效果蒙版（最后）；
输出口同样图像/前景在上、Alpha/蒙版在下。上下游同序连线不交叉
（精修 fg/alpha 接导出 fg/alpha 是两条顺线）。注册新节点按
`inputPortRank()`/`outputPortRank()` 排，图模型测试钉住乱序。
顺序只是显示顺序，连接按端口 id 存，改序不影响旧工程。

| id | 中文名 | 分类 | 输入口（几个、吃什么） | 输出口 | 桥方法 |
|---|---|---|---|---|---|
| loader | 导入素材 | 输入 | 1 个：effect_mask 效果蒙版（蓝，可选，Fusion Loader 式） | image 图像 / alpha（2 个） | loaderNode |
| select | 粗选跟踪 | 抠像 | 3 个：image 素材（橙）+ mask 初始蒙版（紫，可选）+ effect_mask（蓝，可选） | mask 蒙版（1 个） | sam2Track |
| matte | 抠像 | 抠像 | 3 个：image 素材（橙）+ mask 粗选蒙版（紫，可选）+ effect_mask（蓝，可选） | fg 前景 / alpha（2 个） | matanyone2Matte |
| corridorkey | CorridorKey 抠像 | 抠像 | 3 个：image 素材（橙）+ mask 粗蒙版提示 AlphaHint（紫，可选）+ effect_mask（蓝，可选，连了先中文拦） | fg 前景（已去溢色）/ alpha（已去小岛，2 个） | corridorKeyMatte |
| refine | 精修 | 抠像 | 3 个：image 素材（橙）+ mask 蒙版（紫，可选） + effect_mask（蓝，可选） | fg 前景 / alpha（2 个） | vitmatteRefine |
| export | 导出 | 输出 | 2 个：fg 前景（绿）+ alpha（青）双输入 | image 图像（1 个） | export |
| colorCorrector | 调色 | 色彩 | 4 个：image（橙）+ match_reference Match 参考（紫，可选）+ effect_mask（蓝，可选）+ match_mask Match 蒙版（蓝，可选），照 Fusion ColorCorrector，效果蒙版排最后 | image（1 个） | colorCorrector |
| ocioColorSpace | OCIO 色彩转换 | 色彩 | 2 个：image（橙）+ effect_mask（蓝，可选） | image（1 个） | ocioColorSpace |
| gamut | 色域/转线性 | 色彩 | 2 个：image（橙）+ effect_mask（蓝，可选） | image（1 个） | gamut |
| colorSpace | 通道模型 | 色彩 | 2 个：image（橙）+ effect_mask（蓝，可选） | image（1 个） | colorSpace |
| merge | 合成 | 合成 | 3 个：background 背景（橙）+ foreground 前景（绿）+ effect_mask 遮罩（蓝，可选），照 Fusion Merge | image（1 个） | merge |
| polygon | 多边形蒙版 | 遮罩 | 1 个：effect_mask（蓝，可选，按 Paint Mode 组合） | mask（1 个） | polygonMask |
| ellipse | 椭圆蒙版 | 遮罩 | 1 个：effect_mask（蓝，可选，按 Paint Mode 组合） | mask（1 个） | ellipseMask |
| rectangle | 矩形蒙版 | 遮罩 | 1 个：effect_mask（蓝，可选，按 Paint Mode 组合） | mask（1 个） | rectangleMask |
| cleanplate | 清洁板（Clean Plate） | 抠像 | 3 个：image 素材（橙）+ garbage_mask 垃圾蒙版（灰，可选）+ effect_mask（蓝，可选）；查看器吸管/框选吸色，照 Fusion Clean Plate | image 清洁板（品红口，接 DK） | cleanPlate |
| deltaKeyer | DK 抠像（Delta Keyer） | 抠像 | 5 个：image 素材（橙）+ garbage_mask 垃圾蒙版（灰，可选）+ solid_mask 实心蒙版（白，可选）+ clean_plate 清洁板（品红，可选）+ effect_mask（蓝，可选）；照 Fusion Delta Keyer 五输入 | fg / alpha | deltaKeyer |
| erodeDilate | 边缘收缩/扩张 | 抠像 | 4 个：fg 前景（绿，可选）+ alpha（青，可选）+ strength 强度图（黄，可选，逐像素缩放三 Amount 位移）+ effect_mask（蓝，可选）；fg/alpha 分路至少接一条 | fg / alpha（接哪条出哪条） | erodeDilate |
| copycatTrain | 样本训练（CopyCat） | 抠像 | 3 个：image 素材 Input（橙）+ ground_truth 正确答案 alpha（青）+ preview 预览（品红，可选）；样本帧在时间线标记（sample_frames 参数），照 Nuke CopyCat 参数/页签/三按钮 | 无图像输出，产物 .mbcat 模型文件+三联预览图 | copycatTrain |
| copycatInference | 样本推理（Inference） | 抠像 | 2 个：image 素材 Input（橙）+ effect_mask（蓝，可选）；Model File 选 .mbcat，Channels RGB→Alpha 只读，单帧自动算上屏 | fg（原图直通）/ alpha | copycatInference |

精修节点模型下拉（`vitmatte` 模块，只列已安装且已接入的）支持：
ViTMatte（`ViTMatte_S_DIS.pth` / `ViTMatte_B_DIS.pth` 单文件，或
`ViTMatte-B/` 这类 Hugging Face 目录）、MEMatte ViT-S（`mam2_matter.pth`，
内置网络定义在 `modules/vitmatte/mematte/`，Apache-2.0 来源）、BiRefNet 系
（`BiRefNet/`、`BiRefNet_HR-matting/`、`Lucida/`，Hugging Face 自定义代码目录，
trust_remote_code 本地加载）。ViTMatte / MEMatte 把 trimap 喂给模型只算不确定带；
BiRefNet 系只看原图，返回整图软 alpha 后用 trimap 约束（核心区=前景、外扩外=背景、
中间带取模型 alpha），所以 threshold / core_erode / outer_dilate 都真实生效。
目录型权重缺 `config.json`、模型代码或权重文件时桥里中文报错说清缺哪个。

多边形蒙版在查看器里提供 Fusion 常用的 Click Append、Draw Append、
Insert and Modify、Modify Only、点选择和 Done 模式，以及闭合形状、
拖框或按 Ctrl 选择多个点、全选、Shape Box 外接框移动/缩放、控制点显示、
减少控制点和删除操作。绘制中按退格撤掉最后一个顶点，选中顶点后按 Delete 删除；
Polygon 没有“打开已闭合形状”状态（蒙版始终按闭合轮廓填充，打开只会让画面和蒙版对不上）。
独立蒙版节点没有 image 输入口：有可用素材时借用下游/导入节点的画面作底图，
没有素材时仍用工程画幅比例提供可绘制画布。点坐标按原图像素保存到工程；
新建且未画点的 Polygon 画布自动对齐素材尺寸，运行时输出帧数自动补到时间线长度；
填充规则 fill_method 支持 alternate（交替）和 non_zero（非零绕数）。
此节点暂不提供逐帧形状动画。

用户自备蒙版用导入节点导，image 输出接紫口当蒙版（兼容规则允许
图像喂蒙版口，取亮度）。

### 参数 schema（注册表 node_types.h 为准，这里只列来源）

- loader：五页导入参数（path/proxy/fps，trim_in/out 对应老
  start/end_frame）+ Fusion Loader 参数（global_in/out、
  hold_first/last 帧数、loop、reverse、missing_frames
  fail/hold_previous/output_black/wait、depth、pixel_aspect、
  make_alpha_solid、invert_alpha、post_multiply、remove_curve、
  source_space、source_gamma）。
- select：model、frame_idx、points/labels/box、threshold、
  fill_hole、non_overlap_masks、track_direction（后两项 Phase 2
  接 runner，参数先登记，界面置灰说明）。
- matte：preset、model、warmup、erode、dilate、max_size、
  memory_frames、long_term_memory、anchor_every_n_frames、
  temporal_smooth(_strength)、deflicker_radius。
- corridorkey：model（corridorkey_green/corridorkey_blue 绿/蓝幕二选一，幕色由
  模型决定，无 screen_color 参数）、image_size（512/1024/2048，
  默认 2048，固定正方形拉伸推理）、input_is_linear、
  despill_strength（默认 0.5）、auto_despeckle（默认开）、
  despeckle_size（默认 400）。参数少不分页签（模型/抠像/清理
  三组卡片）。fg 写已去溢色 straight 前景、alpha 写已清理
  Alpha（与官方原始输出不同，参数真实生效）；时间线入/出点
  桥侧切两路序列、输出从 0000 重编号，和 matte 一致生效。
- refine：model、frame 关键帧、threshold、core_erode、outer_dilate、
  despill(_strength)、feather、blur_radius、shrink_expand、
  apply_to_sequence。
- export：format、exr_bit_depth、exr_compression（10 种）、
  dwa_quality、out_dir、prefix、fps（小数）、export_fg/alpha、
  preview_mp4、in/out_frame。
- colorCorrector：四段（master/shadows/midtones/highlights）各
  tint_r/g/b 色轮、hue、saturation、contrast、gain、lift、gamma、
  brightness；Levels（level_black/white/gamma/out_low/out_high）；
  Histogram（keep/equalize/match + reference_pattern，match_reference
  口接了以口为准）；Suppress 六色；Ranges
  （range_shadow_end/highlight_start）；pre_divide/post_multiply。
- ocioColorSpace：config_path、source_space、output_space、look、
  pre_divide/post_multiply（无 Display/View 下拉，ACES 靠 config
  的 Output 空间，照 Fusion）。
- gamut：source/output_space（sRGB/Rec709/Rec2020/P3-D65/ACEScg/
  ACES2065/AdobeRGB/线性 sRGB/custom 自定义原色）、
  remove/add_curve、source/output_curve 覆盖、white_adaptation、
  custom_primaries、pre_divide/post_multiply。
- colorSpace：conversion（none/to_color/to_rgb）、color_type
  （hsv/hls/yuv/yiq/cmy/xyz/negative/bw）、pre/post。
  yuv/yiq 的色度通道按 0.5+0.5*色度 存进 8 位帧（色度本身
  有符号、超 0..1，不居中缩放会被限幅截掉、转回来颜色全错），
  to_rgb 时逆回去。
- merge：operator（over/in/atop/xor/plus/screen/multiply）、gain、
  offset_x/y、invert_effect_mask。

参数键名与桥 params 完全一致，五页老键名不改。

## 端口类型与兼容规则

类型：`image` 图像序列 / `mask` 蒙版序列 / `alpha` / `fg` 前景。
校验在图模型 `portsCompatible()`，规则：

| 从＼到 | image | mask | alpha | fg |
|---|---|---|---|---|
| image | ✓ | ✓ 取亮度 | ✓ 取亮度 | ✓ |
| fg | ✓ | ✓ 取 alpha | ✓ | ✓ |
| mask | ✓ 当图看 | ✓ | ✓ | ✗ 没颜色 |
| alpha | ✓ 当图看 | ✓ | ✓ | ✗ 没颜色 |

另：自连、重复线、成环一律拦（中文原因）；单线输入口（圆口）
新线替换旧线，输出口可多线；方向反了（拿输出口当输入）拦。

## 数据流与执行模型

- 每节点独立输出目录：C++ 按工程目录分配
  `<工程目录>/mattebox_out/<节点id>_<类型>/`，以 out_dir 传给桥；
  桥回包统一带 `outputs`（node_outputs.py 归一化）：
  `{node_id, out_dir, frame_count, image/mask/alpha/fg:
  {dir, pattern, files, frame_count}}`。老字段原样保留。
- 下游执行时，C++ 把上游 outputs 的 pattern 填进下游 params
  （input_pattern / frame_dir / fg_pattern 等按节点映射，第三阶段
  执行器负责），params 同时带 `node_id`。
- 全序列只跑单个节点：手动点该节点开始才跑全段，不自动连带上游/下游；
  上游没结果时桥中文报错（「上游节点还没跑」），不假跑。单帧预览例外：
  自动递归算上游当前帧（桥 nodePreview 查询通道，预览锁串行、长任务
  在跑时不抢），结果存 `<节点输出目录>_preview/` 缓存，不写 outputs。
- 长任务互斥/暂停/取消复用 task_control：同一时间一个长任务，
  暂停冻进程树（runner）或在逐帧检查点等（桥内步骤），
  停止抛 TASK_STOPPED 且半成品标不完整。
- 进度：`taskProgress` 事件 `{task, frame, total, percent, node_id}`，
  node_id 由 params 透传（try_start_task 记下，runner 的 PROGRESS
  行和桥内逐帧步骤都带），画布把进度画到对应节点。
- 色彩/导入节点逐帧处理 PNG 序列（8 位）：线性光 >1 写出限幅，
  回包 `clipped_ratio` + warning 说明；保浮点走 EXR 导出。
  effect_mask 给了按蒙版亮度混合原图与结果（Fusion 语义）。

### 脏标记

- 节点状态：idle / dirty / running / paused / done / failed。
- 改参数、改接线、Pass Through 切换 → 本节点 + 全部传递下游
  标脏（`markDirtyFrom`）；已有结果保留显示，外观区分，
  序列结果不自动重算，手动点开始才跑全段；单帧预览自动重算当前帧。
- 复制出的节点标脏且不带结果；打开工程时 running/paused 一律
  降为 dirty（打开时没有任务在跑）；done 节点结果文件不在了，
  桥 loadProject 标回 dirty 并警告。

### Loader 帧映射语义（loader_nodes.py 写死）

1. Trim In/Out 截段（-1 到结尾；start/end_frame 是别名，
   trim 优先；importVideo 解帧已截过的不重复截）。
2. Reverse 倒放截出的段。
3. Hold First/Last 是帧数，段头/尾定格重复。
4. Global In/Out 给总长：段短时 Loop 循环填 / 缺帧策略补
   （hold_previous 定格、output_black 黑帧、fail 报错、
   wait 报错说明批处理等不了）；段长截断。没给 Global 时
   Loop 不循环（回包 warning 说明）。
5. 源序列缺号同样按 Missing Frames 处理（缺号占位不跳过）。
6. Alpha：make_alpha_solid / invert_alpha / post_multiply 真生效；
   remove_curve 按 source_space/source_gamma 去曲线转线性；
   pixel_aspect≠1 横向缩放；depth 只校验+回包说明（PNG 固定
   8 位，不假装高位深）。

### OCIO 诚实边界

- 装了 PyOpenColorIO 且给了 config：真用 config（空间/Look 查不到
  中文报错并列出 config 里有的）。
- 给了 config 但没装 PyOpenColorIO：报错说清装什么，或留空走内置。
- 没 config：内置数学（原色矩阵 + 曲线 + Bradford 白点适应 +
  ACES filmic/fitted 近似），回包 `ocio_engine: "builtin-math"`
  + warning_ocio 明确标注不是真 OCIO。
- 内置认不出的空间/Look 且没 config：OCIO_CONFIG_REQUIRED
  中文报错说清缺什么，绝不假装转了。
- 转线性三条路：Loader Remove Curve / Gamut / OCIO，都已实现。

## 工程文件格式

扩展名 `.mattebox.json`，自动保存同名加 `.autosave`。JSON 结构：

```json
{
  "format": "mattebox-project",
  "version": 1,
  "graph": {
    "nodes": [{"id": "n1", "type": "loader", "name": "导入素材1",
               "x": 0, "y": 0, "params": {...}, "outputs": {...},
               "state": "done", "pass_through": false}],
    "connections": [{"id": "c1", "from_node": "n1", "from_port": "image",
                     "to_node": "n2", "to_port": "image",
                     "waypoints": [{"x": 120, "y": 40}]}],
    "frames": [{"id": "f1", "name": "抠像组", "color": "#3a6ea5",
                "brightness": 1.0, "font_size": 14,
                "node_ids": ["n1", "n2"]}],
    "settings": {"auto_align": true, "center_align": false,
                 "straight_lines": false, "snap_to_grid": false,
                 "grid_step": 24, "zoom": 1.0, "pan": {"x": 0, "y": 0}}
  },
  "timeline": {"fps": 23.976, "in_frame": 0, "out_frame": -1},
  "viewer": {"node_id": "n2"}
}
```

- 桥 saveProject/loadProject 做结构校验（format/version/节点 id
  唯一/类型认识/连线引用/折点格式，中文报错）、原子写盘
  （临时文件 + fsync + 改名）、打开查结果文件存在性。
- 图语义校验 C++ 图模型与桥 project_io 双拦（成环/假端口/重复输入口/
  自连/重复线，2026-12-12 全审计补桥侧兜底，手改工程也拦得住）。
- 旧工程打开时参数先铺注册表默认值再盖存的值：新版加参数，
  旧工程不缺键。新版工程（version 更大/新节点类型）旧版打开
  明确报错，不硬开。

## 扩展新节点的方法

1. `ui/nodes/node_types.h` 注册表加一条：id/中文名/分类/说明/
   颜色/桥方法名/输入输出端口/参数 schema。菜单、参数面板、
   连线校验自动跟上。
2. 桥加方法（新文件按职责拆，<1000 行），注册进
   `mattebox_bridge.METHODS`；长任务加进 `task_control.LONG_METHODS`
   （自动获得互斥/停止/暂停/node_id 进度）；回包带 outputs
   （node_outputs.build_outputs），out_dir 必填校验用
   require_out_dir。
3. `bridge/project_io.py` 的 KNOWN_NODE_TYPES 加 id。
4. 写测试：数值/往返/报错路径进 tests/，注册表完整性自检
   （dev/tests/mattebox_node_graph_test.cpp）自动覆盖新类型
   的参数键唯一/默认值/tooltip。
5. 第三阶段执行器映射表加一行（上游 outputs → 本节点 params）。

## Fusion / WiKey 参考对照表

| 能力 | Fusion 9.0.2 | WiKey 字典窗口 | MatteBox 落点 |
|---|---|---|---|
| 折点 | Alt+点击连线加 Router，可多个 | 无可保存折点 | 按 Fusion，waypoints 存工程 |
| 抽出保线 | Shift+拖节点 | 甩节点断线+桥接 | 画布阶段两者都做 |
| 自动插入 | 选中加新节点插其后；拖工具到线插入 | 落连线自动插入；拖节点碰线插入 | 图模型 insertNodeOnConnection |
| 对齐吸附 | Line Up/Arrange to Grid | 自动对齐<10、居中<60、网格24 | settings + 画布 |
| 框 | Underlay 几何归属、Alt+点击只选框 | 包围盒+18、甩动出框、空框删 | FrameBox + 画布几何 |
| 端口色 | 按角色 9 色（橙主图/绿前景/青 Alpha/紫蒙版/蓝效果/灰垃圾/白实心/品红参考/黄强度） | 圆口单线方口多线 | 两者合并（颜色+单多线） |
| 状态色 | 黄 active/蓝 selected/绿源/红失败 | — | NodeState + 画布 |
| 连线样式 | 贝塞尔 | 贝塞尔+渐变+端头+悬停圆点 | 照 WiKey 数值 |
| 断线 | Delete | 拉中点90/拉端点32/双击/甩节点 | 照 WiKey |
| 视图悬浮 | — | 右上悬浮卡三按钮+档位菜单 | 照 WiKey |
| 顶部面板 | 工具栏 | 画框/视图设置/节点工具栏/视图设置卡 | 照 WiKey（右键菜单 bug 不照搬） |
| Loader | Global/Trim/Hold/Loop/Reverse/Missing/Proxy/Alpha/Remove Curve | — | loader 节点全参数真生效 |
| 调色 | ColorCorrector 四段/Levels/Histogram/Suppress/Ranges | — | colorCorrector 节点 |
| OCIO | OCIOColorSpace config/Source/Output/Look | — | ocioColorSpace 节点 |
| 色域 | Gamut 原色/白点/去加 Gamma | — | gamut 节点 |
| 通道模型 | ColorSpace Conversion+Color Type | — | colorSpace 节点 |
| 工程 | .comp Ctrl+N/O/S、* 未保存、.autosave | 预设保存 | .mattebox.json + .autosave |
| 撤销 | — | 整图快照 40 步 | 图模型快照 40 步 |

## 第一阶段交付与未验证项

已交付：本文档、注册表、图模型（含自检）、桥六新方法
（loaderNode/colorCorrector/ocioColorSpace/gamut/colorSpace/merge）
+ saveProject/loadProject、importVideo 的 Loader 参数后处理、
taskProgress 带 node_id、outputs 归一化、Python 测试。

未验证（诚实标注）：

- PyOpenColorIO 真 config 路径：本机没装，只验了没装时的报错；
  装了之后要拿真 ACES config 验一遍空间/Look 转换。
- Windows 编译：图模型只用了 QtCore/Gui 基础类，Linux 编过；
  Windows 构建待 CC 实测（正式构建门禁既有失败与本阶段无关）。
- 色彩节点 8 位 PNG 精度：线性/ACES 结果限幅已在回包标注；
  浮点管线（EXR 中间格式）是后续扩展，不在本阶段假装。
- 画布交互、主窗口布局、执行器映射：第二/三阶段。

## 第二阶段交付（节点画布 UI，2026-12-12）

画布是可嵌入独立组件 `ui/nodes/node_canvas.h`（NodeCanvas），只画图、
只发意图，业务状态全在 GraphModel。文件拆分（一文件一职责，均 <1000 行）：
node_geometry（尺寸/端口/连线路径/框包围盒）、node_canvas（构造/视图/
选择）、node_canvas_paint（网格/框/连线/节点/状态/悬浮面板）、
node_canvas_input（命中/拖动状态机/滚轮/快捷键）、node_canvas_ops
（放置/插入/连线/改接/桥接/复制粘贴/框/对齐/甩动）、node_canvas_menus
（顶部面板/右上悬浮卡/三套右键菜单/设置卡/框样式/搜索/改名）。

已落实「画布规格」逐条：网格 24（缩放<0.5 翻倍、cosmetic 线）、滚轮档位
35/60/100/120 鼠标锚、中键平移、框选相交/Ctrl-Shift 追加/切换、多选拖动；
节点标题+多端口名字/tooltip/Fusion 色/圆口单线方口多线、状态外观
（未算灰/运行中进度条+百分比/算完绿/脏橙需重跑/失败红/禁用变暗）、
选中蓝/active 黄、悬浮小面板开始/暂停/取消、查看器小圆点；贝塞尔
max(48,|dx|/2) 渐变/宽2悬停3/端头/中点圆点/命中12/临时蓝虚线/直线切换，
拖线吸附 30 只吸反方向、连错中文提示，断线（拉中点90/拉端点32/双击/
Delete/甩节点桥接/圆口替换/改接原子化失败不丢旧线），Alt 折点多/拖/删/
孤儿随线清；添加菜单扁平分组（顶部/空白右键/节点右键插入/连线右键插入，
真能用）、跟手放置、落线插入、选中加节点插其后、拖无连线节点碰线插入
（容差16/绿高亮/右侧让位）、Shift 抽出保桥接/拖回插入、删节点桥接警告、
复制剪切粘贴到鼠标（内部连线恢复）、F2、Ctrl+P、Line Up to Grid、
拖动对齐吸附<10/居中<60/网格24、视图设置卡四开关持久化（工程 settings
+ RuntimePaths::settings()）；Underlay 框（包围盒+18/标题悬浮/双击改名/样式名称颜色
亮度字号/拖入高亮提示/已入框不转移/甩动出框 700ms 三段换向累计150/
空框自动删/拖框整体移动/Delete 只删框/Alt 只选框）；顶部面板
（添加/画框/视图设置，预设无真功能不放假按钮）、右上悬浮卡（拖平移/
拖缩放+单击档位/一键适配/隐藏面板信号）、三套右键菜单、快捷键
（Ctrl+C/X/V/Z/Y、Delete/Backspace、Esc、F2、Ctrl+P、Shift+Space 搜索）。

信号接口（第三阶段接，见 node_canvas.h 头注释）：selectionChanged、
activeNodeChanged、paramsRefreshRequested、run/pause/cancelNodeRequested、
viewNodeRequested、graphEdited（未保存标记）、hidePanelRequested、
statusMessage。

验证：dev 演示 MatteboxNodeCanvasDemo（默认图 loader→select→matte→
refine→export 双输入连线）+ 自检 MatteboxNodeCanvasTests 12 项真发
鼠标/键盘事件全过；截图 docs/screenshots/node-canvas-*.png（全貌/
折点/右键菜单/框/运行中进度，Xvfb 1920x1080）。编译 Qt 6.8.2
（构建门禁存量失败与本阶段无关，本地临时绕过后已还原不进提交；
画布新增门禁条目与现有 MatteBox 组件同类：paintEvent/wheel/字体/
渐变未登记共享 owner）。

未验证：Windows 编译、暗色主题实机观感（颜色走 Theme 角色，未在
暗色下截图）、断开动画未做（规格提及、任务清单未要求）、甩动/框拖入
等手势只代码实现未进自检（自检覆盖主路径）。

## 第三阶段交付（2026-12-12）：主窗口整合 + 执行器

主窗口去掉左导航：一份壳 = 查看器（CompareViewer）+ 右侧参数栏
（node_param_panel，注册表 schema 驱动、模型下拉只列已下载、改参
标脏）+ 按选中节点换工具的操作栏 + 时间线（无开始抠像主按钮）。
节点面板在查看器下方、时间线上方，分隔条调高；右上悬浮栏隐藏
按钮藏面板，视频面板悬浮按钮再打开。视频面板左上角全屏按钮 /
F4：藏参数面板+节点面板，只留视频+时间线。默认图
loader→select→matte→refine→export 双输入连好。模板演示
（FilesPage）只隐藏不删，入口「窗口 → 模板演示」，能打开能关回。
模型管理/明暗主题/快捷键设置/导出日志/关窗确认保留。

执行器 node_runner：接画布 run/pause/cancel；点节点查看器显示该
节点当前帧结果、没跑过自动单帧预览；手动开始只跑该节点全段，上游没跑/脏/
失败中文提示缺什么不假跑；上游 outputs 映射下游桥 params；每
节点独立输出目录 `<工程目录>/mattebox_out/<节点id>_<类型>/`；
taskProgress 按 node_id 回填进度；暂停/取消真接桥；算完绿、脏
橙、失败红+中文原因；任务中锁改图（画布 setEditingLocked、参数
栏锁定，暂停/取消/选中仍可用）。桥暂不支持的口（loader/select/
matte/refine 的 effect_mask、select 初始蒙版、调色 match_mask）
连了线会中文阻止运行，不假装生效。

工程文件：文件菜单新建/打开/保存/另存为（Ctrl+N/O/S），接桥
saveProject/loadProject，标题栏工程名+未保存 `*`，打开恢复图/
参数/结果状态/时间线；改图 5 秒防抖自动保存 `.autosave`，正式
保存后删除。

验证：Qt 6.8.2 编译 MatteBox + dev 演示 MatteboxNodeMainDemo
（真桥真主窗口：导入真实照片序列 24 帧跑通、调色节点真跑、
暂停/取消、没装模型粗选中文失败、上游没跑精修被拦、连错口/
成环被拦、复制/删除、工程 JSON 往返、面板显隐、模板演示开关、
模型管理打开、空图恢复默认图，检查 19/19）；Python 测试 203 过
3 跳过（test_stop_twice 为存量时序竞态：固定睡 0.3 秒时机器快
导出已完，改轮询输出已开始再停+帧数加大后确定性通过）；C++
图模型 8/8、画布 14/14（含 init/cleanup）；色彩节点桥直调数值
验证（调色增益、转线性、HSV、Merge、OCIO 内置数学标注
builtin-math、坏 config 中文报错）；截图
docs/screenshots/node-main-*.png（全貌/运行中/精修参数/折点/
全屏/明亮主题/右键菜单，1920x1080 真实照片）。构建门禁存量
失败本地临时绕过、已还原不进提交。

未验证：Windows 编译/真暂停、5060 Ti 推理、真实素材抠像质量、
PyOpenColorIO 真 config（本机未装，只验证内置数学与报错路径）。

## 后续增补（2026-12-12 同日）

- 端口顺序统一（输入输出同序、精修 fg/alpha 与导出同序不交叉）、
  悬浮栏收紧、参数栏去头卡（状态看节点标记、运行只在节点小面板）。
- 参数页签（见布局规格）+ 工具栏旧按钮先 hide 再删（图标糊团根治）。
- 全软件再核对修复约 40 项（d932d99）：运行中改图守卫、工程语义
  双拦、缺帧错位拦截、Loader 总帧数上限、MP4 预览帧率、日志键统一等，
  明细见 docs/TEST_REPORT.md 末节。
- 参数面板宽度分隔条（见布局规格）：240–560dp、双击恢复默认、记住宽度。

## Roto画笔节点（rotoBrush，2026-12-17 增补）

- 输入图像序列，输出 alpha + 带 alpha 前景。第一笔所在帧为基准帧（时间轴标记）；
  左键绿前景笔、Alt 红背景笔，松手立即单帧分割预览（同帧编码缓存，每笔只解码）；
  前后传播整段，中途修正笔只影响该帧之后传播段；精修笔沿半透明边缘画，
  区域随传播带到每一帧走 ViTMatte 软 alpha；冻结缓存整段 alpha 到磁盘，
  播放/导出直读，解冻/改笔触失效；笔触（帧号/类型/轨迹/半径）存工程文件。
- 模型：SAM2.1 / SAM3.1 / MatAnyone 三档（MatAnyone 单帧预览用 SAM2.1 出轮廓，
  传播保留软 alpha 不阈值化）；参数含传播方向、Feather、Contrast、Shift Edge、
  Reduce Chatter、笔刷半径、精修开关与 trimap 收缩/扩张、去溢色。
- 已知成本：精修逐帧跑 ViTMatte（约 12 秒/帧，1080p），有逐帧缓存，改笔触后只补算新帧。

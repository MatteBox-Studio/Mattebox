# MatteBox 图标：来源和对应关系

MatteBox 的竖工具栏和动作按钮图标用同一套画法（节点版无左导航，
下表“左导航栏 6 个”是旧页图标映射，图标现复用在节点/工具栏）：Lucide
画的 PNG 光栅（`ui_runtime/resources/icons/ui/light/*.png` 和
`dark/*.png`，两套是同一个文件），运行时由 `RasterIcons::symbol`
按前景色着色，所以深色/浅色界面都看得清；`Icons::paint` 里按名
取（见 `ui_runtime/cpp/ui/theme/icons.cpp` 里的光栅名表），
`SideNavigation` 直接调 `RasterIcons::symbol` 取。

## 来源和许可证

- 图标库：**Lucide**，版本 **0.469.0**，ISC 许可证（免费可商用，
  开源）。
- 下载地址（2026-12-11 从这里取的 SVG）：
  `https://cdn.jsdelivr.net/npm/lucide-static@0.469.0/icons/<名>.svg`
  （源仓库 `https://github.com/lucide-icons/lucide`，LICENSE 是 ISC）。
- 渲染：SVG 的 `currentColor` 换成白色，cairosvg 渲染成 192×192
  PNG（和模板原有图标同一尺寸），白色描边、透明底，着色后就是
  前景色。Lucide 是 24×24 网格、2px 圆角描边，16/20px 小尺寸下
  也认得出来。
- 不在 `symbol_assets.json` 清单里：那份清单只管 Segoe MDL2
  Assets 导出的那批图标（`check_icon_assets.py` 只校验清单里的
  项，多出来的 PNG 文件是允许的，只要 light/dark 成对、同一目录
  里没有内容重复的文件）。加新图标只改 `icons.cpp` 里的光栅名表
  + 放两套 PNG，别再手画矢量分支（v6 那批手画的已全删掉）。

## 旧图标 → 新图标（逐个对应）

### 左导航栏 6 个（`side_navigation.cpp`）

| 页面 | 旧图标（模板原有） | 新图标（Lucide） | 为什么这么换 |
| --- | --- | --- | --- |
| 导入 | folder（文件夹） | import（托盘 + 向下箭头） | 导入是“收进来”，文件夹意思不对 |
| 粗选 | people（两个人） | scan（四角取景框） | 粗选是框出/点出目标，不是“人” |
| 抠像 | eye（眼睛） | wand-sparkles（魔法棒 + 星星） | 抠像是 AI 抠图，眼睛意思不对 |
| 精修 | details（列表） | paintbrush（漆刷） | 精修是笔刷细修，不是列表 |
| 导出 | share（分享） | upload（托盘 + 向上箭头） | 导出是“送出去”，分享意思不对 |
| 模板演示 | folder（和导入重复） | layout-template（版式块） | 原来和导入撞图标，现在分开了 |

### 竖工具栏 11 个画笔类（`mattebox_tool_bar`，各节点共用）

| 工具名 | 旧图标（v6 手画矢量） | 新图标（Lucide） |
| --- | --- | --- |
| brush（画笔） | 斜笔手画 | brush（斜画笔） |
| trimap | 3×3 网格手画 | grid-3x3（3×3 网格） |
| eraser（橡皮） | 斜长方形手画 | eraser（橡皮） |
| lasso（套索） | 圈 + 绳尾手画 | lasso-select（套索圈 + 光标） |
| marquee（框选） | 虚线框手画 | square-dashed（虚线方框） |
| eyedropper（取色笔） | 滴管手画 | pipette（滴管） |
| hand（手形） | 手掌手画 | hand（手掌） |
| zoom（放大镜） | 圆 + 手柄手画 | zoom-in（放大镜 + 号） |
| heal（细节修复） | 圆 + 十字手画 | sparkles（四角星，修补/提亮的意思） |
| frames（图片序列） | 两帧错开手画 | layers（叠放的三层） |
| point（点选，粗选页已换成下面两个） | 准星手画 | crosshair（准星） |

### 粗选节点打点两个按钮（2026-12-11 新增，见下）

| 工具名 | 图标（Lucide） | 意思 |
| --- | --- | --- |
| point-fg（前景点） | circle-plus（圆圈 + 号） | ⊕ 打前景点（绿点） |
| point-bg（背景点） | circle-minus（圆圈 − 号） | ⊖ 打背景点（红点） |

### 动作类（各节点工具栏里的一次性按钮）

| 旧图标名 | 新图标（Lucide） | 用在哪 |
| --- | --- | --- |
| import（导入视频，手画托盘） | import | 导入节点“选择视频” |
| play（开始，手画三角） | play | 粗选“开始跟踪”、精修“对这帧精修” |
| refresh（重置，手画圆箭头） | rotate-ccw（圆箭头） | 粗选/精修“重置”（改名避开模板文件浏览器的 refresh） |
| back（撤销，手画左箭头） | undo-2（U 形回箭头） | 精修“撤销”（改名避开模板文件浏览器的 back） |
| export（应用到导出，手画托盘） | upload | 精修“应用到导出”（Lucide 没有 export 这个名） |

没换的（模板原有 PNG，沿用）：file（序列识别）、folder（打开素材
文件夹）、plus（加号）、trash（删选中点）。这四个是模板 Segoe
那套专业画的，和 Lucide 风格接近，又是模板演示页（文件浏览器）
共用的资源，改了会连模板页一起变，所以不动。

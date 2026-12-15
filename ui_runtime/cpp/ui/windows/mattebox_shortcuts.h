// MatteBox 快捷键：Fusion 9（2017）手册核实的默认键位。
//
// CC 2026-12-10 第 3 轮纠正：之前抄的是 DaVinci Resolve 里 Fusion
// 页面的键位，那份是错的。这里按 Fusion 9 独立版来，并按 CC 同日
// 的紧急纠正标清来源：
// - I/O 不是查看器缩放：Fusion 9 里 I/O 是样条步进/步出，
//   查看器缩放只用 = 放大、− 缩小（小键盘 +/- 也行）。I/O 不绑定。
// - J/K/L 倒放/停/正放、Shift+←/→ 跳 10 帧、Shift+Space 加工具，
//   在 Fusion 9 手册正文里没找到（JKL 只在 DaVinci 手册的 Fusion
//   页面里有，独立版 9.0.2 未证实）：JKL 和 Shift+Space 保留默认键，
//   但设置窗口里标“未在 Fusion 9 手册中证实”；Shift+←/→ 和
//   Shift+Space 改标 MatteBox 自定义默认（非 Fusion 9 原生）。
// - 已核实：Space 播放/暂停；[ ] 和 ←/→ 都能逐帧；Ctrl+[ / Ctrl+]
//   到渲染范围两端；Alt+[ / Alt+] 上一个/下一个关键帧；1/2 送左右
//   查看器；R/G/B/A/C 看通道，另加 M 遮罩、Z 深度；,/. 选 A/B 缓冲；
//   / 切换擦除；Ctrl+1 100%、Ctrl+F 适应（流程面板里 Ctrl+F 是查找，
//   要按面板区分）；F4 隐藏/显示面板、F5 流程、F7 时间轴、F8 样条、
//   F10 工具控制、F12 开始渲染。
// - 手册是 Fusion 9（2017），9.0.2 的小差别以 CC 自己机器上的为准，
//   设置窗口能改键就是兜底。
//
// 不是每个 Fusion 动作在 MatteBox 里都有对应功能（MatteBox 没有流程
// 视图 Flow、没有样条视图 Spline、没有关键帧轨道、没有工具箱“加工具”）：
// 那些动作在表里标“未接通”，快捷键栏留空、改不了，不做点了没反应的
// 假快捷键。已接通的动作才能改键，改完存在 QSettings 里
// （mattebox/shortcuts/<动作>），恢复默认一键回 Fusion 9.0.2。
// 改完的键立刻生效：所有 QShortcut 经 makeShortcut 登记，
// setSequence 时统一更新已注册的（画布写死键也走登记表）。

#pragma once

#include <QKeySequence>
#include <QList>
#include <QString>

class QShortcut;
class QWidget;

namespace MatteboxShortcuts {

// 一个动作：一行 = 动作名 + 默认键（主）+ 备用键 + 接没接通。
// 有些动作有两个键都能按（[ 和 ← 都是上一帧）：主 + 备用两个都存，
// 改的时候各改各的，互不覆盖。
struct Action {
    QString id;           // 存设置的键名，如 "prev_frame"
    QString label;        // 界面显示的中文名
    QString group;        // 分组：播放 / 查看器 / 通道 / 视图 / 文件
    QString defaultSeq;   // Fusion 9.0.2 默认（主）
    QString defaultAlt;   // Fusion 9.0.2 默认（备用），没有为空
    bool implemented;     // MatteBox 里有没有这个功能
    QString note;         // 未接通时写清为什么
};

// 全部动作（顺序就是设置窗口里表的顺序）。
QList<Action> actions();
const Action *findAction(const QString &id);

// 读/写一个动作的键：没改过返回 Fusion 默认；存了空字符串表示
// 用户把它清空了（不绑定）。alt=true 读备用键。
QKeySequence sequence(const QString &id, bool alt = false);
void setSequence(const QString &id, const QKeySequence &seq, bool alt = false);
void restoreDefaults();

// 建一个登记过的快捷键：改键/恢复默认时自动更新它的键位，
// 不用重启、不用切页。调用方只 connect activated。
QShortcut *makeShortcut(QWidget *parent, const QString &id,
                        bool alt = false);

// 设置窗口的 body（ChildWindowHost 的 layout factory 直接用它）：
// 表格（动作 | 快捷键 | 状态）+ 恢复默认按钮。改键即存，
// 状态栏写“已保存，立刻生效”。
QWidget *buildSettingsBody(QWidget *parent);

}  // namespace MatteboxShortcuts

#pragma once

// 右边参数面板的卡片 + 滑条行 + 行布局助手。
// 从 mattebox_page_shared.h/.cpp 里拆出来单独成文件；
// makeFullWidthRow / switchRow 原来是抠像页里的局部 lambda，
// 导出页也要用，现在是公用的，只留这一份。

#include "../controls/surface.h"
#include <QLayout>
#include <QString>
#include <QVBoxLayout>
#include <functional>

class QLabel;
class ScaleSlider;
class QWidget;

namespace PageShared {

class Switch;

// ------------------------------------------------------------------ 界面重设计
// （CC 2026-12-10 晚上批准）：画面最大、参数进卡片、A/B 擦除是默认查看方式。
//
// - makeParamCard：右边参数面板的一张卡（一个功能一张卡，标题栏 +
//   圆角边框，卡和卡之间留空；标题行是小箭头 + 标题字，点一下收起/展开卡身，
//   只藏参数，不改值、不禁用）。
//   模板里没有现成的“参数卡片”控件：最接近的是模板的 Surface
//   （Kind::Settings，组件库里就叫 Default card，圆角 + 描边 +
//   模板内边距），控制台页就是拿它当卡片用的。本函数就是用它做的：
//   外层是模板 Surface，标题行是模板 ActionButton（chevron 箭头），
//   折叠走模板 Surface::setSectionExpanded（180ms 动画，控制台页
//   同款）。QGroupBox 版已经换掉——QGroupBox 的框线样式不是模板的卡片样式。
//   contentOut 是卡身里的布局，参数行往它里面加。
//   第 4 轮收紧：卡内边距和行距按参考图密度收小（之前太松）。
Surface *makeParamCard(const QString &title, QWidget *parent,
                       QVBoxLayout **contentOut);
// 提示文字（一行或几行说明，别和参数标签挤在一起）：字号收小一档
// （12px，模板正文 14px 的下一档）、次要色、行距拉到 160%，
// 上下留白，放在卡里不显挤。CC 2026-12-11 14:05：导入页“视频”卡
// 那段提示字太大、行距太紧，看着拥挤不舒适——这类提示统一走这里，
// 别各处自己 new QLabel 写说明。悬浮提示（tooltip）是另一套样式，
// 不走这里。
QLabel *makeHintLabel(const QString &text, QWidget *parent);
// 动态变的提示文字（比如导入后显示的视频信息）：只定样式（12px、
// 次要色、可换行），文字由调用方随后 setText，样式不变。
void styleHintLabel(QLabel *label);
// 滑杆参数行（第 3 轮：两段式——上行标签+数值、中间细滑条通栏、
// 下行最小/最大值小字；返回 QLayout*，调用方只管 addLayout）。
// format 为空时数值显示为“数字 + 单位”（如 10px、3帧）；
// 传了 format 就按它显示（如平滑强度 0-100 存成 0.55）。
// valueOut 不为空时回填数值标签（调用方想一起置灰它时用）。
// 第 4 轮：滑条是模板 ScaleSlider（Purpose::Palette：细滑条、无刻度数字），
// 不是原生 QSlider；页面传进来的滑条指针类型也跟着改成 ScaleSlider*。
QLayout *makeSliderRow(const QString &label, int min, int max, int step,
                       int value, const QString &unit, const QString &tooltip,
                       ScaleSlider **out, QLabel **valueOut = nullptr,
                       const std::function<QString(int)> &format = {},
                       int dragBaseStep = 0,
                       const std::function<bool(const QString &, int *)>
                           &parseValue = {},
                       const std::function<void(const QString &)>
                           &invalidInput = {});
// 下拉框占整行宽（标签在上面、框在下面），别和标签挤一行——
// 以前“预设”那行框只有 150 像素，长名字被截断。
// 原来是抠像页里的局部 lambda（mattebox_page_matte.cpp:185-197），
// 导出页的格式/位深/压缩行也要用，提成公用的。
void makeFullWidthRow(QVBoxLayout *card, const QString &label,
                      QWidget *control, const QString &tooltip);
// 开关行：中文标签左、开关右对齐。原来是抠像页里的局部 lambda
// （mattebox_page_matte.cpp:112-130），提成公用的。
QHBoxLayout *switchRow(const QString &label, Switch *sw,
                       const QString &tooltip);

}  // namespace PageShared

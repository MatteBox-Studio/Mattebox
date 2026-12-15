#pragma once

// 数字拖拽调整（Blender 式，CC 2026-12-12）：鼠标放到数字上变
// 左右箭头指针，按住左键左右拖动调整（左减右加），松开结束；
// Shift 精细慢调（细一位数），Ctrl 按大步长吸附（粗一位数），
// 拖动中按 Esc（或右键）取消恢复原值。单击不拖动照旧：
// 输入框照常打字，滑条旁的数值标签单击打开小编辑框打字。
//
// 这是全软件唯一一份实现：滑条行数值标签、节点参数的大范围
// 整数框、时间线入/出点都走 installNumberDrag，不要在各面板
// 再复制一份拖拽逻辑。数值内部统一按整数单位算（小数参数在
// 滑条里本来就是放大成整数的），baseStep 是“显示位数”的
// 一步：普通拖动按它走，Shift 按细一位（baseStep/10，至少 1
// 个最小单位）慢调，Ctrl 吸附到粗一位（baseStep*10）。

#include <QPair>
#include <QString>
#include <functional>

class QWidget;

namespace PageShared {

struct NumberDragSpec {
    std::function<int()> value;
    std::function<void(int)> setValue;
    int minimum = 0;
    int maximum = 0;
    // 范围会变的数字（时间线入/出点随总帧数变）传这个，
    // 拖动时现取；不传就用上面的 minimum/maximum。
    std::function<QPair<int, int>()> bounds;
    // 显示位数的一步（整数单位）：整数参数 1；小数参数是
    // 显示最后一位对应的单位数（如帧率显示 25.00、内部
    // 单位 0.001，则 baseStep=10）。
    int baseStep = 1;
    // 控件被置灰时不许拖（没接通的参数滑条置灰，数值标签
    // 本身没置灰，靠这个拦）。不传按目标控件 enabled 判断。
    std::function<bool()> enabled;
    // 数值标签单击打字：打开覆盖在标签上的小编辑框。
    // 输入框（NumberInput）本身能打字，不要开这个。
    bool clickToEdit = false;
    std::function<QString(int)> editText;
    std::function<bool(const QString &, int *)> parseText;
    // 单击打字填错时的提示通道：面板接状态栏，不静默吞掉。
    std::function<void(const QString &)> invalidInput;
};

// 悬浮提示里统一加的拖动用法说明（中文，和实际实现一致）。
QString numberDragHint();

// 给一个数字控件装上拖拽：target 是数值标签或 NumberInput
// （输入框会自动同时装到它内部的文本框上）。指针变左右箭头，
// 悬浮提示自动在原提示后追加拖动用法（装之前先 setToolTip）。
void installNumberDrag(QWidget *target, NumberDragSpec spec);

}  // namespace PageShared

#pragma once
#include <functional>
class QWidget;
class QLabel;
class QMouseEvent;

namespace TextDragSelection {
// Preserve native selection; normalize only horizontal dragging below its last line.
void install(QWidget *,std::function<void(QMouseEvent *)> nativeMove);
int textLength(const QLabel &);
}

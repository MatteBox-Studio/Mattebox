#pragma once
class QWidget;
namespace Theme {
// One transient owner per window; repeat requests cancel the previous effect.
void toggleWithFade(QWidget *window);
}

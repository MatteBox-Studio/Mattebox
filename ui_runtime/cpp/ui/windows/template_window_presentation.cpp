// MatteBox：TemplateWindow 演示窗口的两个演示方法（第 27 轮 Linux 首跑补）。
//
// 为什么需要这个文件：frame_ui 里的 ApplicationWindowPolicy（共用的窗口
// 策略，ChildWindowHost 的 reveal() 在用）调了
// TemplateWindow::setPresentationActive / whenPresentationPrepared，
// 但 TemplateWindow 整个演示窗口没编译进 MatteBox（Phase 1 决定，
// MatteBoxMainWindow 替代了它；想把它加回来也编不过——MatteBox 把
// SideNavigation 的页枚举换成了自己的 6 页，演示窗口要的
// AboutPage/LayoutPage/FilesPage/ItemsPage/ConsolePage 都没了）。
// 不给这两个方法一个定义，链接器就找不到符号，MatteBox 整个都链不上
//（Windows 也一样，不只是 Linux）。
//
// 为什么这里是 qFatal 而不是“实现”：MatteBox 里从来没人 new
// TemplateWindow，也没人 new ApplicationWindowPolicy（全仓库 grep 过，
// 只有 template_window.cpp 自己构造它，而那个文件没编译）。这两个方法
// 在产品里永远走不到——调它们的策略方法（restore/minimize/
// suspendPresentation/showSavedState）同样走不到。所以这里不假装实现
// 演示窗口的挂起/恢复逻辑（那需要 showPage/releasePage/
// preparePresentation，同样没编译，抄过来也跑不了），而是万一哪天真
// 走到了就直接崩掉并报清楚，而不是静默当没事。
//
// 长期修法（要 CC/模板方定）：要么把演示窗口修好加回来，要么把
// ApplicationWindowPolicy 从 TemplateWindow 上解耦。见 TEST_REPORT 第 27 轮。
#include "template_window.h"

#include <QtGlobal>

void TemplateWindow::setPresentationActive(bool /*active*/) {
    qFatal("TemplateWindow presentation is not compiled into MatteBox: "
           "setPresentationActive must never run here");
}

void TemplateWindow::whenPresentationPrepared(std::function<void()> /*ready*/) {
    qFatal("TemplateWindow presentation is not compiled into MatteBox: "
           "whenPresentationPrepared must never run here");
}

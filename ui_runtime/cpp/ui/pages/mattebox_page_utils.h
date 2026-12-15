#pragma once

// 页面共享助手函数（原来 mattebox_pages.cpp / mattebox_pages_matte.cpp
// 各抄了一份，第二份带 2 后缀；现在统一在这里，只留一份）。
// 从 mattebox_page_shared.h/.cpp 里拆出来单独成文件。

#include <QImage>
#include <QString>
#include <QVariant>
#include <functional>

class QAction;
class ActionButton;
class QLabel;
class QHBoxLayout;
class QWidget;

namespace PageShared {

// A-L1/B-S1/D-1：头文件以前只声明 3 个参数，定义却有 5 个
// （enabled、parent）——别的翻译单元按 3 参调它链接不过。
// 现在声明和定义一致，都是 5 个参数。
ActionButton *makeButton(QAction **actionOut, const QString &text,
                         const QString &tooltip, bool enabled,
                         QWidget *parent);
QVariant settingsValue(const QString &key, const QVariant &fallback);
void setSettingsValue(const QString &key, const QVariant &value);
QHBoxLayout *labeledRow(const QString &label, QWidget *control,
                        const QString &tooltip = QString());
QString bridgeErrorText(const QJsonObject &error);
// 桥回来的文字里偶尔带字面 \n（两个字符，不是换行）：显示前还原成
// 真换行，别让用户在报错里看到 \n。所有直接显示桥文字的地方都过它。
QString displayText(const QString &text);
void sendWithRetry(QWidget *owner, const std::function<int()> &trySend);
// 导出日志（各页/弹窗共用的收尾：调 MatteBoxErrorLog::exportLog，
// 有消息就写进状态栏；空字符串 = 用户在保存框里点了取消，状态不动）。
// 以前这三行在 matte/select/refine/export/task_bar/model_manager
// 各写了一份，现在只留这一份。
void exportLogFor(const QString &windowKey, QWidget *parent,
                     QLabel *statusLabel);
// trimap 画笔覆盖层（一帧一个文件）：画笔/橡皮/套索/框选画出来的
// 覆盖层存在这里，精修跑那帧时当 trimap_overlay_path 发给桥。
// 文件名按帧号，matte 页画的草稿 refine 页能接着用。
QString trimapOverlayPath(const QString &outDir, int frame);
// 帧文件名：把 "frame_%04d.png" 里的 %04d 换成补零帧号。
// 第三轮实测：QString::arg 不认 %04d，.arg(7) 拼出来是
// "frame_7d.png"——精修页以前就这么拼，永远找不到帧图片。
// 所有拼帧文件名的都走这里，别再各写一份 replace。
QString frameFileName(const QString &stem, int frame);
bool saveTrimapOverlay(const QImage &overlay, const QString &path);
QImage loadTrimapOverlay(const QString &path);

}  // namespace PageShared

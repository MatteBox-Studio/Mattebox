// 页面共享助手函数实现。见 mattebox_page_utils.h。

#include "mattebox_page_utils.h"

#include "../../runtime/mattebox_error_log.h"
#include "../../runtime/runtime_paths.h"
#include "../controls/action_button.h"
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include "../controls/task_schedule.h"
#include <QPointer>

namespace PageShared {

// 桥一次只等一个请求：正忙时 sendRequest 返回 -1（界面会弹提示）。
// 页面刚打开就问模型列表/压缩列表时，容易撞上主窗口启动时的 listModules，
// 直接放弃的话下拉一直是空的。500ms 后重试，最多 10 次（5 秒）；
// 再不行就不重试了——切页回来会重建页面、重新问一次。
// trySend 返回请求 id：-1 表示桥忙要重试，0 表示现在别发也别重试，
// 正数表示发出去了。
void sendWithRetry(QWidget *owner, const std::function<int()> &trySend) {
    UiSchedule::retry(owner, 500, 10, trySend);
}


// 模板规矩：按钮是 QAction 驱动的 ActionButton。按钮的启用/禁用改 QAction。
ActionButton *makeButton(QAction **actionOut, const QString &text,
                         const QString &tooltip, bool enabled, QWidget *parent) {
    auto *action = new QAction(text, parent);
    action->setToolTip(tooltip);
    action->setEnabled(enabled);
    if (actionOut) {
        *actionOut = action;
    }
    return new ActionButton(action, QString(), 0, parent,
                            ActionButton::Appearance::Outline);
}


// 参数存取：走 RuntimePaths 的 settings（模板规矩：配置归它管）。
QVariant settingsValue(const QString &key, const QVariant &fallback) {
    return RuntimePaths::settings().value(key, fallback);
}

void setSettingsValue(const QString &key, const QVariant &value) {
    auto settings = RuntimePaths::settings();
    settings.setValue(key, value);
    settings.sync();
}


// 一行“中文主标签 + 控件”：标签中文，英文放括号里小字（见头文件规矩）。
QHBoxLayout *labeledRow(const QString &label, QWidget *control,
                        const QString &tooltip) {
    auto *row = new QHBoxLayout();
    // 第 4 轮：行上下留 3 像素（第 3 轮的 6 太松，右面板显稀）。
    row->setContentsMargins(0, 3, 0, 3);
    auto *text = new QLabel(label);
    text->setToolTip(tooltip);
    text->setWordWrap(true); // 窄面板长标签换行，不撑宽卡片
    text->setMinimumWidth(0);
    control->setToolTip(tooltip);
    // 控件横向不撑宽面板：下拉/数值框的最小宽度是按最长条目算的
    // （如“1080p 画质（默认推荐）”），会把 280px 的参数面板撑宽，
    // 右侧的数值/开关就被滚动区裁掉。让控件在行里撑满剩余空间，
    // 窄了只截断自己的文字，不把整张卡撑出去。
    control->setSizePolicy(QSizePolicy::Ignored,
                           control->sizePolicy().verticalPolicy());
    row->addWidget(text, 1);
    row->addWidget(control, 1);
    return row;
}


QString displayText(const QString &text) {
    QString out = text;
    out.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    out.replace(QStringLiteral("\\t"), QStringLiteral(" "));
    return out;
}

QString bridgeErrorText(const QJsonObject &error) {
    const QString code = error.value(QStringLiteral("code")).toString();
    const QString message =
        displayText(error.value(QStringLiteral("message")).toString());
    if (message.isEmpty()) {
        return QStringLiteral("失败了（%1），看桥日志。").arg(code);
    }
    return message;
}
void exportLogFor(const QString &windowKey, QWidget *parent,
                     QLabel *statusLabel) {
    MatteBoxErrorLog::exportLog(windowKey, parent,
        [label=QPointer<QLabel>(statusLabel)](const QString &message) {
            if (label && !message.isEmpty()) label->setText(message);
        });
}

QString frameFileName(const QString &stem, int frame) {
    QString name = stem;
    name.replace(QStringLiteral("%04d"),
                 QStringLiteral("%1").arg(frame, 4, 10, QLatin1Char('0')));
    return name;
}

QString trimapOverlayPath(const QString &outDir, int frame) {
    return QDir(outDir).filePath(
        QStringLiteral("trimap_overlay_%1.png").arg(frame, 4, 10, QLatin1Char('0')));
}

bool saveTrimapOverlay(const QImage &overlay, const QString &path) {
    if (overlay.isNull() || path.isEmpty()) {
        return false;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    // 存成带 alpha 的 PNG：透明 = 没画过的地方（用自动生成的 trimap），
    // 白 = 一定前景，黑 = 一定背景，灰 = 不确定带。
    return overlay.convertToFormat(QImage::Format_ARGB32).save(path);
}

QImage loadTrimapOverlay(const QString &path) {
    if (path.isEmpty()) {
        return QImage();
    }
    return QImage(path).convertToFormat(QImage::Format_ARGB32);
}

}  // namespace PageShared

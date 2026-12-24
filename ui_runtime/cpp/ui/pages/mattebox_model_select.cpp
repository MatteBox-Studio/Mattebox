// 模型下拉 + 提示行实现。见 mattebox_model_select.h。

#include "mattebox_model_select.h"

#include "mattebox_page_utils.h"
#include "../controls/action_button.h"
#include "../controls/option_select.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QVBoxLayout>

namespace PageShared {



int fillInstalledModels(OptionSelect *combo, const QJsonArray &models,
                        const QString &module, const QString &savedId,
                        const QString &nodeType) {
    // CC 2026-12-10 确认：下拉只列已下载的模型。没装的、跑不了的
    // （supported==false）一律不列——以前列出来还标“（未下载）”，
    // 用户选了才报错，是假可选。现在一个都没装就返回 0，页面显示
    // “未安装模型，去模型管理下载”的提示行。
    // 刷新时保住用户当前选的那个（下载完自动刷新不能把选择跳回
    // 上次存的）；当前选的没了才回落到存档的 savedId。
    const QString keepId = combo->currentData().toString();
    combo->clear();
    int count = 0;
    for (const QJsonValue &v : models) {
        const QJsonObject m = v.toObject();
        if (m.value(QStringLiteral("module")).toString() != module) {
            continue;
        }
        // 节点归属（nodes 非空只在这些节点出现）：MEMatte ViT-S
        // 归粗选跟踪，精修/Roto 下拉里不再出现。
        const QJsonArray nodes = m.value(QStringLiteral("nodes")).toArray();
        if (!nodes.isEmpty()) {
            bool allowed = false;
            for (const QJsonValue &n : nodes)
                allowed = allowed || n.toString() == nodeType;
            if (!allowed)
                continue;
        }
        if (!m.value(QStringLiteral("supported")).toBool(true)) {
            continue;
        }
        if (!m.value(QStringLiteral("installed")).toBool()) {
            continue;
        }
        // 第 4 轮：框里只写模型名。以前写“名（备注）”，备注一长（比如
        // MatAnyone 2 约 141MB……）280px 的卡里框不下，尾巴被截断，
        // 看着像没写完。完整备注放每项的悬浮提示里，鼠标停在上面能
        // 看到；下拉弹出来时 OptionSelect 的弹窗里也能看全。
        const QString name = m.value(QStringLiteral("name")).toString();
        const QString remark = m.value(QStringLiteral("remark")).toString();
        const int index = combo->count();
        combo->addItem(name, m.value(QStringLiteral("id")).toString());
        if (!remark.isEmpty()) {
            combo->setItemData(index, remark, Qt::ToolTipRole);
        }
        ++count;
        const QString id = m.value(QStringLiteral("id")).toString();
        if (id == keepId || (keepId.isEmpty() && id == savedId)) {
            combo->setCurrentIndex(combo->count() - 1);
        }
    }
    return count;
}


QWidget *makeModelHint(QWidget *parent, ActionButton **buttonOut) {
    auto *hint = new QWidget(parent);
    // 竖排：提示一行、按钮一行。横排时“未安装模型，去模型管理下载”
    // +“打开模型管理”两个都宽，280 像素卡片里按钮会被挤到卡片外面
    // （截图里只剩文字、按钮看不见）。
    auto *col = new QVBoxLayout(hint);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(4);
    auto *text = new QLabel(QStringLiteral("未安装模型，去模型管理下载"), hint);
    text->setWordWrap(true);
    col->addWidget(text);
    auto *button = makeButton(nullptr, QStringLiteral("打开模型管理"),
                              QStringLiteral("打开模型管理弹窗，按功能下载模型。关了弹窗下载还在后台跑。"),
                              true, hint);
    col->addWidget(button, 0, Qt::AlignLeft);
    if (buttonOut) {
        *buttonOut = button;
    }
    hint->setVisible(false);
    return hint;
}
int applyInstalledModels(OptionSelect *combo, const QJsonArray &models,
                         const QString &module, const QString &savedId,
                         QWidget *hint) {
    const int installedCount = fillInstalledModels(combo, models, module, savedId);
    if (hint) {
        hint->setVisible(installedCount == 0);
    }
    return installedCount;
}

}  // namespace PageShared

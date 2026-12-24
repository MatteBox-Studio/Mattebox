#pragma once

// 模型下拉 + 没装模型时的提示行。
// 从 mattebox_page_shared.h/.cpp 里拆出来单独成文件。

#include <QJsonArray>
#include <QString>

class ActionButton;
class OptionSelect;
class QWidget;

namespace PageShared {

// 模型下拉只列已下载的模型（CC 2026-12-10 确认）。
// supported==false 或 installed==false 的一律不列；一个都没装返回 0，
// 页面要显示“未安装模型，去模型管理下载”的提示（makeModelHint），
// 而不是把未下载的模型列出来当可选条目。
int fillInstalledModels(OptionSelect *combo, const QJsonArray &models,
                        const QString &module, const QString &savedId,
                        const QString &nodeType = QString());
// 没装模型时的提示行（文字 + “打开模型管理”按钮，
// 按钮不是模型条目，点它发信号让主窗口打开模型管理弹窗）。
QWidget *makeModelHint(QWidget *parent, ActionButton **buttonOut);
// 填下拉 + 提示行可见性，一步到位：返回已安装数；
// 没装返回 0 时提示行显示，页面再按返回值决定主按钮亮不亮。
// 以前 fill + setVisible 两行在粗选/抠像/精修三页各写了一份。
int applyInstalledModels(OptionSelect *combo, const QJsonArray &models,
                         const QString &module, const QString &savedId,
                         QWidget *hint);

}  // namespace PageShared

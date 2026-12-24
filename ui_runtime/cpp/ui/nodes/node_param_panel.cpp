// 节点参数面板实现。见 node_param_panel.h。

#include "node_param_panel.h"

#include "node_prompts.h"
#include "../../runtime/runtime_paths.h"

#include "../controls/action_button.h"
#include "../controls/number_input.h"
#include "../controls/option_select.h"
#include "../controls/scale_slider.h"
#include "../controls/segmented_control.h"
#include "../controls/text_input.h"
#include "../pages/mattebox_model_select.h"
#include "../pages/mattebox_number_drag.h"
#include "../pages/mattebox_page_switch.h"
#include "../pages/mattebox_page_utils.h"
#include "../pages/mattebox_param_card.h"
#include "../theme/theme.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAction>
#include "../controls/app_dialog.h"
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QMetaObject>
#include <QVBoxLayout>
#include <cmath>
#include <memory>

namespace mattebox::nodes {
namespace {

// 还没接通桥的参数：置灰+说明，不假装能调（和执行器不发它们对应）。
bool paramNotWired(const QString &key)
{
    static const QStringList keys = {
        QStringLiteral("memory_frames"),
        QStringLiteral("long_term_memory"),
        QStringLiteral("anchor_every_n_frames"),
        QStringLiteral("deflicker_radius"),
    };
    return keys.contains(key);
}

QString modelModuleFor(const QString &typeId, const QString &key = QString())
{
    if (typeId == QStringLiteral("rotoBrush")) {
        // 主模型三选一跨 sam2 / matanyone2，单独建下拉；精修模型走 vitmatte。
        if (key.isEmpty())
            return QStringLiteral("vitmatte");
        return key == QStringLiteral("refine_model")
            ? QStringLiteral("vitmatte") : QString();
    }
    if (typeId == QStringLiteral("select"))
        return QStringLiteral("sam2");
    if (typeId == QStringLiteral("matte"))
        return QStringLiteral("matanyone2");
    if (typeId == QStringLiteral("corridorkey"))
        return QStringLiteral("corridorkey");
    if (typeId == QStringLiteral("refine"))
        return QStringLiteral("vitmatte");
    if (typeId == QStringLiteral("autoMatte")
        || typeId == QStringLiteral("refFrame"))
        return QStringLiteral("automatting");
    if (typeId == QStringLiteral("inpaint"))
        return QStringLiteral("inpaint");
    return QString();
}

// 自定义原色统一口径：桥只要 8 数数组
// [红x,红y,绿x,绿y,蓝x,蓝y,白x,白y]。面板两种填法都接受
// （8 数数组，或 {"red":[x,y],"green":...,"blue":...,
// "white":...} 对象），归一成 8 数数组存，显示也显示数组。
bool parsePrimaries(const QString &text, QJsonArray *out)
{
    QJsonParseError parseError;
    const QJsonDocument doc =
        QJsonDocument::fromJson(text.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError)
        return false;
    QJsonArray numbers;
    if (doc.isArray()) {
        numbers = doc.array();
    } else if (doc.isObject()) {
        const QJsonObject obj = doc.object();
        for (const char *key : {"red", "green", "blue", "white"}) {
            const QJsonArray pair =
                obj.value(QString::fromLatin1(key)).toArray();
            if (pair.size() != 2)
                return false;
            numbers.append(pair.at(0));
            numbers.append(pair.at(1));
        }
    } else {
        return false;
    }
    if (numbers.size() != 8)
        return false;
    for (const QJsonValue &value : numbers) {
        if (!value.isDouble() || !std::isfinite(value.toDouble()))
            return false;
    }
    *out = numbers;
    return true;
}

QString primariesText(const QJsonValue &value)
{
    // 存量对象格式也显示成 8 数数组（和桥口径一致）。
    QJsonArray numbers;
    if (value.isArray()) {
        numbers = value.toArray();
    } else if (value.isObject()) {
        const QJsonObject obj = value.toObject();
        for (const char *key : {"red", "green", "blue", "white"}) {
            const QJsonArray pair =
                obj.value(QString::fromLatin1(key)).toArray();
            if (pair.size() != 2)
                return QString();
            numbers.append(pair.at(0));
            numbers.append(pair.at(1));
        }
    } else {
        return QString();
    }
    if (numbers.size() != 8)
        return QString();
    return QString::fromUtf8(
        QJsonDocument(numbers).toJson(QJsonDocument::Compact));
}

// 数值显示钳制：极值（fps=1e308）先钳 double 再转 int，
// 不溢出。模型层 setParam/fromJson 已钳，这里是显示保险。
double clampedValue(const ParamDef &def, const QJsonValue &value)
{
    double number = value.toDouble(def.defaultValue.toDouble());
    if (std::isnan(number))
        number = def.defaultValue.toDouble();
    return qBound(def.minValue, number, def.maxValue);
}

} // namespace

NodeParamPanel::NodeParamPanel(GraphModel *model, QWidget *parent)
    : QWidget(parent), m_model(model)
{
    // 宽度由工作区横向分隔条拖（CC 2026-12-12，和节点面板
    // 高度分隔条一样）：这里只定上下限——最窄 240dp 页签/滑条
    // 还能用，最宽 560dp 不把查看器挤没。默认 300dp 在工作区。
    setMinimumWidth(Theme::dp(240));
    setMaximumWidth(Theme::dp(560));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    // 页签栏在滚动区上方固定，滚参数时页签不动（Fusion 式）。
    // rebuild 时按节点类型重建/隐藏。
    m_tabs = new SegmentedControl({}, this);
    m_tabs->hide();
    layout->addWidget(m_tabs, 0, Qt::AlignHCenter);
    connect(m_tabs, &SegmentedControl::activated, this,
            [this](int index) {
                if (!m_tabTypeId.isEmpty())
                    m_tabByType.insert(m_tabTypeId, index);
                rebuild();
            });
    m_scroll = new QScrollArea(this);
    m_scroll->setFocusPolicy(Qt::NoFocus); // 不占 Tab 停靠，见 focusFirstControl
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);
    layout->addWidget(m_scroll, 1);
    rebuild();
}

void NodeParamPanel::setResultInfo(const QString &nodeId,
                                   const QString &dir, qint64 bytes)
{
    if (nodeId != m_nodeId)
        return;
    if (m_resultDir == dir && m_resultBytes == bytes)
        return;
    m_resultDir = dir;
    m_resultBytes = bytes;
    if (!m_building)
        rebuild();
}

void NodeParamPanel::showNode(const QString &nodeId)
{
    if (m_nodeId == nodeId && m_content)
        return;
    if (m_nodeId != nodeId)
        m_rotoSelectedStroke.clear();
    m_nodeId = nodeId;
    rebuild();
}

void NodeParamPanel::setRotoSelectedStroke(const QString &strokeId)
{
    m_rotoSelectedStroke = strokeId;
}

void NodeParamPanel::setCopycatInfo(const QJsonObject &info)
{
    if (info == m_copycatInfo)
        return;
    m_copycatInfo = info;
    const NodeInstance *node = m_model ? m_model->node(m_nodeId) : nullptr;
    if (node && (node->typeId == QStringLiteral("copycatTrain")
                 || node->typeId == QStringLiteral("copycatInference")))
        rebuild();
}

void NodeParamPanel::setCorridorKeyAuto(const QString &nodeId,
                                        const QJsonObject &info)
{
    if (nodeId == m_ckAutoNodeId && info == m_ckAutoInfo)
        return;
    m_ckAutoNodeId = nodeId;
    m_ckAutoInfo = info;
    if (nodeId == m_nodeId && !m_building)
        rebuild();
}

QString NodeParamPanel::inferenceModelFileDropTarget(
    const QPoint &globalPos) const
{
    // 只认当前显示的样本推理节点模型文件路径框本身：框外
    // （含面板其它区域）一律不算落点，拖训练节点松手在
    // 面板上只是普通移动，不误填模型。
    if (!m_modelFileEdit || m_modelFileNodeId.isEmpty()
        || m_modelFileNodeId != m_nodeId || !m_modelFileEdit->isVisible())
        return {};
    const QRect rect(m_modelFileEdit->mapToGlobal(QPoint(0, 0)),
                     m_modelFileEdit->size());
    return rect.contains(globalPos) ? m_modelFileNodeId : QString();
}

void NodeParamPanel::setModels(const QJsonArray &models)
{
    if (models == m_models)
        return; // 模型列表没变不重建面板（任务结束常喂同一份）
    m_models = models;
    // 只在当前节点有模型下拉时重建（下载完立刻刷新，CC 规矩）。
    const NodeInstance *node = m_model ? m_model->node(m_nodeId) : nullptr;
    if (node && !modelModuleFor(node->typeId).isEmpty())
        rebuild();
}

void NodeParamPanel::setLocked(bool locked)
{
    m_locked = locked;
    if (m_content)
        m_content->setEnabled(!locked);
    if (m_tabs)
        m_tabs->setEnabled(!locked); // 页签也纳入运行锁定
}

void NodeParamPanel::refresh()
{
    rebuild();
}

void NodeParamPanel::focusFirstControl()
{
    // 页签可见时先落页签（切页是面板第一层操作），否则第一个
    // 可见可用的参数控件。按视觉顺序找：页签在滚动区上方。
    if (m_tabs && m_tabs->isVisible() && m_tabs->isEnabled()) {
        for (QWidget *child : m_tabs->findChildren<QWidget *>())
            if (child->isVisible() && child->isEnabled()
                && (child->focusPolicy() & Qt::TabFocus)) {
                child->setFocus(Qt::TabFocusReason);
                return;
            }
    }
    if (m_content) {
        for (QWidget *child : m_content->findChildren<QWidget *>())
            if (child->isVisible() && child->isEnabled()
                && (child->focusPolicy() & Qt::TabFocus)) {
                child->setFocus(Qt::TabFocusReason);
                return;
            }
    }
    setFocus(Qt::TabFocusReason);
}

void NodeParamPanel::applyParam(const QString &key,
                                const QJsonValue &value)
{
    if (m_building || m_locked || m_nodeId.isEmpty())
        return;
    applyParamTo(m_nodeId, key, value);
}

void NodeParamPanel::applyParamTo(const QString &nodeId,
                                  const QString &key,
                                  const QJsonValue &value)
{
    if (m_building || m_locked || nodeId.isEmpty())
        return;
    const auto *node = m_model->node(nodeId);
    const bool switchObject = node && key == QStringLiteral("obj_id")
        && node->typeId == QStringLiteral("select") && node->params.value(key) != value;
    if (switchObject) {
        // 切换编号前固定老工程的目标归属。
        const auto saved = promptsToJson(promptsOf(node->params));
        m_model->beginUndoGroup();
        if (!saved.isEmpty())
            m_model->setParam(nodeId, QStringLiteral("prompts"), saved);
    }
    const bool changed = m_model->setParam(nodeId, key, value);
    if (switchObject)
        m_model->endUndoGroup();
    if (changed) {
        emit paramEdited(nodeId);
        emit paramEditedKey(nodeId, key);
    }
}

QColor NodeParamPanel::maskTintColor() const
{
    return QColor::fromHsv(m_maskHue, 255, 226, qRound(255 * (100 - m_maskTransparency) / 100.));
}

void NodeParamPanel::setPromptFrame(int frame)
{
    const bool moved = frame != m_promptFrame;
    m_promptFrame = frame;
    if (!m_promptEdit || (!moved && m_promptEdit->isModified())) return;
    const auto *node = m_model->node(m_nodeId);
    if (!node || node->typeId != "select") return;
    auto prompts = promptsOf(node->params);
    const int index = promptIndex(prompts, frame, node->params);
    const QString text = index >= 0 ? prompts[index].text : QString();
    m_promptEdit->setEnabled(frame >= 0);
    if (moved || text != m_promptEdit->text()) m_promptEdit->setText(text);
}

void NodeParamPanel::rebuild()
{
    m_promptEdit.clear();
    m_modelFileEdit.clear();
    m_modelFileNodeId.clear();
    // 同一节点重建（任务结束/套预设/切页签）保留滚动位置，
    // 不跳回顶部；换节点才从头看。
    const int savedScroll =
        m_lastBuiltNodeId == m_nodeId && m_scroll
                && m_scroll->verticalScrollBar()
            ? m_scroll->verticalScrollBar()->value()
            : 0;
    m_lastBuiltNodeId = m_nodeId;
    m_building = true;
    auto *content = new QWidget(m_scroll);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, Theme::scrollTriggerWidth(), 0);
    layout->setSpacing(8);

    const NodeInstance *node = m_model ? m_model->node(m_nodeId) : nullptr;
    if (!node || !node->type()) {
        m_tabs->hide();
        m_tabTypeId.clear();
        auto *hint = PageShared::makeHintLabel(
            QStringLiteral("先在下面节点面板里选一个节点，"
                           "这里显示它的参数。\n"
                           "默认流程：导入素材 → 粗选跟踪 → 抠像 → "
                           "精修 → 导出，逐个点节点上的开始跑。"),
            content);
        layout->addWidget(hint);
        layout->addStretch();
        m_content = content;
        m_scroll->setWidget(content);
        m_building = false;
        return;
    }
    const NodeTypeDef *type = node->type();

    // 参数栏直接从参数开始：节点信息卡整体去掉（CC 2026-12-12），
    // 节点名/状态在节点本身上看（绿/橙/红标），开始/暂停/取消在
    // 节点悬浮小面板，参数栏不重复放。

    // ---- 参数页签：参数多的节点顶部横向导航（Fusion 式）----
    // 页签控件标签构造时定死，换节点类型就重建一个；同类型切页
    // 只 rebuild 内容。记住每种节点停在哪页。
    int tabIndex = 0;
    if (type->tabs.isEmpty()) {
        m_tabs->hide();
        m_tabTypeId.clear();
    } else {
        if (m_tabTypeId != type->id) {
            QStringList labels;
            for (const ParamTabDef &tab : type->tabs)
                labels.append(tab.name);
            auto *tabs = new SegmentedControl(labels, this);
            // 页签行适配面板宽：SegmentedControl 默认按内容定宽
            // （SetMinAndMaxSize），调色六页签总宽超过面板时居中
            // 溢出、最后一个“范围”被右缘裁掉（审计实测）。改成
            // 通栏均分：按钮弹性宽度平分面板宽，页签多时字号
            // 收一档，六个页签全可见。
            if (tabs->layout())
                tabs->layout()->setSizeConstraint(
                    QLayout::SetDefaultConstraint);
            tabs->setSizePolicy(QSizePolicy::Expanding,
                                QSizePolicy::Fixed);
            for (QAbstractButton *child :
                 tabs->findChildren<QAbstractButton *>()) {
                auto *button = dynamic_cast<ActionButton *>(child);
                if (!button)
                    continue;
                button->setFlexibleWidth(true);
                button->setMinimumWidth(0);
                if (labels.size() >= 5)
                    button->setProperty("labelPixels", Theme::auxiliaryFontPixels());
            }
            auto *panelLayout =
                qobject_cast<QVBoxLayout *>(this->layout());
            panelLayout->replaceWidget(m_tabs, tabs);
            panelLayout->setAlignment(tabs, Qt::Alignment());
            m_tabs->hide();
            m_tabs->deleteLater();
            m_tabs = tabs;
            m_tabTypeId = type->id;
            connect(m_tabs, &SegmentedControl::activated, this,
                    [this](int index) {
                        if (!m_tabTypeId.isEmpty())
                            m_tabByType.insert(m_tabTypeId, index);
                        rebuild();
                    });
        }
        tabIndex = qBound(0, m_tabByType.value(type->id, 0),
                          int(type->tabs.size()) - 1);
        m_tabs->setCurrentIndex(tabIndex);
        m_tabs->show();
    }

    // ---- 参数卡：按 schema 分组（有页签只显示本页分组）----
    auto paramVisible = [node](const ParamDef &def) {
        return def.visibleWhenKey.isEmpty()
            || node->params.value(def.visibleWhenKey).toBool(true)
                   == def.visibleWhenValue;
    };
    QStringList groups;
    for (const ParamDef &def : type->params)
        if (paramVisible(def) && !groups.contains(def.group)
            && (type->tabs.isEmpty()
                || type->tabs.at(tabIndex).groups.contains(def.group)))
            groups.append(def.group);
    for (const QString &group : groups) {
        QVBoxLayout *card = nullptr;
        auto *box = PageShared::makeParamCard(group, content, &card);
        for (const ParamDef &def : type->params)
            if (def.group == group && paramVisible(def))
                buildParamControl(*node, def, card);
        layout->addWidget(box);
    }
    if (node->typeId == "select") {
        QVBoxLayout *card = nullptr;
        auto *box = PageShared::makeParamCard(tr("原片蒙版叠加"), content, &card);
        auto settings = RuntimePaths::settings();
        m_maskHue = qBound(0, settings.value("nodeWorkspace/maskHue", 165).toInt(), 359);
        m_maskTransparency = qBound(0, settings.value("nodeWorkspace/maskTransparency", 49).toInt(), 100);
        ScaleSlider *hue = nullptr, *transparency = nullptr;
        card->addLayout(PageShared::makeSliderRow(tr("颜色"), 0, 359, 1, m_maskHue, "°",
            tr("色相角度，0° 红、60° 黄、120° 绿、180° 青、240° 蓝、300° 品红。"), &hue));
        card->addLayout(PageShared::makeSliderRow(tr("透明度"), 0, 100, 1, m_maskTransparency, "%",
            tr("0% 完全覆盖，100% 完全透明。只影响原片预览。"), &transparency));
        hue->setObjectName("mask-tint-hue");
        transparency->setObjectName("mask-tint-transparency");
        connect(hue, &QSlider::valueChanged, this, [this](int value) {
            m_maskHue = value;
            RuntimePaths::settings().setValue("nodeWorkspace/maskHue", value);
            emit maskTintStyleChanged();
        });
        connect(transparency, &QSlider::valueChanged, this, [this](int value) {
            m_maskTransparency = value;
            RuntimePaths::settings().setValue("nodeWorkspace/maskTransparency", value);
            emit maskTintStyleChanged();
        });
        layout->addWidget(box);
    }
    if (node->typeId == QStringLiteral("export")) {
        // 导出源一目了然 + 一键切换（Roto 直达 / 默认精修链）。
        // 旧工程打开不自动改线，在这里手动切，状态就是普通连线。
        QVBoxLayout *card = nullptr;
        auto *box = PageShared::makeParamCard(
            QStringLiteral("导出源"), content, &card);
        QString fgSource = QStringLiteral("未连接");
        QString alphaSource = QStringLiteral("未连接");
        QString fgSourceId, alphaSourceId;
        for (const Connection &conn : m_model->connections()) {
            if (conn.toNode != node->id)
                continue;
            const NodeInstance *from = m_model->node(conn.fromNode);
            if (!from)
                continue;
            if (conn.toPort == QStringLiteral("fg")) {
                fgSource = from->name;
                fgSourceId = from->id;
            } else if (conn.toPort == QStringLiteral("alpha")) {
                alphaSource = from->name;
                alphaSourceId = from->id;
            }
        }
        card->addWidget(PageShared::makeHintLabel(
            QStringLiteral("前景来自「%1」，Alpha 来自「%2」。\n"
                           "跑导出节点就导出这条链的结果。")
                .arg(fgSource, alphaSource),
            box));
        const QString exportId = node->id;
        auto addSwitch = [this, card, box, exportId](
                             const QString &label,
                             const QString &sourceType) {
            const NodeInstance *source = nullptr;
            for (const NodeInstance &candidate : m_model->nodes())
                if (candidate.typeId == sourceType) {
                    source = &candidate;
                    break;
                }
            if (!source)
                return;
            const QString sourceId = source->id;
            const QString sourceName = source->name;
            auto *action = new QAction(label, box);
            auto *button = new ActionButton(
                action, QString(), 0, box,
                ActionButton::Appearance::Outline);
            connect(button, &ActionButton::clicked, this,
                    [this, exportId, sourceId, sourceName] {
                        if (m_locked)
                            return;
                        m_model->beginUndoGroup();
                        QString error;
                        m_model->connectNodes(
                            sourceId, QStringLiteral("fg"), exportId,
                            QStringLiteral("fg"), &error);
                        m_model->connectNodes(
                            sourceId, QStringLiteral("alpha"), exportId,
                            QStringLiteral("alpha"), &error);
                        m_model->endUndoGroup();
                        emit paramEdited(exportId);
                        emit statusMessage(
                            QStringLiteral("导出已改接「%1」，"
                                           "跑导出节点即导出它的结果。")
                                .arg(sourceName),
                            false);
                        rebuild();
                    });
            card->addWidget(button);
        };
        const NodeInstance *fgNode = m_model->node(fgSourceId);
        if (!fgNode || fgNode->typeId != QStringLiteral("rotoBrush"))
            addSwitch(QStringLiteral("切到 Roto画笔直达"),
                      QStringLiteral("rotoBrush"));
        if (!fgNode || fgNode->typeId != QStringLiteral("refine"))
            addSwitch(QStringLiteral("切回默认精修链"),
                      QStringLiteral("refine"));
        layout->addWidget(box);
    }

    if (node->typeId == QStringLiteral("refine")) {
        const QString savedModel =
            node->params.value(QStringLiteral("model")).toString();
        QString migration;
        if (savedModel == QStringLiteral("mematte_vits"))
            migration = QStringLiteral(
                "这个旧工程精修里选的是 MEMatte ViT-S：它已挪到粗选"
                "跟踪节点。软件不会静默换模型——请在精修模型下拉改选 "
                "ViTMatte-B，或去粗选跟踪节点选 MEMatte ViT-S。"
                "没改之前点开始会明确报错。");
        else if (savedModel == QStringLiteral("birefnet")
                 || savedModel == QStringLiteral("birefnet_hf")
                 || savedModel == QStringLiteral("birefnet_hr_matting")
                 || savedModel == QStringLiteral("lucida")
                 || savedModel == QStringLiteral("auto_birefnet")
                 || savedModel == QStringLiteral("auto_birefnet_hr")
                 || savedModel == QStringLiteral("auto_lucida"))
            migration = QStringLiteral(
                "这个旧工程精修里选的单图模型已挪到「参考单帧抠图」"
                "节点。软件不会静默换模型——请新建参考单帧抠图节点选"
                "它，或在精修模型下拉改选 ViTMatte-B / PixelMatte "
                "PRX-7B。没改之前点开始会明确报错。");
        else if (!savedModel.isEmpty()
                 && savedModel != QStringLiteral("vitmatte_base_hf")
                 && savedModel != QStringLiteral("pixelmatte_prx7b"))
            migration = QStringLiteral(
                "这个旧工程精修里选的模型（%1）已不再提供。软件不会"
                "静默换模型——请在精修模型下拉改选 ViTMatte-B 或 "
                "PixelMatte PRX-7B。没改之前点开始会明确报错。")
                            .arg(savedModel);
        if (!migration.isEmpty()) {
            QVBoxLayout *card = nullptr;
            auto *box = PageShared::makeParamCard(
                QStringLiteral("模型迁移提示"), content, &card);
            card->addWidget(PageShared::makeHintLabel(migration, box));
            layout->addWidget(box);
        }
    }
    buildCopycatCards(*node, tabIndex, content, layout);
    if (node->typeId != QStringLiteral("copycatTrain")) {
        // 每节点独立导出入口（硬要求：每个节点都能单独导出文件）。
        QVBoxLayout *card = nullptr;
        auto *box = PageShared::makeParamCard(
            QStringLiteral("导出本节点"), content, &card);
        const bool hasOutputs = node->outputs.contains(QStringLiteral("fg"))
            || node->outputs.contains(QStringLiteral("alpha"))
            || node->outputs.contains(QStringLiteral("image"))
            || node->outputs.contains(QStringLiteral("mask"));
        card->addWidget(PageShared::makeHintLabel(
            hasOutputs
                ? QStringLiteral("把这个节点当前的前景/Alpha（或图像/蒙版）"
                                 "直接导出 PNG 序列到它的 _export 目录，"
                                 "不依赖下游导出节点。")
                : QStringLiteral("这个节点还没有结果：先跑完它，"
                                 "这里就能单独导出它的文件。"),
            box));
        if (m_resultBytes >= 0 && !m_resultDir.isEmpty()) {
            const double mb = m_resultBytes / 1048576.0;
            card->addWidget(PageShared::makeHintLabel(
                QStringLiteral("结果目录占用 %1 MB：%2")
                    .arg(mb, 0, 'f', mb >= 100 ? 0 : 1)
                    .arg(m_resultDir),
                box));
        }
        const QString exportNodeId = node->id;
        auto *row = new QHBoxLayout;
        auto *action = new QAction(QStringLiteral("导出本节点结果"), box);
        auto *button = new ActionButton(
            action, QString(), 0, box, ActionButton::Appearance::Outline);
        button->setEnabled(hasOutputs);
        connect(button, &ActionButton::clicked, this,
                [this, exportNodeId] {
                    if (m_locked) {
                        emit statusMessage(
                            QStringLiteral("有任务正在跑，参数面板已锁定："
                                           "等它结束再导出本节点。"),
                            true);
                        return;
                    }
                    emit exportNodeRequested(exportNodeId);
                });
        row->addWidget(button);
        auto *openAction = new QAction(QStringLiteral("打开结果路径"), box);
        auto *openButton = new ActionButton(
            openAction, QString(), 0, box,
            ActionButton::Appearance::Outline);
        connect(openButton, &ActionButton::clicked, this,
                [this, exportNodeId] {
                    emit openNodeResultRequested(exportNodeId);
                });
        row->addWidget(openButton);
        card->addLayout(row);
        layout->addWidget(box);
    }
    layout->addStretch();
    m_content = content;
    m_scroll->setWidget(content);
    content->setEnabled(!m_locked);
    if (m_tabs)
        m_tabs->setEnabled(!m_locked);
    m_building = false;
    if (savedScroll > 0) {
        QMetaObject::invokeMethod(content, [this, savedScroll] {
            if (m_scroll && m_scroll->verticalScrollBar())
                m_scroll->verticalScrollBar()->setValue(savedScroll);
        }, Qt::QueuedConnection);
    }
}

QWidget *NodeParamPanel::buildParamControl(const NodeInstance &node,
                                           const ParamDef &def,
                                           QVBoxLayout *card)
{
    const QJsonValue value = node.params.value(def.key);
    QString tooltip = def.tooltip;
    const bool notWired = paramNotWired(def.key);
    if (notWired)
        tooltip += QStringLiteral(
            "\n这个参数还没接通（Phase 2），现在置灰，调了也没用，"
            "所以不让调。");
    const QString nodeId = node.id;
    const QString key = def.key;
    QWidget *control = nullptr;

    if (key == QStringLiteral("bg_r")
        && (node.typeId == QStringLiteral("cleanplate")
            || node.typeId == QStringLiteral("deltaKeyer"))) {
        // 背景色色块：吸管/框选吸到的颜色一眼可见，RGB 数值
        // 只作读数和微调（Fusion Background Color 同款位置）。
        const QColor bg(
            qBound(0, node.params.value(QStringLiteral("bg_r")).toInt(),
                   255),
            qBound(0, node.params.value(QStringLiteral("bg_g")).toInt(),
                   255),
            qBound(0, node.params.value(QStringLiteral("bg_b")).toInt(),
                   255));
        auto *row = new QHBoxLayout;
        auto *action = new QAction(card->parentWidget());
        auto *swatch = new ActionButton(
            action, QString(), 28, card->parentWidget(),
            ActionButton::Appearance::Plain,
            ActionButton::Density::Compact);
        swatch->setColorSwatch(bg);
        swatch->setIconOnly(true);
        swatch->setEnabled(false);
        row->addWidget(swatch);
        row->addWidget(PageShared::makeHintLabel(
            QStringLiteral("当前背景色 RGB %1/%2/%3——左侧吸管点"
                           "绿幕、或框选拖住干净绿幕自动填，"
                           "下面三条滑杆只作微调。")
                .arg(bg.red())
                .arg(bg.green())
                .arg(bg.blue()),
            card->parentWidget()),
            1);
        card->addLayout(row);
    }

    if (key == QStringLiteral("range_width")
        && (node.typeId == QStringLiteral("cleanplate")
            || node.typeId == QStringLiteral("deltaKeyer"))) {
        // 重置范围（Reset Ranges，M7）：清空框选累积的色度
        // 范围，回到只用背景色单点；框错一次不用删节点重来。
        const bool sampled = node.params.value(
            QStringLiteral("range_sampled")).toBool();
        auto *resetAction = new QAction(
            sampled ? QStringLiteral("重置范围（Reset Ranges）")
                    : QStringLiteral("重置范围（还没框选累积）"),
            card->parentWidget());
        auto *resetButton = new ActionButton(
            resetAction, QString(), 0, card->parentWidget(),
            ActionButton::Appearance::Outline);
        resetButton->setEnabled(sampled);
        resetButton->setToolTip(QStringLiteral(
            "清空框选累积的色度范围。之后在查看器框选幕布会"
            "重新累积（多次框不同明暗的幕布）。"));
        connect(resetButton, &ActionButton::clicked, this,
                [this, nodeId] {
                    if (m_building || m_locked || !m_model)
                        return;
                    m_model->beginUndoGroup();
                    for (const char *k :
                         {"range_min_r", "range_min_g", "range_min_b",
                          "range_max_r", "range_max_g", "range_max_b"})
                        m_model->setParam(nodeId,
                                          QString::fromLatin1(k), 0.0);
                    m_model->setParam(
                        nodeId, QStringLiteral("range_sampled"), false);
                    m_model->endUndoGroup();
                    m_model->markDirtyFrom(nodeId);
                    emit paramEdited(nodeId);
                    emit statusMessage(
                        QStringLiteral("色度范围已重置：重新框选"
                                       "幕布累积范围。"),
                        false);
                    QMetaObject::invokeMethod(
                        this, &NodeParamPanel::refresh,
                        Qt::QueuedConnection);
                });
        card->addWidget(resetButton);
    }

    if (node.typeId == "select") {
        const bool textModel = supportsTextPrompt(node.params);
        if (key == "text_confidence" && !textModel) return nullptr;
        if (textModel && (key == "async_load_frames" || key == "offload_video_to_cpu"))
            return nullptr; // SAM3 按需从原片取帧。
    }

    // 粗选试用版保留目录中的全部跟踪候选，切换时不覆盖工程参数。
    if (key == QStringLiteral("model") && node.typeId == QStringLiteral("select")) {
        auto *combo = new OptionSelect(card->parentWidget());
        const QString current = value.toString(def.defaultValue.toString());
        bool missing = false;
        for (const auto &entry : m_models) {
            const auto m = entry.toObject();
            bool inSelect = m.value(QStringLiteral("module")).toString()
                == QStringLiteral("sam2");
            for (const QJsonValue &n :
                 m.value(QStringLiteral("nodes")).toArray())
                inSelect = inSelect || n.toString() == QStringLiteral("select");
            if (!inSelect)
                continue;
            const auto id = m.value(QStringLiteral("id")).toString();
            const bool supported = m.value(QStringLiteral("supported")).toBool();
            const bool installed = m.value(QStringLiteral("installed")).toBool();
            const auto state = !supported ? QStringLiteral("未接入")
                : !installed ? QStringLiteral("缺权重") : QStringLiteral("已有权重");
            combo->addItem(m.value(QStringLiteral("name")).toString() + QStringLiteral(" · ") + state, id);
            combo->setItemData(combo->count() - 1, m.value(QStringLiteral("remark")).toString(), Qt::ToolTipRole);
            if (id == current)
                missing = supported && !installed;
        }
        if (combo->findData(current) < 0)
            combo->addItem(current + QStringLiteral(" · 状态未知"), current);
        combo->setCurrentIndex(combo->findData(current));
        PageShared::makeFullWidthRow(card, def.label, combo, tooltip);
        if (missing) {
            ActionButton *button = nullptr;
            auto *hint = PageShared::makeModelHint(card->parentWidget(), &button);
            connect(button, &ActionButton::clicked, this, &NodeParamPanel::openModelManagerRequested);
            card->addWidget(hint);
            hint->show();
        }
        connect(combo, &QComboBox::currentIndexChanged, this, [this, combo, nodeId, key](int index) {
            if (index < 0 || nodeId != m_nodeId)
                return;
            applyParamTo(nodeId, key, combo->itemData(index).toString());
            QMetaObject::invokeMethod(this, &NodeParamPanel::refresh, Qt::QueuedConnection);
        });
        if (supportsTextPrompt(node.params)) {
            auto *edit = new TextInput(card->parentWidget());
            edit->setObjectName("selection-text-prompt");
            edit->setMaxLength(256);
            edit->setPlaceholderText(tr("可选，例 person（人）"));
            PageShared::makeFullWidthRow(card, tr("当前帧文字提示"), edit,
                tr("输入英文描述后回车，选中当前帧匹配的目标。可配合点、框修正。清空后回车移除文字。"));
            m_promptEdit = edit;
            setPromptFrame(m_promptFrame);
            connect(edit, &QLineEdit::editingFinished, this, [this, edit, nodeId] {
                const auto *current = m_model->node(nodeId);
                if (m_building || m_locked || m_promptEdit != edit || !current || m_nodeId != nodeId
                    || m_promptFrame < 0 || !supportsTextPrompt(current->params)) return;
                const QString text = edit->text().trimmed();
                edit->setText(text);
                auto prompts = promptsOf(current->params);
                const int index = promptIndex(prompts, m_promptFrame, current->params, !text.isEmpty());
                if (index < 0 || prompts[index].text == text) return;
                prompts[index].text = text;
                const auto saved = promptsToJson(prompts);
                m_model->beginUndoGroup();
                if (prompts.size() == 1 && !saved.isEmpty())
                    m_model->setParam(nodeId, "reference_frame", m_promptFrame);
                m_model->setParam(nodeId, "frame_idx", m_promptFrame);
                m_model->setParam(nodeId, "prompts", saved);
                for (const auto *legacy : {"points", "labels", "box"})
                    m_model->setParam(nodeId, legacy, QJsonValue());
                if (saved.isEmpty()) m_model->setNodeOutputs(nodeId, {});
                m_model->endUndoGroup();
                emit paramEdited(nodeId);
                emit paramEditedKey(nodeId, "prompts");
                QMetaObject::invokeMethod(this, &NodeParamPanel::refresh, Qt::QueuedConnection);
            });
        }
        return combo;
    }
    if (key == QStringLiteral("model")
        && node.typeId == QStringLiteral("rotoBrush")) {
        // Roto 主模型三选一（SAM2.1 / SAM3.1 / MatAnyone）：没装的也列出来
        // 标清状态，不藏功能；当前选中的没装时给打开模型管理的入口。
        auto *combo = new OptionSelect(card->parentWidget());
        const QString rawCurrent = value.toString(def.defaultValue.toString());
        const QString current =
            (rawCurrent == QStringLiteral("sam2.1") || rawCurrent == QStringLiteral("sam2"))
                ? QStringLiteral("sam2.1_hiera_base_plus")
            : (rawCurrent == QStringLiteral("sam3") || rawCurrent == QStringLiteral("sam3.1"))
                ? QStringLiteral("sam3.1")
            : (rawCurrent == QStringLiteral("matanyone") || rawCurrent == QStringLiteral("matanyone2"))
                ? QStringLiteral("matanyone2") : rawCurrent;
        const QVector<QPair<QString, QString>> options = {
            {QStringLiteral("sam2.1_hiera_base_plus"),
             QStringLiteral("SAM2.1（sam2.1_hiera_base_plus）")},
            {QStringLiteral("sam3.1"), QStringLiteral("SAM3.1（sam3.1）")},
            {QStringLiteral("matanyone2"), QStringLiteral("MatAnyone（matanyone2）")}};
        bool missing = false;
        for (const auto &entry : options) {
            QString state = QStringLiteral("未找到");
            for (const auto &item : m_models) {
                const auto m = item.toObject();
                if (m.value(QStringLiteral("id")).toString() != entry.first)
                    continue;
                const bool supported = m.value(QStringLiteral("supported")).toBool(true);
                const bool installed = m.value(QStringLiteral("installed")).toBool(false);
                state = !supported ? QStringLiteral("未接入")
                    : installed ? QStringLiteral("已有权重") : QStringLiteral("缺权重");
                combo->setItemData(combo->count(), m.value(QStringLiteral("remark")).toString(),
                                   Qt::ToolTipRole);
                break;
            }
            combo->addItem(entry.second + QStringLiteral(" · ") + state, entry.first);
            if (entry.first == current && state != QStringLiteral("已有权重"))
                missing = true;
        }
        if (combo->findData(current) < 0) {
            combo->addItem(current + QStringLiteral(" · 状态未知"), current);
            missing = true;
        }
        combo->setCurrentIndex(combo->findData(current));
        PageShared::makeFullWidthRow(card, def.label, combo, tooltip);
        ActionButton *hintButton = nullptr;
        QWidget *hint = PageShared::makeModelHint(card->parentWidget(), &hintButton);
        connect(hintButton, &ActionButton::clicked, this,
                &NodeParamPanel::openModelManagerRequested);
        hint->setVisible(missing);
        card->addWidget(hint);
        connect(combo, &QComboBox::currentIndexChanged, this,
                [this, combo, nodeId, key](int index) {
                    if (index < 0 || nodeId != m_nodeId)
                        return;
                    applyParamTo(nodeId, key, combo->itemData(index).toString());
                });
        return combo;
    }
    const QString modelModule = modelModuleFor(node.typeId, key);
    if ((key == QStringLiteral("model")
         || (node.typeId == QStringLiteral("rotoBrush")
             && key == QStringLiteral("refine_model")))
        && !modelModule.isEmpty()) {
        auto *combo = new OptionSelect(card->parentWidget());
        const QString current = value.toString();
        const int installed = PageShared::fillInstalledModels(
            combo, m_models, modelModule, current,
            key == QStringLiteral("refine_model")
                ? QStringLiteral("rotoBrush") : node.typeId);
        ActionButton *hintButton = nullptr;
        QWidget *hint =
            PageShared::makeModelHint(card->parentWidget(), &hintButton);
        connect(hintButton, &ActionButton::clicked, this,
                &NodeParamPanel::openModelManagerRequested);
        hint->setVisible(installed == 0);
        PageShared::makeFullWidthRow(card, def.label, combo, tooltip);
        card->addWidget(hint);
        if (installed > 0 && combo->findData(current) < 0) {
            combo->setCurrentIndex(-1);
            card->addWidget(PageShared::makeHintLabel(
                QStringLiteral("当前参数里的模型还没下载：去模型管理"
                               "下载，或在上面选一个已下载的。"),
                card->parentWidget()));
        }
        connect(combo, &QComboBox::currentIndexChanged, this,
                [this, combo, key, nodeId](int index) {
                    if (index < 0)
                        return;
                    applyParam(key, combo->itemData(index).toString());
                    // 精修切模型可能联动外扩默认值，面板要刷新
                    // 滑条才看得见新值（手动值不覆盖的逻辑在
                    // GraphModel::setParam）。
                    const auto *node = m_model->node(nodeId);
                    if (node && node->typeId == QStringLiteral("refine")
                        && key == QStringLiteral("model"))
                        QMetaObject::invokeMethod(
                            this, [this] { rebuild(); },
                            Qt::QueuedConnection);
                });
        control = combo;
    } else if (def.type == ParamType::Bool) {
        auto *sw = new PageShared::Switch(card->parentWidget());
        sw->setChecked(value.toBool(def.defaultValue.toBool()));
        card->addLayout(PageShared::switchRow(def.label, sw, tooltip));
        connect(sw, &PageShared::Switch::toggled, this,
                [this, key](bool checked) {
                    applyParam(key, checked);
                    if (key == QStringLiteral("lock_xy"))
                        QMetaObject::invokeMethod(
                            this, [this] { rebuild(); },
                            Qt::QueuedConnection);
                });
        control = sw;
    } else if (def.type == ParamType::Enum) {
        auto *combo = new OptionSelect(card->parentWidget());
        for (const auto &option : def.options) {
            QString label = option.second;
            // CorridorKey 自动档显示具体值（桥解析，与运行同源）：
            // 只换 auto 项文案，手动项原样；还没查到时保持
            // 「自动（按显存选，默认）」不编数字。
            if (node.typeId == QStringLiteral("corridorkey")
                && (key == QStringLiteral("time_awareness")
                    || key == QStringLiteral("low_gpu_memory"))
                && option.first == QStringLiteral("auto")
                && m_ckAutoNodeId == node.id) {
                const QString resolved = m_ckAutoInfo.value(
                    key == QStringLiteral("time_awareness")
                        ? QStringLiteral("time_label")
                        : QStringLiteral("low_label")).toString();
                if (!resolved.isEmpty())
                    label = resolved;
            }
            combo->addItem(label, option.first);
        }
        const int index = combo->findData(value.toString());
        // 非法枚举值（工程手改/旧版本）显示为空（-1），不
        // 假装是第一项；用户选一项就改回合法值。
        combo->setCurrentIndex(index);
        PageShared::makeFullWidthRow(card, def.label, combo, tooltip);
        if (index < 0 && !value.toString().isEmpty())
            card->addWidget(PageShared::makeHintLabel(
                QStringLiteral("当前值「%1」不在可选列表里，"
                               "在上面选一项改回来。")
                    .arg(value.toString()),
                card->parentWidget()));
        connect(combo, &QComboBox::currentIndexChanged, this,
                [this, combo, key, nodeId](int idx) {
                    if (idx < 0)
                        return;
                    const QString chosen = combo->itemData(idx).toString();
                    // 抠像预设：套成具体参数（和桥 common.PRESETS
                    // 一致），套完每项还能再单改。预设里的导出
                    // 部分套到下游导出节点（没有下游就套图里全部
                    // 导出节点）；存档预设只有导出部分，以前是
                    // 空操作，现在真套并说明。
                    if (key == QStringLiteral("preset")) {
                        m_model->beginUndoGroup();
                        applyParam(key, chosen);
                        QVector<QPair<QString, QJsonValue>> matteParams;
                        QVector<QPair<QString, QJsonValue>> exportParams;
                        if (chosen == QStringLiteral("1080p_fast")) {
                            matteParams = {
                                {QStringLiteral("max_size"), 720},
                                {QStringLiteral("warmup"), 5}};
                            exportParams = {
                                {QStringLiteral("format"),
                                 QStringLiteral("png_sequence")}};
                        } else if (chosen
                                   == QStringLiteral("1080p_quality")) {
                            matteParams = {
                                {QStringLiteral("max_size"), 1080},
                                {QStringLiteral("warmup"), 10}};
                            exportParams = {
                                {QStringLiteral("format"),
                                 QStringLiteral("png_sequence")}};
                        } else if (chosen == QStringLiteral("4k_proxy")) {
                            matteParams = {
                                {QStringLiteral("max_size"), 1280},
                                {QStringLiteral("warmup"), 10}};
                            exportParams = {
                                {QStringLiteral("format"),
                                 QStringLiteral("exr_sequence")},
                                {QStringLiteral("exr_compression"),
                                 QStringLiteral("ZIP")}};
                        } else if (chosen == QStringLiteral("archive")) {
                            exportParams = {
                                {QStringLiteral("format"),
                                 QStringLiteral("exr_sequence")},
                                {QStringLiteral("exr_bit_depth"),
                                 QStringLiteral("16f")},
                                {QStringLiteral("exr_compression"),
                                 QStringLiteral("PIZ")}};
                        }
                        for (const auto &param : matteParams)
                            applyParam(param.first, param.second);
                        QStringList exportIds;
                        for (const QString &down :
                             m_model->allDownstream(nodeId)) {
                            const NodeInstance *downNode =
                                m_model->node(down);
                            if (downNode
                                && downNode->typeId
                                       == QStringLiteral("export"))
                                exportIds.append(down);
                        }
                        if (exportIds.isEmpty())
                            for (const NodeInstance &candidate :
                                 m_model->nodes())
                                if (candidate.typeId
                                    == QStringLiteral("export"))
                                    exportIds.append(candidate.id);
                        for (const QString &exportId : exportIds)
                            for (const auto &param : exportParams)
                                applyParamTo(exportId, param.first,
                                             param.second);
                        m_model->endUndoGroup();
                        if (!exportParams.isEmpty())
                            emit statusMessage(
                                exportIds.isEmpty()
                                    ? QStringLiteral(
                                          "预设已套抠像参数；图里没有"
                                          "导出节点，导出部分没地方套，"
                                          "加个导出节点再选一次预设。")
                                    : QStringLiteral(
                                          "预设已套好：抠像参数在这里，"
                                          "导出格式已套到导出节点"
                                          "（选中导出节点能看/能改）。"),
                                exportIds.isEmpty());
                        if (m_nodeId == nodeId)
                            rebuild();
                    } else {
                        applyParam(key, chosen);
                    }
                });
        control = combo;
    } else if (def.type == ParamType::Int
               && def.maxValue - def.minValue <= 10000) {
        ScaleSlider *slider = nullptr;
        const bool isDepth = key == QStringLiteral("depth");
        const bool isMaxSize = key == QStringLiteral("max_size");
        int initial = int(std::round(clampedValue(def, value)));
        if (isDepth) // 位深只允许 8/16/32，显示先吸附
            initial = initial <= 12 ? 8 : (initial <= 24 ? 16 : 32);
        // 拖拽步长按范围放大：max_size 这种大范围一步 1
        // 要拖几千像素，按范围给 5/10 一步（Shift 还能精细）。
        const double range = def.maxValue - def.minValue;
        const int dragStep = isDepth ? 8
            : range >= 4000 ? 10 : range >= 1000 ? 5 : 1;
        card->addLayout(PageShared::makeSliderRow(
            def.label, int(def.minValue), int(def.maxValue),
            isDepth ? 8 : qMax(1, int(def.step)), initial, QString(),
            tooltip, &slider, nullptr,
            [isMaxSize](int v) {
                return isMaxSize && v == -1
                    ? QStringLiteral("不限")
                    : QString::number(v);
            },
            dragStep,
            [def, isDepth, isMaxSize](const QString &text, int *out) {
                const QString trimmed = text.trimmed();
                if (isMaxSize && trimmed == QStringLiteral("不限")) {
                    *out = -1;
                    return true;
                }
                bool ok = false;
                const double number = trimmed.toDouble(&ok);
                if (!ok || !std::isfinite(number))
                    return false;
                // 先钳 double 再转 int：大数钳到上限，
                // 不溢出成最小值；科学计数 toDouble 支持。
                int parsed = int(std::round(
                    qBound(def.minValue, number, def.maxValue)));
                if (isDepth)
                    parsed = parsed <= 12 ? 8
                        : (parsed <= 24 ? 16 : 32);
                *out = parsed;
                return true;
            },
            [this](const QString &message) {
                emit statusMessage(message, true);
            }));
        connect(slider, &QSlider::valueChanged, this,
                [this, key, slider, isDepth](int v) {
                    if (isDepth) {
                        const int snapped =
                            v <= 12 ? 8 : (v <= 24 ? 16 : 32);
                        if (snapped != v) {
                            const QSignalBlocker blocker(slider);
                            slider->setValue(snapped);
                        }
                        v = snapped;
                    }
                    applyParam(key, v);
                });
        control = slider;
    } else if (def.type == ParamType::Int) {
        auto *spin = new NumberInput(card->parentWidget());
        // 和参数名同一行的数值框（打点帧/目标编号这类大范围整数）：
        // 框高 = 字体行高 + 上下各 3px（CC 2026-12-16 定），字号不变；
        // 以前吃 actionHeight=32px，行高 16px 上下各空 8px，比参数名那行松一圈。
        spin->setTextInsetMetrics(3);
        spin->setRange(int(def.minValue), int(def.maxValue));
        spin->setValue(int(std::round(clampedValue(def, value))));
        // 特殊值文本只给 min==-1 的参数（-1=不限/到结尾）；
        // 合成偏移 min=-100000 以前也显示"不限/到结尾"，错。
        // 文案取短的，窄面板不裁切。
        if (def.minValue == -1)
            spin->setSpecialValueText(
                key == QStringLiteral("out_frame")
                        || key == QStringLiteral("trim_out")
                        || key == QStringLiteral("global_out")
                    ? QStringLiteral("到结尾")
                    : QStringLiteral("不限"));
        card->addLayout(
            PageShared::labeledRow(def.label, spin, tooltip));
        // 大范围整数框同样 Blender 式拖拽：按住数字左右拖，
        // Shift 慢调、Ctrl 吸附到 10 的倍数、Esc 取消；
        // 单击照常打字。没接通置灰时拖拽自动拦下。
        PageShared::NumberDragSpec drag;
        drag.value = [spin] { return spin->value(); };
        drag.setValue = [spin](int v) { spin->setValue(v); };
        drag.minimum = int(def.minValue);
        drag.maximum = int(def.maxValue);
        drag.baseStep = 1;
        PageShared::installNumberDrag(spin, drag);
        connect(spin, &QSpinBox::valueChanged, this,
                [this, key](int v) { applyParam(key, v); });
        control = spin;
    } else if (def.type == ParamType::Double) {
        const double step = def.step > 0 ? def.step : 0.01;
        const int scale = qBound(1, int(std::round(1.0 / step)), 100000);
        ScaleSlider *slider = nullptr;
        const int decimals = step >= 1 ? 0
            : (step >= 0.1 ? 1
               : (step >= 0.01 ? 2 : (step >= 0.001 ? 3 : 5)));
        // 滑杆范围可小于参数范围（Amount：滑杆 ±0.01，手动 ±1）：
        // 实际值在滑杆外时滑杆停在端点、数值标签显示实际值，
        // 手动输入越界值直接写参数（见下面 parse 与 valueChanged）。
        const bool narrowSlider = def.sliderMax > def.sliderMin;
        const double sliderLo = narrowSlider ? def.sliderMin : def.minValue;
        const double sliderHi = narrowSlider ? def.sliderMax : def.maxValue;
        auto actual = std::make_shared<double>(
            clampedValue(def, value));
        auto suppress = std::make_shared<bool>(false);
        card->addLayout(PageShared::makeSliderRow(
            def.label, int(std::round(sliderLo * scale)),
            int(std::round(sliderHi * scale)), 1,
            int(std::round(qBound(sliderLo, *actual, sliderHi) * scale)),
            QString(), tooltip, &slider, nullptr,
            [scale, decimals, actual, sliderLo, sliderHi](int v) {
                const double shown =
                    (*actual < sliderLo || *actual > sliderHi)
                        && v == int(std::round(
                               qBound(sliderLo, *actual, sliderHi) * scale))
                    ? *actual
                    : v / double(scale);
                return QString::number(shown, 'f', decimals);
            },
            // 拖拽步长按显示位数：显示 25.00 时普通拖一步
            // 0.01、Shift 精细到内部最小单位 0.001、Ctrl
            // 吸附 0.1（位数增减，Blender 习惯）。
            qMax(1, int(std::pow(10.0,
                                 std::log10(double(scale)) - decimals))),
            [this, def, key, scale, actual, suppress,
             sliderLo, sliderHi](const QString &text, int *out) {
                bool ok = false;
                const double number = text.trimmed().toDouble(&ok);
                // nan/inf/大数：拒绝或先钳 double 再转 int，
                // 不溢出成最小值；科学计数 toDouble 支持。
                if (!ok || !std::isfinite(number))
                    return false;
                const double clamped =
                    qBound(def.minValue, number, def.maxValue);
                *actual = clamped;
                if (clamped < sliderLo || clamped > sliderHi) {
                    // 手动输入越过滑杆范围：直接写参数，滑杆停端点；
                    // suppress 防滑杆移到端点的 valueChanged 把
                    // 刚写的值覆盖回端点值。
                    *suppress = true;
                    applyParam(key, clamped);
                }
                *out = int(std::round(
                    qBound(sliderLo, clamped, sliderHi) * scale));
                return true;
            },
            [this](const QString &message) {
                emit statusMessage(message, true);
            }));
        connect(slider, &QSlider::valueChanged, this,
                [this, key, scale, actual, suppress](int v) {
                    if (*suppress) {
                        *suppress = false;
                        return;
                    }
                    *actual = v / double(scale);
                    applyParam(key, *actual);
                });
        control = slider;
    } else if (def.type == ParamType::Path) {
        auto *edit = new TextInput(card->parentWidget());
        edit->setText(value.toString());
        edit->setPlaceholderText(
            key == QStringLiteral("out_dir")
                ? QStringLiteral("留空 = 节点自己的输出目录")
                : key == QStringLiteral("data_dir")
                    ? QStringLiteral("留空 = 节点输出目录/copycat/节点名")
                    : (key == QStringLiteral("model_file")
                       || key == QStringLiteral("checkpoint_file"))
                        ? QStringLiteral(
                              "把 .mbcat 或样本训练节点拖到这里，"
                              "或点下面按钮选文件")
                        : QStringLiteral("点下面按钮选文件"));
        if (key == QStringLiteral("model_file")
            || key == QStringLiteral("checkpoint_file")) {
            // 模型路径拖拽（Hashimoto 2026-12-19）：.mbcat
            // 拖进路径框自动填并走 applyParam 重算单帧；
            // 非 .mbcat 明确提示、不乱填。
            edit->acceptLocalFileDrops(
                [this, edit, key, id = m_nodeId](
                    const QString &path) {
                    if (m_locked || id != m_nodeId)
                        return;
                    if (!path.endsWith(QStringLiteral(".mbcat"),
                                       Qt::CaseInsensitive)) {
                        emit statusMessage(
                            QStringLiteral(
                                "拖进来的不是 .mbcat 模型文件：%1。"
                                "模型路径没改。")
                                .arg(path),
                            true);
                        return;
                    }
                    edit->setText(path);
                    applyParam(key, path);
                    emit statusMessage(
                        QStringLiteral("模型文件已填入：%1")
                            .arg(path),
                        false);
                });
        }
        if (key == QStringLiteral("model_file")
            && node.typeId == QStringLiteral("copycatInference")) {
            // 登记落点：拖样本训练节点到这个路径框松手，
            // 自动填该训练节点训好的 latest 模型。
            m_modelFileEdit = edit;
            m_modelFileNodeId = node.id;
        }
        PageShared::makeFullWidthRow(card, def.label, edit, tooltip);
        auto *row = new QHBoxLayout();
        row->setSpacing(6);
        auto addPick = [this, edit, key, row, card](
                           const QString &label, bool directory) {
            auto *action = new QAction(label, card->parentWidget());
            auto *button =
                new ActionButton(action, QString(), 0, card->parentWidget(),
                                 ActionButton::Appearance::Outline);
            connect(button, &ActionButton::clicked, this,
                    [this, edit, key, directory] {
                        AppDialog::selectPaths(edit,
                            directory ? AppDialog::FileSelection::Directory
                                      : AppDialog::FileSelection::OpenFile,
                            directory ? QStringLiteral("选择文件夹") : QStringLiteral("选择文件"),
                            edit->text(), {}, [this, edit, key, id=m_nodeId](QStringList paths) {
                            if (m_locked || id != m_nodeId) return;
                            const auto chosen = paths.first();
                            edit->setText(chosen);
                            applyParam(key, chosen);
                        });
                    });
            row->addWidget(button);
        };
        if (key == QStringLiteral("path")) {
            addPick(QStringLiteral("选视频或图片"), false);
            addPick(QStringLiteral("选序列文件夹"), true);
        } else if (key == QStringLiteral("out_dir")) {
            addPick(QStringLiteral("选导出目录"), true);
        } else if (key == QStringLiteral("data_dir")) {
            addPick(QStringLiteral("选数据目录"), true);
            // 打开模型路径（Hashimoto 2026-12-19）：选数据
            // 目录右边，在资源管理器打开该训练节点的数据
            // 目录（模型所在文件夹）；目录不存在时工作区
            // 先创建再打开，创建失败给中文提示，不点了
            // 没反应。带路径框当前文字，手填没失焦也算。
            auto *openAction = new QAction(
                QStringLiteral("打开模型路径"), card->parentWidget());
            auto *openButton = new ActionButton(
                openAction, QString(), 0, card->parentWidget(),
                ActionButton::Appearance::Outline);
            openButton->setToolTip(QStringLiteral(
                "在资源管理器打开这个训练节点的数据目录"
                "（模型 .mbcat 所在文件夹）。目录还不存在"
                "会先创建再打开。"));
            connect(openButton, &ActionButton::clicked, this,
                    [this, edit, id = m_nodeId] {
                        if (m_locked || id != m_nodeId)
                            return;
                        emit copycatOpenDataDirRequested(
                            id, edit->text().trimmed());
                    });
            row->addWidget(openButton);
        } else if (key == QStringLiteral("model_file")
                   || key == QStringLiteral("checkpoint_file")) {
            addPick(QStringLiteral("选 .mbcat 模型文件"), false);
        } else {
            addPick(QStringLiteral("选文件"), false);
        }
        row->addStretch();
        card->addLayout(row);
        connect(edit, &QLineEdit::editingFinished, this,
                [this, edit, key] { applyParam(key, edit->text()); });
        control = edit;
    } else if (def.type == ParamType::Json) {
        // 打点/框选在查看器上操作，这里只显示当前值；自定义原色
        // 允许手填 JSON（填错中文提示，不存坏值）。
        if (key == QStringLiteral("strokes")
            && node.typeId == QStringLiteral("rotoBrush")) {
            auto *box = new QWidget(card->parentWidget());
            auto *boxLayout = new QVBoxLayout(box);
            boxLayout->setContentsMargins(0, 0, 0, 0);
            boxLayout->setSpacing(4);
            const QJsonArray strokes = value.toArray();
            if (strokes.isEmpty()) {
                boxLayout->addWidget(PageShared::makeHintLabel(
                    QStringLiteral("还没有笔触：选前景笔在画面上左键画一笔，"
                                   "松手立即出当前帧分割预览；Alt+左键画背景笔。"),
                    box));
            } else {
                for (int i = 0; i < strokes.size(); ++i) {
                    const QJsonObject s = strokes.at(i).toObject();
                    const QString id = s.value(QStringLiteral("id")).toString();
                    const QString kind = s.value(QStringLiteral("kind")).toString();
                    const QString kindText = kind == QStringLiteral("fg") ? QStringLiteral("前景")
                        : kind == QStringLiteral("bg") ? QStringLiteral("背景")
                        : kind == QStringLiteral("refine_erase")
                            ? QStringLiteral("精修擦除")
                            : QStringLiteral("精修");
                    const int frame = s.value(QStringLiteral("frame")).toInt();
                    const int radius = s.value(QStringLiteral("radius")).toInt(24);
                    const int pointCount = s.value(QStringLiteral("points")).toArray().size();
                    const bool selected = nodeId == m_nodeId && id == m_rotoSelectedStroke;
                    const QString label = QStringLiteral(
                        "%1. 第 %2 帧 · %3笔 · 半径 %4 · %5 点")
                        .arg(i + 1).arg(frame).arg(kindText).arg(radius).arg(pointCount);
                    auto *row = new QHBoxLayout();
                    row->setSpacing(4);
                    auto *pickAction = new QAction(label, box);
                    auto *pick = new ActionButton(pickAction, QString(), 0, box,
                        selected ? ActionButton::Appearance::Primary
                                 : ActionButton::Appearance::Outline);
                    pick->setToolTip(QStringLiteral(
                        "选中这一笔：查看器高亮并跳到第 %1 帧。").arg(frame));
                    connect(pick, &ActionButton::clicked, this, [this, nodeId, id] {
                        if (m_building)
                            return;
                        m_rotoSelectedStroke = id;
                        emit rotoStrokeSelected(nodeId, id);
                        QMetaObject::invokeMethod(this, &NodeParamPanel::refresh, Qt::QueuedConnection);
                    });
                    row->addWidget(pick, 1);
                    auto *delAction = new QAction(QStringLiteral("删除"), box);
                    delAction->setToolTip(QStringLiteral("删除这一笔笔触（可撤销）。"));
                    auto *del = new ActionButton(delAction, QStringLiteral("trash"), 0, box,
                                                 ActionButton::Appearance::Outline);
                    connect(del, &ActionButton::clicked, this, [this, nodeId, id, kindText] {
                        if (m_building || m_locked)
                            return;
                        const auto *cur = m_model->node(nodeId);
                        if (!cur)
                            return;
                        QJsonArray arr = cur->params.value(QStringLiteral("strokes")).toArray();
                        const int oldBase = cur->params.value(QStringLiteral("base_frame")).toInt(-1);
                        int found = -1;
                        int removedFrame = 0;
                        for (int k = 0; k < arr.size(); ++k) {
                            const QJsonObject o = arr.at(k).toObject();
                            if (o.value(QStringLiteral("id")).toString() != id)
                                continue;
                            found = k;
                            removedFrame = o.value(QStringLiteral("frame")).toInt();
                            break;
                        }
                        if (found < 0)
                            return;
                        arr.removeAt(found);
                        m_model->beginUndoGroup();
                        m_model->setParam(nodeId, QStringLiteral("strokes"), arr);
                        int firstAnchor = -1;
                        bool baseHasStroke = false;
                        for (const QJsonValue &v : arr) {
                            const QJsonObject o = v.toObject();
                            const QString k = o.value(QStringLiteral("kind")).toString();
                            if (k != QStringLiteral("fg") && k != QStringLiteral("bg"))
                                continue;
                            if (firstAnchor < 0)
                                firstAnchor = o.value(QStringLiteral("frame")).toInt();
                            if (oldBase >= 0
                                && o.value(QStringLiteral("frame")).toInt() == oldBase)
                                baseHasStroke = true;
                        }
                        if (!baseHasStroke)
                            m_model->setParam(nodeId, QStringLiteral("base_frame"), firstAnchor);
                        m_model->endUndoGroup();
                        if (m_rotoSelectedStroke == id)
                            m_rotoSelectedStroke.clear();
                        emit paramEdited(nodeId);
                        emit paramEditedKey(nodeId, QStringLiteral("strokes"));
                        emit statusMessage(QStringLiteral(
                            "已删除第 %1 笔（%2笔，第 %3 帧）。Ctrl+Z 可撤销。")
                            .arg(found + 1).arg(kindText).arg(removedFrame), false);
                        QMetaObject::invokeMethod(this, &NodeParamPanel::refresh, Qt::QueuedConnection);
                    });
                    row->addWidget(del);
                    boxLayout->addLayout(row);
                }
                auto *undoAction = new QAction(QStringLiteral("撤销上一笔"), box);
                undoAction->setToolTip(QStringLiteral(
                    "撤销上一步改图（Ctrl+Z）：删除的笔触和改过的参数都还原。"));
                auto *undoButton = new ActionButton(undoAction, QStringLiteral("undo-2"), 0,
                                                    box, ActionButton::Appearance::Plain);
                connect(undoButton, &ActionButton::clicked, this, [this, nodeId] {
                    emit rotoStrokeUndoRequested(nodeId);
                });
                boxLayout->addWidget(undoButton, 0, Qt::AlignLeft);
            }
            PageShared::makeFullWidthRow(card, def.label, box, tooltip);
            return box;
        }
        if (key == QStringLiteral("sample_frames")) {
            // 样本帧列表：跳转/删除在这里，标记在下方特殊卡片
            // （要读时间线当前帧，面板发信号给工作区）。
            auto *box = new QWidget(card->parentWidget());
            auto *boxLayout = new QVBoxLayout(box);
            boxLayout->setContentsMargins(0, 0, 0, 0);
            boxLayout->setSpacing(4);
            const QJsonArray frames = value.toArray();
            if (frames.isEmpty()) {
                boxLayout->addWidget(PageShared::makeHintLabel(
                    QStringLiteral("还没标记样本帧：导入稀疏 alpha"
                                   "（只有几帧）接 Ground Truth 后"
                                   "会自动按实际帧号标记，直接点"
                                   "开始训练；连续 alpha 才需手动"
                                   "标记代表帧。至少 2 帧，建议 6 帧。"),
                    box));
            } else {
                for (const QJsonValue &entry : frames) {
                    const int frame = entry.toInt();
                    auto *row = new QHBoxLayout();
                    row->setSpacing(4);
                    auto *jumpAction = new QAction(
                        QStringLiteral("第 %1 帧（样本）").arg(frame), box);
                    auto *jump = new ActionButton(
                        jumpAction, QString(), 0, box,
                        ActionButton::Appearance::Outline);
                    jump->setToolTip(QStringLiteral(
                        "跳到第 %1 帧看这帧样本。").arg(frame));
                    connect(jump, &ActionButton::clicked, this,
                            [this, nodeId, frame] {
                                emit copycatJumpSampleRequested(nodeId, frame);
                            });
                    row->addWidget(jump, 1);
                    auto *delAction = new QAction(QStringLiteral("删除"), box);
                    delAction->setToolTip(QStringLiteral(
                        "取消第 %1 帧的样本标记（可撤销）。").arg(frame));
                    auto *del = new ActionButton(
                        delAction, QStringLiteral("trash"), 0, box,
                        ActionButton::Appearance::Outline);
                    connect(del, &ActionButton::clicked, this,
                            [this, nodeId, frame] {
                                if (m_building || m_locked)
                                    return;
                                const auto *cur = m_model->node(nodeId);
                                if (!cur)
                                    return;
                                QJsonArray arr = cur->params
                                    .value(QStringLiteral("sample_frames"))
                                    .toArray();
                                QJsonArray kept;
                                for (const QJsonValue &v : arr)
                                    if (v.toInt() != frame)
                                        kept.append(v);
                                m_model->setParam(
                                    nodeId,
                                    QStringLiteral("sample_frames"), kept);
                                emit paramEdited(nodeId);
                                emit paramEditedKey(
                                    nodeId,
                                    QStringLiteral("sample_frames"));
                                emit statusMessage(
                                    QStringLiteral("已取消第 %1 帧的"
                                                   "样本标记。").arg(frame),
                                    false);
                                QMetaObject::invokeMethod(
                                    this, &NodeParamPanel::refresh,
                                    Qt::QueuedConnection);
                            });
                    row->addWidget(del);
                    boxLayout->addLayout(row);
                }
            }
            PageShared::makeFullWidthRow(card, def.label, box, tooltip);
            return box;
        }
        if (key == QStringLiteral("points")
            || key == QStringLiteral("sample_colors")) {
            auto *edit = new TextInput(card->parentWidget());
            edit->setText(QString::fromUtf8(QJsonDocument(value.toArray())
                               .toJson(QJsonDocument::Compact)));
            edit->setPlaceholderText(key == QStringLiteral("points")
                ? QStringLiteral("[[x1,y1],[x2,y2],[x3,y3]]")
                : QStringLiteral("[[R,G,B]]"));
            PageShared::makeFullWidthRow(card, def.label, edit, tooltip);
            connect(edit, &QLineEdit::editingFinished, this,
                    [this, edit, key] {
                        QJsonParseError parseError;
                        const auto doc = QJsonDocument::fromJson(
                            edit->text().toUtf8(), &parseError);
                        if (parseError.error != QJsonParseError::NoError
                            || !doc.isArray()) {
                            emit statusMessage(
                                QStringLiteral("%1 必须是 JSON 数组，内容未保存。")
                                    .arg(key), true);
                            return;
                        }
                        applyParam(key, doc.array());
                    });
            control = edit;
        } else if (key == QStringLiteral("custom_primaries")) {
            auto *edit = new TextInput(card->parentWidget());
            edit->setText(primariesText(value));
            edit->setPlaceholderText(QStringLiteral(
                "留空不用；[红x,红y,…] 见提示"));
            PageShared::makeFullWidthRow(card, def.label, edit, tooltip);
            connect(edit, &QLineEdit::editingFinished, this,
                    [this, edit, key] {
                        const QString text = edit->text().trimmed();
                        if (text.isEmpty()) {
                            applyParam(key, QJsonValue());
                            return;
                        }
                        QJsonArray numbers;
                        if (!parsePrimaries(text, &numbers)) {
                            emit statusMessage(
                                QStringLiteral(
                                    "自定义原色填错了：要 8 个数，"
                                    "[红x,红y,绿x,绿y,蓝x,蓝y,白x,白y]，"
                                    "如 [0.64,0.33,0.30,0.60,0.15,"
                                    "0.06,0.3127,0.329]；也接受 "
                                    "{\"red\":[x,y],\"green\":[x,y],"
                                    "\"blue\":[x,y],\"white\":[x,y]}。"
                                    "没保存。"),
                                true);
                            return;
                        }
                        // 归一成 8 数数组存（桥只认这个口径），
                        // 框里也回写数组显示，三处口径一致。
                        applyParam(key, numbers);
                        edit->setText(primariesText(numbers));
                    });
            control = edit;
        } else {
            QString summary;
            if (key == QStringLiteral("prompts")) {
                const QVector<PromptFrame> prompts = activePrompts(node.params);
                if (prompts.isEmpty()) {
                    summary = QStringLiteral(
                        "还没打点：选中这个节点，在查看器上点要抠的人"
                        "（右键打背景点）或拖一个框，当前帧立刻出预览。");
                } else {
                    QStringList parts;
                    int foreground = 0;
                    for (const PromptFrame &entry : prompts) {
                        foreground += entry.foregroundCount();
                        parts.append(
                            QStringLiteral("目标 %1 第 %2 帧 %3 点%4")
                                .arg(entry.objId)
                                .arg(entry.frame)
                                .arg(entry.points.size())
                                .arg(entry.box.size() == 4
                                         ? QStringLiteral(" + 框")
                                         : QString()) + (entry.text.isEmpty() ? QString() : tr(" + 文字")));
                    }
                    summary = QStringLiteral(
                                  "已标 %1 组：%2（共 %3 个前景点）。"
                                  "补点修正在别的帧接着点就行。")
                                  .arg(prompts.size())
                                  .arg(parts.join(QStringLiteral("、")))
                                  .arg(foreground);
                }
            } else {
                summary = tooltip;
            }
            auto *hint = PageShared::makeHintLabel(
                QStringLiteral("%1：%2").arg(def.label, summary),
                card->parentWidget());
            hint->setToolTip(tooltip);
            card->addWidget(hint);
            control = hint;
        }
    } else { // String
        auto *edit = new TextInput(card->parentWidget());
        edit->setText(value.toString(def.defaultValue.toString()));
        PageShared::makeFullWidthRow(card, def.label, edit, tooltip);
        connect(edit, &QLineEdit::editingFinished, this,
                [this, edit, key] { applyParam(key, edit->text()); });
        control = edit;
    }
    if (control && notWired)
        control->setEnabled(false);
    return control;
}

} // namespace mattebox::nodes

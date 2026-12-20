// 样本训练/样本推理参数卡片（Nuke CopyCat/Inference 式）：
// 样本与训练动作、Progress 的 Loss 曲线/runs、推理模型信息。
// 从 node_param_panel.cpp 拆出（单文件责任），面板重建时调用。

#include "node_param_panel.h"

#include "../controls/action_button.h"
#include "../pages/mattebox_page_utils.h"
#include "../pages/mattebox_param_card.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QJsonDocument>
#include <QVBoxLayout>
#include <cmath>

namespace mattebox::nodes {

void NodeParamPanel::buildCopycatCards(const NodeInstance &node,
                                       int tabIndex, QWidget *content,
                                       QVBoxLayout *layout)
{
    if (node.typeId == QStringLiteral("copycatTrain")
        || node.typeId == QStringLiteral("copycatInference")) {
        const bool train =
            node.typeId == QStringLiteral("copycatTrain");
        const QJsonObject copycat =
            node.outputs.value(QStringLiteral("copycat")).toObject();
        const QJsonObject gpu =
            m_copycatInfo.value(QStringLiteral("gpu")).toObject();
        const QString gpuName = gpu.value(QStringLiteral("name"))
            .toString(copycat.value(QStringLiteral("gpu")).toString(
                QStringLiteral("检测中…")));
        if (train && tabIndex == 0) {
            const QJsonArray samples = node.params
                .value(QStringLiteral("sample_frames")).toArray();
            const int epochs = node.params
                .value(QStringLiteral("epochs")).toInt(10000);
            const QString batchType = node.params
                .value(QStringLiteral("batch_size_type"))
                .toString(QStringLiteral("auto"));
            const int manualBatch = node.params
                .value(QStringLiteral("batch_size")).toInt(8);
            const QString batchText =
                batchType == QStringLiteral("manual")
                    ? QString::number(manualBatch)
                    : QStringLiteral("Auto（训练时按显存定）");
            const QString stepsText =
                batchType == QStringLiteral("manual")
                        && manualBatch > 0 && !samples.isEmpty()
                    ? QString::number(qMax(
                          1, int(std::round(double(epochs)
                                            * samples.size()
                                            / manualBatch))))
                    : QStringLiteral("批大小定下后算");
            const QString nodeId = node.id;
            QVBoxLayout *card = nullptr;
            auto *box = PageShared::makeParamCard(
                QStringLiteral("样本与训练"), content, &card);
            card->addWidget(PageShared::makeHintLabel(
                QStringLiteral(
                    "本地 GPU（Local GPU）：%1\n"
                    "通道（Channels）：RGB → Alpha（只学 alpha，"
                    "fg 直通，去溢色走现有链路）\n"
                    "样本对数：%2 对\n批大小（Batch Size）：%3\n"
                    "总步数（Total Steps）：%4\n"
                    "流程：接素材 + 导入稀疏 alpha 样本接 "
                    "Ground Truth（自动标记样本帧）→ 开始"
                    "训练 → 创建推理节点。手动标记只作可选"
                    "增删。")
                    .arg(gpuName).arg(samples.size())
                    .arg(batchText, stepsText),
                box));
            auto *markAction = new QAction(
                QStringLiteral("手动增删当前帧样本（可选）"), box);
            auto *mark = new ActionButton(
                markAction, QString(), 0, box,
                ActionButton::Appearance::Primary);
            mark->setToolTip(QStringLiteral(
                "可选调整：把时间线当前帧标记/取消为样本帧。"
                "稀疏 alpha 样本导入后已自动标记，不用逐帧"
                "手动选。"));
            connect(mark, &ActionButton::clicked, this, [this, nodeId] {
                if (!m_locked)
                    emit copycatMarkSampleRequested(nodeId);
            });
            card->addWidget(mark);
            auto *startAction = new QAction(
                QStringLiteral("开始训练（Start Training）"), box);
            auto *start = new ActionButton(
                startAction, QString(), 0, box,
                ActionButton::Appearance::Primary);
            start->setEnabled(samples.size() >= 2);
            if (samples.size() < 2)
                start->setToolTip(QStringLiteral(
                    "样本太少：导入稀疏 alpha 接 Ground Truth "
                    "会自动标记，至少 2 帧才能训练。"));
            connect(start, &ActionButton::clicked, this, [this, nodeId] {
                if (!m_locked)
                    emit copycatStartTrainingRequested(nodeId, false);
            });
            card->addWidget(start);
            const bool hasCheckpoint =
                !copycat.value(QStringLiteral("latest_model_file"))
                     .toString().isEmpty()
                || !m_copycatInfo.value(QStringLiteral("runs"))
                        .toArray().isEmpty();
            auto *resumeAction = new QAction(
                QStringLiteral("继续训练（Resume Training）"), box);
            auto *resume = new ActionButton(
                resumeAction, QString(), 0, box,
                ActionButton::Appearance::Outline);
            resume->setEnabled(hasCheckpoint && samples.size() >= 2);
            if (!hasCheckpoint)
                resume->setToolTip(QStringLiteral(
                    "还没有检查点：先开始训练一次，之后补样本帧"
                    "再继续训练。"));
            connect(resume, &ActionButton::clicked, this, [this, nodeId] {
                if (!m_locked)
                    emit copycatStartTrainingRequested(nodeId, true);
            });
            card->addWidget(resume);
            auto *createAction = new QAction(
                QStringLiteral("创建推理节点（Create Inference）"), box);
            auto *create = new ActionButton(
                createAction, QString(), 0, box,
                ActionButton::Appearance::Outline);
            create->setEnabled(hasCheckpoint);
            if (!hasCheckpoint)
                create->setToolTip(QStringLiteral(
                    "还没训出模型：训练出检查点后这里自动加"
                    "推理节点、填模型文件、接素材线。"));
            connect(create, &ActionButton::clicked, this, [this, nodeId] {
                if (!m_locked)
                    emit copycatCreateInferenceRequested(nodeId);
            });
            card->addWidget(create);
            layout->addWidget(box);
        }
        if (train && tabIndex == 2) {
            // Progress 页：loss 曲线（文本条）+ runs 列表。
            QJsonArray loss = copycat.value(QStringLiteral("loss"))
                                  .toArray();
            QJsonArray runs = copycat.value(QStringLiteral("runs"))
                                  .toArray();
            if (runs.isEmpty())
                runs = m_copycatInfo.value(QStringLiteral("runs"))
                           .toArray();
            if (loss.isEmpty() && !runs.isEmpty())
                loss = runs.last().toObject()
                           .value(QStringLiteral("loss")).toArray();
            const double smoothness = node.params
                .value(QStringLiteral("loss_smoothness"))
                .toDouble(0.6);
            const bool logScale = node.params
                .value(QStringLiteral("loss_log_scale")).toBool(false);
            const bool showOriginal = node.params
                .value(QStringLiteral("loss_show_original"))
                .toBool(true);
            QStringList lines;
            if (loss.isEmpty()) {
                lines.append(QStringLiteral(
                    "还没训练记录：开始训练后这里显示 Loss 曲线"
                    "和每次训练（Runs）。"));
            } else {
                double smoothed = -1;
                QVector<double> values;
                for (const QJsonValue &entry : loss) {
                    const QJsonArray pair = entry.toArray();
                    if (pair.size() < 2)
                        continue;
                    const double raw = pair.at(1).toDouble();
                    smoothed = smoothed < 0
                        ? raw
                        : smoothness * smoothed
                              + (1.0 - smoothness) * raw;
                    values.append(showOriginal ? raw : smoothed);
                }
                double lo = values.isEmpty() ? 0 : values.first();
                double hi = lo;
                for (double v : values) {
                    lo = qMin(lo, v);
                    hi = qMax(hi, v);
                }
                const int rows = qMin(24, int(values.size()));
                for (int i = 0; i < rows; ++i) {
                    const int index = rows <= 1 ? 0
                        : i * (values.size() - 1) / (rows - 1);
                    double v = values.at(index);
                    double shown = v;
                    double shownLo = lo;
                    double shownHi = hi;
                    if (logScale) {
                        shown = std::log10(qMax(1e-6, v));
                        shownLo = std::log10(qMax(1e-6, lo));
                        shownHi = std::log10(qMax(1e-6, hi));
                    }
                    const int bars = shownHi > shownLo
                        ? qBound(0, int(std::round(
                              (shown - shownLo) / (shownHi - shownLo)
                              * 28)), 28)
                        : 0;
                    lines.append(QStringLiteral("%1 %2")
                                     .arg(QString(bars, QChar(0x2588)))
                                     .arg(v, 0, 'f', 4));
                }
                lines.append(QStringLiteral(
                    "Loss：首 %1 → 末 %2（平滑 %3%4）")
                    .arg(values.isEmpty() ? 0 : values.first(), 0, 'f', 4)
                    .arg(values.isEmpty() ? 0 : values.last(), 0, 'f', 4)
                    .arg(smoothness, 0, 'f', 2)
                    .arg(logScale ? QStringLiteral("，对数坐标")
                                  : QString()));
            }
            if (!runs.isEmpty()) {
                lines.append(QStringLiteral("训练记录（Runs）："));
                for (const QJsonValue &entry : runs) {
                    const QJsonObject run = entry.toObject();
                    lines.append(QStringLiteral(
                        "· %1 · 第 %2/%3 步 · %4")
                        .arg(run.value(QStringLiteral("name")).toString())
                        .arg(run.value(QStringLiteral("step")).toInt())
                        .arg(run.value(QStringLiteral("total_steps")).toInt())
                        .arg(run.value(QStringLiteral("finished_at"))
                                 .toString()));
                }
            }
            QVBoxLayout *card = nullptr;
            auto *box = PageShared::makeParamCard(
                QStringLiteral("Loss 曲线与训练记录"), content, &card);
            card->addWidget(PageShared::makeHintLabel(
                lines.join(QStringLiteral("\n")), box));
            layout->addWidget(box);
        }
        if (!train) {
            const QString modelFile = node.params
                .value(QStringLiteral("model_file")).toString();
            const QJsonObject model =
                m_copycatInfo.value(QStringLiteral("model")).toObject();
            const QString modelError =
                m_copycatInfo.value(QStringLiteral("model_error"))
                    .toString();
            QString modelText = modelFile.isEmpty()
                ? QStringLiteral("还没选模型文件")
                : modelFile;
            if (!model.isEmpty())
                modelText += QStringLiteral("\n模型大小：%1 · 样本帧：%2")
                    .arg(model.value(QStringLiteral("model_size"))
                             .toString())
                    .arg(QString::fromUtf8(QJsonDocument(
                        model.value(QStringLiteral("meta")).toObject()
                            .value(QStringLiteral("sample_frames"))
                            .toArray())
                        .toJson(QJsonDocument::Compact)));
            if (!modelError.isEmpty())
                modelText += QStringLiteral("\n%1").arg(modelError);
            QVBoxLayout *card = nullptr;
            auto *box = PageShared::makeParamCard(
                QStringLiteral("模型信息"), content, &card);
            card->addWidget(PageShared::makeHintLabel(
                QStringLiteral(
                    "本地 GPU（Local GPU）：%1\n"
                    "输入通道（Channels In）：RGB\n"
                    "输出通道（Channels Out）：Alpha\n"
                    "模型文件：%2\n"
                    "单帧自动算上屏不用点跑；跑序列/导出才全段。")
                    .arg(gpuName, modelText),
                box));
            layout->addWidget(box);
        }
    }
}

} // namespace mattebox::nodes

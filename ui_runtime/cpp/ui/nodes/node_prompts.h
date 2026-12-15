#pragma once

// 粗选节点的逐帧提示（点、框、文字）。
//
// 一份参数里可以给多帧打提示：跟踪时每帧都当条件帧，用来修整段跟踪里
// 某几帧抠错的地方。存成参数 `prompts`：
//   [{"frame":5,"points":[[x,y],...],"labels":[1,0,...],"box":[x1,y1,x2,y2]}]
// 只列有提示的帧，按帧号升序。
//
// 老工程存的是顶层 points / labels / box + frame_idx（只有一帧）：
// promptsOf() 读的时候自动折成一条，界面和 runner 不用分两套；用户再
// 点一次就把它们并进 prompts，随后删掉老键（见 node_workspace_tools）。
//
// 这里只做 JSON 数据整理，不碰界面、不碰模型：查看器画点、参数卡摘要、
// 执行器校验、桥的 payload 都用这一份口径。

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QVector>

#include <algorithm>

namespace mattebox::nodes {

inline bool supportsTextPrompt(const QJsonObject &params)
{
    const auto model = params.value("model").toString();
    return model == "sam3" || model == "sam3.1";
}

struct PromptFrame {
    int frame = 0;
    int objId = 1;
    QJsonArray points; // [[x, y], ...]
    QJsonArray labels; // [1, 0, ...] 1=前景 0=背景
    QJsonArray box;    // [x1, y1, x2, y2]，没框选就是空数组
    QString text;
    bool isEmpty() const
    {
        return points.isEmpty() && box.size() != 4 && text.isEmpty();
    }
    int foregroundCount() const
    {
        int count = 0;
        for (const QJsonValue &label : labels)
            if (label.toInt() != 0)
                ++count;
        return count;
    }
};

namespace detail {

inline QJsonArray normalizedPoints(const QJsonValue &value)
{
    QJsonArray out;
    for (const QJsonValue &pair : value.toArray()) {
        const QJsonArray xy = pair.toArray();
        if (xy.size() != 2 || !xy.at(0).isDouble() || !xy.at(1).isDouble())
            continue;
        out.append(QJsonArray{xy.at(0), xy.at(1)});
    }
    return out;
}

inline QJsonArray normalizedLabels(const QJsonValue &value, int pointCount)
{
    QJsonArray out;
    const QJsonArray labels = value.toArray();
    for (int i = 0; i < pointCount; ++i) {
        const QJsonValue label =
            i < labels.size() ? labels.at(i) : QJsonValue(1);
        out.append(label.toInt(1) == 0 ? 0 : 1);
    }
    return out;
}

inline QJsonArray normalizedBox(const QJsonValue &value)
{
    const QJsonArray box = value.toArray();
    if (box.size() != 4)
        return QJsonArray();
    for (const QJsonValue &number : box)
        if (!number.isDouble())
            return QJsonArray();
    return box;
}

inline PromptFrame entryFromObject(const QJsonObject &object, int defaultObjId)
{
    PromptFrame entry;
    entry.frame = object.value(QStringLiteral("frame")).toInt(0);
    entry.objId = object.value(QStringLiteral("obj_id")).toInt(defaultObjId);
    entry.points = normalizedPoints(object.value(QStringLiteral("points")));
    entry.labels =
        normalizedLabels(object.value(QStringLiteral("labels")),
                         entry.points.size());
    entry.box = normalizedBox(object.value(QStringLiteral("box")));
    entry.text = object.value("text").toString().trimmed();
    return entry;
}

inline void sortPrompts(QVector<PromptFrame> *prompts)
{
    std::stable_sort(prompts->begin(), prompts->end(),
              [](const PromptFrame &a, const PromptFrame &b) {
                  return a.frame == b.frame ? a.objId < b.objId
                                            : a.frame < b.frame;
              });
}

} // namespace detail

// 读一个节点参数里的提示（新格式优先，老格式折成一条）。
inline QVector<PromptFrame> promptsOf(const QJsonObject &params)
{
    QVector<PromptFrame> prompts;
    const int defaultObjId = qMax(1, params.value(QStringLiteral("obj_id")).toInt(1));
    const QJsonValue raw = params.value(QStringLiteral("prompts"));
    if (raw.isArray()) {
        for (const QJsonValue &value : raw.toArray()) {
            if (!value.isObject())
                continue;
            const PromptFrame entry =
                detail::entryFromObject(value.toObject(), defaultObjId);
            if (entry.frame < 0 || entry.isEmpty())
                continue;
            prompts.append(entry);
        }
    }
    if (prompts.isEmpty()) {
        // 老工程：顶层 points/labels/box，属于 frame_idx 那一帧。
        PromptFrame legacy;
        legacy.frame =
            params.value(QStringLiteral("frame_idx")).toInt(0);
        legacy.objId = defaultObjId;
        legacy.points =
            detail::normalizedPoints(params.value(QStringLiteral("points")));
        legacy.labels =
            detail::normalizedLabels(params.value(QStringLiteral("labels")),
                                     legacy.points.size());
        legacy.box =
            detail::normalizedBox(params.value(QStringLiteral("box")));
        if (!legacy.isEmpty())
            prompts.append(legacy);
    }
    detail::sortPrompts(&prompts);
    return prompts;
}

// 切换到只接受点框的模型时，工程仍保留各帧的文字，推理只送可用提示。
inline QVector<PromptFrame> activePrompts(const QJsonObject &params)
{
    auto prompts = promptsOf(params);
    if (!supportsTextPrompt(params)) {
        for (auto &prompt : prompts) prompt.text.clear();
        prompts.removeIf([](const PromptFrame &prompt) { return prompt.isEmpty(); });
    }
    return prompts;
}

// 写回参数用：丢掉空帧、按帧号排序，同帧合并（点接着排、框后写的算）。
inline QJsonArray promptsToJson(const QVector<PromptFrame> &promptsIn)
{
    QVector<PromptFrame> prompts = promptsIn;
    QVector<PromptFrame> merged;
    detail::sortPrompts(&prompts);
    for (const PromptFrame &entry : prompts) {
        if (entry.isEmpty())
            continue;
        if (!merged.isEmpty() && merged.last().frame == entry.frame
            && merged.last().objId == entry.objId) {
            PromptFrame &target = merged.last();
            for (int i = 0; i < entry.points.size(); ++i) {
                target.points.append(entry.points.at(i));
                target.labels.append(entry.labels.at(i));
            }
            if (entry.box.size() == 4)
                target.box = entry.box;
            if (!entry.text.isEmpty()) target.text = entry.text;
            continue;
        }
        merged.append(entry);
    }
    QJsonArray out;
    for (const PromptFrame &entry : merged) {
        if (entry.isEmpty())
            continue;
        QJsonObject object;
        object[QStringLiteral("frame")] = entry.frame;
        object[QStringLiteral("obj_id")] = entry.objId;
        if (!entry.text.isEmpty()) object["text"] = entry.text;
        if (!entry.points.isEmpty()) {
            object[QStringLiteral("points")] = entry.points;
            object[QStringLiteral("labels")] = entry.labels;
        }
        if (entry.box.size() == 4)
            object[QStringLiteral("box")] = entry.box;
        out.append(object);
    }
    return out;
}

inline int promptIndex(QVector<PromptFrame> &prompts, int frame,
                       const QJsonObject &params, bool create = false)
{
    const int id = params.value(QStringLiteral("obj_id")).toInt(1);
    for (int i = 0; i < prompts.size(); ++i)
        if (prompts.at(i).frame == frame && prompts.at(i).objId == id)
            return i;
    if (!create)
        return -1;
    PromptFrame fresh;
    fresh.frame = frame;
    fresh.objId = id;
    prompts.append(fresh);
    return prompts.size() - 1;
}

} // namespace mattebox::nodes

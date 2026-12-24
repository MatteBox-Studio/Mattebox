#pragma once

// 节点类型注册表（节点化第一阶段，设计见 docs/NODE_DESIGN.md）。
//
// 这是节点系统的唯一事实来源：添加节点菜单、参数面板、连线校验、
// 工程文件校验都读这里。加新节点 = 在 nodeTypeRegistry() 里注册
// 一条（类型 id / 中文名 / 分类 / 输入输出端口 / 参数 schema /
// 桥方法名），菜单和参数面板自动长出来，不用改别处；桥那边再加
// 对应方法、project_io.py 的 KNOWN_NODE_TYPES 同步加 id。
//
// 端口颜色按角色分（2026-12-20 定稿，照 Fusion 逻辑）：
// 橙=主图像/素材/背景，绿=前景 fg，青=Alpha/正确答案，
// 紫=普通蒙版，蓝空心=效果蒙版，灰=垃圾蒙版，白=实心蒙版，
// 品红=参考图（清洁板/空背景/Match 参考/预览），黄=强度图。
// 可选口空心粗描边、必选口实心填满；连线颜色跟目标口走。
// 参数 schema 的键名
// 与桥 params 完全一致（五页老参数原样搬，键名不改，桥不用翻译）。
//
// 端口顺序规矩（CC 2026-12-12 定，输入输出同一套，照 Fusion 习惯）：
// 从上到下 主图像/背景/前景 → 蒙版/Alpha/垃圾/实心 → 参考/强度图
// → 效果蒙版（最后）。
// 输出口同样：图像/前景在上，Alpha/蒙版在下。上下游同序连线才不
// 交叉（如精修 fg/alpha 接导出 fg/alpha 是两条顺线）。注册新节点
// 按 inputPortRank()/outputPortRank() 排，图模型测试会拦乱序。
// 顺序只是显示顺序：连接关系按端口 id 存，改序不影响旧工程。

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QPair>
#include <QString>
#include <QVector>

namespace mattebox::nodes {

// ---- 端口类型 -------------------------------------------------------------
// image 图像序列 / mask 蒙版序列 / alpha / fg 前景（带 alpha 的前景）。
// 兼容规则在 portsCompatible()，一句话：图像可以当蒙版用（取亮度，
// 用户自备蒙版走导入节点就是靠这条），前景/alpha/mask 之间可互喂，
// 但纯蒙版不能当素材/前景（没有 RGB，喂过去只会出灰图，拦下来讲清）。
enum class PortType { Image, Mask, Alpha, Fg };

inline QString portTypeId(PortType type)
{
    switch (type) {
    case PortType::Image: return QStringLiteral("image");
    case PortType::Mask: return QStringLiteral("mask");
    case PortType::Alpha: return QStringLiteral("alpha");
    case PortType::Fg: return QStringLiteral("fg");
    }
    return QStringLiteral("image");
}

inline QString portTypeName(PortType type)
{
    switch (type) {
    case PortType::Image: return QStringLiteral("图像序列");
    case PortType::Mask: return QStringLiteral("蒙版序列");
    case PortType::Alpha: return QStringLiteral("Alpha 序列");
    case PortType::Fg: return QStringLiteral("前景序列");
    }
    return QStringLiteral("图像序列");
}

// 端口角色色（2026-12-20 定稿，唯一颜色来源，绘制层
// portVisual() 直接取这里）：按角色分不按数据类型，
// 同一张图作背景橙、作前景绿（Fusion 逻辑）。
inline QColor portRoleColor(const QString &role)
{
    if (role == QStringLiteral("foreground"))
        return QColor(0x3f, 0xb9, 0x50); // 前景 fg 绿
    if (role == QStringLiteral("alpha"))
        return QColor(0x22, 0xc1, 0xc3); // Alpha/正确答案 青
    if (role == QStringLiteral("mask"))
        return QColor(0x9e, 0x6b, 0xd8); // 普通蒙版 紫（入出同色）
    if (role == QStringLiteral("effectMask"))
        return QColor(0x2f, 0x81, 0xf7); // 效果蒙版 蓝（空心）
    if (role == QStringLiteral("garbage"))
        return QColor(0x9a, 0xa0, 0xa6); // 垃圾蒙版 灰（Fusion 同款）
    if (role == QStringLiteral("solid"))
        return QColor(0xf2, 0xf2, 0xf2); // 实心蒙版 白（Fusion 同款）
    if (role == QStringLiteral("reference"))
        return QColor(0xd6, 0x33, 0x84); // 参考图 品红（清洁板/空背景/
                                         // Match 参考/预览）
    if (role == QStringLiteral("strength"))
        return QColor(0xff, 0xd2, 0x1f); // 强度图 纯黄（与橙拉开）
    return QColor(0xed, 0x7d, 0x1a); // background 主图像/素材/背景 橙
}

// 端口顺序名次（见文件头规矩）：名次小的排上面，注册表里每个节点
// 的 inputs/outputs 必须按名次非递减排，测试钉住。
inline int inputPortRank(const QString &role)
{
    if (role == QStringLiteral("mask")
        || role == QStringLiteral("alpha")
        || role == QStringLiteral("garbage")
        || role == QStringLiteral("solid"))
        return 1; // 蒙版/Alpha/垃圾/实心
    if (role == QStringLiteral("reference")
        || role == QStringLiteral("strength"))
        return 2; // 参考图（品红）/ 强度图（黄）
    if (role == QStringLiteral("effectMask"))
        return 3; // 效果蒙版（蓝）永远最后
    return 0;     // background 主图像/背景、foreground 前景
}
inline int outputPortRank(PortType type)
{
    // 图像/前景在上，Alpha/蒙版在下。
    return (type == PortType::Image || type == PortType::Fg) ? 0 : 1;
}

struct PortDef {
    QString id;          // 端口 id（连线/工程文件里用，如 "image"）
    QString name;        // 中文名（画布/菜单显示）
    PortType type = PortType::Image;
    QString role;        // 角色（定颜色/顺序）：background/foreground/
                         // alpha/mask/effectMask/garbage/solid/
                         // reference/strength
    bool optional = false; // 不接也能跑（如效果蒙版）
    bool multi = false;    // 输入口允许多条线（方口）；默认单线、新线替换旧线
    QString tooltip;       // 端口用途说明（画布悬停显示，连线时看清连哪个口）

    QColor color() const { return portRoleColor(role); }
};

inline bool portsCompatible(PortType from, PortType to, QString *reason = nullptr)
{
    bool ok = false;
    if (from == to) {
        ok = true;
    } else if (from == PortType::Image) {
        ok = true; // 图像喂任何口：当蒙版取亮度、当 alpha 取亮度、当前景带 alpha
    } else if (from == PortType::Fg) {
        ok = to == PortType::Image || to == PortType::Alpha
            || to == PortType::Mask; // 前景的 RGB/alpha 都能取
    } else if (from == PortType::Mask || from == PortType::Alpha) {
        ok = to == PortType::Mask || to == PortType::Alpha
            || to == PortType::Image; // 蒙版当图像看可以，当前景不行
    }
    if (!ok && reason) {
        *reason = QStringLiteral("%1不能接到%2口：蒙版/Alpha 没有颜色，"
                                 "当素材或前景用只会出灰图。")
                      .arg(portTypeName(from), portTypeName(to));
    }
    return ok;
}

// ---- 参数 schema ----------------------------------------------------------
enum class ParamType { Bool, Int, Double, String, Enum, Path, Json };

struct ParamDef {
    QString key;        // 桥 params 键名
    QString label;      // 中文标签
    QString group;      // 参数面板分组（卡片标题）
    ParamType type = ParamType::Double;
    QJsonValue defaultValue;
    double minValue = 0;
    double maxValue = 0;
    double step = 1;
    QVector<QPair<QString, QString>> options; // Enum：(值, 中文名)
    QString tooltip;
    // 滑杆范围与参数范围分离（Fusion Amount：滑杆 -0.01..0.01，
    // 手动输入可到 -1..1）。sliderMax<=sliderMin = 用 min/max。
    double sliderMin = 0;
    double sliderMax = 0;
    // 条件可见：visibleWhenKey 非空时，该布尔参数等于
    // visibleWhenValue 才显示（如 Lock X/Y 决定显示 3 条还是 6 条）。
    QString visibleWhenKey;
    bool visibleWhenValue = true;
};

// 参数面板页签（Fusion 式横向导航，CC 2026-12-12）：参数多的
// 节点按同类分组分页签，每页一屏放得下不用滚轮找；参数少的
// 节点 tabs 留空，参数栏保持一页卡片不加导航。
struct ParamTabDef {
    QString name;          // 中文页签名
    QStringList groups;    // 本页包含的参数分组（卡片标题）
};

struct NodeTypeDef {
    QString id;           // 类型 id（工程文件/桥 node_type）
    QString name;         // 中文名
    QString category;     // 添加菜单分类
    QString description;  // 一句话说明（菜单 tooltip）
    QColor color;         // 节点标题条颜色
    QString bridgeMethod; // 桥方法名（执行时调用）
    QVector<PortDef> inputs;
    QVector<PortDef> outputs;
    QVector<ParamDef> params;
    QVector<ParamTabDef> tabs; // 空 = 不分页签

    const PortDef *inputPort(const QString &portId) const
    {
        for (const PortDef &port : inputs)
            if (port.id == portId)
                return &port;
        return nullptr;
    }
    const PortDef *outputPort(const QString &portId) const
    {
        for (const PortDef &port : outputs)
            if (port.id == portId)
                return &port;
        return nullptr;
    }
    const ParamDef *param(const QString &key) const
    {
        for (const ParamDef &def : params)
            if (def.key == key)
                return &def;
        return nullptr;
    }
};

inline QJsonObject defaultParams(const NodeTypeDef &def)
{
    QJsonObject params;
    for (const ParamDef &param : def.params)
        params.insert(param.key, param.defaultValue);
    return params;
}

// 自动接线选口（插入连线 / 选中节点后添加）：不能无脑用第一个口——
// 粗选的蒙版输出接抠像时第一个输入是素材口，蒙版喂素材口类型上
// 虽然兼容（蒙版当图像），语义全错。按类型精确匹配优先、主口
// 优先、效果蒙版/参考口最后打分，选语义最对的口；没有兼容口
// 返回空，调用方报错不硬接。
inline int autoInputPortScore(PortType fromType, const PortDef &port)
{
    if (!portsCompatible(fromType, port.type))
        return -1000;
    int score = fromType == port.type ? 40 : 10;
    // 蒙版/Alpha 互喂比喂图像口更对味（粗选蒙版→抠像蒙版口）。
    if ((fromType == PortType::Mask || fromType == PortType::Alpha)
        && (port.type == PortType::Mask || port.type == PortType::Alpha))
        score += 6;
    if (port.role == QStringLiteral("background"))
        score += 6;
    else if (port.role == QStringLiteral("foreground")
             || port.role == QStringLiteral("mask")
             || port.role == QStringLiteral("alpha"))
        score += 4;
    else if (port.role == QStringLiteral("reference"))
        score -= 20; // 参考图（含清洁板）是辅助口，自动接线别抢主图口
    else if (port.role == QStringLiteral("garbage")
             || port.role == QStringLiteral("solid"))
        score -= 10; // 垃圾/实心是强制口，自动接线别抢普通蒙版口
    else if (port.role == QStringLiteral("strength"))
        score -= 25; // 强度图是控制口，自动接线别抢主蒙版口
    else if (port.role == QStringLiteral("effectMask"))
        score -= 30;
    if (port.optional)
        score -= 2;
    return score;
}

inline int autoOutputPortScore(const PortDef &port, PortType toType)
{
    if (!portsCompatible(port.type, toType))
        return -1000;
    int score = port.type == toType ? 40 : 10;
    if ((toType == PortType::Mask || toType == PortType::Alpha)
        && (port.type == PortType::Mask || port.type == PortType::Alpha))
        score += 6;
    if ((toType == PortType::Image || toType == PortType::Fg)
        && (port.type == PortType::Image || port.type == PortType::Fg))
        score += 6;
    return score;
}

// 给定上游输出类型，挑目标节点最合适的输入口 id（无兼容口回空）。
inline QString bestInputPortId(PortType fromType, const NodeTypeDef &target)
{
    QString bestId;
    int bestScore = -1000;
    for (const PortDef &port : target.inputs) {
        const int score = autoInputPortScore(fromType, port);
        if (score > bestScore) {
            bestScore = score;
            bestId = port.id;
        }
    }
    return bestScore <= -1000 ? QString() : bestId;
}

// 给定下游输入类型，挑源节点最合适的输出口 id（无兼容口回空）。
inline QString bestOutputPortId(const NodeTypeDef &source, PortType toType)
{
    QString bestId;
    int bestScore = -1000;
    for (const PortDef &port : source.outputs) {
        const int score = autoOutputPortScore(port, toType);
        if (score > bestScore) {
            bestScore = score;
            bestId = port.id;
        }
    }
    return bestScore <= -1000 ? QString() : bestId;
}

// 删节点/抽出节点自动桥接的配对打分：上游输出经被删节点的
// 输入口→输出口，接到下游输入口。按语义配对（主图→主图、
// 蒙版/Alpha→蒙版/Alpha），参考口和效果蒙版口不参与桥接
// （它们是辅助输入，桥过去会把参考图当主图喂下游）。
// 分数越高越对；-1000 = 不许接。调用方对每个下游口只取
// 分数最高的一条，不交叉全接。
inline int bridgePairScore(const PortDef &upstreamOut,
                           const PortDef &deletedIn,
                           const PortDef &deletedOut,
                           const PortDef &downstreamIn)
{
    if (deletedIn.role == QStringLiteral("reference")
        || deletedIn.role == QStringLiteral("effectMask")
        || deletedIn.role == QStringLiteral("strength")
        || deletedIn.role == QStringLiteral("garbage")
        || deletedIn.role == QStringLiteral("solid")
        || downstreamIn.role == QStringLiteral("reference")
        || downstreamIn.role == QStringLiteral("effectMask")
        || downstreamIn.role == QStringLiteral("strength")
        || downstreamIn.role == QStringLiteral("garbage")
        || downstreamIn.role == QStringLiteral("solid"))
        return -1000;
    if (!portsCompatible(upstreamOut.type, downstreamIn.type))
        return -1000;
    const auto isMask = [](PortType type) {
        return type == PortType::Mask || type == PortType::Alpha;
    };
    int score = 0;
    // 被删节点内部的对应关系是主判据：主图进→主图出、
    // 蒙版进→蒙版出。单输入多输出（如导入只有主图进、
    // 前景+Alpha 出）时主图也能喂 Alpha 口，只是分低些，
    // 有真蒙版上游时会被真蒙版抢走那个下游口。
    score += isMask(deletedIn.type) == isMask(deletedOut.type) ? 50 : -20;
    if (upstreamOut.type == downstreamIn.type)
        score += 30;
    else if (isMask(upstreamOut.type) == isMask(downstreamIn.type))
        score += 15;
    // 合成类节点两个主图输入（背景+前景）桥接时优先背景：
    // 删掉合成后下游看到的应该是背景那一路。
    if (deletedIn.role == QStringLiteral("background"))
        score += 6;
    else if (deletedIn.role == QStringLiteral("foreground"))
        score += 3;
    if (downstreamIn.role == QStringLiteral("background"))
        score += 6;
    else if (downstreamIn.role == QStringLiteral("foreground"))
        score += 3;
    return score;
}

namespace detail {

inline PortDef inPort(const char *id, const char *name, PortType type,
                      const char *role, bool optional = false,
                      const char *tip = "")
{
    return {QString::fromUtf8(id), QString::fromUtf8(name), type,
            QString::fromLatin1(role), optional, false,
            QString::fromUtf8(tip)};
}
inline PortDef outPort(const char *id, const char *name, PortType type,
                       const char *tip = "")
{
    return {QString::fromUtf8(id), QString::fromUtf8(name), type,
            QStringLiteral("background"), false, true,
            QString::fromUtf8(tip)};
}
inline PortDef outPortRole(const char *id, const char *name, PortType type,
                           const char *role, const char *tip = "")
{
    return {QString::fromUtf8(id), QString::fromUtf8(name), type,
            QString::fromLatin1(role), false, true,
            QString::fromUtf8(tip)};
}
inline ParamDef pBool(const char *key, const char *label, const char *group,
                      bool def, const char *tip)
{
    return {QString::fromLatin1(key), QString::fromUtf8(label),
            QString::fromUtf8(group), ParamType::Bool, def, 0, 1, 1, {},
            QString::fromUtf8(tip)};
}
inline ParamDef pInt(const char *key, const char *label, const char *group,
                     int def, int lo, int hi, const char *tip)
{
    return {QString::fromLatin1(key), QString::fromUtf8(label),
            QString::fromUtf8(group), ParamType::Int, def, double(lo),
            double(hi), 1, {}, QString::fromUtf8(tip)};
}
inline ParamDef pDouble(const char *key, const char *label, const char *group,
                        double def, double lo, double hi, double step,
                        const char *tip)
{
    return {QString::fromLatin1(key), QString::fromUtf8(label),
            QString::fromUtf8(group), ParamType::Double, def, lo, hi, step,
            {}, QString::fromUtf8(tip)};
}
// Fusion Amount 式参数：参数范围 -1..1（图宽分数），滑杆只走
// -0.01..0.01，步长 0.00001；visibleWhen 决定锁/解锁时是否显示。
inline ParamDef pAmount(const char *key, const char *label,
                        const char *tip, bool visibleWhenLocked)
{
    ParamDef def{QString::fromLatin1(key), QString::fromUtf8(label),
                 QString::fromUtf8("边缘"), ParamType::Double, 0.0,
                 -1.0, 1.0, 0.00001, {}, QString::fromUtf8(tip)};
    def.sliderMin = -0.01;
    def.sliderMax = 0.01;
    def.visibleWhenKey = QStringLiteral("lock_xy");
    def.visibleWhenValue = visibleWhenLocked;
    return def;
}
inline ParamDef pString(const char *key, const char *label, const char *group,
                        const char *def, const char *tip)
{
    return {QString::fromLatin1(key), QString::fromUtf8(label),
            QString::fromUtf8(group), ParamType::String,
            QString::fromUtf8(def), 0, 0, 1, {}, QString::fromUtf8(tip)};
}
inline ParamDef pPath(const char *key, const char *label, const char *group,
                      const char *tip)
{
    return {QString::fromLatin1(key), QString::fromUtf8(label),
            QString::fromUtf8(group), ParamType::Path, QString(), 0, 0, 1,
            {}, QString::fromUtf8(tip)};
}
inline ParamDef pEnum(const char *key, const char *label, const char *group,
                      const char *def,
                      QVector<QPair<QString, QString>> options,
                      const char *tip)
{
    return {QString::fromLatin1(key), QString::fromUtf8(label),
            QString::fromUtf8(group), ParamType::Enum,
            QString::fromLatin1(def), 0, 0, 1, std::move(options),
            QString::fromUtf8(tip)};
}
inline QPair<QString, QString> opt(const char *value, const char *label)
{
    return {QString::fromLatin1(value), QString::fromUtf8(label)};
}

inline QVector<QPair<QString, QString>> spaceOptions()
{
    return {opt("srgb", "sRGB"), opt("rec709", "Rec.709"),
            opt("rec2020", "Rec.2020"), opt("p3_d65", "P3-D65"),
            opt("adobe_rgb", "Adobe RGB"), opt("acescg", "ACEScg（线性）"),
            opt("aces2065", "ACES2065-1"), opt("linear_srgb", "线性 sRGB")};
}
inline QVector<QPair<QString, QString>> curveOptions()
{
    return {opt("", "按空间默认"), opt("linear", "线性（无曲线）"),
            opt("srgb", "sRGB 曲线"), opt("rec709", "Rec.709 曲线"),
            opt("gamma18", "Gamma 1.8"), opt("gamma22", "Gamma 2.2"),
            opt("gamma24", "Gamma 2.4"), opt("gamma26", "Gamma 2.6")};
}

// ---- 各节点参数表（五页老参数键名原样 + Fusion 参数）----------------------

inline QVector<ParamDef> loaderParams()
{
    return {
        pPath("path", "素材文件或序列文件夹", "素材",
              "选择视频、单张图片或序列中的任意一帧，自动识别同名前缀和格式。"),
        pBool("single_image", "仅导入所选单张图片", "素材", false,
              "选取图片文件时忽略同组其他帧，文件夹仍按序列读取。"),
        pEnum("proxy", "代理模式", "素材", "none",
              {opt("none", "原片"), opt("half", "1/2 分辨率"),
               opt("quarter", "1/4 分辨率")},
              "查看器和粗选使用缩小图，点位、蒙版和正式抠像保留原片尺寸。"),
        pDouble("fps", "帧率（序列素材）", "素材", 25.0, 0.1, 240.0, 0.001,
                "图片序列没有帧率信息，按这个算时长；视频素材忽略此项。"),
        pEnum("input_color_space", "输入色彩空间（EXR）", "素材", "auto",
              {opt("auto", "自动识别"),
               opt("linear", "linear（线性，转 sRGB 显示）"),
               opt("srgb", "sRGB（原样）")},
              "EXR 素材的色彩：自动按文件标记识别，无标记默认 sRGB；"
              "linear 会转 sRGB 预览和喂模型，sRGB 不重复转换。"
              "画面发灰选 linear，画面过曝选 sRGB。"),
        pInt("global_in", "全局起始帧（Global）", "范围", -1, -1, 100000000,
             "素材在时间线上的起点，默认从 0 开始。"),
        pInt("global_out", "全局结束帧（Global）", "范围", -1, -1, 100000000,
             "含结束帧。缩短时裁尾，延长时定格尾帧或循环。范围外不输出。"),
        pInt("trim_in", "源起始帧（Trim）", "范围", 0, 0, 100000000,
             "从源素材第几帧开始取（老导入页的开始帧）。"),
        pInt("trim_out", "源结束帧（Trim）", "范围", -1, -1, 100000000,
             "取到源素材第几帧；-1 = 到结尾（老导入页的结束帧）。"),
        pInt("hold_first", "定格首帧（帧数）", "范围", 0, 0, 100000,
             "段头把第一帧定格重复多少帧（Fusion Hold First）。"),
        pInt("hold_last", "定格尾帧（帧数）", "范围", 0, 0, 100000,
             "段尾把最后一帧定格重复多少帧（Fusion Hold Last）。"),
        pBool("loop", "循环填满（Loop）", "范围", false,
              "按裁剪和定格后的片段循环至全局结束帧，默认填满 1000 帧标尺。"),
        pBool("reverse", "倒放（Reverse）", "范围", false,
              "把截出的段倒着放。"),
        pEnum("missing_frames", "缺帧处理", "范围", "fail",
              {opt("fail", "报错（Fail）"),
               opt("sparse", "稀疏样本（缺帧=无样本）"),
               opt("hold_previous", "定格上一帧（Hold Previous）"),
               opt("output_black", "输出黑帧（Output Black）"),
               opt("wait", "等待补帧（可取消）")},
              "序列内部缺号按稀疏样本识别（只有 0/10/20… 帧的"
              "alpha 样本直接导入，缺帧是无样本，不拿黑帧补）；"
              "接到样本训练 Ground Truth 会自动标记样本帧。"
              "等待时每秒重查，可从节点停止。"),
        pInt("depth", "导入处理位深", "画面", 8, 8, 32,
             "8/16 位整数或 32 位浮点。仅控制导入处理，预览、模型和下游 PNG 接口为 8 位。"),
        pDouble("pixel_aspect", "像素宽高比", "画面", 1.0, 0.1, 10.0, 0.01,
                "变形宽银幕素材的像素宽高比；不为 1 时横向缩放校正。"),
        pBool("make_alpha_solid", "纯色 Alpha", "Alpha", false,
              "Alpha 全部置 1（Fusion Make Alpha Solid）。"),
        pBool("invert_alpha", "反转 Alpha", "Alpha", false,
              "Alpha 取反（1-alpha）。"),
        pBool("post_multiply", "后乘（Post-Multiply）", "Alpha", false,
              "RGB 乘 Alpha，变成预乘图。"),
        pBool("invert_effect_mask", "反转效果蒙版", "Alpha", false,
              "反转蓝口蒙版后与素材透明度相乘。"),
        pBool("remove_curve", "去曲线转线性", "色彩", false,
              "按源空间/源 Gamma 去掉曲线转线性光（转线性三条路之一）。"),
        pEnum("source_space", "源色彩空间", "色彩", "srgb", spaceOptions(),
              "素材本身的色彩空间，去曲线时用。"),
        pEnum("source_gamma", "源 Gamma", "色彩", "", curveOptions(),
              "单独指定源曲线；留空按源色彩空间的默认曲线。"),
    };
}

inline QVector<ParamDef> selectParams()
{
    return {
        pString("model", "粗选模型", "模型", "sam2.1_hiera_base_plus",
                "各模型均支持点选、框选和跟踪。SAM3 和 SAM3.1 还可输入文字。"),
        pDouble("text_confidence", "识别置信度", "模型", 0.5, 0.0, 1.0, 0.01,
                "文字识别的最低置信度。调高减少误选，调低找回遗漏的目标。"),
        pBool("preview_on_click", "点选即时预览", "预览", true,
              "打点、框选、改阈值后，自动只算当前帧给你看，不用先跑整段。"
              "关掉就只在点节点上的开始时才算。"),
        pInt("frame_idx", "打点帧", "提示", 0, 0, 100000000,
             "当前在编辑的那一帧（打点/框选都记在这帧）；改它会跳到那一帧，"
             "跟踪按所有打过提示的帧双向展开。"),
        pInt("obj_id", "目标编号", "跟踪", 1, 1, 1000000000,
             "当前提示对应哪个目标。同一段片子里抠多个人时用不同编号，"
             "互不干扰。"),
        pEnum("track_direction", "跟踪方向", "跟踪", "both",
              {opt("both", "双向"), opt("forward", "只向前"),
               opt("backward", "只向后")},
              "节点开始从打点帧跟踪。查看器下方的跟踪按钮从当前帧开始，"
              "向前到片尾，向后到片头。区间外保留已有结果，覆盖全片后可接下游。"),
        pDouble("threshold", "Mask 阈值", "跟踪", 0.0, -10.0, 10.0, 0.01,
                "SAM 输出二值化阈值，0 是默认；边缘多/少时微调。"),
        pBool("fill_hole", "填洞", "跟踪", true,
              "把 mask 内部面积小于整帧 0.1% 的小洞填上；大洞（手臂和"
              "身体之间的缝）不填，边缘不糊。"),
        pBool("non_overlap_masks", "多目标不重叠", "高级跟踪", false,
              "多个目标同时跟踪时，按分数压制重叠部分，mask 互不吃。"
              "单目标无影响；官方默认关。"),
        pBool("multimask_on_first_click", "首点多候选", "高级跟踪", true,
              "第一次打点时 SAM 出 3 个候选并自动选最稳的那个（官方后处理）。"
              "关掉只出 1 个，速度快一点，边缘可能差些。"),
        pBool("clear_non_cond_mem", "纠正点清邻近旧记忆", "高级跟踪", false,
              "在已跟踪过的帧补点纠正时，清掉前后帧里含旧信息的记忆。"
              "改错了想立刻纠正时打开，纠正更贴手，但可能跳变。"),
        pBool("add_all_frames_as_cond", "纠正帧全进条件帧", "高级跟踪", false,
              "每个补过点的帧都当成条件帧参与后续记忆。补点多的镜头打开"
              "更稳，显存也更高。"),
        pInt("max_cond_frames_in_attn", "条件帧上限", "高级跟踪", -1, -1, 256,
             "记忆注意力最多看几个条件帧，-1 = 不限。补点帧很多、显存不够"
             "时调小（如 16），会牺牲一点长段一致性。"),
        pInt("memory_temporal_stride", "记忆采样间隔", "高级跟踪", 1, 1, 128,
             "记忆库隔几帧取一帧，1 = 每帧都用（官方默认，最准）。"
             "快速测试长镜头时可调大省显存，代价是长段一致性变差。"),
        pBool("offload_video_to_cpu", "帧放内存", "性能", true,
              "整段帧缓存在内存、不占显存（官方推荐）。关掉会吃显存，"
              "速度快一点。"),
        pBool("offload_state_to_cpu", "跟踪状态放内存", "性能", false,
              "每帧的跟踪状态存内存，显存占用低很多，长镜头不容易爆显存；"
              "代价是速度慢一两成。"),
        pBool("async_load_frames", "异步加载帧", "性能", false,
              "加载帧时后台线程预读，启动快一点；小片段看不出差别。"),
        pEnum("precision", "计算精度", "性能", "bfloat16",
              {opt("bfloat16", "bfloat16（默认）"),
               opt("float16", "float16"),
               opt("off", "float32（最慢最稳）")},
              "推理精度。5060 Ti 用 bfloat16 最快且不用改权重；"
              "出现 NaN/花屏时换 float32 排查。"),
        {QStringLiteral("prompts"), QStringLiteral("逐帧提示"),
         QStringLiteral("提示（原始数据）"), ParamType::Json,
         QJsonValue(QJsonArray()), 0, 0, 1, {},
         QStringLiteral("每帧的点和框：[{\"frame\":5,\"points\":[[x,y]],"
                        "\"labels\":[1],\"box\":[x1,y1,x2,y2]}]。"
                        "一般用查看器点/框，不手改；补点修正是往别的帧"
                        "接着点，旧帧的提示不会挪走。")},
    };
}

inline QVector<ParamDef> rotoBrushParams()
{
    return {
        pEnum("track_direction", "传播方向", "常用", "both",
              {opt("both", "双向"), opt("forward", "只向前"),
               opt("backward", "只向后")},
              "从基准帧向整段传播的方向；中途补修正笔只影响该帧之后的段。"),
        pInt("feather", "羽化（Feather）", "常用", 0, 0, 64,
             "边缘柔化半径（像素），只柔化轮廓边缘带，0 = 关闭。"),
        pDouble("contrast", "对比（Contrast）", "常用", 1.0, 0.0, 4.0, 0.01,
                "Alpha 边缘对比增益：1 = 原样，越大边缘越硬，越小越柔。"),
        pInt("shift_edge", "边缘偏移（Shift Edge）", "常用", 0, -64, 64,
             "正数向外扩张 Alpha，负数向内收缩，单位像素。"),
        pDouble("reduce_chatter", "减少抖动（Reduce Chatter）", "常用", 0.0,
                0.0, 1.0, 0.01,
                "Alpha 时间平滑强度：0 = 关闭，越接近 1 相邻帧越稳但不跟手。"),
        pInt("brush_radius", "笔刷半径（像素）", "常用", 24, 1, 200,
             "画笔半径，原图像素；也可在查看器 Ctrl+上下拖动或按 [ ] 调整。"),
        pString("model", "传播模型", "高级", "sam2.1_hiera_base_plus",
                "SAM2.1 逐帧跟踪 / SAM3.1 / MatAnyone（时间抠像）。"
                "选 MatAnyone 时单帧交互预览用 SAM2.1 出轮廓，传播阶段走 MatAnyone。"),
        pBool("refine_enable", "精修开关（ViTMatte）", "高级", true,
              "打开后精修笔区域随传播段带到每一帧，按每帧轮廓边缘生成灰带"
              "交 ViTMatte 出软 alpha；关闭则忽略精修笔。"),
        pInt("trimap_erode", "trimap 收缩", "高级", 10, 0, 64,
             "精修 trimap 前景核心向内收缩像素数。"),
        pInt("trimap_dilate", "trimap 扩张", "高级", 10, 0, 64,
             "精修 trimap 未知带向外扩张像素数。"),
        pString("refine_model", "精修模型", "高级", "vitmatte_base_hf",
                "精修笔使用的模型（ViTMatte-B；MEMatte ViT-S 在粗选跟踪节点）。"),
        pInt("refine_band", "精修窄带宽度", "高级", 6, 0, 64,
             "精修 alpha 只在基础轮廓边缘带内生效的宽度（像素）：带外深内部"
             "保留基础 Alpha 不发灰，轮廓外仍补飞发。调大精修作用更深，"
             "调小更保实心；0 = 只补轮廓外。"),
        pBool("despill", "去溢色开关", "高级", true,
              "输出前景前压掉边缘溢色（默认开）；只影响前景 RGB，不改 Alpha。"
              "绿色衣服/道具边缘被误压时关掉或调低强度。"),
        pInt("despill_strength", "去溢色强度", "高级", 85, 0, 100,
             "去溢色压边强度，0 = 不去，100 = 最强，默认 85。"),
        pInt("despill_radius", "去溢色半径", "高级", 12, 1, 64,
             "距透明边界多少像素内压溢色（像素）：绿边宽时调大，"
             "怕误压绿色前景时调小。"),
        pInt("base_frame", "基准帧（base_frame）", "高级", -1, -1, 100000000,
             "作为传播起点的帧；-1 = 由第一笔前景/背景笔触所在帧自动推导。"),
        {QStringLiteral("strokes"), QStringLiteral("笔触列表"),
         QStringLiteral("笔触"), ParamType::Json, QJsonValue(QJsonArray()), 0, 0,
         1, {},
         QStringLiteral("每笔：帧号、类型（前景/背景/精修）、半径、轨迹点。"
                        "在查看器上直接画；这里以卡片列出，可选中、删除、撤销。")},
    };
}

inline QVector<ParamTabDef> rotoBrushTabs()
{
    return {{QStringLiteral("常用参数"), {QStringLiteral("常用")}},
            {QStringLiteral("高级参数"),
             {QStringLiteral("高级"), QStringLiteral("笔触")}}};
}

inline QVector<ParamDef> matteParams()
{
    return {
        pEnum("preset", "预设", "预设", "1080p_quality",
              {opt("1080p_fast", "1080p 快速"),
               opt("1080p_quality", "1080p 画质（默认）"),
               opt("4k_proxy", "4K 代理"), opt("archive", "存档")},
              "一键套参数（和桥 PRESETS 一致）：快速/画质/4K 代理改这里的"
                "处理尺寸+预热，并把导出格式套到下游导出节点；存档只改导出节点"
                "（EXR 16f + PIZ），不改抠像参数。套完每项还能再单改。"),
        pString("model", "抠像模型", "模型", "matanyone2",
                "抠像模型：MatAnyone 1/2/E、SAM2Matting、mam2近似（非原版）、"
                "MAM2 原版（官方权重+官方驱动）。"),
        pInt("warmup", "预热帧数", "抠像", 10, 0, 60,
             "开头先空跑几帧让时间记忆稳定，边缘更稳。"),
        pInt("erode", "腐蚀", "抠像", 10, 0, 64,
             "trimap 前景核心腐蚀量；0 = 不做。"),
        pInt("dilate", "膨胀", "抠像", 10, 0, 64,
             "trimap 未知带外扩量；0 = 不做。"),
        pInt("max_size", "处理尺寸", "抠像", 1080, -1, 8192,
             "短边超过这个值就降采样；-1 = 原片不限。1080p 默认 1080。"),
        pInt("memory_frames", "短期记忆帧数", "时间记忆", 8, 1, 64,
             "时间记忆保留最近多少帧（Phase 2 接入 runner）。"),
        pBool("long_term_memory", "长期记忆", "时间记忆", true,
              "保留锚点帧的长期记忆（Phase 2 接入 runner）。"),
        pInt("anchor_every_n_frames", "锚点间隔", "时间记忆", 48, 1, 10000,
             "每多少帧存一个锚点（Phase 2 接入 runner）。"),
        pBool("temporal_smooth", "时间平滑", "时间记忆", true,
              "alpha 时间上平滑，减闪烁。"),
        pDouble("temporal_smooth_strength", "平滑强度", "时间记忆", 0.55,
                0.0, 1.0, 0.01, "时间平滑强度，0.55 是默认。"),
        pInt("deflicker_radius", "去闪烁半径", "时间记忆", 1, 0, 16,
             "去闪烁的时间半径（Phase 2 接入 runner）。"),
        // MAM2 原版官方参数（2026-12-24，默认=官方 configs/inference.yaml；
        // 只对 MAM2 原版生效，选其他模型时不生效）。
        pInt("matter_max_size", "精修长边上限（MAM2，matter_max_size）",
             "MAM2原版", 0, 0, 8192,
             "matter_max_size：MEMatte 精修输入长边上限，0=不限（官方默认 null）。"),
        pInt("matter_resolution_h", "精修分辨率高（MAM2，matter_resolution）",
             "MAM2原版", 1080, 64, 8192,
             "matter_resolution[0]：官方默认 1080。"),
        pInt("matter_resolution_w", "精修分辨率宽（MAM2，matter_resolution）",
             "MAM2原版", 1920, 64, 8192,
             "matter_resolution[1]：官方默认 1920。"),
        pInt("fill_hole_area", "填洞面积（MAM2，fill_hole_area）",
             "MAM2原版", 0, 0, 10000,
             "fill_hole_area：官方默认 0（历史评估实际未填洞）；设 8 开 OpenCV 填洞。"),
        pBool("save_masks", "保存 mask 调试图（MAM2，save_masks）",
              "MAM2原版", false,
              "save_masks：输出目录另存 mask_%04d.png（官方默认关）。"),
        pBool("save_trimaps", "保存 trimap 调试图（MAM2，save_trimaps）",
              "MAM2原版", false,
              "save_trimaps：输出目录另存 trimap_%04d.png（官方默认关）。"),
        pInt("unknown_band", "未知带补充（MAM2，unknown_band）",
             "MAM2原版", 6, 0, 64,
             "旧自研驱动参数，官方驱动忽略此项。原说明：学出来的 trimap 未知类在不透明主体上极弱，"
             "沿前景边界补未知带喂 MEMatte；0=不补，纯学出来的 trimap。"),
    };
}

inline QVector<ParamDef> corridorKeyParams()
{
    // 2026-12-23 参数补全：对照官方 2.0 手册 + vendor runtime
    // InferenceConfig。默认值全部等于补全前的实际行为（旧工程缺
    // 参数时语义不变）：时间感知/低显存默认 auto（原 auto_vram 按
    // 空闲显存选窗，16GB 跑 4K 约落到 8 帧低显存）、hint 强度
    // 0.95（官方手册推荐 0.75，但那是改行为，不偷偷改）、去溢色
    // 0.5（官方手册默认 0，同理不偷偷改）。标 2.0 的参数选 1.0
    // 模型时不生效，桥会回 warning 明说，不静默。
    return {
        pString("model", "模型（model）", "模型", "corridorkey_green",
                "CorridorKey 模型：1.0 绿幕/蓝幕按幕色选；2.0 通用"
                "（hint 可选）。没下载的模型下拉里会提示（非商用）。"),
        pEnum("image_size", "推理尺寸（1.0，image_size）", "抠像", "2048",
              {opt("512", "512（快，试效果）"),
               opt("1024", "1024（平衡）"),
               opt("2048", "2048（画质最好，默认）")},
              "只对 1.0 生效：固定正方形推理，画面拉伸到这个尺寸跑，"
              "再缩放回原尺寸。2048 边缘最细、显存最吃；显存不够降 "
              "1024。2.0 不用这个，看「内部分辨率」。"),
        pBool("input_is_linear", "输入是线性光（Input is Linear）",
              "抠像", false,
              "input_is_linear：素材是线性光（linear）时打开。1.0："
              "先在线性空间缩放，再转 sRGB 喂模型；2.0：按线性光"
              "解码素材帧（frame_dir_linear）。普通 sRGB/Rec709 "
              "素材关着。"),
        pEnum("time_awareness", "时间感知帧数（2.0，Time Awareness）",
              "抠像", "auto",
              {opt("auto", "自动（按显存选，默认）"),
               opt("1", "1 帧（无时间感知）"),
               opt("2", "2 帧"), opt("4", "4 帧"),
               opt("8", "8 帧（16GB 跑 4K 参考）"),
               opt("24", "24 帧"), opt("48", "48 帧"),
               opt("80", "80 帧（最长，显存极吃）")},
              "只对 2.0 生效：一次看多少帧做时间一致（Hann 窗口 "
              "hann_chunk，步长取一半）。帧数越大时间越稳、显存越"
              "吃。自动=按空闲显存选，下拉项直接显示具体值"
              "（自动（当前 N 帧），与实际运行同源解析）；"
              "手动选帧数后低显存默认开（见下一项）。"),
        pEnum("low_gpu_memory", "低显存模式（2.0，Low GPU Memory）",
              "抠像", "auto",
              {opt("auto", "自动（按显存选，默认）"),
               opt("on", "开（省显存，精确不降质）"),
               opt("off", "关（快，显存吃得多）")},
              "只对 2.0 生效：低显存模式把两阶段拆开跑，官方说"
              "结果精确、不是降画质，只是慢些。自动=和时间感知"
              "一起按空闲显存选，下拉项直接显示当前开启/关闭；"
              "手动开/关时时间感知若还是自动，按 8 帧跑。"),
        pEnum("internal_resolution",
              "内部分辨率（2.0，Internal Resolution）", "抠像", "1",
              {opt("1", "1.0（原生，默认）"),
               opt("0.75", "0.75"), opt("0.5", "0.5（省显存）"),
               opt("0.25", "0.25（最快试效果）")},
              "只对 2.0 生效：模型内部按这个比例缩放跑，再放大回"
              "原尺寸输出。降了省显存、快，边缘细节变粗。"),
        pBool("use_alpha_hint", "使用粗蒙版提示（Use Alpha Hint）",
              "Alpha Hint", true,
              "use_alpha_hint：开=用蒙版口连的粗蒙版当 AlphaHint；"
              "关=不看连线，2.0 无 hint 直接抠、1.0 自动生成 hint"
              "（和没连蒙版一样）。"),
        pEnum("hint_frames", "提示帧方式（Hint Frames）",
              "Alpha Hint", "all",
              {opt("all", "全部帧（All，默认）"),
               opt("single", "单帧参考（Single）")},
              "hint_frames：全部帧=粗蒙版逐帧提示（1.0 必须逐帧；"
              "2.0 全序列 hint）；单帧参考=只取参考帧那一张粗蒙版"
              "提示整段（2.0 首帧 hint 式；1.0 把那张广播到每帧）。"),
        pInt("hint_reference_frame", "参考帧（Reference Frame）",
             "Alpha Hint", 0, 0, 100000,
             "hint_reference_frame：单帧参考方式时取粗蒙版序列的"
             "第几帧（0 起，按本节点时间线范围内的下标）。全部帧"
             "方式时不用。"),
        pDouble("hint_quality", "Alpha提示强度（Alpha Hint Strength）",
                "Alpha Hint", 0.95, 0.0, 1.0, 0.01,
                "只对 2.0 生效：多信粗蒙版提示（hint_quality）。"
                "默认 0.95 是补全前的实际值；官方手册推荐 0.75，"
                "粗蒙版不准（比如自动生成的）时往 0.75 甚至更低调。"),
        pDouble("internal_hint_strength",
                "内部提示强度（2.0，Internal Hint Strength）",
                "Alpha Hint", 0.95, 0.0, 1.0, 0.01,
                "只对 2.0 生效：模型内部把上一窗口的 alpha 当提示"
                "传递时多信它（carry_hint_quality），默认 0.95。"),
        pBool("carry_hint", "内部提示传递（2.0，Carry Hint）",
              "Alpha Hint", true,
              "只对 2.0 生效：窗口之间传递内部 alpha 提示，帮时间"
              "一致；关掉则每个窗口独立。默认开（补全前行为）。"),
        pEnum("despill_color", "去溢色颜色（Despill Color）",
              "清理", "auto",
              {opt("auto", "自动（默认）"),
               opt("green", "绿幕"), opt("blue", "蓝幕")},
              "despill_color：去哪种幕色溢色。自动=1.0 按所选模型"
              "（绿模型去绿、蓝模型去蓝）、2.0 去绿（补全前行为）；"
              "2.0 抠蓝幕时改选蓝幕。"),
        pDouble("despill_strength", "去溢色量（Despill Amount）",
                "清理", 0.5, 0.0, 1.0, 0.01,
                "despill_strength：亮度保持式去溢色强度，0.5 是"
                "默认（官方手册默认 0，这里保持补全前行为不偷改），"
                "0 = 不去。前景输出写的是已去溢色的 straight 前景"
                "（输出方式改了则按输出方式）。"),
        pBool("auto_despeckle", "自动去小岛（despeckle）",
              "清理", false,
              "auto_despeckle：连通域去小岛，清掉跟踪标记、噪点这类小块。"
              "默认关（2026-12-23）：辐条/发丝/线缆等细结构会被误吃，"
              "这类素材建议保持关；素材有跟踪点或绿幕脏时可开。"
              "Alpha 输出写的是已清理的 Alpha。注意：离主体近的小岛"
              "可能落在安全区膨胀范围内清不掉，和距离/分辨率有关，"
              "这时调大面积或先手动擦。"),
        pInt("despeckle_size", "去小岛面积",
             "清理", 400, 0, 100000,
             "despeckle_size：面积（像素数）小于这个值的连通块清掉，400 是默认；"
             "主体被切成小块时调小，标记清不掉时调大。离主体近的小岛"
             "可能因安全区膨胀清不掉（与距离/分辨率相关）。主体全小于"
             "阈值会被整幅清掉，结果里会回警告。"),
        pEnum("output_mode", "前景输出方式（Output）", "输出",
              "straight",
              {opt("straight", "Straight 前景（默认）"),
               opt("premultiplied", "预乘 Premultiplied"),
               opt("matte", "Matte（前景口出灰度蒙版）"),
               opt("original", "Original（前景口出原图）")},
              "output_mode：前景口写什么。默认 Straight 是补全前"
              "行为（已去溢色、未预乘）；预乘=前景×Alpha；Matte/"
              "Original 是检查用的。Alpha 口始终是清理后的 Alpha。"),
        pBool("linearize_output", "输出线性化（Linearize Output）",
              "输出", false,
              "linearize_output：把前景口的 sRGB 值转成线性光数值"
              "再写（8 位 PNG 存线性值，暗部会变暗，这是对的）。"
              "下游按线性光读时才开。"),
        pBool("original_passthrough",
              "原图直通（Original Image Passthrough）", "输出", false,
              "original_passthrough：Alpha 大于 0.95 的像素，前景"
              "直接贴回原素材像素（官方同款），主体内部不被模型"
              "改色；边缘半透明区仍用模型前景。"),
    };
}

inline QVector<ParamDef> refineParams()
{
    return {
        pString("model", "精修模型", "模型", "vitmatte_base_hf",
                "精修三个模型：ViTMatte-B（快、稳，默认）、"
                "PixelMatte PRX-7B FP8 与 PixelMatte HiDream-8B FP8"
                "（飞发/半透明更细；两者均为 FP8 单文件权重，"
                "HiDream 原生 2048）。"
                "trimap 由蒙版自动生成。BiRefNet 系单图模型在"
                "「参考单帧抠图」节点。"),
        pBool("pixel_subject_crop", "PixelMatte 主体裁剪", "精修", true,
              "只对 PixelMatte 生效：按粗蒙版裁出主体区再喂模型，"
              "同样的显存封顶下主体占的像素更多、飞发更细。"
              "没连蒙版时不裁。"),
        pInt("pixel_area_cap", "PixelMatte 输入封顶", "精修", 2048,
             512, 2560,
             "只对 PixelMatte 生效：网络输入面积封顶（边长等效值，"
             "面积=该值²）。默认 2048（2026-12-22 实测：FP8+主体"
             "裁剪 4K 显存峰值约 10.6GB、不裁剪约 12.2GB，16GB 卡"
             "安全；1080p 主体裁剪后原生尺寸更小，不受影响）。"
             "2560 只建议开主体裁剪时用，不裁剪会把显存撑满分页、"
             "慢到不可用。显存不够会自动降档重跑并在状态栏明说。"
             "调小更快、飞发细节更少。"),
        pEnum("refine_mode", "精修模式", "精修", "sequence",
              {opt("sequence", "全序列逐帧精修"),
               opt("keyframe", "只修关键帧")},
              "全序列：每一帧都跑精修模型出软边（默认，正式结果用这个）。"
              "只修关键帧：只算下面那一帧看效果，其余帧保留抠像 alpha，"
              "状态栏会明说合并了几帧。"),
        pInt("frame", "关键帧", "精修", 0, 0, 100000000,
             "只修关键帧模式修哪一帧；全序列模式不用它。"),
        pDouble("threshold", "Trimap 阈值", "精修", 0.5, 0.0, 1.0, 0.01,
                "硬边蒙版二值化成 trimap 的阈值。软边 alpha 输入自动识别，"
                "按下面两个软边阈值转 trimap，不走这个阈值。"),
        pDouble("soft_fg", "软边前景阈值", "精修", 0.95, 0.0, 1.0, 0.01,
                "软边输入时 alpha 高于此值算确定前景。调低更保虚边，"
                "太低会把半透明杂边锁成前景。"),
        pDouble("soft_bg", "软边背景阈值", "精修", 0.05, 0.0, 1.0, 0.01,
                "软边输入时 alpha 低于此值算确定背景，中间是未知带。"),
        pInt("core_erode", "核心腐蚀", "精修", 10, 0, 64,
             "前景核心腐蚀量，决定未知带内边界。"),
        pInt("outer_dilate", "外扩", "精修", 30, 0, 64,
             "未知带向外扩多少（核宽，实际约半数像素/边：30 约 "
             "15px/边、50 约 25px/边），头发丝这类细节靠它。"
             "按模型默认：ViTMatte-B 30，PixelMatte PRX/HiDream "
             "FP8 50（2026-12-22 fat_mis f20/f30 实测：PixelMatte "
             "50 罩得住脑门前缕、80 绿边代价过大；ViTMatte 50 "
             "反比 30 差）。没手动调过时切模型自动跟随；手动调过"
             "后切模型不覆盖你的值。"),
        pBool("despill", "去溢色", "边缘", false,
              "去掉边缘的背景色溢出（绿幕溢色）。"),
        pInt("despill_strength", "去溢色强度", "边缘", 50, 0, 100,
             "去溢色强度，50 是默认。"),
        pInt("feather", "羽化", "边缘", 0, 0, 64, "alpha 边缘羽化量。"),
        pInt("blur_radius", "模糊半径", "边缘", 0, 0, 64,
             "alpha 模糊半径。"),
        pInt("shrink_expand", "收缩/扩张", "边缘", 0, -64, 64,
             "alpha 整体收缩（负）或扩张（正）。"),

    };
}

inline QVector<ParamDef> refFrameParams()
{
    return {
        pString("model", "参考单帧抠图模型", "模型", "auto_birefnet",
                "BiRefNet 通用分割 / BiRefNet HR-Matting / Lucida："
                "单图自动抠图，只连素材就出软 alpha，不看上游粗选，"
                "会自己重新选主体（木板/标记可能被选进来）。"
                "适合当参考或单帧出图。"),
    };
}

inline QVector<ParamDef> autoMatteParams()
{
    return {
        pString("model", "自动抠像模型", "模型", "auto_rvm",
                "RVM 只连素材就能跑；BackgroundMattingV2 "
                "还要连空背景 plate。InSPyReNet 无权重未接入。"
                "BiRefNet 系单图模型在「参考单帧抠图」节点。"),
        pDouble("downsample_ratio", "RVM 下采样比", "抠像", 0.25,
                0.01, 1.0, 0.01,
                "RVM 编码器下采样比：1080p 用 0.25，4K 用 0.125，"
                "边缘糊就调大（更吃显存）。"),
    };
}

inline QVector<ParamDef> inpaintParams()
{
    return {
        pString("model", "擦除模型", "模型", "lama",
                "LaMa 快速擦除修复；PowerPaint 文本引导重绘（慢）。"),
        pString("prompt", "文本提示", "擦除", "",
                "PowerPaint 用：擦掉区域要生成什么（英文效果好）；"
                "留空 = 直接擦除修复。LaMa 忽略此项。"),
        pInt("steps", "采样步数", "擦除", 20, 1, 150,
             "PowerPaint 扩散采样步数，20 是默认；LaMa 忽略。"),
    };
}

inline QVector<ParamDef> exportParams()
{
    return {
        pEnum("format", "导出格式", "格式", "png_sequence",
              {opt("png_sequence", "PNG 序列"),
               opt("exr_sequence", "EXR 序列"),
               opt("prores4444", "ProRes 4444 MOV"),
               opt("mp4_preview", "MP4 预览")},
              "PNG 最通用，EXR 给 Nuke，ProRes 给 Resolve/AE。"),
        pEnum("exr_bit_depth", "EXR 位深", "EXR", "16f",
              {opt("16f", "16f（半浮点）"), opt("32f", "32f（全浮点）")},
              "EXR 位深，16f 够用且文件小。"),
        pEnum("exr_compression", "EXR 压缩", "EXR", "ZIP",
              {opt("ZIP", "ZIP"), opt("ZIPS", "ZIPS"), opt("PIZ", "PIZ"),
               opt("RLE", "RLE"), opt("PXR24", "PXR24"),
               opt("DWAA", "DWAA"), opt("DWAB", "DWAB"),
               opt("B44", "B44"), opt("B44A", "B44A"),
               opt("None", "不压缩")},
              "颗粒素材用 PIZ，一般 ZIP；DWAA 文件最小但有损。"),
        pInt("dwa_quality", "DWA 质量", "EXR", 45, 0, 100,
             "DWAA/DWAB 压缩质量，45 是默认。"),
        pPath("out_dir", "导出目录", "输出", "导出的文件写到这个目录。"),
        pString("prefix", "文件名前缀", "输出", "clip",
                "导出文件名前缀，如 clip_fg_0000.png。"),
        pDouble("fps", "帧率", "输出", 25.0, 0.1, 240.0, 0.001,
                "导出帧率，小数原样保留（23.976 不取整）。"),
        pBool("export_fg", "导出前景", "内容", true, "导前景 RGB 序列。"),
        pBool("export_alpha", "导出 Alpha", "内容", true, "导 alpha 序列。"),
        pBool("preview_mp4", "附带 MP4 预览", "内容", false,
              "顺带出一个黑底合成 MP4 看效果，不当正式输出。"),
        pInt("in_frame", "导出入点", "范围", 0, 0, 100000000,
             "从第几帧开始导（时间线入点）。"),
        pInt("out_frame", "导出出点", "范围", -1, -1, 100000000,
             "导到第几帧；-1 = 到结尾（时间线出点）。"),
    };
}

inline QVector<ParamDef> colorCorrectorParams()
{
    QVector<ParamDef> params;
    const struct { const char *key; const char *label; } ranges[] = {
        {"master", "整体"}, {"shadows", "阴影"},
        {"midtones", "中间调"}, {"highlights", "高光"}};
    for (const auto &range : ranges) {
        const QString group = QString::fromUtf8(range.label)
            + QStringLiteral("（Colors）");
        const QString prefix = QString::fromLatin1(range.key) + '_';
        auto add = [&](const char *key, const char *label, double def,
                       double lo, double hi, double step, const char *tip) {
            ParamDef def2;
            def2.key = prefix + QString::fromLatin1(key);
            def2.label = QString::fromUtf8(range.label) + ' '
                + QString::fromUtf8(label);
            def2.group = group;
            def2.type = ParamType::Double;
            def2.defaultValue = def;
            def2.minValue = lo;
            def2.maxValue = hi;
            def2.step = step;
            def2.tooltip = QString::fromUtf8(tip);
            params.append(def2);
        };
        add("tint_r", "色轮红", 0, -1, 1, 0.01, "色轮偏移：往红/青推。");
        add("tint_g", "色轮绿", 0, -1, 1, 0.01, "色轮偏移：往绿/品红推。");
        add("tint_b", "色轮蓝", 0, -1, 1, 0.01, "色轮偏移：往蓝/黄推。");
        add("hue", "色相", 0, -180, 180, 1, "色相旋转（度）。");
        add("saturation", "饱和度", 1, 0, 4, 0.01, "饱和度倍数，0 = 灰度（按亮度 0.2126/0.7152/0.0722 去色，"
              "纯红去饱和约 54 灰，不会变白）。");
        add("contrast", "对比度", 1, 0, 4, 0.01, "绕中灰的对比度。");
        add("gain", "增益 Gain", 1, 0, 8, 0.01, "高光增益（乘）。");
        add("lift", "黑位 Lift", 0, -1, 1, 0.01, "黑位抬升/压低。");
        add("gamma", "伽马 Gamma", 1, 0.1, 4, 0.01, "中间调伽马。");
        add("brightness", "亮度", 0, -1, 1, 0.01, "整体亮度偏移。");
    }
    params += {
        pDouble("level_black", "黑点", "色阶（Levels）", 0, -0.5, 1, 0.01,
                "输入黑点，低于它压到黑。"),
        pDouble("level_white", "白点", "色阶（Levels）", 1, 0, 2, 0.01,
                "输入白点，高于它压到白。"),
        pDouble("level_gamma", "色阶伽马", "色阶（Levels）", 1, 0.1, 4, 0.01,
                "色阶中间调伽马。"),
        pDouble("level_out_low", "输出低", "色阶（Levels）", 0, -0.5, 1, 0.01,
                "输出范围下限。"),
        pDouble("level_out_high", "输出高", "色阶（Levels）", 1, 0, 2, 0.01,
                "输出范围上限。"),
        pEnum("histogram_mode", "直方图", "直方图（Histogram）", "keep",
              {opt("keep", "保持（Keep）"), opt("equalize", "均衡（Equalize）"),
               opt("match", "匹配参考（Match）")},
              "Match 需要参考序列（reference_pattern）。"),
        pString("reference_pattern", "Match 参考序列", "直方图（Histogram）",
                "", "直方图 Match 的参考帧通配符，如 ref/frame_%04d.png。"),
        pDouble("range_shadow_end", "阴影范围上限", "范围（Ranges）", 0.25,
                0.01, 1, 0.01, "阴影段影响到多亮为止。"),
        pDouble("range_highlight_start", "高光范围下限", "范围（Ranges）",
                0.75, 0, 0.99, 0.01, "高光段从多亮开始影响。"),
    };
    const struct { const char *key; const char *label; } suppress[] = {
        {"red", "抑制红"}, {"yellow", "抑制黄"}, {"green", "抑制绿"},
        {"cyan", "抑制青"}, {"blue", "抑制蓝"}, {"magenta", "抑制品红"}};
    for (const auto &item : suppress) {
        params.append(pDouble(
            (QStringLiteral("suppress_") + QString::fromLatin1(item.key))
                .toLatin1().constData(),
            item.label, "六色抑制（Suppress）", 0, 0, 1, 0.01,
            "把这个颜色往灰度拉（去溢色类），0 = 不抑制。"));
    }
    params += {
        pBool("pre_divide", "预除（Pre-Divide）", "Alpha", false,
              "预乘图先除 Alpha 再调色，边缘不发黑。"),
        pBool("post_multiply", "后乘（Post-Multiply）", "Alpha", false,
              "调完乘回 Alpha。"),
    };
    return params;
}

inline QVector<ParamDef> ocioParams()
{
    return {
        pPath("config_path", "OCIO Config", "OCIO",
              ".ocio 配置文件；留空用内置空间（回包会标注是内置数学，"
              "不是真 OCIO）。给了 config 必须装 PyOpenColorIO。"),
        pString("source_space", "源空间", "OCIO", "srgb",
                "config 里的空间名，或内置空间（srgb/acescg 等）。"),
        pString("output_space", "目标空间", "OCIO", "acescg",
                "ACES 靠 config 的 Output 空间；内置可选 acescg 等。"),
        pString("look", "Look", "OCIO", "none",
                "config 里的 Look 名；内置只有 aces_filmic/aces_fitted "
                "两个 ACES 近似。"),
        pBool("pre_divide", "预除（Pre-Divide）", "Alpha", false,
              "预乘图先除 Alpha 再转换。"),
        pBool("post_multiply", "后乘（Post-Multiply）", "Alpha", false,
              "转换完乘回 Alpha。"),
    };
}

inline QVector<ParamDef> gamutParams()
{
    QVector<QPair<QString, QString>> spaces = spaceOptions();
    spaces.append(opt("custom", "自定义原色"));
    return {
        pEnum("source_space", "源空间", "色域", "srgb", spaces,
              "素材现在的色域。"),
        pEnum("output_space", "目标空间", "色域", "linear_srgb", spaces,
              "转到哪个色域；转线性选线性 sRGB 或 ACEScg。"),
        pBool("remove_curve", "去源曲线", "曲线", true,
              "去掉源空间的曲线（转线性的关键一步）。"),
        pBool("add_curve", "加目标曲线", "曲线", true,
              "加上目标空间的曲线；目标是线性空间时自动无曲线。"),
        pEnum("source_curve", "源曲线覆盖", "曲线", "", curveOptions(),
              "单独指定源曲线，留空按源空间默认。"),
        pEnum("output_curve", "目标曲线覆盖", "曲线", "", curveOptions(),
              "单独指定目标曲线，留空按目标空间默认。"),
        pBool("white_adaptation", "白点适应", "色域", true,
              "D65↔D60 等白点不同时做 Bradford 适应，白还是白。"),
        {QStringLiteral("custom_primaries"), QStringLiteral("自定义原色"),
         QStringLiteral("色域"), ParamType::Json, QJsonValue(),
         0, 0, 1, {},
         QStringLiteral("[红x,红y,绿x,绿y,蓝x,蓝y,白x,白y] 八个数，"
                        "源/目标选自定义时用。")},
        pBool("pre_divide", "预除（Pre-Divide）", "Alpha", false,
              "预乘图先除 Alpha 再转换。"),
        pBool("post_multiply", "后乘（Post-Multiply）", "Alpha", false,
              "转换完乘回 Alpha。"),
    };
}

inline QVector<ParamDef> colorSpaceParams()
{
    return {
        pEnum("conversion", "转换方向", "通道模型", "to_color",
              {opt("none", "不转换"), opt("to_color", "RGB → 通道模型"),
               opt("to_rgb", "通道模型 → RGB")},
              "Fusion ColorSpace 的 Conversion。"),
        pEnum("color_type", "通道模型", "通道模型", "hsv",
              {opt("hsv", "HSV"), opt("hls", "HLS"), opt("yuv", "YUV"),
               opt("yiq", "YIQ"), opt("cmy", "CMY"), opt("xyz", "XYZ"),
               opt("negative", "负片"), opt("bw", "黑白（有损）")},
              "三个通道分别代表什么；黑白只留亮度，转不回来。"),
        pBool("pre_divide", "预除（Pre-Divide）", "Alpha", false,
              "预乘图先除 Alpha 再转换。"),
        pBool("post_multiply", "后乘（Post-Multiply）", "Alpha", false,
              "转换完乘回 Alpha。"),
    };
}

inline QVector<ParamDef> mergeParams()
{
    return {
        pEnum("operator", "合成方式", "合成", "over",
              {opt("over", "Over（前景盖背景）"), opt("in", "In（只留重叠）"),
               opt("atop", "Atop（贴在背景上）"), opt("xor", "Xor（异或）"),
               opt("plus", "Plus（相加）"), opt("screen", "Screen（滤色）"),
               opt("multiply", "Multiply（正片叠底）")},
              "Fusion Merge 的 Apply Mode。"),
        pDouble("gain", "前景增益 Gain", "合成", 1.0, 0.0, 4.0, 0.01,
                "前景 alpha 增益，1 = 原样。"),
        pInt("offset_x", "横向偏移", "合成", 0, -100000, 100000,
             "前景往右移多少像素（负数往左）。"),
        pInt("offset_y", "纵向偏移", "合成", 0, -100000, 100000,
             "前景往下移多少像素（负数往上）。"),
        pBool("invert_effect_mask", "反转效果蒙版", "合成", false,
              "效果蒙版取反后再限制合成区域。"),
    };
}

inline QVector<ParamDef> maskParams(bool polygon, bool rectangle)
{
    QVector<ParamDef> params;
    if (polygon) {
        params.append({QStringLiteral("points"), QStringLiteral("顶点坐标"),
                       QStringLiteral("形状"), ParamType::Json,
                       QJsonArray{}, 0, 0, 1, {},
                       QStringLiteral("图像像素坐标；至少 3 个点。")});
        params.append(pEnum("fill_method", "填充规则（Fill Method）",
                            "形状", "alternate",
                            {opt("alternate", "交替规则（Alternate）"),
                             opt("non_zero", "非零绕数（Non Zero Winding）")},
                            "控制自交多边形的内部填充判定。"));
    } else {
        params.append(pDouble("center_x", "中心 X", "形状", 0.5, 0, 1, 0.001,
                              "蒙版中心的水平归一化坐标。"));
        params.append(pDouble("center_y", "中心 Y", "形状", 0.5, 0, 1, 0.001,
                              "蒙版中心的垂直归一化坐标。"));
        params.append(pDouble("width", "宽度", "形状", 0.5, 0, 2, 0.001,
                              "相对画布宽度，允许超出画布。"));
        params.append(pDouble("height", "高度", "形状", 0.5, 0, 2, 0.001,
                              "相对画布高度，允许超出画布。"));
        params.append(pDouble("angle", "角度", "形状", 0, -360, 360, 0.1,
                              "绕中心旋转角度。"));
        if (rectangle)
            params.append(pDouble("corner_radius", "圆角半径", "形状", 0,
                                  0, 1, 0.001, "相对短边的圆角半径。"));
    }
    params.append(pInt("width_px", "画布宽度（像素）", "输出", 1920, 1,
                        16384, "蒙版输出画布宽度。"));
    params.append(pInt("height_px", "画布高度（像素）", "输出", 1080, 1,
                        16384, "蒙版输出画布高度。"));
    params.append(pInt("frame_count", "输出帧数", "输出", 1, 1, 200000,
                        "生成的蒙版序列帧数。"));
    params.append(pDouble("level", "强度（Level）", "遮罩", 1, 0, 1, 0.01,
                          "输出蒙版整体强度。"));
    params.append(pDouble("soft_edge", "柔化边缘（Soft Edge）", "遮罩", 0,
                          0, 512, 0.1, "边缘高斯柔化半径，单位像素。"));
    params.append(pEnum("filter", "边缘滤镜（Filter）", "遮罩", "gaussian",
                        {opt("box", "方框（Box）"),
                         opt("bartlett", "巴特利特（Bartlett）"),
                         opt("multi_box", "多重方框（Multi-box）"),
                         opt("gaussian", "高斯（Gaussian）")},
                        "选择蒙版边缘滤镜类型。"));
    params.append(pInt("num_passes", "滤镜遍数（Num Passes）", "遮罩", 3,
                       1, 16, "仅用于多重方框滤镜。"));
    params.append(pEnum("paint_mode", "组合方式（Paint Mode）", "遮罩",
                        "multiply",
                        {opt("merge", "合并（Merge）"), opt("add", "相加（Add）"),
                         opt("subtract", "相减（Subtract）"),
                         opt("minimum", "最小值（Minimum）"),
                         opt("maximum", "最大值（Maximum）"),
                         opt("average", "平均（Average）"),
                         opt("multiply", "相乘（Multiply）"),
                         opt("replace", "替换（Replace）"),
                         opt("invert", "反转（Invert）"),
                         opt("copy", "复制（Copy）"),
                         opt("ignore", "忽略（Ignore）")},
                        "蓝色效果蒙版与本节点形状的组合运算。"));
    params.append(pDouble("border_width", "边框宽度（Border Width）",
                          "遮罩", 2, 0, 4096, 0.1,
                          "关闭实心时的描边宽度，单位像素。"));
    params.append(pBool("solid", "实心（Solid）", "遮罩", true,
                        "输出填充区域；关闭后只输出边框。"));
    params.append(pBool("invert", "反转（Invert）", "遮罩", false,
                        "反转黑白蒙版。"));
    return params;
}

inline QVector<ParamDef> cleanPlateParams()
{
    // Fusion Clean Plate（手册 Ch.50）：和 DK 并联双分支，素材同时
    // 进清洁板和 DK，清洁板输出进 DK 的品红 Clean Plate 口。
    // 吸色在查看器：左侧吸管点一下绿幕、或框选工具拖框住一块
    // 干净绿幕，颜色自动填进下面 RGB（数值只是辅助微调）。
    // 第二轮：Color=差分法、Ranges=色度范围（框选累积，
    // Reset 清空）；Grow 按距离传播、Fill 兜底；输出带 alpha
    // 有效性（透明洞=没填满）。
    QVector<ParamDef> params = {
        pEnum("view_mode", "查看（View Mode）", "幕布", "plate",
              {opt("plate", "清洁板（Plate）"),
               opt("pre_matte", "幕布识别（Pre-Matte）")},
              "Plate 看生成的底板；Pre-Matte 看幕布识别灰度"
              "（白=认成幕布，含垃圾蒙版/裁切口径），调阈值时"
              "切这个看。识别视图输出是灰度图，接 DK 前切回 "
              "Plate。"),
        pEnum("method", "取样方法（Method）", "幕布", "color",
              {opt("color", "颜色（Color）"),
               opt("ranges", "范围（Ranges）")},
              "Color 差分法识别幕布（看主通道优势量，明暗不均"
              "也不怕），幕布均匀时用；Ranges 色度范围法，框选"
              "多次累积范围，幕布有阴影/色差时用。"),
        pDouble("bg_r", "背景色 R（Background Color）", "幕布", 0, 0,
                255, 1,
                "幕布颜色红色分量。别手填：选左侧吸管在查看器点"
                "绿幕，或框选拖住一块干净绿幕，自动填好。默认"
                "纯绿只是占位，没吸色前别当真。"),
        pDouble("bg_g", "背景色 G", "幕布", 255, 0, 255, 1,
                "幕布颜色绿色分量，吸管/框选自动填。"),
        pDouble("bg_b", "背景色 B", "幕布", 0, 0, 255, 1,
                "幕布颜色蓝色分量，吸管/框选自动填。"),
        pBool("lock_picking", "锁定取样（Lock Color Picking）", "幕布",
              false,
              "锁定后吸管/框选不再改背景色和范围，防调参时误点"
              "冲掉好不容易吸准的颜色。"),
        pDouble("threshold_low", "阈值低（Matte Threshold Low）",
                "幕布", 0.25, 0, 1, 0.01,
                "幕布识别下限：像幕布程度低于它算前景（要填补的"
                "洞），高于阈值高算幕布，中间渐变。识别漏了幕布"
                "就调低，前景被吃就调高。"),
        pDouble("threshold_high", "阈值高（Matte Threshold High）",
                "幕布", 0.55, 0, 1, 0.01,
                "幕布识别上限，须大于阈值低。两值拉开边缘更软，"
                "收窄更硬。"),
        pDouble("range_width", "范围宽度（Ranges）", "幕布", 0.12, 0,
                1, 0.01,
                "只在 Ranges 方法生效：累积色度范围外再宽容多少，"
                "调大认的幕布色差更宽。框选幕布会把框内色度范围"
                "累积进来（多次框不同明暗的幕布），面板下方按钮"
                "可重置范围。"),
        pBool("range_sampled", "已累积范围取样", "幕布", false,
              "框选幕布后自动打开：Ranges/预蒙版按累积的色度"
              "范围认幕布。关掉=只用背景色单点。"),
        pDouble("erode", "腐蚀（Erode）", "边缘", 1, 0, 128, 0.5,
                "收缩幕布识别区（像素），吃掉前景边缘沾的幕布色"
                "小点，防底板带前景残影。"),
        pDouble("grow_edges", "扩边（Grow Edges）", "边缘", 32, 0,
                256, 1,
                "幕布色往主体洞里传播的距离（像素）：离幕布"
                "这么远内的洞被填上，洞大就调大。"),
        pBool("fill", "填补（Fill）", "边缘", true,
              "开：Grow 没够到的剩余洞也用周围幕布色兜底填满，"
              "底板一整块；关：剩余洞留透明（DK 该处回退全局"
              "标尺），能看出洞的形状查识别对不对。"),
        pInt("crop_left", "裁切左（Crop Left）", "边缘", 0, 0, 2048,
             "左边多少像素排除在底板外（透明无效区），挡画面"
             "边缘的黑边/标记。"),
        pInt("crop_bottom", "裁切下（Crop Bottom）", "边缘", 0, 0,
             2048, "下边裁切像素数。"),
        pInt("crop_right", "裁切右（Crop Right）", "边缘", 0, 0,
             2048, "右边裁切像素数。"),
        pInt("crop_top", "裁切上（Crop Top）", "边缘", 0, 0, 2048,
             "上边裁切像素数。"),
        pEnum("time_mode", "时间模式（Time Mode）", "时间", "sequence",
              {opt("sequence", "序列（Sequence）"),
               opt("hold_frame", "保持帧（Hold Frame）")},
              "Sequence 每帧现算底板；Hold Frame 用指定帧的底板"
              "全段复用（机位不动、幕布光不变时更稳，预览切帧"
              "底板也不变）。"),
        pInt("hold_frame", "保持帧号（Hold Frame）", "时间", 0, 0,
             200000,
             "保持模式用时间线全局第几帧算底板（从 0 数），挑"
             "主体占画面最小的那帧。超出素材范围会报错。"),
        pBool("garbage_invert", "反转垃圾蒙版", "输入", false,
              "垃圾蒙版白=排除区（强制填补）；反转后黑=排除区。"),
    };
    // 累积色度范围读数：框选后才显示，数值可微调。
    for (const char *key :
         {"range_min_r", "range_min_g", "range_min_b", "range_max_r",
          "range_max_g", "range_max_b"}) {
        ParamDef def = pDouble(key, key, "幕布", 0, 0, 1, 0.001,
                               "累积色度范围（框选幕布自动写入），"
                               "重置范围按钮可清空。");
        def.visibleWhenKey = QStringLiteral("range_sampled");
        def.visibleWhenValue = true;
        params.append(def);
    }
    return params;
}

inline QVector<ParamTabDef> cleanPlateTabs()
{
    return {{QStringLiteral("幕布"), {QStringLiteral("幕布")}},
            {QStringLiteral("边缘"), {QStringLiteral("边缘")}},
            {QStringLiteral("时间/输入"),
             {QStringLiteral("时间"), QStringLiteral("输入")}}};
}

inline QVector<ParamDef> deltaKeyerParams()
{
    // Fusion Delta Keyer（手册 Ch.50）：颜色差分抠像。素材进橙口，
    // 清洁板输出进品红口（可选但推荐，逐像素背景参考）；没接板
    // 就用吸的背景色。吸色同清洁板：左侧吸管点绿幕或框选拖框。
    QVector<ParamDef> params = {
        pEnum("view_mode", "查看（View Mode）", "Key", "final",
              {opt("final", "最终结果（Final）"),
               opt("pre_matte", "预蒙版（Pre-Matte）"),
               opt("matte", "蒙版（Matte，合并前）"),
               opt("final_alpha", "最终 Alpha（Final Alpha）")},
              "只改前景输出的显示：Final 正常结果；Matte 看"
              "垃圾/实心/效果蒙版合并前的 alpha 调阈值；最终 "
              "Alpha 看合并后。非 Final 时 fg 是灰度图，导出/"
              "接下游前切回 Final（状态栏会警告）。"),
        pDouble("bg_r", "背景色 R（Background Color）", "Key", 0, 0,
                255, 1,
                "幕布颜色红色分量。别手填：左侧吸管点绿幕或框选"
                "拖住干净绿幕自动填。接了清洁板时逐像素以板子"
                "为准，这个色决定哪条通道是幕布通道，要和清洁"
                "板吸同一处。默认纯绿只是占位。"),
        pDouble("bg_g", "背景色 G", "Key", 255, 0, 255, 1,
                "幕布颜色绿色分量，吸管/框选自动填。"),
        pDouble("bg_b", "背景色 B", "Key", 0, 0, 255, 1,
                "幕布颜色蓝色分量，吸管/框选自动填。"),
        pBool("lock_picking", "锁定取样（Lock Color Picking）", "Key",
              false, "锁定后吸管/框选不再改背景色和范围。"),
        pDouble("gain", "增益（Gain）", "Key", 1, 0.5, 2, 0.01,
                "幕布分离标尺倍率，在 1 附近微调：调大背景更透"
                "（发丝可能被吃），调小前景更实（背景可能残留）。"),
        pDouble("balance", "平衡（Balance）", "Key", 0.5, 0, 1, 0.01,
                "另两条通道怎么合成参考：0 取较小者，1 取较大者，"
                "0.5 平均。它同时改分子分母，挪完 Gain 最佳点会"
                "漂，看 alpha 图调。"),
        pDouble("pre_blur", "预模糊（Pre-Blur）", "Key", 0, 0, 3,
                0.1,
                "算 alpha 前先模糊素材和清洁板（像素），压噪点"
                "让蒙版不抖；太大吃发丝。"),
        pBool("pre_matte_enable", "启用预蒙版（Pre-Matte）", "预蒙版",
              false,
              "抠像前先把认出的幕布区拉匀到背景色/板子色，幕布"
              "不均匀时开；接了清洁板通常不用开。"),
        pDouble("pre_threshold_low", "预阈值低（Threshold Low）",
                "预蒙版", 0.25, 0, 1, 0.01,
                "预蒙版幕布识别下限，低于算前景不拉匀。"),
        pDouble("pre_threshold_high", "预阈值高（Threshold High）",
                "预蒙版", 0.55, 0, 1, 0.01,
                "预蒙版幕布识别上限，高于算幕布拉匀。"),
        pDouble("pre_soft_range", "柔和范围（Soft Range）", "预蒙版",
                0.1, 0, 1, 0.01,
                "预蒙版边缘渐变宽度，调大过渡更软。"),
        pDouble("pre_erode", "预腐蚀（Erode）", "预蒙版", 0, 0, 64,
                0.5,
                "收缩预蒙版幕布区（像素），防预蒙版啃前景边缘。"),
        pDouble("pre_matte_blur", "预模糊（Blur）", "预蒙版", 0, 0, 3,
                0.1, "柔化预蒙版边缘（像素）。"),
        pDouble("range_width", "范围宽度（Ranges）", "预蒙版", 0.12, 0,
                1, 0.01,
                "框选累积色度范围后，预蒙版按范围认幕布；这个值"
                "是范围外再宽容多少。面板下方按钮可重置范围。"),
        pBool("range_sampled", "已累积范围取样", "预蒙版", false,
              "框选幕布后自动打开：预蒙版按累积色度范围认幕布。"
              "关掉=只用背景色单点。"),
        pDouble("matte_threshold_low", "阈值低（Threshold Low）",
                "蒙版", 0, 0, 1, 0.01,
                "alpha 低于它直接变 0，清背景残雾。"),
        pDouble("matte_threshold_high", "阈值高（Threshold High）",
                "蒙版", 1, 0, 1, 0.01,
                "alpha 高于它直接变 1，前景更实。"),
        pDouble("restore_fringe", "恢复边缘（Restore Fringe）",
                "蒙版", 0, 0, 1, 0.01,
                "把阈值切掉的边缘半透明按比例找回来（带宽随"
                "腐蚀量自适应），清理后发丝变秃时调。"),
        pDouble("erode_dilate", "腐蚀/扩张（Erode/Dilate）", "蒙版",
                0, -32, 32, 0.5,
                "蒙版边缘整体收缩（负）或扩张（正），像素，支持"
                "半像素。去绿边常用 -1 左右。"),
        pDouble("matte_blur", "蒙版模糊（Blur）", "蒙版", 0, 0, 3,
                0.1, "柔化 alpha 边缘（像素）。"),
        pDouble("clean_foreground", "清前景（Clean Foreground）",
                "蒙版", 0, 0, 1, 0.01,
                "填主体内部浅灰半透区，主体更实心；低 alpha "
                "边缘不动。"),
        pDouble("clean_background", "清背景（Clean Background）",
                "蒙版", 0, 0, 1, 0.01,
                "压背景弱 alpha 残留，背景更干净；主体实心区"
                "几乎不动。"),
        pEnum("replace_mode", "替换模式（Replace Mode）", "蒙版",
              "source",
              {opt("none", "不补（None）"),
               opt("source", "原图（Source）"),
               opt("hard_color", "硬补色（Hard Color）"),
               opt("soft_color", "软补色（Soft Color）")},
              "Matte 操作把 alpha 改大后，新露出像素的颜色"
              "来源：原图 / 全补替换色 / 按改大量补替换色。"),
        pDouble("replace_r", "替换色 R（Replace Color）", "蒙版", 0, 0,
                255, 1, "硬/软补色用的颜色红色分量。"),
        pDouble("replace_g", "替换色 G", "蒙版", 255, 0, 255, 1,
                "替换色绿色分量。"),
        pDouble("replace_b", "替换色 B", "蒙版", 0, 0, 255, 1,
                "替换色蓝色分量。"),
        pDouble("spill_amount", "溢色抑制（Spill）", "边缘", 0.5, 0,
                1, 0.01,
                "只压前景边缘带沾的幕布色，主体内部不动：调大"
                "绿边更净，太大边缘发灰。"),
        pDouble("spill_balance", "溢色平衡（Spill Balance）", "边缘",
                0.5, 0, 1, 0.01,
                "削掉的幕布色补回另两条通道的比例，调肤色偏向。"),
        pBool("garbage_invert", "反转垃圾蒙版", "输入", false,
              "垃圾蒙版白=强制透明；反转后黑=强制透明。"),
        pBool("solid_invert", "反转实心蒙版", "输入", false,
              "实心蒙版白=强制不透明；反转后黑=强制不透明。"),
        pEnum("solid_priority", "重叠优先级", "输入", "solid_wins",
              {opt("solid_wins", "实心优先（Solid）"),
               opt("garbage_wins", "垃圾优先（Garbage）")},
              "垃圾与实心蒙版重叠区听谁的。"),
        pBool("solid_replace_enable", "实心区补色（Solid Replace）",
              "输入", false,
              "开：实心蒙版救回的区域前景色换成下面指定色，"
              "不带被溢色抑制削过的颜色。"),
        pDouble("solid_replace_r", "实心补色 R", "输入", 128, 0, 255, 1,
                "实心区补色红色分量。"),
        pDouble("solid_replace_g", "实心补色 G", "输入", 128, 0, 255, 1,
                "实心补色绿色分量。"),
        pDouble("solid_replace_b", "实心补色 B", "输入", 128, 0, 255, 1,
                "实心补色蓝色分量。"),
    };
    for (const char *key :
         {"range_min_r", "range_min_g", "range_min_b", "range_max_r",
          "range_max_g", "range_max_b"}) {
        ParamDef def = pDouble(key, key, "预蒙版", 0, 0, 1, 0.001,
                               "累积色度范围（框选幕布自动写入），"
                               "重置范围按钮可清空。");
        def.visibleWhenKey = QStringLiteral("range_sampled");
        def.visibleWhenValue = true;
        params.append(def);
    }
    return params;
}

inline QVector<ParamTabDef> deltaKeyerTabs()
{
    return {{QStringLiteral("Key"), {QStringLiteral("Key")}},
            {QStringLiteral("预蒙版"), {QStringLiteral("预蒙版")}},
            {QStringLiteral("蒙版"), {QStringLiteral("蒙版")}},
            {QStringLiteral("边缘"), {QStringLiteral("边缘")}},
            {QStringLiteral("输入"), {QStringLiteral("输入")}}};
}

inline QVector<ParamDef> erodeDilateParams()
{
    // 面板顺序即执行叠加顺序：实边 → 虚边 → Both。
    // 默认只开 A 通道（Fusion 默认 RGBA 全开，这里防 fg 颜色边缘被吃）。
    return {
        pBool("channel_r", "R 通道", "通道", false,
              "fg 路径的红色通道跟 Amount（Both）走。默认关，"
              "防前景颜色边缘被吃。"),
        pBool("channel_g", "G 通道", "通道", false,
              "fg 路径的绿色通道跟 Amount（Both）走。默认关。"),
        pBool("channel_b", "B 通道", "通道", false,
              "fg 路径的蓝色通道跟 Amount（Both）走。默认关。"),
        pBool("channel_a", "A 通道", "通道", true,
              "alpha 路径总开关：关掉则 alpha 原样输出，"
              "三个 Amount 不生效。"),
        pEnum("filter", "形状 Filter", "边缘", "circle",
              {opt("box", "Box（方形）"), opt("linear", "Linear（线性衰减）"),
               opt("gaussian", "Gaussian（高斯衰减）"),
               opt("circle", "Circle（圆形）")},
              "结构元形状：Box 拐角方、Circle 拐角圆、"
              "Linear/Gaussian 边缘带衰减。默认 Circle。"),
        pBool("lock_xy", "锁定 X/Y（Lock X/Y）", "边缘", true,
              "锁定：每个 Amount 一条滑杆，X/Y 同量；"
              "解锁：每个 Amount 分 X/Y 两条，共六条。"),
        pAmount("amount_solid", "Amount（实边）",
                "只动实心边界（alpha≥0.99）：正数实心往外长，"
                "最多长到虚边为止（半透明带压成硬边）；负数实心往里收，"
                "可以收没，之后峰值继续降。无实心的发丝区正数抬峰值、"
                "可长回实心。单位图宽分数，滑杆 ±0.01，手动输入可到 ±1。",
                true),
        pAmount("amount_solid_x", "Amount（实边）X",
                "实边横向位移，规则同锁定版 Amount（实边）。", false),
        pAmount("amount_solid_y", "Amount（实边）Y",
                "实边纵向位移，规则同锁定版 Amount（实边）。", false),
        pAmount("amount_soft", "Amount（虚边）",
                "只动最外边界（alpha≤0.01）：正数半透明带往外摊；"
                "负数往里收，最多收到与实边重合（变硬边），不吃实心。"
                "单位图宽分数，滑杆 ±0.01，手动输入可到 ±1。",
                true),
        pAmount("amount_soft_x", "Amount（虚边）X",
                "虚边横向位移，规则同锁定版 Amount（虚边）。", false),
        pAmount("amount_soft_y", "Amount（虚边）Y",
                "虚边纵向位移，规则同锁定版 Amount（虚边）。", false),
        pAmount("amount_both", "Amount（Both）",
                "实边虚边一起动（Fusion 默认效果）：正数整体扩张、"
                "负数整体收缩，半透明带宽保持。fg 路径只跟这个走。"
                "接强度图口可逐像素缩放三个 Amount 的位移量"
                "（白全量/黑不动/灰按比例）。"
                "单位图宽分数，滑杆 ±0.01，手动输入可到 ±1。",
                true),
        pAmount("amount_both_x", "Amount（Both）X",
                "Both 横向位移，fg 路径也跟这个走。", false),
        pAmount("amount_both_y", "Amount（Both）Y",
                "Both 纵向位移，fg 路径也跟这个走。", false),
        pDouble("blend", "混合 Blend", "混合", 1.0, 0.0, 1.0, 0.01,
                "处理结果与原图的混合比例，1 = 全用处理结果。"),
    };
}


#include "node_types_copycat.h"

inline PortDef effectMaskPort()
{
    return inPort("effect_mask", "效果蒙版", PortType::Mask, "effectMask",
                  true, "蓝口：按蒙版亮度限制效果范围，不接 = 全画面生效。");
}

} // namespace detail

// ---- 参数页签划分（CC 2026-12-12，参考 Fusion）---------------------------
// 只给参数多、一屏放不下的节点分页签；粗选/OCIO/色域/通道模型/
// 合成参数少（一屏放得开）不加导航。页签内仍是原来的分组卡片。
inline QVector<ParamTabDef> loaderTabs()
{
    // Fusion Loader: File / Import / Format。
    return {{QStringLiteral("文件"),
             {QStringLiteral("素材"), QStringLiteral("范围")}},
            {QStringLiteral("导入"), {QStringLiteral("画面"), QStringLiteral("Alpha")}},
            {QStringLiteral("色彩"), {QStringLiteral("色彩")}}};
}
inline QVector<ParamTabDef> matteTabs()
{
    return {{QStringLiteral("抠像"),
             {QStringLiteral("预设"), QStringLiteral("模型"),
              QStringLiteral("抠像")}},
            {QStringLiteral("时间记忆"), {QStringLiteral("时间记忆")}}};
}
inline QVector<ParamTabDef> refineTabs()
{
    return {{QStringLiteral("精修"),
             {QStringLiteral("模型"), QStringLiteral("精修")}},
            {QStringLiteral("边缘"), {QStringLiteral("边缘")}}};
}
inline QVector<ParamTabDef> exportTabs()
{
    return {{QStringLiteral("格式"),
             {QStringLiteral("格式"), QStringLiteral("EXR"),
              QStringLiteral("内容")}},
            {QStringLiteral("输出"),
             {QStringLiteral("输出"), QStringLiteral("范围")}}};
}
inline QVector<ParamTabDef> colorCorrectorTabs()
{
    // Fusion ColorCorrector: Correction / Ranges / Options；四段
    // 色轮各一页（每段 10 个滑杆正好一屏），色阶/直方图/Alpha
    // 归一页，范围/六色抑制归一页。
    return {{QStringLiteral("整体"),
             {QStringLiteral("整体（Colors）")}},
            {QStringLiteral("阴影"),
             {QStringLiteral("阴影（Colors）")}},
            {QStringLiteral("中间调"),
             {QStringLiteral("中间调（Colors）")}},
            {QStringLiteral("高光"),
             {QStringLiteral("高光（Colors）")}},
            {QStringLiteral("色阶"),
             {QStringLiteral("色阶（Levels）"),
              QStringLiteral("直方图（Histogram）"),
              QStringLiteral("Alpha")}},
            {QStringLiteral("范围"),
             {QStringLiteral("范围（Ranges）"),
              QStringLiteral("六色抑制（Suppress）")}}};
}


// ---- 注册表 ---------------------------------------------------------------
inline const QVector<NodeTypeDef> &nodeTypeRegistry()
{
    using namespace detail;
    static const QVector<NodeTypeDef> registry = {
        {QStringLiteral("loader"), QStringLiteral("导入素材"),
         QStringLiteral("输入"),
         QStringLiteral("导入视频/图片序列（Fusion Loader 式）；"
                        "自备蒙版也用它导，接紫口当蒙版。"),
         QColor(0x2e, 0x7d, 0x5b), QStringLiteral("loaderNode"),
         {effectMaskPort()}, // Fusion Loader 式效果蒙版输入（可选）
         {outPort("image", "图像", PortType::Image, "导入的素材序列。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha", "素材自带 alpha。")},
         loaderParams(), loaderTabs()},
        {QStringLiteral("select"), QStringLiteral("粗选跟踪"),
         QStringLiteral("抠像"),
         QStringLiteral("SAM2/SAM3 打点/框选跟踪，出粗 mask。"),
         QColor(0x3a, 0x6e, 0xa5), QStringLiteral("sam2Track"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：要跟踪的素材序列。"),
          inPort("mask", "初始蒙版", PortType::Mask, "mask", true,
                 "紫口（可选）：已有粗蒙版时接这里当初始提示，"
                 "自备蒙版用导入节点导。"),
          effectMaskPort()},
         {outPortRole("mask", "蒙版", PortType::Mask, "mask", "跟踪出的粗 mask 序列。")},
         selectParams(),
         {{QStringLiteral("常用参数"), {QStringLiteral("模型"),
              QStringLiteral("预览"), QStringLiteral("提示"),
              QStringLiteral("跟踪")}},
          {QStringLiteral("高级参数"),
           {QStringLiteral("高级跟踪"), QStringLiteral("性能"),
            QStringLiteral("提示（原始数据）")}}}},
        {QStringLiteral("rotoBrush"), QStringLiteral("Roto画笔"),
         QStringLiteral("抠像"),
         QStringLiteral("AE Roto Brush 式：前景/背景笔触即时分割预览，"
                        "按锚点分段双向传播到整段，精修笔经 ViTMatte 出软 alpha，"
                        "可冻结整段缓存。"),
         QColor(0x2f, 0x8a, 0x62), QStringLiteral("rotoBrush"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：要抠的素材序列。")},
         {outPortRole("fg", "前景", PortType::Fg, "foreground", "带 alpha 的 straight 前景序列。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha", "灰度 8 位 Alpha 序列。")},
         rotoBrushParams(), rotoBrushTabs()},
        {QStringLiteral("matte"), QStringLiteral("抠像"),
         QStringLiteral("抠像"),
         QStringLiteral("时间抠像：MatAnyone 1/2/E、SAM2Matting、mam2近似管线、MAM2原版，出前景 + alpha。粗蒙版可选，没连自动生成首帧蒙版。"),
         QColor(0x6a, 0x4c, 0x93), QStringLiteral("matanyone2Matte"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：原片素材序列。"),
          inPort("mask", "粗选蒙版", PortType::Mask, "mask", true,
                 "紫口（可选）：粗选跟踪出的 mask（或自备蒙版）。"
                 "没连时自动生成首帧蒙版（MatAnyone/SAM2Matting/mam2近似）。"),
          effectMaskPort()},
         {outPortRole("fg", "前景", PortType::Fg, "foreground", "抠出的前景序列。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha", "抠出的 alpha 序列。")},
         matteParams(), matteTabs()},
        {QStringLiteral("corridorkey"), QStringLiteral("CorridorKey 抠像"),
         QStringLiteral("抠像"),
         QStringLiteral("CorridorKey 绿幕/蓝幕神经网络抠像（1.0 绿/蓝、"
                        "2.0 原生分辨率）：粗蒙版提示可选，不连也能跑，"
                        "出已去溢色前景 + 已清理 Alpha（非商用）。"),
         QColor(0x0e, 0x7c, 0x61), QStringLiteral("corridorKeyMatte"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：绿幕/蓝幕原片素材序列（sRGB/Rec709）。"),
          inPort("mask", "粗蒙版提示", PortType::Mask, "mask",
                 true,
                 "紫口（可选）：粗蒙版提示（AlphaHint），粗选跟踪的 mask "
                 "就行；不连也能跑（2.0 无 hint，1.0 自动生成 hint）。"),
          effectMaskPort()},
         {outPortRole("fg", "前景", PortType::Fg, "foreground",
                  "已去溢色的 straight 前景序列。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha",
                  "已去小岛清理的 Alpha 序列。")},
         corridorKeyParams()},
        {QStringLiteral("refine"), QStringLiteral("精修"),
         QStringLiteral("抠像"),
         QStringLiteral("软 alpha 精修：ViTMatte-B / PixelMatte PRX-7B / HiDream-8B FP8。蒙版可选，硬边/软边自动识别转 trimap。"),
         QColor(0x8e, 0x44, 0xad), QStringLiteral("vitmatteRefine"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：原片素材序列。"),
          inPort("mask", "蒙版", PortType::Mask, "mask", true,
                 "紫口（可选）：粗选 mask 或抠像 alpha，当 trimap 来源。"
                 "没连时全灰 trimap（整图未知带），质量不如有蒙版。"),
          effectMaskPort()},
         {outPortRole("fg", "前景", PortType::Fg, "foreground", "精修后的前景。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha", "精修后的软 alpha。")},
         refineParams(), refineTabs()},
        {QStringLiteral("refFrame"), QStringLiteral("参考单帧抠图"),
         QStringLiteral("抠像"),
         QStringLiteral("单图自动抠图：BiRefNet 通用分割 / HR-Matting / "
                        "Lucida 只连素材就出软 alpha，自己选主体，"
                        "不看上游粗选。"),
         QColor(0x3a, 0x8a, 0x6a), QStringLiteral("modelNode"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：要抠的素材序列（逐帧单图抠）。"),
          effectMaskPort()},
         {outPortRole("fg", "前景", PortType::Fg, "foreground", "抠出的前景序列。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha", "抠出的软 alpha 序列。")},
         refFrameParams()},
        {QStringLiteral("autoMatte"), QStringLiteral("自动抠像"),
         QStringLiteral("抠像"),
         QStringLiteral("不选目标自动去背：RVM 只连素材就能跑；"
                        "BackgroundMattingV2 需空背景 plate。"),
         QColor(0x2e, 0x8a, 0x7a), QStringLiteral("modelNode"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：要去背的素材序列。"),
          inPort("background", "空背景", PortType::Image, "reference",
                 true,
                 "品红口（可选）：BackgroundMattingV2 的空背景 plate，"
                 "单帧就行；其他模型不用连。"),
          effectMaskPort()},
         {outPortRole("fg", "前景", PortType::Fg, "foreground", "自动抠出的前景序列。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha", "自动抠出的 alpha 序列。")},
         autoMatteParams()},
        {QStringLiteral("inpaint"), QStringLiteral("擦除修复"),
         QStringLiteral("修复"),
         QStringLiteral("擦掉标记/道具并修复：LaMa 快速，PowerPaint "
                        "文本引导重绘。素材 + 擦除蒙版（白=擦掉）。"),
         QColor(0xa5, 0x6a, 0x2e), QStringLiteral("modelNode"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：要修复的素材序列。"),
          inPort("mask", "擦除蒙版", PortType::Mask, "mask", false,
                 "紫口：要擦掉的区域蒙版（白=擦掉），单帧广播或逐帧。"),
          effectMaskPort()},
         {outPort("image", "图像", PortType::Image, "修复后的整图序列。")},
         inpaintParams()},
        {QStringLiteral("export"), QStringLiteral("导出"),
         QStringLiteral("输出"),
         QStringLiteral("导出 PNG/EXR/ProRes/MP4 预览。"),
         QColor(0xa5, 0x3a, 0x3a), QStringLiteral("export"),
         {inPort("fg", "前景", PortType::Fg, "foreground", false,
                 "绿口：要导出的前景序列。"),
          inPort("alpha", "Alpha", PortType::Alpha, "alpha", false,
                 "青口：要导出的 alpha 序列。")},
         {outPort("image", "图像", PortType::Image,
                  "导出结果预览（可再接下游）。")},
         exportParams(), exportTabs()},
        {QStringLiteral("colorCorrector"), QStringLiteral("调色"),
         QStringLiteral("色彩"),
         QStringLiteral("Fusion ColorCorrector 式调色：四段色轮/色阶/"
                        "直方图/六色抑制。"),
         QColor(0xb0, 0x6a, 0x1e), QStringLiteral("colorCorrector"),
         {inPort("image", "图像", PortType::Image, "background", false,
                 "橙口：要调色的图像序列。"),
          inPort("match_mask", "Match 蒙版", PortType::Mask, "mask",
                 true, "紫口（可选）：Match 只统计蒙版内区域。"),
          inPort("match_reference", "Match 参考", PortType::Image,
                 "reference", true,
                 "品红口（可选）：直方图 Match 的参考素材，"
                 "接了就不用填 reference_pattern。"),
          effectMaskPort()},
         {outPort("image", "图像", PortType::Image, "调色后的图像序列。")},
         colorCorrectorParams(), colorCorrectorTabs()},
        {QStringLiteral("ocioColorSpace"), QStringLiteral("OCIO 色彩转换"),
         QStringLiteral("色彩"),
         QStringLiteral("OCIOColorSpace：config + 源/目标空间 + Look，"
                        "ACES 靠 config 的 Output 空间。"),
         QColor(0x1e, 0x7a, 0x8c), QStringLiteral("ocioColorSpace"),
         {inPort("image", "图像", PortType::Image, "background", false,
                 "橙口：要转换的图像序列。"),
          effectMaskPort()},
         {outPort("image", "图像", PortType::Image, "转换后的图像序列。")},
         ocioParams()},
        {QStringLiteral("gamut"), QStringLiteral("色域/转线性"),
         QStringLiteral("色彩"),
         QStringLiteral("Fusion Gamut 式色域转换与转线性。"),
         QColor(0x2a, 0x8c, 0x6a), QStringLiteral("gamut"),
         {inPort("image", "图像", PortType::Image, "background", false,
                 "橙口：要转色域/转线性的图像序列。"),
          effectMaskPort()},
         {outPort("image", "图像", PortType::Image, "转换后的图像序列。")},
         gamutParams()},
        {QStringLiteral("colorSpace"), QStringLiteral("通道模型"),
         QStringLiteral("色彩"),
         QStringLiteral("Fusion ColorSpace 式通道模型互转"
                        "（HSV/YUV/XYZ 等）。"),
         QColor(0x5a, 0x6e, 0x2a), QStringLiteral("colorSpace"),
         {inPort("image", "图像", PortType::Image, "background", false,
                 "橙口：要转通道模型的图像序列。"),
          effectMaskPort()},
         {outPort("image", "图像", PortType::Image, "转换后的图像序列。")},
         colorSpaceParams()},
        {QStringLiteral("merge"), QStringLiteral("合成"),
         QStringLiteral("合成"),
         QStringLiteral("Fusion Merge 式合成：前景 over 背景，"
                        "效果蒙版限制区域。"),
         QColor(0x7a, 0x3a, 0x5e), QStringLiteral("merge"),
         {inPort("background", "背景", PortType::Image, "background",
                 false, "橙口：背景素材序列。"),
          inPort("foreground", "前景", PortType::Fg, "foreground",
                 false, "绿口：带 alpha 的前景序列。"),
          effectMaskPort()},
          {outPort("image", "图像", PortType::Image, "合成结果序列。")},
          mergeParams()},
        {QStringLiteral("polygon"), QStringLiteral("多边形蒙版"),
         QStringLiteral("遮罩"), QStringLiteral("Fusion Polygon 多边形遮罩。"),
         QColor(0x48, 0x76, 0x9b), QStringLiteral("polygonMask"),
         {effectMaskPort()},
         {outPortRole("mask", "蒙版", PortType::Mask, "mask", "多边形蒙版序列。")},
         maskParams(true, false)},
        {QStringLiteral("ellipse"), QStringLiteral("椭圆蒙版"),
         QStringLiteral("遮罩"), QStringLiteral("Fusion Ellipse 椭圆遮罩。"),
         QColor(0x48, 0x76, 0x9b), QStringLiteral("ellipseMask"),
         {effectMaskPort()},
         {outPortRole("mask", "蒙版", PortType::Mask, "mask", "椭圆蒙版序列。")},
         maskParams(false, false)},
        {QStringLiteral("rectangle"), QStringLiteral("矩形蒙版"),
         QStringLiteral("遮罩"), QStringLiteral("Fusion Rectangle 矩形遮罩。"),
         QColor(0x48, 0x76, 0x9b), QStringLiteral("rectangleMask"),
         {effectMaskPort()},
         {outPortRole("mask", "蒙版", PortType::Mask, "mask", "矩形蒙版序列。")},
         maskParams(false, true)},
        {QStringLiteral("cleanplate"),
         QStringLiteral("清洁板（Clean Plate）"),
         QStringLiteral("抠像"),
         QStringLiteral("Fusion Clean Plate：生成只有幕布的参考底板，"
                        "输出接 DK 抠像的品红清洁板口（和 DK 并联，"
                        "素材同时进两边）。"),
         QColor(0x2d, 0x7c, 0x70), QStringLiteral("cleanPlate"),
         {inPort("image", "素材（Input）", PortType::Image,
                 "background", false,
                 "橙口：绿幕或蓝幕素材，和 DK 的素材口接同一路。"),
          inPort("garbage_mask", "垃圾蒙版（Garbage Matte）",
                 PortType::Mask, "garbage", true,
                 "灰口（可选）：白=排除区，该区不算幕布、强制"
                 "填补（如话筒杆、标记点）。"),
          effectMaskPort()},
         {outPortRole("image", "清洁板", PortType::Image, "reference",
                      "品红口：参考底板，接 DK 抠像的清洁板口。")},
         cleanPlateParams(), cleanPlateTabs()},
        {QStringLiteral("deltaKeyer"),
         QStringLiteral("DK 抠像（Delta Keyer）"),
         QStringLiteral("抠像"),
         QStringLiteral("Fusion Delta Keyer 颜色差分抠像：吸幕布色"
                        "出 alpha，接清洁板逐像素参考更准。"),
         QColor(0x1f, 0x8a, 0x5b), QStringLiteral("deltaKeyer"),
         {inPort("image", "素材（Input）", PortType::Image,
                 "background", false,
                 "橙口：要抠的绿幕/蓝幕素材。"),
          inPort("garbage_mask", "垃圾蒙版（Garbage Matte）",
                 PortType::Mask, "garbage", true,
                 "灰口（可选）：白=强制透明（挡话筒、标记）。"),
          inPort("solid_mask", "实心蒙版（Solid Matte）",
                 PortType::Mask, "solid", true,
                 "白口（可选）：白=强制不透明（保住被吃掉的"
                 "前景块）。"),
          inPort("clean_plate", "清洁板（Clean Plate）",
                 PortType::Image, "reference", true,
                 "品红口（可选，推荐）：接清洁板节点的输出，"
                 "逐像素幕布参考，幕布不均匀也抠得净。"),
          effectMaskPort()},
         {outPortRole("fg", "前景 fg", PortType::Fg, "foreground",
                  "抠好的前景（带 alpha）。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha",
                  "抠像 alpha。")},
         deltaKeyerParams(), deltaKeyerTabs()},
        {QStringLiteral("erodeDilate"),
         QStringLiteral("边缘收缩/扩张"),
         QStringLiteral("抠像"),
         QStringLiteral("Fusion Erode Dilate 式边缘收缩/扩张："
                        "fg/alpha 分路，实边/虚边/Both 三个 Amount。"),
         QColor(0x2a, 0x6e, 0x8c), QStringLiteral("erodeDilate"),
         {inPort("fg", "前景 fg", PortType::Fg, "foreground", true,
                 "绿口（可选）：前景序列，只跟 Amount（Both）和 "
                 "RGB 开关走。不接就不出 fg。"),
          inPort("alpha", "Alpha", PortType::Alpha, "alpha", true,
                 "青口（可选）：alpha 序列，三个 Amount 顺序叠加。"
                 "不接就不出 alpha。fg/alpha 至少接一条。"),
          inPort("strength", "强度图", PortType::Mask, "strength", true,
                 "黄口（可选）：黑白/灰度图，逐像素缩放三个 "
                 "Amount（实边/虚边/Both）各自的位移量——白=全量、"
                 "黑=不动、灰=按比例，边缘只挪相应比例（不是结果"
                 "混合，不双边）。fg 只跟 Both，强度对 fg 的 Both "
                 "同样生效。不接 = 全白全量。"),
          effectMaskPort()},
         {outPortRole("fg", "前景 fg", PortType::Fg, "foreground",
                  "处理后的前景序列（只在接了 fg 时产出）。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha",
                  "处理后的 alpha 序列（只在接了 alpha 时产出）。")},
         erodeDilateParams()},
        {QStringLiteral("copycatTrain"),
         QStringLiteral("样本训练（CopyCat）"),
         QStringLiteral("抠像"),
         QStringLiteral("Nuke CopyCat 式样本学习：标记几帧修好的 "
                        "alpha 当样本，现场训一个只懂这条片子的小"
                        "网络，产出 .mbcat 模型文件（无图像输出）。"),
         QColor(0x7a, 0x4e, 0x9e), QStringLiteral("copycatTrain"),
         {inPort("image", "素材（Input）", PortType::Image,
                 "background", false,
                 "橙口：要学的素材序列（Input）。"),
          inPort("ground_truth", "正确答案（Ground Truth）",
                 PortType::Alpha, "alpha", false,
                 "青口：修好的标准 alpha 序列（Ground Truth），"
                 "和素材同段同尺寸；样本帧从这两路取。"),
          inPort("preview", "预览（Preview）", PortType::Image,
                 "reference", true,
                 "品红口（可选）：三联预览图取材的参考序列，"
                 "不接就用样本帧本身。")},
         {},
         copycatTrainParams(), copycatTrainTabs()},
        {QStringLiteral("copycatInference"),
         QStringLiteral("样本推理（Inference）"),
         QStringLiteral("抠像"),
         QStringLiteral("Nuke Inference 式逐帧推理：选样本训练的 "
                        ".mbcat 模型出 alpha，fg 原图直通；单帧"
                        "自动算上屏，跑序列/导出才全段。"),
         QColor(0x7a, 0x4e, 0x9e), QStringLiteral("copycatInference"),
         {inPort("image", "素材（Input）", PortType::Image,
                 "background", false,
                 "橙口：要推理的素材序列（Input）。"),
          effectMaskPort()},
         {outPortRole("fg", "前景 fg", PortType::Fg, "foreground",
                  "原图直通前景（RGB 不变，alpha 换成推理结果）。"),
          outPortRole("alpha", "Alpha", PortType::Alpha, "alpha",
                  "推理出的 alpha 序列。")},
         copycatInferenceParams()},
    };
    return registry;
}

inline const NodeTypeDef *findNodeType(const QString &typeId)
{
    for (const NodeTypeDef &def : nodeTypeRegistry())
        if (def.id == typeId)
            return &def;
    return nullptr;
}

inline QStringList nodeCategories()
{
    QStringList categories;
    for (const NodeTypeDef &def : nodeTypeRegistry())
        if (!categories.contains(def.category))
            categories.append(def.category);
    return categories;
}

} // namespace mattebox::nodes

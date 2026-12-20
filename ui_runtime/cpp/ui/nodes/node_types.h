#pragma once

// 节点类型注册表（节点化第一阶段，设计见 docs/NODE_DESIGN.md）。
//
// 这是节点系统的唯一事实来源：添加节点菜单、参数面板、连线校验、
// 工程文件校验都读这里。加新节点 = 在 nodeTypeRegistry() 里注册
// 一条（类型 id / 中文名 / 分类 / 输入输出端口 / 参数 schema /
// 桥方法名），菜单和参数面板自动长出来，不用改别处；桥那边再加
// 对应方法、project_io.py 的 KNOWN_NODE_TYPES 同步加 id。
//
// 端口颜色照 Fusion：橙=主输入/背景，绿=前景/蒙版，蓝=效果蒙版
// （Effect Mask）；强度图（边缘收缩/扩张三 Amount 控制口）黄，
// 输出是方块（画布阶段画）。参数 schema 的键名
// 与桥 params 完全一致（五页老参数原样搬，键名不改，桥不用翻译）。
//
// 端口顺序规矩（CC 2026-12-12 定，输入输出同一套，照 Fusion 习惯）：
// 从上到下 主图像/背景/前景 → 蒙版/Alpha → 参考/强度图 → 效果蒙版（最后）。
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

// Fusion 端口色：橙主输入 / 绿前景 / 蓝效果蒙版；强度图黄（本节点扩展）。
inline QColor portRoleColor(const QString &role)
{
    if (role == QStringLiteral("foreground"))
        return QColor(0x3f, 0xb9, 0x50);
    if (role == QStringLiteral("effectMask"))
        return QColor(0x2f, 0x81, 0xf7);
    if (role == QStringLiteral("reference"))
        return QColor(0x9e, 0x6b, 0xd8); // Match Reference 参考口（紫）
    if (role == QStringLiteral("strength"))
        return QColor(0xd8, 0xa0, 0x21); // 强度图口（黄）
    return QColor(0xf0, 0x8c, 0x2e); // background / 主输入
}

// 端口顺序名次（见文件头规矩）：名次小的排上面，注册表里每个节点
// 的 inputs/outputs 必须按名次非递减排，测试钉住。
inline int inputPortRank(const QString &role)
{
    if (role == QStringLiteral("foreground"))
        return 1; // 前景/蒙版（绿）
    if (role == QStringLiteral("reference")
        || role == QStringLiteral("strength"))
        return 2; // Match 参考（紫）/ 强度图（黄）
    if (role == QStringLiteral("effectMask"))
        return 3; // 效果蒙版（蓝）永远最后
    return 0;     // background：主图像/背景/前景（橙）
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
    QString role;        // background / foreground / effectMask（定颜色）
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
    else if (port.role == QStringLiteral("foreground"))
        score += 4;
    else if (port.role == QStringLiteral("reference"))
        score -= 20;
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
        || downstreamIn.role == QStringLiteral("reference")
        || downstreamIn.role == QStringLiteral("effectMask")
        || downstreamIn.role == QStringLiteral("strength"))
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
                "精修笔使用的 vitmatte 模块模型（ViTMatte / MEMatte 等）。"),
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
                "抠像模型：MatAnyone 1/2/E、SAM2Matting、mam2近似（非原版）。"),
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
    };
}

inline QVector<ParamDef> corridorKeyParams()
{
    // 参数少，一页卡片分组（模型/抠像/清理），不分页签。
    // 幕色由所选模型决定（绿模型去绿溢色、蓝模型去蓝溢色），
    // 不再加 screen_color 参数，免得和模型下拉打架。
    return {
        pString("model", "模型（model）", "模型", "corridorkey_green",
                "CorridorKey 模型：1.0 绿幕/蓝幕按幕色选；2.0 通用"
                "（hint 可选）。没下载的模型下拉里会提示（非商用）。"),
        pEnum("image_size", "推理尺寸（size）", "抠像", "2048",
              {opt("512", "512（快，试效果）"),
               opt("1024", "1024（平衡）"),
               opt("2048", "2048（画质最好，默认）")},
              "推理尺寸 image_size：固定正方形推理，画面拉伸到这个尺寸跑，再缩放回"
              "原尺寸。2048 边缘最细、显存最吃；显存不够降 1024。"),
        pBool("input_is_linear", "输入是线性光（linear）",
              "抠像", false,
              "input_is_linear：素材是线性光（linear）时打开：先在线性空间缩放，"
              "再转 sRGB 喂模型。普通 sRGB/Rec709 素材关着。"),
        pDouble("despill_strength", "去溢色强度（despill）",
                "清理", 0.5, 0.0, 1.0, 0.01,
                "despill_strength：亮度保持式去溢色强度，0.5 是默认，0 = 不去。"
                "前景输出写的是已去溢色的 straight 前景。"),
        pBool("auto_despeckle", "自动去小岛（despeckle）",
              "清理", true,
              "auto_despeckle：连通域去小岛，清掉跟踪标记、噪点这类小块。"
              "Alpha 输出写的是已清理的 Alpha。注意：离主体近的小岛"
              "可能落在安全区膨胀范围内清不掉，和距离/分辨率有关，"
              "这时调大面积或先手动擦。"),
        pInt("despeckle_size", "去小岛面积",
             "清理", 400, 0, 100000,
             "despeckle_size：面积（像素数）小于这个值的连通块清掉，400 是默认；"
             "主体被切成小块时调小，标记清不掉时调大。离主体近的小岛"
             "可能因安全区膨胀清不掉（与距离/分辨率相关）。主体全小于"
             "阈值会被整幅清掉，结果里会回警告。"),
    };
}

inline QVector<ParamDef> refineParams()
{
    return {
        pString("model", "精修模型", "模型", "vitmatte_base_hf",
                "精修模型，下拉只列已安装的：ViTMatte（.pth 或目录版）、"
                "MEMatte ViT-S、PixelMatte/SDMatte（trimap 由粗蒙版自动生成）、"
                "BiRefNet 系（整图重抠；连了粗蒙版才约束，没连整图软 alpha 直出）。"),
        pInt("frame", "关键帧", "精修", 0, 0, 100000000,
             "先精修哪一帧看效果，满意再应用到全序列。"),
        pDouble("threshold", "Trimap 阈值", "精修", 0.5, 0.0, 1.0, 0.01,
                "粗 mask 二值化成 trimap 的阈值。"),
        pInt("core_erode", "核心腐蚀", "精修", 10, 0, 64,
             "前景核心腐蚀量，决定未知带内边界。"),
        pInt("outer_dilate", "外扩", "精修", 10, 0, 64,
             "未知带向外扩多少，头发丝这类细节靠它。"),
        pBool("despill", "去溢色", "边缘", false,
              "去掉边缘的背景色溢出（绿幕溢色）。"),
        pInt("despill_strength", "去溢色强度", "边缘", 50, 0, 100,
             "去溢色强度，50 是默认。"),
        pInt("feather", "羽化", "边缘", 0, 0, 64, "alpha 边缘羽化量。"),
        pInt("blur_radius", "模糊半径", "边缘", 0, 0, 64,
             "alpha 模糊半径。"),
        pInt("shrink_expand", "收缩/扩张", "边缘", 0, -64, 64,
             "alpha 整体收缩（负）或扩张（正）。"),
        pBool("apply_to_sequence", "应用到全序列", "精修", true,
              "关键帧参数满意后，把精修应用到整段序列。"),
    };
}

inline QVector<ParamDef> autoMatteParams()
{
    return {
        pString("model", "自动抠像模型", "模型", "auto_birefnet",
                "BiRefNet 系/RVM 只连素材就能跑；BackgroundMattingV2 "
                "还要连空背景 plate。InSPyReNet 无权重未接入。"),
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
    return {
        pEnum("method", "取样方法（Method）", "幕布", "color",
              {opt("color", "颜色（Color）"), opt("ranges", "范围（Ranges）")},
              "Color 按取样色建立底板；Ranges 扩展幕布色相范围。"),
        {QStringLiteral("sample_colors"), QStringLiteral("幕布取样颜色（RGB）"),
         QStringLiteral("幕布"), ParamType::Json,
         QJsonArray{QJsonArray{0, 255, 0}}, 0, 0, 1, {},
         QStringLiteral("RGB 取样列表，例如 [[0,255,0]]。")},
        pDouble("threshold", "阈值（Matte Threshold）", "幕布", 42, 0,
                441.7, 0.1, "幕布颜色距离阈值，增大扩大识别范围。"),
        pDouble("erode", "腐蚀（Erode）", "边缘", 1, 0, 128, 0.1,
                "在扩边和填补前收缩识别区域。"),
        pInt("crop", "边缘裁切（Crop）", "边缘", 0, 0, 8192,
             "从图像四边排除的像素数。"),
        pDouble("grow_edges", "扩边（Grow Edges）", "边缘", 32, 0, 512,
                0.1, "向外扩张底板区域。"),
        pBool("fill", "填补（Fill）", "边缘", true,
              "填补底板区域中的小孔。"),
        pEnum("time_mode", "时间模式（Time Mode）", "时间", "sequence",
              {opt("sequence", "序列（Sequence）"),
               opt("hold_frame", "保持帧（Hold Frame）")},
              "Sequence 逐帧生成；Hold Frame 使用首帧结果。"),
        pBool("garbage_invert", "反转垃圾蒙版", "输入", false,
              "反转垃圾蒙版后再排除区域."),
    };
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
                        "自备蒙版也用它导，接绿口当蒙版。"),
         QColor(0x2e, 0x7d, 0x5b), QStringLiteral("loaderNode"),
         {effectMaskPort()}, // Fusion Loader 式效果蒙版输入（可选）
         {outPort("image", "图像", PortType::Image, "导入的素材序列。"),
          outPort("alpha", "Alpha", PortType::Alpha, "素材自带 alpha。")},
         loaderParams(), loaderTabs()},
        {QStringLiteral("select"), QStringLiteral("粗选跟踪"),
         QStringLiteral("抠像"),
         QStringLiteral("SAM2/SAM3 打点/框选跟踪，出粗 mask。"),
         QColor(0x3a, 0x6e, 0xa5), QStringLiteral("sam2Track"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：要跟踪的素材序列。"),
          inPort("mask", "初始蒙版", PortType::Mask, "foreground", true,
                 "绿口（可选）：已有粗蒙版时接这里当初始提示，"
                 "自备蒙版用导入节点导。"),
          effectMaskPort()},
         {outPort("mask", "蒙版", PortType::Mask, "跟踪出的粗 mask 序列。")},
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
         {outPort("fg", "前景", PortType::Fg, "带 alpha 的 straight 前景序列。"),
          outPort("alpha", "Alpha", PortType::Alpha, "灰度 8 位 Alpha 序列。")},
         rotoBrushParams(), rotoBrushTabs()},
        {QStringLiteral("matte"), QStringLiteral("抠像"),
         QStringLiteral("抠像"),
         QStringLiteral("时间抠像：MatAnyone 1/2/E、SAM2Matting、mam2近似管线，出前景 + alpha。粗蒙版可选，没连自动生成首帧蒙版。"),
         QColor(0x6a, 0x4c, 0x93), QStringLiteral("matanyone2Matte"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：原片素材序列。"),
          inPort("mask", "粗选蒙版", PortType::Mask, "foreground", true,
                 "绿口（可选）：粗选跟踪出的 mask（或自备蒙版）。"
                 "没连时自动生成首帧蒙版（MatAnyone/SAM2Matting/mam2近似）。"),
          effectMaskPort()},
         {outPort("fg", "前景", PortType::Fg, "抠出的前景序列。"),
          outPort("alpha", "Alpha", PortType::Alpha, "抠出的 alpha 序列。")},
         matteParams(), matteTabs()},
        {QStringLiteral("corridorkey"), QStringLiteral("CorridorKey 抠像"),
         QStringLiteral("抠像"),
         QStringLiteral("CorridorKey 绿幕/蓝幕神经网络抠像（1.0 绿/蓝、"
                        "2.0 原生分辨率）：粗蒙版提示可选，不连也能跑，"
                        "出已去溢色前景 + 已清理 Alpha（非商用）。"),
         QColor(0x0e, 0x7c, 0x61), QStringLiteral("corridorKeyMatte"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：绿幕/蓝幕原片素材序列（sRGB/Rec709）。"),
          inPort("mask", "粗蒙版提示", PortType::Mask, "foreground",
                 true,
                 "绿口（可选）：粗蒙版提示（AlphaHint），粗选跟踪的 mask "
                 "就行；不连也能跑（2.0 无 hint，1.0 自动生成 hint）。"),
          effectMaskPort()},
         {outPort("fg", "前景", PortType::Fg,
                  "已去溢色的 straight 前景序列。"),
          outPort("alpha", "Alpha", PortType::Alpha,
                  "已去小岛清理的 Alpha 序列。")},
         corridorKeyParams()},
        {QStringLiteral("refine"), QStringLiteral("精修"),
         QStringLiteral("抠像"),
         QStringLiteral("软 alpha 精修：ViTMatte/MEMatte/BiRefNet系/PixelMatte/SDMatte。蒙版可选，trimap 自动生成。"),
         QColor(0x8e, 0x44, 0xad), QStringLiteral("vitmatteRefine"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：原片素材序列。"),
          inPort("mask", "蒙版", PortType::Mask, "foreground", true,
                 "绿口（可选）：粗选 mask 或抠像 alpha，当 trimap 来源。"
                 "没连时 BiRefNet 系整图直出，trimap 类模型全灰 trimap。"),
          effectMaskPort()},
         {outPort("fg", "前景", PortType::Fg, "精修后的前景。"),
          outPort("alpha", "Alpha", PortType::Alpha, "精修后的软 alpha。")},
         refineParams(), refineTabs()},
        {QStringLiteral("autoMatte"), QStringLiteral("自动抠像"),
         QStringLiteral("抠像"),
         QStringLiteral("不选目标自动去背：BiRefNet/HR/Lucida/RVM 只连"
                        "素材就能跑；BackgroundMattingV2 需空背景 plate。"),
         QColor(0x2e, 0x8a, 0x7a), QStringLiteral("modelNode"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：要去背的素材序列。"),
          inPort("background", "空背景", PortType::Image, "foreground",
                 true,
                 "绿口（可选）：BackgroundMattingV2 的空背景 plate，"
                 "单帧就行；其他模型不用连。"),
          effectMaskPort()},
         {outPort("fg", "前景", PortType::Fg, "自动抠出的前景序列。"),
          outPort("alpha", "Alpha", PortType::Alpha, "自动抠出的 alpha 序列。")},
         autoMatteParams()},
        {QStringLiteral("inpaint"), QStringLiteral("擦除修复"),
         QStringLiteral("修复"),
         QStringLiteral("擦掉标记/道具并修复：LaMa 快速，PowerPaint "
                        "文本引导重绘。素材 + 擦除蒙版（白=擦掉）。"),
         QColor(0xa5, 0x6a, 0x2e), QStringLiteral("modelNode"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：要修复的素材序列。"),
          inPort("mask", "擦除蒙版", PortType::Mask, "foreground", false,
                 "绿口：要擦掉的区域蒙版（白=擦掉），单帧广播或逐帧。"),
          effectMaskPort()},
         {outPort("image", "图像", PortType::Image, "修复后的整图序列。")},
         inpaintParams()},
        {QStringLiteral("export"), QStringLiteral("导出"),
         QStringLiteral("输出"),
         QStringLiteral("导出 PNG/EXR/ProRes/MP4 预览。"),
         QColor(0xa5, 0x3a, 0x3a), QStringLiteral("export"),
         {inPort("fg", "前景", PortType::Fg, "background", false,
                 "橙口：要导出的前景序列。"),
          inPort("alpha", "Alpha", PortType::Alpha, "foreground", false,
                 "绿口：要导出的 alpha 序列。")},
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
          inPort("match_reference", "Match 参考", PortType::Image,
                 "reference", true,
                 "紫口（可选）：直方图 Match 的参考素材，"
                 "接了就不用填 reference_pattern。"),
          effectMaskPort(),
          inPort("match_mask", "Match 蒙版", PortType::Mask, "effectMask",
                 true, "蓝口（可选）：Match 只统计蒙版内区域。")},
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
         {outPort("mask", "蒙版", PortType::Mask, "多边形蒙版序列。")},
         maskParams(true, false)},
        {QStringLiteral("ellipse"), QStringLiteral("椭圆蒙版"),
         QStringLiteral("遮罩"), QStringLiteral("Fusion Ellipse 椭圆遮罩。"),
         QColor(0x48, 0x76, 0x9b), QStringLiteral("ellipseMask"),
         {effectMaskPort()},
         {outPort("mask", "蒙版", PortType::Mask, "椭圆蒙版序列。")},
         maskParams(false, false)},
        {QStringLiteral("rectangle"), QStringLiteral("矩形蒙版"),
         QStringLiteral("遮罩"), QStringLiteral("Fusion Rectangle 矩形遮罩。"),
         QColor(0x48, 0x76, 0x9b), QStringLiteral("rectangleMask"),
         {effectMaskPort()},
         {outPort("mask", "蒙版", PortType::Mask, "矩形蒙版序列。")},
         maskParams(false, true)},
        {QStringLiteral("cleanplate"), QStringLiteral("Clean Plate 幕布底板"),
         QStringLiteral("抠像"), QStringLiteral("生成绿/蓝幕参考底板序列。"),
         QColor(0x2d, 0x7c, 0x70), QStringLiteral("cleanPlate"),
         {inPort("image", "素材", PortType::Image, "background", false,
                 "橙口：绿幕或蓝幕素材。"),
          inPort("garbage_mask", "垃圾蒙版", PortType::Mask, "foreground",
                 true, "绿口：底板计算前排除的区域。"),
          effectMaskPort()},
         {outPort("image", "参考底板", PortType::Image,
                  "供后续 Delta Keyer 使用的参考底板。")},
         cleanPlateParams()},
        {QStringLiteral("erodeDilate"),
         QStringLiteral("边缘收缩/扩张"),
         QStringLiteral("抠像"),
         QStringLiteral("Fusion Erode Dilate 式边缘收缩/扩张："
                        "fg/alpha 分路，实边/虚边/Both 三个 Amount。"),
         QColor(0x2a, 0x6e, 0x8c), QStringLiteral("erodeDilate"),
         {inPort("fg", "前景 fg", PortType::Fg, "background", true,
                 "橙口（可选）：前景序列，只跟 Amount（Both）和 "
                 "RGB 开关走。不接就不出 fg。"),
          inPort("alpha", "Alpha", PortType::Alpha, "foreground", true,
                 "绿口（可选）：alpha 序列，三个 Amount 顺序叠加。"
                 "不接就不出 alpha。fg/alpha 至少接一条。"),
          inPort("strength", "强度图", PortType::Mask, "strength", true,
                 "黄口（可选）：黑白/灰度图，逐像素缩放三个 "
                 "Amount（实边/虚边/Both）各自的位移量——白=全量、"
                 "黑=不动、灰=按比例，边缘只挪相应比例（不是结果"
                 "混合，不双边）。fg 只跟 Both，强度对 fg 的 Both "
                 "同样生效。不接 = 全白全量。"),
          effectMaskPort()},
         {outPort("fg", "前景 fg", PortType::Fg,
                  "处理后的前景序列（只在接了 fg 时产出）。"),
          outPort("alpha", "Alpha", PortType::Alpha,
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
                 PortType::Alpha, "foreground", false,
                 "绿口：修好的标准 alpha 序列（Ground Truth），"
                 "和素材同段同尺寸；样本帧从这两路取。"),
          inPort("preview", "预览（Preview）", PortType::Image,
                 "reference", true,
                 "紫口（可选）：三联预览图取材的参考序列，"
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
         {outPort("fg", "前景 fg", PortType::Fg,
                  "原图直通前景（RGB 不变，alpha 换成推理结果）。"),
          outPort("alpha", "Alpha", PortType::Alpha,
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

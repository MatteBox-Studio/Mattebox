// 节点图模型自检（第一阶段）：注册表完整性、连线校验、桥接/插入、
// 脏传播、撤销、JSON 往返。画布（第二阶段）之前先把模型钉住。
#include "ui/nodes/graph_model.h"
#include "ui/nodes/node_prompts.h"

#include <QJsonDocument>
#include <QtTest>

using namespace mattebox::nodes;

class MatteboxNodeGraphTests : public QObject {
    Q_OBJECT
private slots:
    void promptsSurviveProjectRoundTrip()
    {
        GraphModel graph;
        const auto id = graph.addNode(QStringLiteral("select"), {});
        const QVector<PromptFrame> frames{
            {8, 7, {QJsonValue(QJsonArray{44, 52})}, {0}, {12, 12, 96, 120}},
            {5, 7, {QJsonValue(QJsonArray{33, 42})}, {1}, {}},
            {5, 2, {QJsonValue(QJsonArray{73, 87})}, {1}, {}}};
        QCOMPARE(frames.first().points.first().toArray().size(), 2);
        graph.setParam(id, QStringLiteral("obj_id"), 7);
        graph.setParam(id, QStringLiteral("prompts"), promptsToJson(frames));
        GraphModel loaded;
        QString error;
        const auto bytes = QJsonDocument(graph.toJson()).toJson();
        QVERIFY2(loaded.fromJson(QJsonDocument::fromJson(bytes).object(), &error), qPrintable(error));
        QVERIFY(loaded.node(id));
        const auto params = loaded.node(id)->params;
        QCOMPARE(params.value(QStringLiteral("obj_id")).toInt(), 7);
        const auto restored = promptsOf(params);
        QCOMPARE(restored.size(), 3);
        QCOMPARE(promptsToJson(restored), promptsToJson(frames));
        QCOMPARE(restored.last().box, frames.first().box);
        QCOMPARE(restored.last().foregroundCount(), 0);
    }
    void registryComplete()
    {
        const QStringList expected = {
            QStringLiteral("loader"), QStringLiteral("select"),
            QStringLiteral("matte"), QStringLiteral("corridorkey"),
            QStringLiteral("refine"),
            QStringLiteral("export"), QStringLiteral("colorCorrector"),
            QStringLiteral("ocioColorSpace"), QStringLiteral("gamut"),
            QStringLiteral("colorSpace"), QStringLiteral("merge")};
        QCOMPARE(nodeTypeRegistry().size(), expected.size());
        for (const QString &id : expected) {
            const NodeTypeDef *def = findNodeType(id);
            QVERIFY2(def, qPrintable(id));
            QVERIFY(!def->name.isEmpty());
            QVERIFY(!def->bridgeMethod.isEmpty());
            QVERIFY(!def->params.isEmpty());
            // 参数键不重复、默认值齐全
            QStringList keys;
            for (const ParamDef &param : def->params) {
                QVERIFY2(!keys.contains(param.key),
                         qPrintable(id + '/' + param.key));
                keys.append(param.key);
                QVERIFY2(!param.label.isEmpty(), qPrintable(param.key));
                QVERIFY2(!param.tooltip.isEmpty(), qPrintable(param.key));
            }
            QCOMPARE(defaultParams(*def).size(), def->params.size());
        }
        // 多端口（CC 2026-12-12 补充）：每口有名字/用途/颜色，
        // 画布不写死，全从注册表读。
        QCOMPARE(findNodeType(QStringLiteral("refine"))->inputs.size(), 3);
        QCOMPARE(findNodeType(QStringLiteral("matte"))->inputs.size(), 3);
        QCOMPARE(findNodeType(QStringLiteral("corridorkey"))->inputs.size(), 3);
        QCOMPARE(findNodeType(QStringLiteral("corridorkey"))->outputs.size(), 2);
        QCOMPARE(findNodeType(QStringLiteral("corridorkey"))->bridgeMethod,
                 QStringLiteral("corridorKeyMatte"));
        QCOMPARE(findNodeType(QStringLiteral("merge"))->inputs.size(), 3);
        QCOMPARE(findNodeType(QStringLiteral("colorCorrector"))
                     ->inputs.size(), 4);
        QCOMPARE(findNodeType(QStringLiteral("loader"))->inputs.size(), 1);
        QCOMPARE(findNodeType(QStringLiteral("export"))->inputs.size(), 2);
        for (const NodeTypeDef &def : nodeTypeRegistry()) {
            for (const PortDef &port : def.inputs) {
                QVERIFY2(!port.name.isEmpty(), qPrintable(port.id));
                QVERIFY2(!port.tooltip.isEmpty(),
                         qPrintable(def.id + '/' + port.id));
                QVERIFY(port.color().isValid());
            }
        }
        // 端口顺序规矩（CC 2026-12-12：精修 Alpha/前景和导出反着，
        // 连线交叉）：输入 主图/背景/前景 → 蒙版/Alpha → 参考 →
        // 效果蒙版最后；输出 图像/前景在上、Alpha/蒙版在下。
        // 每个节点类型都按名次非递减排，上下游同序线不交叉。
        for (const NodeTypeDef &def : nodeTypeRegistry()) {
            int lastRank = -1;
            for (const PortDef &port : def.inputs) {
                const int rank = inputPortRank(port.role);
                QVERIFY2(rank >= lastRank,
                         qPrintable(def.id + "/in/" + port.id));
                lastRank = rank;
            }
            lastRank = -1;
            for (const PortDef &port : def.outputs) {
                const int rank = outputPortRank(port.type);
                QVERIFY2(rank >= lastRank,
                         qPrintable(def.id + "/out/" + port.id));
                lastRank = rank;
            }
        }
        // 精修输出和导出输入同序：前景在上、Alpha 在下。
        const NodeTypeDef *refine = findNodeType(QStringLiteral("refine"));
        QCOMPARE(refine->outputs.at(0).id, QStringLiteral("fg"));
        QCOMPARE(refine->outputs.at(1).id, QStringLiteral("alpha"));
        const NodeTypeDef *exporter = findNodeType(QStringLiteral("export"));
        QCOMPARE(exporter->inputs.at(0).id, QStringLiteral("fg"));
        QCOMPARE(exporter->inputs.at(1).id, QStringLiteral("alpha"));
        // Merge 三口角色：背景橙/前景绿/遮罩蓝
        const NodeTypeDef *merge = findNodeType(QStringLiteral("merge"));
        QCOMPARE(merge->inputPort(QStringLiteral("background"))->role,
                 QStringLiteral("background"));
        QCOMPARE(merge->inputPort(QStringLiteral("foreground"))->role,
                 QStringLiteral("foreground"));
        QCOMPARE(merge->inputPort(QStringLiteral("effect_mask"))->role,
                 QStringLiteral("effectMask"));
    }

    void connectValidation()
    {
        GraphModel graph;
        const QString loader = graph.addNode(QStringLiteral("loader"), {});
        const QString matte = graph.addNode(QStringLiteral("matte"), {});
        const QString refine = graph.addNode(QStringLiteral("refine"), {});
        QString error;
        // loader image → matte image OK；loader image → matte mask OK
        // （自备蒙版靠图像喂蒙版口）
        QVERIFY(!graph.connectNodes(loader, QStringLiteral("image"), matte,
                                    QStringLiteral("image"), &error)
                     .isEmpty());
        QVERIFY(!graph.connectNodes(loader, QStringLiteral("image"), matte,
                                    QStringLiteral("mask"), &error)
                     .isEmpty());
        // 自连拦
        QVERIFY(graph.connectNodes(matte, QStringLiteral("fg"), matte,
                                   QStringLiteral("image"), &error)
                    .isEmpty());
        QVERIFY(!error.isEmpty());
        // 重复线拦
        QVERIFY(graph.connectNodes(loader, QStringLiteral("image"), matte,
                                   QStringLiteral("image"), &error)
                    .isEmpty());
        // 蒙版当前景拦（select mask → export fg）
        const QString select = graph.addNode(QStringLiteral("select"), {});
        const QString exporter = graph.addNode(QStringLiteral("export"), {});
        QVERIFY(graph.connectNodes(select, QStringLiteral("mask"), exporter,
                                   QStringLiteral("fg"), &error)
                    .isEmpty());
        // 成环拦：matte fg → refine image，refine fg → matte image
        QVERIFY(!graph.connectNodes(matte, QStringLiteral("fg"), refine,
                                    QStringLiteral("image"), &error)
                     .isEmpty());
        QVERIFY(graph.connectNodes(refine, QStringLiteral("fg"), matte,
                                   QStringLiteral("image"), &error)
                    .isEmpty());
        // 单线输入替换：loader alpha → matte mask 替换掉 image 那条
        const int before = graph.connections().size();
        QVERIFY(!graph.connectNodes(loader, QStringLiteral("alpha"), matte,
                                    QStringLiteral("mask"), &error)
                     .isEmpty());
        QCOMPARE(graph.connections().size(), before);
    }

    void deleteBridgesAndInsert()
    {
        GraphModel graph;
        const QString loader = graph.addNode(QStringLiteral("loader"), {});
        const QString color = graph.addNode(QStringLiteral("colorCorrector"),
                                            {});
        const QString exporter = graph.addNode(QStringLiteral("export"), {});
        graph.connectNodes(loader, QStringLiteral("image"), color,
                           QStringLiteral("image"));
        graph.connectNodes(color, QStringLiteral("image"), exporter,
                           QStringLiteral("fg"));
        QStringList warnings;
        QVERIFY(graph.removeNodes({color}, true, &warnings));
        // 桥接成功：loader 直接接 export
        QCOMPARE(graph.connections().size(), 1);
        QCOMPARE(graph.connections().first().fromNode, loader);
        QCOMPARE(graph.connections().first().toNode, exporter);
        // 插入节点到连线中间
        const QString gamut = graph.addNode(QStringLiteral("gamut"), {});
        QString error;
        QVERIFY2(graph.insertNodeOnConnection(
                     graph.connections().first().id, gamut, &error),
                 qPrintable(error));
        QCOMPARE(graph.connections().size(), 2);
        QCOMPARE(graph.upstreamNodes(gamut), QStringList{loader});
        QCOMPARE(graph.downstreamNodes(gamut), QStringList{exporter});
        // 折点增删
        const QString connId = graph.connections().first().id;
        QVERIFY(graph.addWaypoint(connId, 0, {10, 20}));
        QVERIFY(graph.addWaypoint(connId, 1, {30, 20}));
        QCOMPARE(graph.connection(connId)->waypoints.size(), 2);
        QVERIFY(graph.removeWaypoint(connId, 0));
        QCOMPARE(graph.connection(connId)->waypoints.size(), 1);
    }

    void dirtyPropagationAndUndo()
    {
        GraphModel graph;
        const QString loader = graph.addNode(QStringLiteral("loader"), {});
        const QString matte = graph.addNode(QStringLiteral("matte"), {});
        const QString exporter = graph.addNode(QStringLiteral("export"), {});
        graph.connectNodes(loader, QStringLiteral("image"), matte,
                           QStringLiteral("image"));
        graph.connectNodes(matte, QStringLiteral("fg"), exporter,
                           QStringLiteral("fg"));
        graph.setNodeState(loader, NodeState::Done);
        graph.setNodeState(matte, NodeState::Done);
        graph.setNodeState(exporter, NodeState::Done);
        // 上游改参 → 自己+全部下游标脏
        graph.setParam(loader, QStringLiteral("trim_in"), 5);
        QCOMPARE(graph.node(loader)->state, NodeState::Dirty);
        QCOMPARE(graph.node(matte)->state, NodeState::Dirty);
        QCOMPARE(graph.node(exporter)->state, NodeState::Dirty);
        // 撤销删节点
        graph.removeNodes({matte}, true);
        QVERIFY(!graph.node(matte));
        QVERIFY(graph.undo());
        QVERIFY(graph.node(matte));
        QVERIFY(graph.redo());
        QVERIFY(!graph.node(matte));
    }

    void jsonRoundtrip()
    {
        GraphModel graph;
        const QString loader = graph.addNode(QStringLiteral("loader"),
                                             {24, 48});
        const QString color = graph.addNode(QStringLiteral("colorCorrector"),
                                            {300, 48});
        graph.setParam(color, QStringLiteral("master_gain"), 1.5);
        const QString conn = graph.connectNodes(
            loader, QStringLiteral("image"), color, QStringLiteral("image"));
        graph.addWaypoint(conn, 0, {180, 60});
        graph.addFrame({loader, color}, QStringLiteral("组1"));
        const QJsonObject json = graph.toJson();
        GraphModel restored;
        QString error;
        QVERIFY2(restored.fromJson(json, &error), qPrintable(error));
        QCOMPARE(restored.nodes().size(), 2);
        QCOMPARE(restored.connections().size(), 1);
        QCOMPARE(restored.connections().first().waypoints.size(), 1);
        QCOMPARE(restored.frames().size(), 1);
        QCOMPARE(restored.node(color)->params
                     .value(QStringLiteral("master_gain")).toDouble(),
                 1.5);
        // 旧工程缺新参数键时补默认值
        QJsonObject stripped = json;
        QJsonArray nodes = stripped.value(QStringLiteral("nodes")).toArray();
        QJsonObject first = nodes.at(0).toObject();
        first.insert(QStringLiteral("params"), QJsonObject());
        nodes.replace(0, first);
        stripped.insert(QStringLiteral("nodes"), nodes);
        GraphModel old;
        QVERIFY(old.fromJson(stripped, &error));
        QVERIFY(old.nodes().first().params.contains(
            QStringLiteral("trim_in")));
        // 旧工程连接按端口 id 存：端口显示顺序改了（精修 fg/alpha
        // 换序）打开旧工程连线不能错位。
        GraphModel oldGraph;
        const QString refine = oldGraph.addNode(
            QStringLiteral("refine"), {0, 0});
        const QString exporter = oldGraph.addNode(
            QStringLiteral("export"), {400, 0});
        oldGraph.connectNodes(refine, QStringLiteral("fg"), exporter,
                              QStringLiteral("fg"));
        oldGraph.connectNodes(refine, QStringLiteral("alpha"), exporter,
                              QStringLiteral("alpha"));
        GraphModel reopened;
        QVERIFY2(reopened.fromJson(oldGraph.toJson(), &error),
                 qPrintable(error));
        QCOMPARE(reopened.connections().size(), 2);
        QCOMPARE(reopened.connections().at(0).fromPort,
                 QStringLiteral("fg"));
        QCOMPARE(reopened.connections().at(0).toPort,
                 QStringLiteral("fg"));
        QCOMPARE(reopened.connections().at(1).fromPort,
                 QStringLiteral("alpha"));
        QCOMPARE(reopened.connections().at(1).toPort,
                 QStringLiteral("alpha"));
        // 不认识的类型报错
        QJsonObject bad = json;
        QJsonArray badNodes = bad.value(QStringLiteral("nodes")).toArray();
        QJsonObject badNode = badNodes.at(0).toObject();
        badNode.insert(QStringLiteral("type"), QStringLiteral("nope"));
        badNodes.replace(0, badNode);
        bad.insert(QStringLiteral("nodes"), badNodes);
        QVERIFY(!restored.fromJson(bad, &error));
        QVERIFY(!error.isEmpty());
    }

    void duplicateKeepsInternalWires()
    {
        GraphModel graph;
        const QString loader = graph.addNode(QStringLiteral("loader"), {});
        const QString color = graph.addNode(QStringLiteral("gamut"), {});
        graph.connectNodes(loader, QStringLiteral("image"), color,
                           QStringLiteral("image"));
        const QStringList copies = graph.duplicateNodes({loader, color},
                                                        {0, 200});
        QCOMPARE(copies.size(), 2);
        QCOMPARE(graph.nodes().size(), 4);
        QCOMPARE(graph.connections().size(), 2);
        QCOMPARE(graph.node(copies.at(1))->state, NodeState::Dirty);
    }
};

#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(MatteboxNodeGraphTests)
#include "mattebox_node_graph_test.moc"

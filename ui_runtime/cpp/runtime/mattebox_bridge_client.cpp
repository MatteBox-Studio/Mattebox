// MatteBox：桥客户端实现。协议见 mattebox_bridge_client.h。

#include "mattebox_bridge_client.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonParseError>
#include <QProcessEnvironment>

MatteboxBridgeClient::MatteboxBridgeClient(const QString &appDir,
                                           const QString &pythonExecutable,
                                           QObject *parent)
    : QObject(parent), m_appDir(appDir), m_pythonExecutable(pythonExecutable) {
    m_process = new QProcess(this);
    connect(m_process, &QProcess::readyReadStandardOutput, this,
            &MatteboxBridgeClient::onReadyReadStdout);
    connect(m_process, &QProcess::readyReadStandardError, this,
            &MatteboxBridgeClient::onReadyReadStderr);
    connect(m_process, &QProcess::finished, this,
            &MatteboxBridgeClient::onProcessFinished);
    connect(m_process, &QProcess::errorOccurred, this,
            &MatteboxBridgeClient::onProcessError);
    m_timeoutTimer.setSingleShot(true);
    connect(&m_timeoutTimer, &QTimer::timeout, this,
            &MatteboxBridgeClient::onRequestTimeout);
    m_stopTimer.setSingleShot(true);
    connect(&m_stopTimer, &QTimer::timeout, this,
            &MatteboxBridgeClient::onStopTimeout);
    m_pauseTimer.setSingleShot(true);
    connect(&m_pauseTimer, &QTimer::timeout, this,
            &MatteboxBridgeClient::onPauseTimeout);
}

MatteboxBridgeClient::~MatteboxBridgeClient() { stop(); }

QString MatteboxBridgeClient::bridgeScriptPath() const {
    return QDir(m_appDir).filePath(QStringLiteral("bridge/mattebox_bridge.py"));
}

bool MatteboxBridgeClient::start() {
    if (m_process->state() != QProcess::NotRunning) {
        return true;
    }
    if (m_pythonExecutable.isEmpty()) {
        emit bridgeError(QStringLiteral("找不到 Python：程序旁边的 common/ 目录里没有 "
                                        "Python，系统里也找不"
                                        "到 Python（python3 / python）。AI 功能用不了，导入/导出/模"
                                        "板演示照常用。"));
        return false;
    }
    const QString script = bridgeScriptPath();
    if (!QFileInfo::exists(script)) {
        emit bridgeError(QStringLiteral("找不到桥脚本：%1 不存在，安装包可能不完整。")
                             .arg(script));
        return false;
    }
    // 桥协议是 UTF-8：Windows 默认 cp936 时中文请求会崩桥/乱码。
    // 启动桥时钉 PYTHONUTF8=1（桥和 runner 入口也 reconfigure，
    // 双保险）；继承系统环境，只覆盖这一项。
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PYTHONUTF8"), QStringLiteral("1"));
    m_process->setProcessEnvironment(env);
    m_process->start(m_pythonExecutable, QStringList{script});
    if (!m_process->waitForStarted(5000)) {
        // 不把 QProcess::errorString 的英文原文弹给用户（CC 英文不好）。
        emit bridgeError(QStringLiteral("Python 桥启动失败：Python 起不来，"
                                        "检查程序旁边 common/ 里的 Python 在不在。"));
        return false;
    }
    // R23：记下这次启动的时间，重启计数在 onProcessFinished 里
    // 按“活了多久”归零——见那里。不能在这里直接归零：桥如果
    // 启动就崩（比如脚本语法错），归零会让它无限重启。
    m_bridgeStartedAtMs = QDateTime::currentMSecsSinceEpoch();
    emit bridgeStarted();
    return true;
}

void MatteboxBridgeClient::stop() {
    if (m_process->state() == QProcess::NotRunning) {
        return;
    }
    m_stopping = true;
    m_timeoutTimer.stop();
    m_stopTimer.stop();
    m_stopId = -1;
    m_pauseTimer.stop();
    m_pauseId = -1;
    failQueries(QStringLiteral("正在退出"));
    failPending(QStringLiteral("正在退出"));
    m_timedOutId = -1;  // 桥都要停了，没有“还在跑的旧任务”了
    // 先关 stdin，让桥自己收尾退出；等 2 秒，超时 terminate，再超时 kill。
    m_process->closeWriteChannel();
    if (!m_process->waitForFinished(2000)) {
        m_process->terminate();
        if (!m_process->waitForFinished(2000)) {
            m_process->kill();
            m_process->waitForFinished(1000);
        }
    }
    m_stopping = false;
}

bool MatteboxBridgeClient::isRunning() const {
    return m_process->state() != QProcess::NotRunning;
}

int MatteboxBridgeClient::sendRequest(const QString &method,
                                      const QJsonObject &params, int timeoutMs) {
    if (!isRunning() && !start()) {
        return -1;
    }
    if (m_timedOutId != -1) {
        // B15：上一个请求超时了，但桥还在跑它——现在重发等于排队再跑
        // 一遍（跟踪/抠像最长 60 分钟），第一遍的结果还会被丢弃。
        // 等旧任务的回包到了（handleLine 里清掉 m_timedOutId）再发。
        emit bridgeError(QStringLiteral("上一个任务超时了，但桥还在跑它，"
                                        "等它跑完再点，别现在重发。"));
        return -1;
    }
    if (m_pendingId != -1) {
        // 同一时间只发一个需要等结果的请求：以前直接返回 -1，
        // 调用方基本都不检查，按钮点了没反应、用户不知道为什么。
        // 现在明确报错，界面会弹提示。
        emit bridgeError(QStringLiteral("上一个请求还没回，先等它跑完再点。"));
        return -1;
    }
    const int id = m_nextId++;
    QJsonObject request;
    request[QStringLiteral("id")] = id;
    request[QStringLiteral("method")] = method;
    request[QStringLiteral("params")] = params;
    const QByteArray line =
        QJsonDocument(request).toJson(QJsonDocument::Compact) + "\n";
    m_pendingId = id;
    m_pendingMethod = method;
    m_pendingModelId = params.value(QStringLiteral("model_id")).toString();
    m_pendingTimeoutMs = timeoutMs;
    // D-14：QProcess::write 的返回值要查——管道满了/桥死了会短写，
    // 以前不查，请求发一半丢了，界面还以为发出去了，一直等回包等到超时。
    if (m_process->write(line) != line.size()) {
        m_pendingId = -1;
        m_pendingMethod.clear();
        m_pendingModelId.clear();
        emit bridgeError(QStringLiteral("发给桥的请求没写完（管道可能断了），请重试。"));
        return -1;
    }
    if (timeoutMs > 0) m_timeoutTimer.start(timeoutMs);
    // 长任务开始：主窗口据此锁住左导航（CC 2026-12-10 决定）。
    // 只有写出去成功了才算开始；上面任何一步返回 -1 都不会到这里。
    setTaskRunning(isLongTaskMethod(method));
    return id;
}

bool MatteboxBridgeClient::isQueryMethod(const QString &method) {
    // 短查询白名单：这些方法在桥主循环里直接回，不占工作线程，
    // 长任务跑着也能并发问。长任务（跟踪/抠像/导出等）不在名单里。
    static const QStringList kQueries = {
        QStringLiteral("ping"), QStringLiteral("listModules"),
        QStringLiteral("getModelStatus"), QStringLiteral("getDefaults"),
        QStringLiteral("listExrCompressions"),
        QStringLiteral("getDownloadStatus"), QStringLiteral("downloadModel"),
        QStringLiteral("pauseDownload"), QStringLiteral("cancelDownload"),
        // 工程存读是短文件操作：任务跑着也能存工程（自动保存靠它），
        // 不占长任务位。桥那边 loadProject 本来就在只读名单里。
        QStringLiteral("saveProject"), QStringLiteral("loadProject"),
        // 粗选当前帧预览：走并发查询通道，不占 m_pendingId；桥那边
        // 有会话锁内部串行，长任务跑着时会直接回 TASK_ALREADY_RUNNING。
        QStringLiteral("openSource"), QStringLiteral("sourceFrame"), QStringLiteral("sam2Preview"),
        // Roto 画笔：单帧预览走只读通道（桥内部会话锁串行）；解冻只清磁盘缓存。
        QStringLiteral("rotoBrushPreview"), QStringLiteral("rotoBrushRefinePreview"), QStringLiteral("rotoBrushUnfreeze"), QStringLiteral("rotoBrushApplyPost"),
        // 通用单帧预览：params={method,params} 包一层原桥方法，只读通道；
        // 桥内预览锁串行，长任务在跑回 TASK_ALREADY_RUNNING、预览忙回 PREVIEW_BUSY。
        QStringLiteral("nodePreview"),
        // 只读信息查询（CopyCat 信息 / CorridorKey 自动档具体值）：
        // 桥那边在 READONLY_METHODS 里，这边漏登记会让
        // sendQueryRequest 直接回 -1，面板永远刷不出具体值。
        QStringLiteral("copycatInfo"),
        QStringLiteral("corridorKeyAuto")};
    return kQueries.contains(method);
}

int MatteboxBridgeClient::sendQueryRequest(const QString &method,
                                           const QJsonObject &params,
                                           int timeoutMs) {
    if (!isQueryMethod(method)) {
        return -1;  // 长任务不许走并发通道，调用方走 sendRequest。
    }
    if (!isRunning() && !start()) {
        return -1;
    }
    const int id = m_nextId++;
    QJsonObject request;
    request[QStringLiteral("id")] = id;
    request[QStringLiteral("method")] = method;
    request[QStringLiteral("params")] = params;
    const QByteArray line =
        QJsonDocument(request).toJson(QJsonDocument::Compact) + "\n";
    if (m_process->write(line) != line.size()) {
        return -1;
    }
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, id, timeoutMs] {
        auto it = m_queries.find(id);
        if (it == m_queries.end()) {
            return;
        }
        const Query query = it.value();
        m_queries.erase(it);
        query.timer->deleteLater();
        QJsonObject error;
        error[QStringLiteral("code")] = QStringLiteral("QUERY_TIMEOUT");
        error[QStringLiteral("message")] =
            QStringLiteral("这次查询 %1 秒没回，算失败了（桥还在跑）。")
                .arg(timeoutMs / 1000);
        noteRequestResult(query.method, query.modelId, false, error);
        emit requestFinished(id, false, error);
    });
    m_queries.insert(id, Query{method,
                               params.value(QStringLiteral("model_id")).toString(),
                               timer});
    timer->start(timeoutMs);
    return id;
}

void MatteboxBridgeClient::failQueries(const QString &message) {
    if (m_queries.isEmpty()) {
        return;
    }
    const QMap<int, Query> queries = m_queries;
    m_queries.clear();
    for (auto it = queries.constBegin(); it != queries.constEnd(); ++it) {
        it.value().timer->stop();
        it.value().timer->deleteLater();
        QJsonObject error;
        error[QStringLiteral("code")] = QStringLiteral("BRIDGE_GONE");
        error[QStringLiteral("message")] = message;
        emit requestFinished(it.key(), false, error);
    }
}

QString MatteboxBridgeClient::taskDescriptionForMethod(const QString &method) {
    if (method == QStringLiteral("importVideo")) return QStringLiteral("导入解帧");
    if (method == QStringLiteral("sam2Track")) return QStringLiteral("粗选跟踪");
    if (method == QStringLiteral("matanyone2Matte")) return QStringLiteral("抠像");
    if (method == QStringLiteral("corridorKeyMatte")) return QStringLiteral("CorridorKey 抠像");
    if (method == QStringLiteral("vitmatteRefine")) return QStringLiteral("精修");
    if (method == QStringLiteral("applyRefined")) return QStringLiteral("应用精修到导出");
    if (method == QStringLiteral("export")) return QStringLiteral("导出");
    if (method == QStringLiteral("loaderNode")) return QStringLiteral("导入素材");
    if (method == QStringLiteral("colorCorrector")) return QStringLiteral("调色");
    if (method == QStringLiteral("ocioColorSpace")) return QStringLiteral("OCIO 色彩转换");
    if (method == QStringLiteral("gamut")) return QStringLiteral("色域转换");
    if (method == QStringLiteral("colorSpace")) return QStringLiteral("通道模型转换");
    if (method == QStringLiteral("merge")) return QStringLiteral("合成");
    if (method == QStringLiteral("rotoBrush")) return QStringLiteral("Roto 传播");
    if (method == QStringLiteral("rotoBrushFreeze")) return QStringLiteral("Roto 冻结");
    if (method == QStringLiteral("erodeDilate")) return QStringLiteral("边缘收缩/扩张");
    return QString();
}

QString MatteboxBridgeClient::currentTaskDescription() const {
    if (m_taskRunning || m_timedOutId != -1) {
        const QString name = taskDescriptionForMethod(m_pendingMethod);
        return name.isEmpty() ? QStringLiteral("任务") : name;
    }
    return QString();
}

QStringList MatteboxBridgeClient::activeDownloadDescriptions() const {
    QStringList out;
    for (auto it = m_activeDownloads.constBegin();
         it != m_activeDownloads.constEnd(); ++it) {
        const QString state = it.value() == QStringLiteral("paused")
                                  ? QStringLiteral("已暂停")
                              : it.value() == QStringLiteral("queued")
                                  ? QStringLiteral("排队等待下载")
                                  : QStringLiteral("下载中");
        out.append(QStringLiteral("%1（%2）")
                       .arg(m_modelNames.value(it.key(), it.key()), state));
    }
    return out;
}

void MatteboxBridgeClient::noteRequestResult(const QString &method,
                                             const QString &modelId, bool ok,
                                             const QJsonObject &payload) {
    if (!ok) {
        return;
    }
    if (method == QStringLiteral("getModelStatus")) {
        m_cachedModelStatus = payload;
        m_hasCachedModelStatus = true;
        for (const QJsonValue &v :
             payload.value(QStringLiteral("models")).toArray()) {
            const QJsonObject m = v.toObject();
            m_modelNames[m.value(QStringLiteral("id")).toString()] =
                m.value(QStringLiteral("name")).toString();
        }
    } else if (method == QStringLiteral("getDownloadStatus")) {
        m_cachedDownloadStatus = payload;
        m_hasCachedDownloadStatus = true;
        const QJsonObject downloads =
            payload.value(QStringLiteral("downloads")).toObject();
        for (auto it = downloads.constBegin(); it != downloads.constEnd(); ++it) {
            const QString state =
                it.value().toObject().value(QStringLiteral("status")).toString();
            if (state == QStringLiteral("downloading") ||
                state == QStringLiteral("queued") ||
                state == QStringLiteral("paused")) {
                m_activeDownloads[it.key()] = state;
            } else {
                m_activeDownloads.remove(it.key());
            }
        }
    } else if (method == QStringLiteral("downloadModel") && !modelId.isEmpty()) {
        // 桥回了 started：先记成下载中，进度事件来了再细化状态。
        if (!m_activeDownloads.contains(modelId)) {
            m_activeDownloads[modelId] = QStringLiteral("downloading");
        }
    } else if (method == QStringLiteral("pauseDownload") && !modelId.isEmpty()) {
        m_activeDownloads[modelId] = QStringLiteral("paused");
    } else if (method == QStringLiteral("cancelDownload") && !modelId.isEmpty()) {
        m_activeDownloads.remove(modelId);
    }
}

bool MatteboxBridgeClient::stopCurrentTask() {
    // 没任务在跑：页面上的停止按钮应该是禁用的，走到这里就是误触，
    // 直接返回 false，页面提示“没有正在跑的任务”。
    // R19：请求超时后 m_pendingId 已经清了，但任务还在桥里跑
    // （m_timedOutId），这时点停止必须能发出去——不然超时后的任务
    // 永远停不掉，只能等它自己跑完（最长 60 分钟）或关窗口。
    if (!isRunning() || (m_pendingId == -1 && m_timedOutId == -1)) {
        return false;
    }
    if (m_stopId != -1) {
        return false;  // 已经在停了，别连点发两遍。
    }
    const int id = m_nextId++;
    QJsonObject request;
    request[QStringLiteral("id")] = id;
    request[QStringLiteral("method")] = QStringLiteral("stopTask");
    request[QStringLiteral("params")] = QJsonObject();
    const QByteArray line =
        QJsonDocument(request).toJson(QJsonDocument::Compact) + "\n";
    m_stopId = id;
    // D-14：同 sendRequest，停止请求短写了也不能当发出去了——
    // 用户以为点了停止，桥根本没收到。
    if (m_process->write(line) != line.size()) {
        m_stopId = -1;
        emit bridgeError(QStringLiteral("停止请求没发出去（管道可能断了），请重试。"));
        return false;
    }
    m_stopTimer.start(15000);
    return true;
}

bool MatteboxBridgeClient::sendControlRequest(const QString &method,
                                              int &slotId, QTimer &timer) {
    // 插队请求（stop / pause / resume）的公共发送：不占 m_pendingId，
    // 不碰任务锁；没任务在跑、或这一个槽已经在等回包，返回 false。
    if (!isRunning() || (m_pendingId == -1 && m_timedOutId == -1)) {
        return false;
    }
    if (slotId != -1) {
        return false;  // 已经在等这个操作的回包了，别连点发两遍。
    }
    const int id = m_nextId++;
    QJsonObject request;
    request[QStringLiteral("id")] = id;
    request[QStringLiteral("method")] = method;
    request[QStringLiteral("params")] = QJsonObject();
    const QByteArray line =
        QJsonDocument(request).toJson(QJsonDocument::Compact) + "\n";
    slotId = id;
    if (m_process->write(line) != line.size()) {
        slotId = -1;
        emit bridgeError(QStringLiteral("控制请求没发出去（管道可能断了），请重试。"));
        return false;
    }
    timer.start(15000);
    return true;
}

bool MatteboxBridgeClient::pauseCurrentTask() {
    return sendControlRequest(QStringLiteral("pauseTask"), m_pauseId,
                              m_pauseTimer);
}

bool MatteboxBridgeClient::resumeCurrentTask() {
    return sendControlRequest(QStringLiteral("resumeTask"), m_pauseId,
                              m_pauseTimer);
}

void MatteboxBridgeClient::onPauseTimeout() {
    // 暂停/继续 15 秒没回：只算这次操作没确认，任务本身还在桥里跑
    // （冻住还是没冻住，以桥为准，下次点暂停/继续会再问一次）。
    // 导航锁不动——暂停本来就不解开导航。
    m_pauseId = -1;
    QJsonObject payload;
    payload[QStringLiteral("code")] = QStringLiteral("PAUSE_TIMEOUT");
    payload[QStringLiteral("message")] =
        QStringLiteral("暂停/继续 15 秒没回：桥可能正忙，再点一次试试。");
    emit pauseFinished(false, payload);
}

void MatteboxBridgeClient::onStopTimeout() {
    // 停止 15 秒没回：不能让界面一直等着——解开导航锁（failsafe），
    // 任务的回包晚到了会被当成超时旧任务丢掉（m_timedOutId），
    // 不会再把页面状态写乱。
    m_stopId = -1;
    QJsonObject payload;
    payload[QStringLiteral("code")] = QStringLiteral("STOP_TIMEOUT");
    payload[QStringLiteral("message")] =
        QStringLiteral("停止 15 秒没回：桥可能还在杀 runner。导航已解开，"
                       "任务如果还在跑，等它自己跑完就行，半成品不完整，"
                       "别当正式结果用。");
    if (m_pendingId != -1) {
        m_timedOutId = m_pendingId;
        failPending(QStringLiteral("停止 15 秒没回，导航已解开（桥还在跑旧任务）。"));
    }
    emit stopFinished(false, payload);
}

bool MatteboxBridgeClient::isLongTaskMethod(const QString &method) {
    static const QStringList kLongTasks = {
        QStringLiteral("importVideo"), QStringLiteral("sam2Track"),
        QStringLiteral("matanyone2Matte"), QStringLiteral("corridorKeyMatte"),
        QStringLiteral("vitmatteRefine"),
        QStringLiteral("applyRefined"), QStringLiteral("export"),
        // 节点化：导入/色彩/合成节点也是长任务（和桥 LONG_METHODS 一致），
        // 不然界面以为没任务在跑，重复点开始会撞桥的互斥。
        QStringLiteral("loaderNode"), QStringLiteral("colorCorrector"),
        QStringLiteral("ocioColorSpace"), QStringLiteral("gamut"),
        QStringLiteral("colorSpace"), QStringLiteral("merge"),
        // Roto 画笔：分段传播与冻结整段都是长任务（可停/可暂停，锁界面）。
        QStringLiteral("rotoBrush"), QStringLiteral("rotoBrushFreeze"),
        QStringLiteral("erodeDilate")};
    return kLongTasks.contains(method);
}

void MatteboxBridgeClient::setTaskRunning(bool running) {
    if (m_taskRunning == running) {
        return;
    }
    m_taskRunning = running;
    emit taskRunningChanged(running);
}

void MatteboxBridgeClient::clearTaskRunning() {
    setTaskRunning(false);
}

void MatteboxBridgeClient::onReadyReadStdout() {
    m_stdoutBuffer += m_process->readAllStandardOutput();
    int newline = -1;
    while ((newline = m_stdoutBuffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_stdoutBuffer.left(newline);
        m_stdoutBuffer.remove(0, newline + 1);
        if (!line.trimmed().isEmpty()) {
            handleLine(line);
        }
    }
}

void MatteboxBridgeClient::onReadyReadStderr() {
    // 桥的日志走 stderr：只记下来，不当协议解析。
    const QByteArray log = m_process->readAllStandardError();
    if (!log.trimmed().isEmpty()) {
        qWarning("[mattebox-bridge] %s", log.constData());
    }
}

void MatteboxBridgeClient::handleLine(const QByteArray &line) {
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        emit bridgeError(QStringLiteral("桥回了一行看不懂的数据，已忽略（看桥日志）。"));
        return;
    }
    const QJsonObject obj = doc.object();
    if (obj.contains(QStringLiteral("event"))) {
        const QString eventName = obj.value(QStringLiteral("event")).toString();
        const QJsonObject data = obj.value(QStringLiteral("data")).toObject();
        bool installedNow = false;
        QString installedId;
        if (eventName == QStringLiteral("downloadProgress")) {
            // 下载状态记在桥客户端这一份：关窗口确认、模型管理缓存
            // 都看它，不用各窗口自己记一份。
            installedId = data.value(QStringLiteral("model_id")).toString();
            const QString state = data.value(QStringLiteral("status")).toString();
            if (state == QStringLiteral("downloading") ||
                state == QStringLiteral("queued") ||
                state == QStringLiteral("paused")) {
                m_activeDownloads[installedId] = state;
            } else {
                m_activeDownloads.remove(installedId);
            }
            if (state == QStringLiteral("done")) {
                installedNow = true;
                // 缓存里的 installed 也同步改掉：下次开模型管理
                // 先画缓存时，这行直接就是“已安装”。
                if (m_hasCachedModelStatus) {
                    QJsonArray models =
                        m_cachedModelStatus.value(QStringLiteral("models")).toArray();
                    for (int i = 0; i < models.size(); ++i) {
                        QJsonObject m = models.at(i).toObject();
                        if (m.value(QStringLiteral("id")).toString() == installedId) {
                            m[QStringLiteral("installed")] = true;
                            models[i] = m;
                        }
                    }
                    m_cachedModelStatus[QStringLiteral("models")] = models;
                }
            }
        }
        emit bridgeEvent(eventName, data);
        if (installedNow) {
            emit modelInstalledChanged(installedId);
        }
        return;
    }
    const int id = obj.value(QStringLiteral("id")).toInt(-1);
    if (id < 0) {
        // R19：桥回了一行没带 id 的数据（比如它自己收到坏 JSON 时
        // 回的 {"id": null, ...}）。以前 id=-1 会撞上“没在停”
        // 的 m_stopId=-1，被当成停止回包，白白发一个 stopFinished，
        // 页面以为用户点了停止。没 id 的行直接忽略。
        emit bridgeError(QStringLiteral("桥回了一行没有 id 的数据，已忽略"
                                        "（看桥日志）。"));
        return;
    }
    if (m_queries.contains(id)) {
        const Query query = m_queries.take(id);
        query.timer->stop();
        query.timer->deleteLater();
        const bool queryOk = obj.value(QStringLiteral("ok")).toBool(false);
        const QJsonObject queryPayload =
            queryOk ? obj.value(QStringLiteral("result")).toObject()
                    : obj.value(QStringLiteral("error")).toObject();
        noteRequestResult(query.method, query.modelId, queryOk, queryPayload);
        emit requestFinished(id, queryOk, queryPayload);
        return;
    }
    if (m_pauseId != -1 && id == m_pauseId) {
        // pauseTask / resumeTask 的回包：只告诉点了按钮的页面结果，
        // 不碰导航锁、不碰 m_pendingId（长任务的回包另走）。
        m_pauseId = -1;
        m_pauseTimer.stop();
        const bool pauseOk = obj.value(QStringLiteral("ok")).toBool(false);
        const QJsonObject pausePayload =
            pauseOk ? obj.value(QStringLiteral("result")).toObject()
                    : obj.value(QStringLiteral("error")).toObject();
        emit pauseFinished(pauseOk, pausePayload);
        return;
    }
    if (m_stopId != -1 && id == m_stopId) {
        // stopTask 的回包：正常情况长任务的回包（TASK_STOPPED）已经
        // 先到了，导航锁已经解了，这里只把停止结果发给页面。
        // 如果桥回的是“10 秒内没停下来”（state=stopping），工作线程
        // 还在跑：导航必须现在就解开（failsafe），晚到的任务回包按
        // 超时旧任务丢掉，别再写乱页面状态。
        m_stopId = -1;
        m_stopTimer.stop();
        const bool stopOk = obj.value(QStringLiteral("ok")).toBool(false);
        const QJsonObject stopPayload =
            stopOk ? obj.value(QStringLiteral("result")).toObject()
                   : obj.value(QStringLiteral("error")).toObject();
        if (!stopOk || stopPayload.value(QStringLiteral("state")).toString()
                           == QStringLiteral("stopping")) {
            if (m_pendingId != -1) {
                m_timedOutId = m_pendingId;
                failPending(QStringLiteral("停止没能在 10 秒内确认，导航已解开"
                                            "（桥还在收尾，晚到的结果会丢弃）。"));
            }
        }
        emit stopFinished(stopOk, stopPayload);
        return;
    }
    if (m_timedOutId != -1 && id == m_timedOutId) {
        // B15：超时那个旧任务终于跑完了——放行重发，并告诉用户一声，
        // 它跑完的结果已经被丢了（界面当时已经算它失败了），要重跑。
        m_timedOutId = -1;
        m_pendingMethod.clear();
        m_pendingModelId.clear();
        emit bridgeError(QStringLiteral("上一个超时的任务在桥里跑完了，"
                                        "结果已丢弃，现在可以重新点了。"));
        return;
    }
    if (id != m_pendingId) {
        return;  // 不是当前等的那条回包，忽略。
    }
    m_pendingId = -1;
    m_timeoutTimer.stop();
    const QString finishedMethod = m_pendingMethod;
    const QString finishedModelId = m_pendingModelId;
    m_pendingMethod.clear();
    m_pendingModelId.clear();
    // 长任务的回包到了：先解开导航锁，再把结果发给等它的页面。
    // 顺序别反——页面 setBusy(false) 之后用户立刻就能点别的页，
    // 锁必须已经解开了。
    clearTaskRunning();
    const bool ok = obj.value(QStringLiteral("ok")).toBool(false);
    const QJsonObject payload =
        ok ? obj.value(QStringLiteral("result")).toObject()
           : obj.value(QStringLiteral("error")).toObject();
    noteRequestResult(finishedMethod, finishedModelId, ok, payload);
    emit requestFinished(id, ok, payload);
}

void MatteboxBridgeClient::failPending(const QString &message) {
    // 超时 / 桥退出 / stop() 都走这里：等的那次请求算失败了，
    // 长任务状态必须一起清掉，不然导航锁永远解不开。
    // （短请求本来就没置过任务状态，清掉是空操作。）
    clearTaskRunning();
    if (m_pendingId == -1) {
        return;
    }
    const int id = m_pendingId;
    m_pendingId = -1;
    m_timeoutTimer.stop();
    QJsonObject error;
    error[QStringLiteral("code")] = QStringLiteral("BRIDGE_GONE");
    error[QStringLiteral("message")] = message;
    emit requestFinished(id, false, error);
}

void MatteboxBridgeClient::onRequestTimeout() {
    // 超时只算这一次请求失败，不杀桥进程。
    // 以前报错里写死“30 秒”，但跟踪/抠像的超时是 10 分钟/60 分钟，
    // 写错秒数会误导用户。按这次实际的 timeoutMs 写。
    // B15：记下这个超时的 id——桥还在跑它，见头文件 m_timedOutId 的说明。
    m_timedOutId = m_pendingId;
    failPending(QStringLiteral("这次请求 %1 秒没回，算失败了（桥还在跑）。")
                    .arg(m_pendingTimeoutMs / 1000));
}

void MatteboxBridgeClient::onProcessFinished(int exitCode,
                                             QProcess::ExitStatus status) {
    Q_UNUSED(exitCode)
    Q_UNUSED(status)
    failQueries(QStringLiteral("Python 桥退出了"));
    failPending(QStringLiteral("Python 桥退出了"));
    // R19：桥死了，超时的旧任务也跟着死了，再也不会回包——
    // m_timedOutId 必须清掉，不然 sendRequest 会一直拒绝新请求
    // （“上一个任务超时了，等它跑完再点”），桥都重启了也等不到，
    // 界面从此发不出任何请求，只能重启软件。start() 里不重置它，
    // 就在这里清（stop() 里本来就清了）。
    m_timedOutId = -1;
    if (m_stopId != -1) {
        // 桥死了，正在等的停止也没了：页面别一直等“正在停止…”。
        m_stopId = -1;
        m_stopTimer.stop();
        QJsonObject payload;
        payload[QStringLiteral("code")] = QStringLiteral("BRIDGE_GONE");
        payload[QStringLiteral("message")] =
            QStringLiteral("桥退出了，任务已随桥一起停了，导航已解开。");
        emit stopFinished(false, payload);
    }
    if (m_pauseId != -1) {
        m_pauseId = -1;
        m_pauseTimer.stop();
        QJsonObject payload;
        payload[QStringLiteral("code")] = QStringLiteral("BRIDGE_GONE");
        payload[QStringLiteral("message")] =
            QStringLiteral("桥退出了，任务已随桥一起停了。");
        emit pauseFinished(false, payload);
    }
    if (m_stopping) {
        return;
    }
    // R23：m_restarts 以前只加不减——一次意外退出+重启之后，
    // 整个会话里再崩就不会再重启，桥死了 AI 功能一直用不了，
    // 只能重启软件。现在按“活了多久”归零：上次启动后活了
    // 超过 10 秒才崩，说明不是启动就崩的死循环，计数归零，
    // 这次崩还能再重启一次；10 秒内就崩的不归零，最多重启
    // 一次，防启动就崩时无限起进程。
    if (m_bridgeStartedAtMs > 0
        && QDateTime::currentMSecsSinceEpoch() - m_bridgeStartedAtMs > 10000) {
        m_restarts = 0;
    }
    if (m_restarts < 1) {
        ++m_restarts;
        if (start()) {
            emit bridgeError(QStringLiteral("Python 桥刚才意外退出了，已经重起了一次。"));
            return;
        }
    }
    emit bridgeError(QStringLiteral("Python 桥退出了，而且重起也没起来。AI 功能暂"
                                    "时用不了，导入/导出/模板演示照常用。"));
}

void MatteboxBridgeClient::onProcessError(QProcess::ProcessError error) {
    if (m_stopping) {
        return;
    }
    if (error == QProcess::FailedToStart) {
        emit bridgeError(QStringLiteral("Python 桥起不来：找不到 Python 启动程序。"));
    } else if (error == QProcess::WriteError) {
        // D-14：以前 WriteError/ReadError 都没处理，管道断了界面一声不吭。
        emit bridgeError(QStringLiteral("写给桥的数据失败了（管道断了）：桥可能已经退出了，"
                                        "等它重起一次再试，任务如果还在跑，等它自己跑完。"));
    } else if (error == QProcess::ReadError) {
        emit bridgeError(QStringLiteral("读桥回来的数据失败了（管道断了）：桥可能已经退出了，"
                                        "等它重起一次再试。"));
    }
}

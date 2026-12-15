// 主窗口工程文件：新建/打开/保存/另存为 + .autosave 自动保存。
// 存读走桥 saveProject/loadProject（结构校验+原子写+结果存在性
// 检查在桥 project_io.py），界面只组 JSON 和处理未保存确认。

#include "mattebox_main_window.h"

#include "../controls/app_dialog.h"
#include "../controls/app_toast.h"
#include "../nodes/node_runner.h"
#include "../nodes/node_workspace.h"
#include "../pages/mattebox_page_utils.h"
#include "../../runtime/mattebox_bridge_client.h"
#include "../../windowing/title_bar.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QLabel>
#include <QStandardPaths>
#include "../controls/task_schedule.h"

namespace {
const QString kProjectFilter =
    QStringLiteral("MatteBox 工程 (*.mattebox.json);;所有文件 (*)");

// 任务运行中换工程会把正在算的图换掉：拦下并说清，先停再换。
bool guardTaskRunning(MatteBoxMainWindow *window,
                      mattebox::nodes::NodeWorkspace *workspace,
                      const QString &action)
{
    if (!workspace->runner()->isRunning())
        return false;
    const auto *running =
        workspace->model()->node(workspace->runner()->runningNodeId());
    AppToast::show(
        window,
        QObject::tr("任务运行中：「%1」正在跑，现在不能%2。"
                    "等它跑完，或先点节点上的取消，再%2。")
            .arg(running ? running->name
                         : workspace->runner()->runningNodeId(),
                 action),
        AppToast::Level::Warning);
    return true;
}
} // namespace

QJsonObject MatteBoxMainWindow::projectJson() const
{
    return QJsonObject{
        {QStringLiteral("format"), QStringLiteral("mattebox-project")},
        {QStringLiteral("version"), 1},
        {QStringLiteral("graph"), m_workspace->model()->toJson()},
        {QStringLiteral("timeline"), m_workspace->timelineJson()},
        {QStringLiteral("viewer"),
         QJsonObject{{QStringLiteral("node_id"),
                      m_workspace->viewerNodeId()}}},
    };
}

void MatteBoxMainWindow::updateTitle()
{
    const QString name = m_projectPath.isEmpty()
                             ? tr("未命名工程")
                             : QFileInfo(m_projectPath).fileName();
    const QString title =
        QStringLiteral("MatteBox — %1%2").arg(name, m_modified
                                                       ? QStringLiteral(" *")
                                                       : QString());
    setWindowTitle(title);
    if (auto *caption =
            titleBar()->findChild<QLabel *>("captionTitle")) {
        caption->setText(title);
        caption->show();
    }
}

void MatteBoxMainWindow::markModified()
{
    ++m_editGeneration;
    if (!m_modified) {
        m_modified = true;
        updateTitle();
    }
    scheduleAutosave();
}

QString MatteBoxMainWindow::autosavePath() const
{
    if (!m_projectPath.isEmpty())
        return m_projectPath + QStringLiteral(".autosave");
    const QString docs =
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir(docs.isEmpty() ? QDir::homePath() : docs)
        .filePath(QStringLiteral(
            "MatteBox/未命名工程.mattebox.json.autosave"));
}

void MatteBoxMainWindow::scheduleAutosave()
{
    if (m_autosaveTimer)
        m_autosaveTimer->start(5000);
}

void MatteBoxMainWindow::writeAutosave()
{
    if (!m_modified)
        return;
    const QString path = autosavePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    const int id = m_bridge->sendQueryRequest(
        QStringLiteral("saveProject"),
        QJsonObject{{QStringLiteral("path"), path},
                    {QStringLiteral("project"), projectJson()}});
    if (id != -1)
        m_projectRequests.insert(
            id, {QStringLiteral("autosave"), path, {},
                 m_editGeneration});
    // 自动保存失败不弹框打扰，状态栏说一句（正式保存还会再报）。
}

void MatteBoxMainWindow::confirmDiscardIfModified(
    std::function<void()> proceed)
{
    if (!m_modified) {
        proceed();
        return;
    }
    if (m_confirmDialogOpen)
        return; // 确认框已开着，连按 Ctrl+N/O 不叠第二个
    m_confirmDialogOpen = true;
    auto *dialog = AppDialog::choice(
        this, tr("工程未保存"),
        tr("当前工程有未保存的改动。先保存再继续，还是不保存直接继续？"),
        tr("保存并继续"),
        [this, proceed] {
            m_confirmDialogOpen = false;
            saveProject(false, [proceed](bool ok) {
                if (ok)
                    proceed();
            });
        },
        tr("不保存继续"),
        [this, proceed] {
            m_confirmDialogOpen = false;
            proceed();
        },
        true);
    if (!dialog) {
        m_confirmDialogOpen = false;
        AppToast::show(this, tr("确认框没打开，操作已取消。"),
                       AppToast::Level::Warning);
        return;
    }
    // 点取消/关框走不到上面两个回调：对话框销毁时复位，
    // 不然 m_confirmDialogOpen 永远 true，新建/打开永久失效。
    connect(dialog, &QObject::destroyed, this,
            [this] { m_confirmDialogOpen = false; });
}

void MatteBoxMainWindow::newProject()
{
    if (guardTaskRunning(this, m_workspace, tr("新建工程")))
        return;
    confirmDiscardIfModified([this] {
        // 确认框期间任务可能刚启动，真正换图前再查一次。
        if (guardTaskRunning(this, m_workspace, tr("新建工程")))
            return;
        m_projectPath.clear();
        m_workspace->buildDefaultGraph();
        // 新工程的默认图搭建不进撤销历史，撤销退不回旧工程。
        m_workspace->model()->clearUndoHistory();
        m_workspace->setProjectBaseDir(QString());
        m_modified = false;
        updateTitle();
        m_workspace->showStatus(
            tr("新工程：默认流程已连好，先选中导入节点选素材。"));
    });
}

void MatteBoxMainWindow::openProject()
{
    if (guardTaskRunning(this, m_workspace, tr("打开工程")))
        return;
    confirmDiscardIfModified([this] {
        if (guardTaskRunning(this, m_workspace, tr("打开工程")))
            return;
        AppDialog::selectPaths(this, AppDialog::FileSelection::OpenFile,
            tr("打开工程"), m_projectPath, kProjectFilter, [this](QStringList paths) {
        const auto path = paths.value(0);
        if (path.isEmpty() || guardTaskRunning(this, m_workspace, tr("打开工程")))
            return;
        const int id = m_bridge->sendQueryRequest(
            QStringLiteral("loadProject"),
            QJsonObject{{QStringLiteral("path"), path}});
        if (id == -1) {
            AppToast::show(this,
                           tr("工程没发出去：桥没起来或正忙，等一下再试。"),
                           AppToast::Level::Error);
            return;
        }
        m_projectRequests.insert(
            id, {QStringLiteral("load"), path, {}, m_editGeneration});
        });
    });
}

void MatteBoxMainWindow::saveProject(bool saveAs,
                                     std::function<void(bool)> done)
{
    QString path = m_projectPath;
    if (saveAs || path.isEmpty()) {
        AppDialog::selectPaths(this, AppDialog::FileSelection::SaveFile,
            saveAs ? tr("另存为") : tr("保存工程"),
            path.isEmpty()
                ? QDir(QStandardPaths::writableLocation(
                           QStandardPaths::DocumentsLocation))
                      .filePath(QStringLiteral("MatteBox/未命名工程"
                                               ".mattebox.json"))
                : path,
            kProjectFilter, [this, done](QStringList paths) {
        QString path = paths.value(0);
        if (path.isEmpty()) {
            if (done)
                done(false);
            return;
        }
        if (!path.endsWith(QStringLiteral(".mattebox.json"),
                           Qt::CaseInsensitive))
            path += QStringLiteral(".mattebox.json");
        saveProjectTo(path, done);
        }, true, true);
        return;
    }
    saveProjectTo(path, done);
}

void MatteBoxMainWindow::saveProjectTo(const QString &path, std::function<void(bool)> done)
{
    const int id = m_bridge->sendQueryRequest(
        QStringLiteral("saveProject"),
        QJsonObject{{QStringLiteral("path"), path},
                    {QStringLiteral("project"), projectJson()}});
    if (id == -1) {
        AppToast::show(this,
                       tr("工程没发出去：桥没起来或正忙，等一下再试。"),
                       AppToast::Level::Error);
        if (done)
            done(false);
        return;
    }
    m_projectRequests.insert(
        id, {QStringLiteral("save"), path, done, m_editGeneration});
}

void MatteBoxMainWindow::applyLoadedProject(const QString &path,
                                            const QJsonObject &payload)
{
    // 载入是异步的：请求发出后用户可能已启动任务，这时换图会把
    // 正在算的图换掉，拦下让用户任务结束后再打开一次。
    if (guardTaskRunning(this, m_workspace, tr("打开工程")))
        return;
    const QJsonObject project =
        payload.value(QStringLiteral("project")).toObject();
    QString error;
    if (!m_workspace->loadProjectGraph(
            project.value(QStringLiteral("graph")).toObject(),
            project.value(QStringLiteral("viewer"))
                .toObject()
                .value(QStringLiteral("node_id"))
                .toString(),
            project.value(QStringLiteral("timeline")).toObject(),
            &error)) {
        AppToast::show(this, tr("工程打开失败：%1").arg(error),
                       AppToast::Level::Error);
        return;
    }
    m_projectPath = path;
    m_workspace->setProjectBaseDir(QFileInfo(path).absolutePath());
    m_modified = false;
    updateTitle();
    QString message = tr("工程已打开：%1（%2 个节点）。")
                          .arg(QFileInfo(path).fileName())
                          .arg(payload.value(QStringLiteral("node_count"))
                                   .toInt());
    const QJsonArray warnings =
        payload.value(QStringLiteral("warnings")).toArray();
    for (const QJsonValue &warning : warnings)
        message += QStringLiteral("\n") + warning.toString();
    // 自动保存比工程文件新：提示有更新的自动保存可打开，不擅自覆盖。
    const QString autosave = path + QStringLiteral(".autosave");
    if (QFileInfo::exists(autosave)
        && QFileInfo(autosave).lastModified()
               > QFileInfo(path).lastModified())
        message += tr("\n同目录有更新的自动保存（%1），"
                      "那是上次没保存就关掉的版本，需要的话用"
                      "「打开工程」选它。")
                       .arg(QFileInfo(autosave).fileName());
    m_workspace->showStatus(message);
    if (!warnings.isEmpty())
        AppToast::show(this, message, AppToast::Level::Warning);
}

void MatteBoxMainWindow::onProjectRequestFinished(
    int id, bool ok, const QJsonObject &payload)
{
    if (id == m_modelsReqId) {
        m_modelsReqId = -1;
        if (ok)
            m_workspace->refreshModels(
                payload.value(QStringLiteral("models")).toArray());
        return;
    }
    const auto it = m_projectRequests.find(id);
    if (it == m_projectRequests.end())
        return;
    const ProjectRequest request = it.value();
    m_projectRequests.erase(it);
    if (!ok) {
        const QString message = PageShared::bridgeErrorText(payload);
        if (request.kind == QStringLiteral("autosave")) {
            m_workspace->showStatus(
                tr("自动保存失败：%1（正式保存时还会再报）").arg(message),
                true);
        } else {
            AppToast::show(
                this,
                (request.kind == QStringLiteral("load")
                     ? tr("工程打开失败：%1")
                     : tr("工程保存失败：%1"))
                    .arg(message),
                AppToast::Level::Error);
        }
        if (request.done)
            request.done(false);
        return;
    }
    if (request.kind == QStringLiteral("load")) {
        // 等待回包期间又编辑过：打开会覆盖这些改动，取消
        // 打开并提示，不静默丢改动。
        if (request.generation != m_editGeneration) {
            AppToast::show(
                this,
                tr("打开已取消：等待期间工程又被改过，打开会"
                   "覆盖这些改动。先保存，或再打开一次。"),
                AppToast::Level::Warning);
            if (request.done)
                request.done(false);
            return;
        }
        applyLoadedProject(request.path, payload);
    } else if (request.kind == QStringLiteral("autosave")) {
        // 自动保存发出后正式保存已完成：这份 autosave 是旧的，
        // 删掉免得下次打开误报“有更新的自动保存”。
        if (request.generation <= m_savedGeneration)
            QFile::remove(request.path);
    } else if (request.kind == QStringLiteral("save")) {
        m_projectPath = request.path;
        m_workspace->setProjectBaseDir(
            QFileInfo(request.path).absolutePath());
        m_savedGeneration = qMax(m_savedGeneration,
                                 request.generation);
        // 保存发出后又改过：未保存标记不能清，最新改动还没落盘。
        if (m_editGeneration == request.generation) {
            m_modified = false;
            // 正式存好了，旧自动保存删掉，免得误报有更新版本。
            QFile::remove(request.path + QStringLiteral(".autosave"));
        } else {
            scheduleAutosave();
        }
        updateTitle();
        m_workspace->showStatus(
            tr("工程已保存：%1").arg(request.path));
    }
    if (request.done) {
        // 保存并继续：保存发出后又改过，继续会丢新改动，
        // 取消继续（保存本身已落盘旧快照，未保存标记还在）。
        const bool stale = request.kind == QStringLiteral("save")
            && m_editGeneration != request.generation;
        if (stale)
            AppToast::show(
                this,
                tr("已保存，但保存期间又改过工程，为防丢改动"
                   "取消了继续操作。确认无误后再操作一次。"),
                AppToast::Level::Warning);
        request.done(!stale);
    }
}

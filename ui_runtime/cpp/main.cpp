// MatteBox Phase 1：程序入口（C++ 界面）。
//
// 替代模板的 main.cpp（那个是文件浏览器演示的入口）。这里只做 MatteBox 需要的事：
//   1. RuntimePaths 初始化（配置/状态/日志目录归它管）；
//   2. 模板 Theme / ScrollStyle 初始化（亮/暗主题、缩放、滚动条都走模板）；
//   3. 启动 Python 业务桥（MatteboxBridgeClient，QProcess + NDJSON）；
//   4. 建 MatteBoxMainWindow（左侧导航 6 页），显示已保存的窗口状态。
// 模板演示页（FilesPage）的文件操作要走模板的辅助子进程
//（--file-shell-host、--mime-classifier-host 等轻量子进程：
// QCoreApplication，只读一条 stdin 请求，答完就退）。之前这里没接
// 它们，helper 启动后跑成完整主程序：自己建 Python 桥、自己开主窗口、
// 自己的模板页又拉 helper——进程指数繁殖，模板页也永远等不到回包。
// 所以分流必须在建 QApplication/桥/主窗口之前。
// 托盘、自身更新是 Phase 2 的事，不在这里假装接通。

#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QStandardPaths>
#include <cstring>
#include <memory>

#include "generated_application_info.h"
#include "runtime/application_behavior.h"
#include "runtime/application_identity.h"
#include "runtime/file_lock_resolution.h"
#include "runtime/file_manager_takeover.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_shell_window_host.h"
#include "runtime/mime_classifier_host.h"
#include "runtime/native_file_operation_host.h"
#include "runtime/performance_policy.h"
#include "runtime/runtime_log.h"
#include "runtime/runtime_paths.h"
#include "ui/theme/application_branding.h"
#include "ui/theme/localized_text.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/scroll_style.h"
#include "ui/windows/mattebox_main_window.h"
#include "runtime/mattebox_bridge_client.h"

namespace {

// 找 Python 桥的启动程序（按优先顺序）：
//   1. 环境变量 MATTEBOX_PYTHON_EXE（开发调试用，填 pythonw.exe 或 python3 的完整路径）；
//   2. 打包模式：程序本体旁边的 common/python.exe（公用环境）；
//   3. 系统里的 python3 / python。
// 找不到时返回空字符串，main() 会弹明确提示，不静默。
QString resolveBridgeExecutable(const QString &appDir) {
    const QString override =
        qEnvironmentVariable("MATTEBOX_PYTHON_EXE", QString());
    if (!override.isEmpty()) {
        const QString found = QStandardPaths::findExecutable(override);
        if (!found.isEmpty()) {
            return found;
        }
        return override;
    }
    const QStringList candidates = {
        // In the release layout the actual application lives in runtime/,
        // alongside common/. Keep the runtime/ candidates for source builds
        // that place their development environment below the build directory.
        QDir(appDir).filePath(QStringLiteral("common/python.exe")),
        QDir(appDir).filePath(QStringLiteral("common/python/python.exe")),
        QDir(appDir).filePath(QStringLiteral("common/bin/python3")),
        QDir(appDir).filePath(QStringLiteral("runtime/common/python.exe")),
        QDir(appDir).filePath(QStringLiteral("runtime/common/python/python.exe")),
        QDir(appDir).filePath(QStringLiteral("runtime/common/bin/python3")),
    };
    for (const QString &candidate : candidates) {
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }
    const QString systemPython = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (!systemPython.isEmpty()) {
        return systemPython;
    }
    return QStandardPaths::findExecutable(QStringLiteral("python"));
}

}  // namespace

int main(int argc, char **argv) {
    // 辅助子进程入口：模板演示页（FilesPage）的目录读取、缩略图、
    // 图标、类型识别这些文件操作，都由父进程拉起同名程序的轻量
    // helper 来做（QCoreApplication，不建桥、不开主窗口、不碰项目）。
    // 分流必须在建 QApplication 之前：helper 自己会建 QCoreApplication。
    // --file-shell-read-supervisor 没有单独的 supervisor 入口（模板
    // 里也没有）：它和 --file-shell-host 走同一条一次性协议——父进程
    // 把一条 JSON 请求写进 helper 的 stdin，helper 答完就退，父进程
    // 的 QProcess 负责回收；不会常驻，也就不需要看门狗。
    {
        // 直接扫 argv：QCoreApplication::arguments() 在没有实例时是空的，
        // 不能用它来判断（实测：它会警告“请先实例化 QApplication”，
        // 分流失效，helper 又跑成完整主程序）。
        const auto has = [argc, argv](const char *flag) {
            for (int i = 1; i < argc; ++i) {
                if (std::strcmp(argv[i], flag) == 0) return true;
            }
            return false;
        };
        if (has("--file-shell-host") || has("--file-shell-read-supervisor") ||
            has("--file-shell-artwork-host") || has("--file-image-preview-host")) {
            return runFileShellHost(argc, argv);
        }
        if (has("--mime-classifier-host")) {
            return runMimeClassifierHost(argc, argv);
        }
        if (has("--mime-classifier-session")) {
            return runMimeClassifierSession(argc, argv);
        }
        if (has("--file-shell-window-host")) {
            return runFileShellWindowHost(argc, argv);
        }
        if (has("--file-shell-bootstrap-host")) {
            return runFileShellBootstrapHost(argc, argv);
        }
        if (has("--file-manager-takeover-host")) {
            return runFileManagerTakeoverHost(argc, argv);
        }
        if (has("--file-lock-resolution-host")) {
            return FileLockResolution::runHost(argc, argv);
        }
        if (has("--native-file-operation-host")) {
            return NativeFileOperationHost::run(argc, argv);
        }
    }

    ApplicationIdentity::initializeProcess();
    QApplication app(argc, argv);

    const auto product = QString::fromLatin1(ApplicationInfo::product);
    app.setOrganizationName(product);
    app.setApplicationName(product);
    app.setApplicationVersion(QString::fromLatin1(ApplicationInfo::version));

    ApplicationBranding::initialize();
    UiText::initialize(app);

    QString pathError;
    if (!RuntimePaths::initialize(QString(), true, &pathError)) {
        QMessageBox::critical(nullptr, product, pathError);
        return 1;
    }
    if (app.arguments().contains("--initialize-user-data")) {
        return 0;
    }
    if (!RuntimeLog::initialize(RuntimePaths::logDirectory())) {
        qWarning("Cannot open runtime log in user config; continuing");
    }

    const QString appDir = QCoreApplication::applicationDirPath();
    const QString bridgeExecutable = resolveBridgeExecutable(appDir);
    auto bridge =
        std::make_unique<MatteboxBridgeClient>(appDir, bridgeExecutable);
    // 桥启动失败不再弹原生白色 QMessageBox（和深色主题脱节）：
    // 先记下中文说明，等主题初始化、主窗口显示后用模板
    // AppDialog 弹，排版和主题一致。
    QString bridgeWarning;
    if (bridgeExecutable.isEmpty()) {
        bridgeWarning = QStringLiteral(
            "找不到 Python：程序旁边 common/ 目录里没有 Python，"
            "系统里也找不到 Python（python3 / python）。\n"
            "界面还能打开，但粗选、抠像、精修这些 AI 功能用不了；"
            "导入、导出、模板演示照常用。");
    } else if (!bridge->start()) {
        bridgeWarning = QStringLiteral(
            "Python 业务桥没有启动，粗选、抠像、精修这些功能暂时"
            "用不了（见桥日志）。");
    }

    ScrollStyle::install();
    Theme::initializePreferences();
    // 默认深色：参考图是深色界面；用户以前没选过主题才设 dark，
    // 选过浅色的就保留他的选择，不覆盖。
    {
        auto settings = RuntimePaths::settings();
        if (!settings.contains(QStringLiteral("theme/mode"))) {
            settings.setValue(QStringLiteral("theme/mode"), QStringLiteral("dark"));
            settings.sync();
        }
    }
    ThemeAppearance::instance()->initialize();
    Theme::applyApplicationDefaults();

    MatteBoxMainWindow window(bridge.get());
    window.restoreNavigation();
    window.setStateKey("main");
    window.showSavedState();
    if (!bridgeWarning.isEmpty()) {
        AppDialog::message(&window, product + QStringLiteral(" · 桥没起来"),
                           bridgeWarning);
    }
    PerformancePolicy::instance()->start();
    if (window.isVisible()) {
        PerformancePolicy::instance()->afterFrame(&window, "startup-settled");
    }
    return app.exec();
}

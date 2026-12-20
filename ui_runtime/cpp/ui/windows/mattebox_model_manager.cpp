// MatteBox：模型管理窗口实现（从 mattebox_main_window.cpp 拆出来，
// 第 27 轮文件分工：主窗口只管壳，模型管理单独成文件）。
//
// 界面重设计（CC 2026-12-10 晚上批准）：模型管理是一个单独的弹窗，
// 不在左导航里，也不在每个功能页里。顶部菜单栏“模型管理”点开它。
// 按参考图做成干净弹窗：上面只留一行“每个功能一张卡片，点下载即可”，
// 下面三张卡：粗选模型 / 抠像模型 / 精修模型（RVM 也算抠像，
// 和 MatAnyone 放一张卡；没有第四张“其他模型”卡）。
// 每行模型就一行：名字 + 大小，右边是蓝色“下载”按钮或绿色“已安装”标；
// 下面是进度条 + 百分比 + 已下多少/总量，未开始显示“等待下载 · 0MB/总量”。
// 底部只剩“导出日志”一个按钮（CC 2026-12-11：单独的“取消”删掉，
// 改成每行下载时自己的暂停/取消小图标按钮；“关闭”右上角已有 ×，
// 底部这个也删掉）。长介绍文字全部拿掉，说明放进
// 每行模型 / 每个按钮的鼠标悬浮提示里。
// 大卡里再分子组（CC 2026-12-11 12:24）：同一家族的模型放一个小组，
// 组标题写明“同组选一个就行”，别让用户以为全都要下；小组是视觉上的
// 子分组，不是再套一层大卡片。名字太长不断词的长串换行显示全名，
// 不截成 …。
// 不同家族之间加分割线（CC 2026-12-11 14:55）：同一张卡里
// 不同家族的小组之间放一条模板 Separator 细线；同一家族内部
// 的不同尺寸/版本之间不用分割线。
// 关了弹窗下载还在后台跑：下载在 Python 桥进程里，不在界面里，
// 关窗口只销毁界面，不停下载。
//
// 黑方块修复：滚动区视口默认按调色板底色（近黑）填底，和弹窗的
// 深灰底对不上，窗口下面就多一块黑色方形。视口和滚动区本身都
// 不填底，透出弹窗底色，打开/关闭后背景干净。

#include "mattebox_model_manager.h"

#include "../controls/action_button.h"
#include "../controls/status_badge.h"
#include "../pages/mattebox_param_card.h"
#include "../pages/mattebox_page_utils.h"
#include "../../runtime/mattebox_bridge_client.h"
#include "../../runtime/mattebox_error_log.h"
#include "../theme/theme.h"

#include "../controls/task_progress.h"
#include "../controls/separator.h"
#include <QAction>
#include <QJsonArray>
#include <QJsonObject>
#include <QScrollBar>
#include <QSet>
#include <QLabel>
#include <QScrollArea>
#include <QShortcut>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <memory>

namespace {

// 一张功能卡里的一行模型：名字 + 大小一行，右边是下载按钮或已安装标，
// 下面是进度条 + 百分比/已下多少/速度。
struct ModelRow {
    QString id;
    QString module;
    QString file;
    double sizeMb = 0;  // 0 = 大小未知（以仓库页面为准）
    QLabel *nameLabel = nullptr;
    TaskProgress *bar = nullptr;
    QLabel *progressLabel = nullptr;
    ActionButton *downloadButton = nullptr;
    QAction *downloadAction = nullptr;
    // 下载中才出现的两个小图标按钮：暂停/继续（同一个按钮换图标）
    // 和取消。没在下时藏起来，只露“下载”。
    ActionButton *pauseButton = nullptr;
    QAction *pauseAction = nullptr;
    ActionButton *cancelButton = nullptr;
    QAction *cancelAction = nullptr;
    StatusBadge *installedBadge = nullptr;
    bool installed = false;
    bool downloading = false;
    bool paused = false;
    double lastDownloaded = 0;  // 最近一次进度事件的已下/总量，暂停时写进度行用
    double lastTotal = 0;
    bool gated = false;
    bool hasUrl = false;
};

// 大小统一按十进制算（和桥的 size_mb 一致：字节数 / 1,000,000，
// 不是 MiB）：1GB 以上写“3.45GB”，以下写整数 MB（“141MB”，
// RVM mobilenetv3 的 15.5MB 写“16MB”）。
QString formatSizeBytes(double bytes) {
    if (bytes >= 1000000000.0) {
        return QStringLiteral("%1GB").arg(bytes / 1000000000.0, 0, 'f', 2);
    }
    return QStringLiteral("%1MB").arg(qRound(bytes / 1000000.0));
}

// 未开始下载时的进度行：总量已知写“等待下载 · 0MB/总量”，
// 总量未知写“等待下载 · 大小未知”。
QString waitingText(double sizeMb) {
    if (sizeMb > 0) {
        return QStringLiteral("等待下载 · 0MB/%1")
            .arg(formatSizeBytes(sizeMb * 1000000.0));
    }
    return QStringLiteral("等待下载 · 大小未知");
}

// 模型家族（桥从 models_catalog.py 的 family 字段发来）：
// 同一个家族是同一个做法的不同版本/大小，选一个下载就行，
// 不用全下。MatAnyone 1 和 2 是同一家族的两个版本，放一组；
// SAM3 和 SAM3.1 同理。分组只按目录顺序出现，不在 C++ 里硬编模型 id。
QString familyTitle(const QString &family) {
    static const QMap<QString, QString> titles = {
        {QStringLiteral("sam2.1"), QStringLiteral("SAM2.1")},
        {QStringLiteral("efficienttam"), QStringLiteral("EfficientTAM")},
        {QStringLiteral("sam3"), QStringLiteral("SAM3")},
        {QStringLiteral("matanyone"), QStringLiteral("MatAnyone")},
        {QStringLiteral("videomama"), QStringLiteral("VideoMaMa")},
        {QStringLiteral("rvm"), QStringLiteral("RVM")},
        {QStringLiteral("corridorkey"), QStringLiteral("CorridorKey")},
        {QStringLiteral("vitmatte"), QStringLiteral("ViTMatte")},
        {QStringLiteral("mematte"), QStringLiteral("MEMatte")},
        {QStringLiteral("birefnet"), QStringLiteral("BiRefNet")},
    };
    return titles.value(family, family);
}

QString familyTip() {
    return QStringLiteral(
        "同组的模型是同一类、同一个做法的不同版本/大小，"
        "选一个下载就行，装多了占地方。\n"
        "已经装了一个的话，其他的就不用下了；想换一个再下也行，"
        "不强制锁死。");
}

// 模型名太长（vitmatte-small-composition-1k 这种不断词的长串）
// 上一版用 ElidedLabel 截成 …，只剩一半名字。超过 26 个字就在
// 连字符/括号处断成两行显示全名，悬浮提示里也留全名。
QString wrapModelName(const QString &name) {
    if (name.size() <= 26) {
        return name;
    }
    // 先找中文括号（VideoMaMa（SammyLim/VideoMaMa）这种），
    // 再找 12 字以后的连字符，找不到就按 26 字硬断。
    const int paren = name.indexOf(QStringLiteral("（"));
    if (paren > 0) {
        return name.left(paren) + QStringLiteral("\n") + name.mid(paren);
    }
    int cut = -1;
    for (int i = qMin(name.size() - 1, 26); i >= 12; --i) {
        if (name.at(i) == QLatin1Char('-')) {
            cut = i + 1;
            break;
        }
    }
    if (cut < 0) {
        cut = 26;
    }
    return name.left(cut) + QStringLiteral("\n") + name.mid(cut);
}

}  // namespace

QWidget *buildModelManagerBody(MatteboxBridgeClient *bridge, QWidget *host) {
    auto *body = new QWidget;
    // Esc 关闭弹窗（下载在桥里跑，关窗不停下载）。只在焦点
    // 落在弹窗内时生效：窗口上下文会让弹窗关掉后还吞全窗口
    // 的 Esc（数字拖拽 Esc 取消就被它吃掉）。
    auto *escShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), body);
    escShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(escShortcut, &QShortcut::activated, body, [body] {
        if (QWidget *window = body->window(); window && window != body)
            window->close();
    });
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(Theme::dp(14), Theme::dp(8), Theme::dp(14), Theme::dp(8));
    layout->setSpacing(Theme::dp(4));
    // 开头不写“模型管理”四个字：弹窗标题栏已经是“模型管理”，再写
    // 一遍就是重复标题。参考图里上面只留这一行说明。
    auto *subtitle = new QLabel(QStringLiteral("每个功能一张卡片，点下载即可。"), body);
    subtitle->setWordWrap(true);
    PageShared::styleHintLabel(subtitle);
    subtitle->setToolTip(QStringLiteral(
        "先走国外直链（GitHub / Hugging Face 官方），不通自动换国内镜像。\n"
        "下完放在 models/<模块>/ 里；SAM3 要先在 Hugging Face 申请权限并登录。\n"
        "关了这个窗口，下载还在后台跑，不会断。"));
    layout->addWidget(subtitle);

    auto *status = new QLabel(QStringLiteral("正在读模型列表…"), body);
    status->setWordWrap(true);  // 状态文字长，窄窗口时换行，别被裁掉。
    // 提示文字收小一档（12px 次要色，和各页提示同一套）：字大行多
    // 会把卡片区挤矮，最后一行就被切半截。
    PageShared::styleHintLabel(status);

    // 三张功能卡并排（窄窗口时横向滚动，别把卡挤扁）。
    auto *scroll = new QScrollArea(body);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    // 卡片区内容多时滑条要让人看得见：模板滑条平时 2 秒就淡出藏起来，
    // 用户看不出下面还有内容，还以为最后一行被切掉了。这根滑条常驻
    // 显示（scrollPersistent，见 ScrollStyle），不用等悬停才出现。
    scroll->verticalScrollBar()->setProperty("scrollPersistent", true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // 黑方块修复（见文件头注释）：滚动区和视口都不填底。
    scroll->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    auto *cardsBody = new QWidget(scroll);
    cardsBody->setAutoFillBackground(false);
    auto *cardsLayout = new QHBoxLayout(cardsBody);
    // 底部留白：滚到底最后一行下面还有 16px 空，不贴底边，
    // 不然最后一行看着像被弹窗底边切掉一半。
    cardsLayout->setContentsMargins(0, 0, 0, Theme::dp(16));
    cardsLayout->setSpacing(12);
    cardsLayout->setAlignment(Qt::AlignTop);
    struct CardSlot {
        QString module;
        QVBoxLayout *content = nullptr;
    };
    // 卡的顺序就是用的顺序：粗选 → 抠像 → 精修。
    QList<CardSlot> cards;
    const QList<QPair<QString, QString>> cardDefs = {
        {QStringLiteral("sam2"), QStringLiteral("粗选模型")},
        {QStringLiteral("matanyone2"), QStringLiteral("抠像模型")},
        {QStringLiteral("vitmatte"), QStringLiteral("精修模型")},
    };
    for (const auto &def : cardDefs) {
        QVBoxLayout *content = nullptr;
        auto *card = PageShared::makeParamCard(def.second, cardsBody, &content);
        // 卡最少 340 宽：3 张 + 间距 + 边距约 1090，弹窗内容区约 1226 宽放得下。
        card->setMinimumWidth(340);
        // 卡内小组之间别留大空：默认 8px 间距三组就是 16px，
        // 最后一行会被挤到卡片区底边外切半行。
        content->setSpacing(Theme::dp(1));
        // AlignTop：不加的话横排布局把三张卡都拉到最高那张的
        // 高度，折叠一张只藏内容、卡身不收缩，留大块空白
        // （审计实测）。顶对齐后折叠真收缩。
        cardsLayout->addWidget(card, 1, Qt::AlignTop);
        cards.append({def.first, content});
    }
    cardsLayout->addStretch();
    scroll->setWidget(cardsBody);
    layout->addWidget(scroll, 1);

    // 每行模型的状态都按 id 存一份，桥的下载事件来了更新对应的那行。
    // shared_ptr：窗口关了、连接断了就一起释放，不留泄漏。
    auto rows = std::make_shared<QMap<QString, ModelRow>>();
    auto reqId = std::make_shared<int>(-1);
    // 重开弹窗时恢复进行中的下载状态：getDownloadStatus 的请求 id。
    // 下载在桥进程里跑，关弹窗不停；但重开时只问 getModelStatus 的话，
    // 进行中的下载会显示成“0% · 等待下载”，直到下一个 downloadProgress
    // 事件才恢复——现在重开就问一次，把状态补回来。
    auto dlReqId = std::make_shared<int>(-1);
    // 点“下载”发出去、还没回包的请求：id → 模型 id。桥拒绝（比如
    // 网络不通）时回包里带错，这里按它把那行恢复成“下载”，别让
    // 按钮一直卡在“停止”上。
    auto startReqs = std::make_shared<QMap<int, QString>>();
    // 每行暂停/继续/取消发出去、还没回包的请求：id → 模型 id。
    // 桥拒绝时按它把那行状态恢复回去，别让界面和真状态对不上。
    auto pauseReqs = std::make_shared<QMap<int, QString>>();
    auto resumeReqs = std::make_shared<QMap<int, QString>>();
    auto cancelReqs = std::make_shared<QMap<int, QString>>();
    // 取消发出去前那行是不是暂停着：取消失败要恢复原样。
    auto cancelWasPaused = std::make_shared<QMap<QString, bool>>();

    // 一行按钮长什么样只看状态：没在下露“下载”；下载中露
    // 暂停+取消两个小图标；暂停中暂停钮换成继续图标（提示“继续下载”）。
    auto refreshRowButtons = [rows](const QString &modelId) {
        auto it = rows->find(modelId);
        if (it == rows->end()) {
            return;
        }
        ModelRow &row = *it;
        const bool active = row.downloading || row.paused;
        // 下载中的行一眼看得出来：名字加粗，暂停钮蓝底（暂停中变
        // 绿底“继续”），取消钮红底。颜色走模板 Appearance，不写 QSS。
        if (row.nameLabel) {
            row.nameLabel->setFont(
                Theme::font(Theme::bodyFontPixels(), active ? QFont::DemiBold : QFont::Normal));
        }
        if (row.pauseButton) {
            row.pauseButton->setAppearance(
                row.paused ? ActionButton::Appearance::Success
                           : ActionButton::Appearance::Primary);
        }
        if (row.cancelButton) {
            row.cancelButton->setAppearance(ActionButton::Appearance::Danger);
        }
        if (row.downloadButton) {
            row.downloadButton->setVisible(!active && !row.installed);
        }
        if (row.pauseButton) {
            row.pauseButton->setVisible(active);
            row.pauseButton->setGlyph(row.paused ? QStringLiteral("play")
                                                  : QStringLiteral("pause"));
            row.pauseButton->setToolTip(row.paused
                                            ? QStringLiteral("继续下载")
                                            : QStringLiteral("暂停下载"));
        }
        if (row.pauseAction) {
            row.pauseAction->setToolTip(row.paused
                                            ? QStringLiteral("继续下载")
                                            : QStringLiteral("暂停下载"));
        }
        if (row.cancelButton) {
            row.cancelButton->setVisible(active);
        }
    };
    auto setRowDownloading = [rows, refreshRowButtons](const QString &modelId,
                                                       bool downloading) {
        auto it = rows->find(modelId);
        if (it == rows->end()) {
            return;
        }
        it->downloading = downloading;
        if (downloading) {
            it->paused = false;
        }
        refreshRowButtons(modelId);
    };
    auto setRowPaused = [rows, refreshRowButtons](const QString &modelId,
                                                  bool paused) {
        auto it = rows->find(modelId);
        if (it == rows->end()) {
            return;
        }
        it->paused = paused;
        it->downloading = !paused;
        refreshRowButtons(modelId);
    };
    auto resetRowToWaiting = [rows, refreshRowButtons](const QString &modelId) {
        auto it = rows->find(modelId);
        if (it == rows->end()) {
            return;
        }
        ModelRow &row = *it;
        row.downloading = false;
        row.paused = false;
        refreshRowButtons(modelId);
        if (row.bar) {
            row.bar->setProgress(0, 100);
        }
        if (row.progressLabel) {
            row.progressLabel->setText(waitingText(row.sizeMb));
        }
    };

    QObject::connect(bridge, &MatteboxBridgeClient::bridgeEvent, body,
                     [rows, status, refreshRowButtons](const QString &name, const QJsonObject &data) {
                         if (name != QStringLiteral("downloadProgress")) {
                             return;
                         }
                         const QString id = data.value(QStringLiteral("model_id")).toString();
                         auto it = rows->find(id);
                         if (it == rows->end()) {
                             return;
                         }
                         ModelRow &row = *it;
                         const QString state = data.value(QStringLiteral("status")).toString();
                         if (state == QStringLiteral("error")) {
                             row.downloading = false;
                             row.paused = false;
                             refreshRowButtons(id);
                             status->setText(QStringLiteral("下载失败：%1")
                                                 .arg(PageShared::displayText(
                                                     data.value(QStringLiteral("error")).toString())));
                             MatteBoxErrorLog::record(
                                 QStringLiteral("model"), QStringLiteral("下载模型"),
                                 QStringLiteral("DOWNLOAD_FAILED"),
                                 data.value(QStringLiteral("error")).toString());
                             return;
                         }
                         const double total = data.value(QStringLiteral("total")).toDouble();
                         const double downloaded = data.value(QStringLiteral("downloaded")).toDouble();
                         row.lastDownloaded = downloaded;
                         row.lastTotal = total;
                         const double speed = data.value(QStringLiteral("speed_bps")).toDouble() / 1000000.0;
                         // 注意：桥发来的 percent 是小数（44.1 这种），
                        // QJsonValue::toInt() 碰上小数直接返回 0（不转换），
                        // 所以进度一直卡在 0%。必须先 toDouble 再转 int。
                         const int percent = qBound(
                            0, static_cast<int>(data.value(QStringLiteral("percent")).toDouble()), 100);
                         if (state == QStringLiteral("done")) {
                             row.installed = true;
                             row.downloading = false;
                             row.paused = false;
                             refreshRowButtons(id);
                             if (row.installedBadge) {
                                 row.installedBadge->show();
                             }
                             if (row.bar) {
                                 row.bar->setProgress(100, 100);
                             }
                             if (row.progressLabel) {
                                 row.progressLabel->setText(
                                     QStringLiteral("100% · 已安装") +
                                     (row.sizeMb > 0
                                         ? QStringLiteral(" · %1").arg(
                                               formatSizeBytes(row.sizeMb * 1000000.0))
                                         : QString()));
                             }
                             status->setText(QStringLiteral("下载完成：%1").arg(id));
                             return;
                         }
                         if (state == QStringLiteral("cancelled")) {
                             // 停下来的 .part 文件留着，下次点“下载”能断点续传。
                             row.downloading = false;
                             row.paused = false;
                             refreshRowButtons(id);
                             if (row.bar) {
                                 // 进度条留已下的比例：以前归 0%，文字却写
                                 // “已下 19MB”，对不上。
                                 row.bar->setProgress(percent, 100);
                             }
                             if (row.progressLabel) {
                                 row.progressLabel->setText(
                                     downloaded > 0
                                         ? QStringLiteral("已取消 · 已下 %1，下次断点续传")
                                               .arg(formatSizeBytes(downloaded))
                                         : waitingText(row.sizeMb));
                             }
                             status->setText(QStringLiteral("已取消下载：%1").arg(id));
                             return;
                         }
                         if (state == QStringLiteral("paused")) {
                             row.paused = true;
                             row.downloading = false;
                             refreshRowButtons(id);
                         } else if (state == QStringLiteral("downloading") ||
                                    state == QStringLiteral("queued")) {
                             row.downloading = true;
                             row.paused = false;
                             refreshRowButtons(id);
                         }
                         if (row.bar) {
                             if (total > 0) {
                                 row.bar->setProgress(qBound(0, percent, 100), 100);
                             } else {
                                 row.bar->setPendingText(
                                     QStringLiteral("已下 %1 · %2 MB/s")
                                         .arg(formatSizeBytes(downloaded)).arg(speed, 0, 'f', 1));
                                 row.bar->setProgress(0, 0);
                             }
                         }
                         if (row.progressLabel) {
                             if (state == QStringLiteral("paused")) {
                                 row.progressLabel->setText(
                                     total > 0
                                         ? QStringLiteral("已暂停 · %1% · %2/%3")
                                               .arg(percent)
                                               .arg(formatSizeBytes(downloaded))
                                               .arg(formatSizeBytes(total))
                                         : QStringLiteral("已暂停 · 已下 %1")
                                               .arg(formatSizeBytes(downloaded)));
                             } else if (total > 0) {
                                 row.progressLabel->setText(
                                     QStringLiteral("正在下载 · %1% · %2/%3 · %4 MB/s")
                                         .arg(percent)
                                         .arg(formatSizeBytes(downloaded))
                                         .arg(formatSizeBytes(total))
                                         .arg(speed, 0, 'f', 1));
                             } else {
                                 row.progressLabel->setText(
                                     QStringLiteral("正在下载 · 已下 %1 · %2 MB/s")
                                         .arg(formatSizeBytes(downloaded))
                                         .arg(speed, 0, 'f', 1));
                             }
                         }
                     });

    // 建行/补下载状态抽成两个函数：打开时先用桥客户端的缓存画
    // 一遍（任务跑着也能立刻看列表和下载状态），查询回来了再用
    // 新数据重画。以前只能等回包，桥忙时整窗只有一句“桥正忙”。
    auto applyModelStatus =
        std::make_shared<std::function<void(const QJsonObject &)>>();
    auto applyDownloadStatus =
        std::make_shared<std::function<void(const QJsonObject &)>>();
    auto shownFromCache = std::make_shared<bool>(false);
    QObject::connect(bridge, &MatteboxBridgeClient::requestFinished, body,
                     [bridge, body, cards, rows, status, reqId, dlReqId, startReqs,
                      pauseReqs, resumeReqs, cancelReqs, cancelWasPaused,
                      resetRowToWaiting, setRowDownloading, setRowPaused,
                      refreshRowButtons, applyModelStatus, applyDownloadStatus,
                      shownFromCache]
                     (int id, bool ok, const QJsonObject &payload) {
                         // 每行自己的暂停/继续/取消回包：失败就把那行
                        // 状态恢复回去，别让用户以为已经停了/接着下了。
                        if (pauseReqs->contains(id)) {
                            const QString modelId = pauseReqs->take(id);
                            if (ok) {
                                setRowPaused(modelId, true);
                                // 进度行也换成已暂停，别还挂着暂停前的速度。
                                auto rowIt = rows->find(modelId);
                                if (rowIt != rows->end() && rowIt->progressLabel) {
                                    const double dl = rowIt->lastDownloaded;
                                    const double tot = rowIt->lastTotal;
                                    rowIt->progressLabel->setText(
                                        tot > 0
                                            ? QStringLiteral("已暂停 · %1% · %2/%3")
                                                  .arg(qBound(0, static_cast<int>(dl * 100 / tot), 100))
                                                  .arg(formatSizeBytes(dl))
                                                  .arg(formatSizeBytes(tot))
                                            : QStringLiteral("已暂停 · 已下 %1")
                                                  .arg(formatSizeBytes(dl)));
                                }
                                status->setText(QStringLiteral("已暂停下载：%1").arg(modelId));
                            } else {
                                setRowDownloading(modelId, true);
                                status->setText(QStringLiteral("暂停失败：%1")
                                                    .arg(PageShared::bridgeErrorText(payload)));
                                MatteBoxErrorLog::recordError(
                                    QStringLiteral("model"), QStringLiteral("暂停下载"),
                                    payload);
                            }
                            return;
                        }
                        if (resumeReqs->contains(id)) {
                            const QString modelId = resumeReqs->take(id);
                            if (ok) {
                                setRowDownloading(modelId, true);
                                status->setText(QStringLiteral("继续下载：%1").arg(modelId));
                            } else {
                                setRowPaused(modelId, true);
                                status->setText(QStringLiteral("继续下载失败：%1")
                                                    .arg(PageShared::bridgeErrorText(payload)));
                                MatteBoxErrorLog::recordError(
                                    QStringLiteral("model"), QStringLiteral("继续下载"),
                                    payload);
                            }
                            return;
                        }
                        if (cancelReqs->contains(id)) {
                            const QString modelId = cancelReqs->take(id);
                            const bool wasPaused = cancelWasPaused->take(modelId);
                            // 第三轮：取消后用户又点了下载/继续，这条
                            // 取消回包就是过期的——别把新下载的行重置
                            // 成等待，也别按旧状态恢复。
                            const bool superseded =
                                startReqs->values().contains(modelId) ||
                                resumeReqs->values().contains(modelId);
                            if (ok && !superseded) {
                                resetRowToWaiting(modelId);
                            } else if (!ok && !superseded) {
                                if (wasPaused) {
                                    setRowPaused(modelId, true);
                                } else {
                                    setRowDownloading(modelId, true);
                                }
                                status->setText(QStringLiteral("取消失败：%1")
                                                    .arg(PageShared::bridgeErrorText(payload)));
                                MatteBoxErrorLog::recordError(
                                    QStringLiteral("model"), QStringLiteral("取消下载"),
                                    payload);
                            }
                            return;
                        }
                        // 点“下载”发出去、桥拒绝了（比如网络不通）：
                         // 把那行恢复成“下载”，别让按钮卡在“停止”上。
                         if (startReqs->contains(id)) {
                             const QString modelId = startReqs->take(id);
                             if (!ok) {
                                 resetRowToWaiting(modelId);
                                 status->setText(QStringLiteral("下载没开始：%1")
                                                     .arg(PageShared::bridgeErrorText(payload)));
                                 MatteBoxErrorLog::recordError(
                                     QStringLiteral("model"), QStringLiteral("下载模型"),
                                     payload);
                             }
                             return;
                         }
                         if (id == *dlReqId) {
                             // 重开弹窗恢复进行中的下载：每行按状态补回进度和按钮。
                             if (!ok) {
                                 return;  // 问不到就先不管，等 downloadProgress 事件来。
                             }
                             (*applyDownloadStatus)(payload);
                             return;
                         }
                         if (id != *reqId) {
                             return;  // 不是模型管理这次要的回包，别乱清列表。
                         }
                         if (!ok) {
                             status->setText(
                                 (*shownFromCache
                                      ? QStringLiteral("刷新模型列表失败，先看上次的列表：")
                                      : QStringLiteral("读模型列表失败：")) +
                                 PageShared::displayText(
                                     payload.value(QStringLiteral("message")).toString()));
                             MatteBoxErrorLog::recordError(
                                 QStringLiteral("model"), QStringLiteral("读模型列表"),
                                 payload);
                             return;
                         }
                         *shownFromCache = false;
                         (*applyModelStatus)(payload);
                     });

    *applyDownloadStatus = [rows, refreshRowButtons](const QJsonObject &payload) {
                             const QJsonObject downloads = payload.value(QStringLiteral("downloads")).toObject();
                             for (auto it = downloads.constBegin(); it != downloads.constEnd(); ++it) {
                                 auto rowIt = rows->find(it.key());
                                 if (rowIt == rows->end()) {
                                     continue;
                                 }
                                 ModelRow &row = *rowIt;
                                 const QJsonObject st = it.value().toObject();
                                 const QString dlState = st.value(QStringLiteral("status")).toString();
                                 if (dlState != QStringLiteral("downloading") &&
                                     dlState != QStringLiteral("queued") &&
                                     dlState != QStringLiteral("paused")) {
                                     continue;
                                 }
                                 row.paused = dlState == QStringLiteral("paused");
                                 row.downloading = !row.paused;
                                 refreshRowButtons(it.key());
                                 const double total = st.value(QStringLiteral("total")).toDouble();
                                 const double downloaded = st.value(QStringLiteral("downloaded")).toDouble();
                                 row.lastDownloaded = downloaded;
                                 row.lastTotal = total;
                                 const double speed = st.value(QStringLiteral("speed_bps")).toDouble() / 1000000.0;
                                 const int percent = total > 0
                                     ? qBound(0, static_cast<int>(downloaded * 100 / total), 100) : 0;
                                 if (row.bar) {
                                     if (total > 0) {
                                         row.bar->setProgress(percent, 100);
                                     } else {
                                         row.bar->setPendingText(
                                             QStringLiteral("已下 %1 · %2 MB/s")
                                                 .arg(formatSizeBytes(downloaded)).arg(speed, 0, 'f', 1));
                                         row.bar->setProgress(0, 0);
                                     }
                                 }
                                 if (row.progressLabel) {
                                     row.progressLabel->setText(
                                         row.paused
                                             ? (total > 0
                                                    ? QStringLiteral("已暂停 · %1% · %2/%3")
                                                          .arg(percent)
                                                          .arg(formatSizeBytes(downloaded))
                                                          .arg(formatSizeBytes(total))
                                                    : QStringLiteral("已暂停 · 已下 %1")
                                                          .arg(formatSizeBytes(downloaded)))
                                             : total > 0
                                             ? QStringLiteral("%1% · %2/%3 · %4 MB/s")
                                                   .arg(percent)
                                                   .arg(formatSizeBytes(downloaded))
                                                   .arg(formatSizeBytes(total))
                                                   .arg(speed, 0, 'f', 1)
                                             : QStringLiteral("已下 %1 · %2 MB/s")
                                                   .arg(formatSizeBytes(downloaded))
                                                   .arg(speed, 0, 'f', 1));
                                 }
                             }
    };
    *applyModelStatus = [bridge, body, cards, rows, status, dlReqId, startReqs,
                         pauseReqs, resumeReqs, cancelReqs, cancelWasPaused,
                         resetRowToWaiting, setRowDownloading, setRowPaused,
                         refreshRowButtons, applyDownloadStatus,
                         shownFromCache](const QJsonObject &payload) {
                         const QJsonArray models = payload.value(QStringLiteral("models")).toArray();
                         // 先清旧行再建新行：进度条/状态 label 都按 id 重建，
                         // 别留已删 widget 的悬空指针（以前 QListWidget 版
                         // 就在这里崩过一次）。
                         rows->clear();
                         for (const CardSlot &slot : cards) {
                             QLayoutItem *item = nullptr;
                             while ((item = slot.content->takeAt(0)) != nullptr) {
                                 delete item->widget();
                                 delete item;
                             }
                         }
                         // 大卡里再分子组：同一家族的模型放一个小组，
                         // 组标题写明“同组选一个就行”，别让用户以为全都要下。
                         // 小组按目录顺序第一次出现时建，组内顺序就是目录顺序。
                         // family → 小组里放模型行的布局。
                         // 哪些卡已经放过小组：同一张卡里第二个及以后
                         // 的家族小组前面，先放一条分割线（见下面）。
                         QSet<QVBoxLayout *> cardsWithGroup;
                         QMap<QString, QVBoxLayout *> groupBodies;
                         auto cardFor = [&cards](const QString &module) {
                             // 粗选卡：sam2（含 SAM3、EfficientTAM）；
                             // 抠像卡：matanyone2 + rvm + corridorkey；
                             // 精修卡：vitmatte。
                             if (module == QStringLiteral("sam2")) {
                                 return cards.at(0).content;
                             }
                             if (module == QStringLiteral("matanyone2") ||
                                 module == QStringLiteral("corridorkey") ||
                                 module == QStringLiteral("rvm")) {
                                 return cards.at(1).content;
                             }
                             if (module == QStringLiteral("vitmatte")) {
                                 return cards.at(2).content;
                             }
                             return cards.last().content;  // 未知模块先放精修卡，不丢行
                         };
                         for (const QJsonValue &v : models) {
                             const QJsonObject m = v.toObject();
                             const QString modelId = m.value(QStringLiteral("id")).toString();
                             const QString name = m.value(QStringLiteral("name")).toString();
                             const QString module = m.value(QStringLiteral("module")).toString();
                             const QString family = m.value(QStringLiteral("family")).toString();
                             const QString file = m.value(QStringLiteral("file")).toString();
                             const QString remark = m.value(QStringLiteral("remark")).toString();
                             const QString license = m.value(QStringLiteral("license")).toString();
                             const bool installed = m.value(QStringLiteral("installed")).toBool();
                             const bool gated = m.value(QStringLiteral("gated")).toBool();
                             const bool isDir = m.value(QStringLiteral("dir")).toBool();
                             const bool hasUrl = !m.value(QStringLiteral("url")).toString().isEmpty();
                             const double sizeMb = m.value(QStringLiteral("size_mb")).toDouble();
                             // 模型介绍不堆在界面上：放进这行的悬浮提示里。
                             QString rowTip = remark;
                             rowTip += QStringLiteral("\n下载到 models/%1/ 里。").arg(module);
                             if (gated) {
                                 // 门控模型桥也下不了（do_download_model 直接
                                 // 拒绝）：别给能点的“下载”，只给手动下载的说明。
                                 rowTip += QStringLiteral(
                                     "\n门控模型，应用内下不了：先在 Hugging Face 申请权限，"
                                     "批了之后手动下载 %1，放到 models/%2/ 里。")
                                     .arg(file, module);
                             } else if (!hasUrl) {
                                 rowTip += isDir
                                     ? QStringLiteral(
                                           "\n目录型权重：把整个 %1 目录（config.json、"
                                           "权重文件和模型代码）拷到 models/%2/ 里。")
                                           .arg(file, module)
                                     : QStringLiteral(
                                           "\n没有直接下载链接：手动下载 %1，放到 models/%2/ 里。")
                                           .arg(file, module);
                             }
                             // 下载源说明（桥 models_catalog 的 source_note）：
                             // 国外源失败自动切国内镜像；手动模型把手动页
                             // （国外 + 国内镜像）写进提示，用户照着去下。
                             const QString sourceNote =
                                 m.value(QStringLiteral("source_note")).toString();
                             if (!sourceNote.isEmpty()) {
                                 rowTip += QStringLiteral("\n下载源：%1").arg(sourceNote);
                             }
                             const QString manualUrl =
                                 m.value(QStringLiteral("manual_url")).toString();
                             const QString manualMirrorUrl =
                                 m.value(QStringLiteral("manual_mirror_url")).toString();
                             if (!manualUrl.isEmpty()) {
                                 rowTip += QStringLiteral("\n手动下载页：%1").arg(manualUrl);
                             }
                             if (!manualMirrorUrl.isEmpty()) {
                                 rowTip += QStringLiteral("\n国内镜像页：%1")
                                               .arg(manualMirrorUrl);
                             }
                             if (!license.isEmpty()) {
                                 rowTip += QStringLiteral("\n协议：%1").arg(license);
                             }
                             auto *rowWidget = new QWidget;
                             rowWidget->setToolTip(rowTip);
                             auto *rowLayout = new QVBoxLayout(rowWidget);
                             rowLayout->setContentsMargins(0, 1, 0, 1);
                             rowLayout->setSpacing(1);
                             // 一行：名字 + 大小，右边是下载按钮或已安装标。
                             // 名字是长英文（vitmatte-small-composition-1k
                             // 这种不断词的长串）：上一版 ElidedLabel 截成 …，
                             // 只剩一半名字。现在用可换行的 QLabel + 手动断行
                             // 显示全名，悬浮提示里也留全名 + 介绍。
                             auto *topRow = new QHBoxLayout();
                             topRow->setContentsMargins(0, 0, 0, 0);
                             topRow->setSpacing(8);
                             auto *nameLabel = new QLabel(rowWidget);
                             nameLabel->setWordWrap(true);
                             // 行压紧凑（CC 2026-12-11：打开第一眼所有行
                             // 都要完整，不切半行）：名字 13、进度字 12、
                             // 进度条 16 高，一行省十几像素，七行就够了。
                             nameLabel->setFont(Theme::font(Theme::auxiliaryFontPixels()));
                             // 名字一行只写名字，不拼大小：名字 + 大小拼一行
                             // 太长时，QLabel 在横向布局里换行后高度不跟着长，
                             // 第二行会被下面的进度条盖住（实测
                             // sam2.1_hiera_base_plus 的 324MB 就丢了）。
                             // 大小本来就在下面那行进度文字里
                             // （“等待下载 · 0MB/324MB”），已安装的也补在
                             // 进度文字里，这里不再拼。
                             nameLabel->setText(wrapModelName(name));
                             nameLabel->setToolTip(
                                 // 全名 + 介绍：名字再长，这里也看得到全名。
                                 name + QStringLiteral("\n") + rowTip);
                             topRow->addWidget(nameLabel, 1);
                             auto *badge = new StatusBadge(
                                 QStringLiteral("已安装"), StatusBadge::State::Online,
                                 rowWidget);
                             badge->setToolTip(
                                 QStringLiteral("这个模型已经装好了，不用重下。"));
                             badge->setVisible(installed);
                             topRow->addWidget(badge);
                             // 没装的才有按钮：能下的给蓝色“下载”，门控 /
                             // 没直链的给置灰“手动下载”（点不了，说明在提示里）。
                             QAction *downloadAction = nullptr;
                             ActionButton *downloadButton = nullptr;
                             if (!installed) {
                                 const bool canDownload = hasUrl && !gated;
                                 downloadAction = new QAction(
                                     canDownload ? QStringLiteral("下载")
                                                 : QStringLiteral("手动下载"),
                                     rowWidget);
                                 downloadAction->setToolTip(
                                     canDownload
                                         ? QStringLiteral("下载这个模型，可以同时下多个。")
                                         : gated
                                             ? QStringLiteral(
                                                   "门控模型，应用内下不了：先在 Hugging Face 申请权限，"
                                                   "批了之后手动下载 %1，放到 models/%2/ 里。")
                                                   .arg(file, module)
                                             : isDir
                                                 ? QStringLiteral(
                                                       "这个模型是目录型权重：把整个 %1 目录"
                                                       "拷到 models/%2/ 里。")
                                                       .arg(file, module)
                                                 : QStringLiteral(
                                                       "这个模型没有直接下载链接：手动下载 %1，"
                                                       "放到 models/%2/ 里。")
                                                       .arg(file, module));
                                 downloadAction->setEnabled(canDownload);
                                 downloadButton = new ActionButton(
                                     downloadAction, QString(), 0, rowWidget,
                                     canDownload ? ActionButton::Appearance::Primary
                                                 : ActionButton::Appearance::Plain,
                                     ActionButton::Density::Compact);
                                 // 按钮压矮：行高由按钮决定，19 行首屏全见。
                                 downloadButton->setDesignHeight(26);
                                 topRow->addWidget(downloadButton);
                             }
                             // 下载中才露的两个小图标按钮（CC 2026-12-11）：
                             // 暂停/继续 + 取消，模板 ActionButton 图标模式，
                             // 悬浮提示中文。没在下时藏起来，不占地方。
                             QAction *pauseAction = nullptr;
                             ActionButton *pauseButton = nullptr;
                             QAction *cancelAction = nullptr;
                             ActionButton *cancelButton = nullptr;
                             if (!installed && hasUrl && !gated) {
                                pauseAction = new QAction(QStringLiteral("暂停下载"), rowWidget);
                                pauseAction->setToolTip(QStringLiteral("暂停下载"));
                                pauseButton = new ActionButton(
                                    pauseAction, QStringLiteral("pause"), Theme::dp(46),
                                    rowWidget, ActionButton::Appearance::Primary,
                                    ActionButton::Density::Compact);
                                pauseButton->setIconOnly(true);
                                pauseButton->setDesignHeight(40);
                                pauseButton->setGlyphScale(150);
                                pauseButton->setToolTip(QStringLiteral("暂停下载"));
                                pauseButton->hide();
                                topRow->addWidget(pauseButton);
                                cancelAction = new QAction(QStringLiteral("取消下载"), rowWidget);
                                cancelAction->setToolTip(QStringLiteral("取消下载"));
                                cancelButton = new ActionButton(
                                    cancelAction, QStringLiteral("x"), Theme::dp(46),
                                    rowWidget, ActionButton::Appearance::Danger,
                                    ActionButton::Density::Compact);
                                cancelButton->setIconOnly(true);
                                cancelButton->setDesignHeight(40);
                                cancelButton->setGlyphScale(150);
                                cancelButton->setToolTip(QStringLiteral(
                                    "取消下载（已下的部分保留，下次断点续传）"));
                                cancelButton->hide();
                                topRow->addWidget(cancelButton);
                             }
                             rowLayout->addLayout(topRow);
                             // 速度/画质短备注直接显示在行上（SPEC：
                             // 每名带短备注，如“约156MB，超轻，速度
                             // 最快，画质最差”），不只藏在悬浮提示里，
                             // 选哪个下不用逐个悬停看。
                             if (!remark.isEmpty()) {
                                 auto *remarkLabel = new QLabel(remark, rowWidget);
                                 // 备注压成一行（长备注省略号，全文在
                                 // 悬浮提示）：19 行首屏全见靠行高压缩，
                                 // VideoMaMa 长备注换 3 行会把末行挤出。
                                 PageShared::styleHintLabel(remarkLabel);
                                 // styleHintLabel 会开换行，必须在它之后关。
                                 remarkLabel->setWordWrap(false);
                                 remarkLabel->setFixedHeight(Theme::dp(16));
                                 remarkLabel->setToolTip(rowTip);
                                 rowLayout->addWidget(remarkLabel);
                             }
                             auto *bar = new TaskProgress(rowWidget);
                             bar->setFont(Theme::font(Theme::auxiliaryFontPixels()));
                             bar->setFixedHeight(Theme::dp(14));
                             bar->setProgress(installed ? 100 : 0, 100);
                             bar->setToolTip(rowTip);
                             auto *progressLabel = new QLabel(
                                 installed
                                     ? QStringLiteral("100% · 已安装") +
                                          (sizeMb > 0
                                              ? QStringLiteral(" · %1").arg(
                                                    formatSizeBytes(sizeMb * 1000000.0))
                                              : QString())
                                     : waitingText(sizeMb),
                                 rowWidget);
                             PageShared::styleHintLabel(progressLabel);
                             progressLabel->setWordWrap(false);
                             progressLabel->setToolTip(rowTip);
                             // 进度条和进度字同一行：一行省约 16px，
                             // 7 行的卡省 112px，19 行首屏全见。
                             auto *progressRow = new QHBoxLayout();
                             progressRow->setContentsMargins(0, 0, 0, 0);
                             progressRow->setSpacing(8);
                             progressRow->addWidget(bar, 1);
                             progressRow->addWidget(progressLabel);
                             rowLayout->addLayout(progressRow);
                             ModelRow row;
                             row.id = modelId;
                             row.module = module;
                             row.file = file;
                             row.sizeMb = sizeMb;
                             row.nameLabel = nameLabel;
                             row.bar = bar;
                             row.progressLabel = progressLabel;
                             row.downloadButton = downloadButton;
                             row.downloadAction = downloadAction;
                             row.pauseButton = pauseButton;
                             row.pauseAction = pauseAction;
                             row.cancelButton = cancelButton;
                             row.cancelAction = cancelAction;
                             row.installedBadge = badge;
                             row.installed = installed;
                             row.gated = gated;
                             row.hasUrl = hasUrl;
                             rows->insert(modelId, row);
                             if (downloadButton) {
                                // 每行自己的下载按钮：点一下就下。下载中它
                                // 藏起来，换成暂停+取消两个小图标（见下面）。
                                // 关了弹窗下载还在后台跑：下载在桥进程里，不在界面里。
                                QObject::connect(downloadButton, &ActionButton::clicked, body,
                                                  [bridge, rows, status, modelId, startReqs,
                                                   setRowDownloading] {
                                                      auto it = rows->find(modelId);
                                                      if (it == rows->end()) {
                                                          return;
                                                      }
                                                      if (it->installed) {
                                                          status->setText(
                                                              QStringLiteral("这个模型已经装好了，不用重下。"));
                                                          return;
                                                      }
                                                      QJsonObject params;
                                                      params[QStringLiteral("window")] =
                                                          QStringLiteral("模型管理");
                                                      params[QStringLiteral("model_id")] = modelId;
                                                      const int req = bridge->sendQueryRequest(
                                                          QStringLiteral("downloadModel"), params);
                                                      if (req == -1) {
                                                          status->setText(
                                                              QStringLiteral("下载没发出去：桥没起来，等一下再点。"));
                                                          return;
                                                      }
                                                      startReqs->insert(req, modelId);
                                                      setRowDownloading(modelId, true);
                                                      status->setText(
                                                          QStringLiteral("开始下载：%1").arg(modelId));
                                                  });
                             }
                             if (pauseButton) {
                                // 暂停/继续同一个按钮：下载中点它暂停
                                // （桥 pauseDownload，真停传输、.part 保留），
                                // 暂停中点它继续（downloadModel，桥对暂停
                                // 任务是 resume，断点续传）。
                                QObject::connect(pauseButton, &ActionButton::clicked, body,
                                                  [bridge, rows, status, modelId, pauseReqs,
                                                   resumeReqs] {
                                                      auto it = rows->find(modelId);
                                                      if (it == rows->end()) {
                                                          return;
                                                      }
                                                      QJsonObject params;
                                                      params[QStringLiteral("window")] =
                                                          QStringLiteral("模型管理");
                                                      params[QStringLiteral("model_id")] = modelId;
                                                      if (it->paused) {
                                                          const int req = bridge->sendQueryRequest(
                                                              QStringLiteral("downloadModel"), params);
                                                          if (req == -1) {
                                                              status->setText(QStringLiteral(
                                                                  "继续没发出去：桥没起来，等一下再点。"));
                                                              return;
                                                          }
                                                          resumeReqs->insert(req, modelId);
                                                          status->setText(
                                                              QStringLiteral("正在继续下载…"));
                                                      } else {
                                                          const int req = bridge->sendQueryRequest(
                                                              QStringLiteral("pauseDownload"), params);
                                                          if (req == -1) {
                                                              status->setText(QStringLiteral(
                                                                  "暂停没发出去：桥没起来，等一下再点。"));
                                                              return;
                                                          }
                                                          pauseReqs->insert(req, modelId);
                                                          status->setText(
                                                              QStringLiteral("正在暂停下载…"));
                                                      }
                                                  });
                             }
                             if (cancelButton) {
                                // 取消只取消这一行：已下部分保留，
                                // 下次点“下载”断点续传，按钮变回“下载”。
                                QObject::connect(cancelButton, &ActionButton::clicked, body,
                                                  [bridge, rows, status, modelId, cancelReqs,
                                                   cancelWasPaused, resetRowToWaiting,
                                                   pauseReqs, resumeReqs] {
                                                      auto it = rows->find(modelId);
                                                      if (it == rows->end()) {
                                                          return;
                                                      }
                                                      QJsonObject params;
                                                      params[QStringLiteral("window")] =
                                                          QStringLiteral("模型管理");
                                                      params[QStringLiteral("model_id")] = modelId;
                                                      const int req = bridge->sendQueryRequest(
                                                          QStringLiteral("cancelDownload"), params);
                                                      if (req == -1) {
                                                          status->setText(QStringLiteral(
                                                              "取消不下来：桥正忙，等一下再点。"));
                                                          return;
                                                      }
                                                      cancelReqs->insert(req, modelId);
                                                      cancelWasPaused->insert(modelId, it->paused);
                                                      // 第三轮：先点的暂停/继续回包
                                                      // 还没到就点了取消——那条回包
                                                      // 到时会把行改回暂停/下载中，
                                                      // 和桥里已取消对不上。作废它。
                                                      for (auto pit = pauseReqs->begin();
                                                           pit != pauseReqs->end();) {
                                                          pit = pit.value() == modelId
                                                              ? pauseReqs->erase(pit) : ++pit;
                                                      }
                                                      for (auto rit = resumeReqs->begin();
                                                           rit != resumeReqs->end();) {
                                                          rit = rit.value() == modelId
                                                              ? resumeReqs->erase(rit) : ++rit;
                                                      }
                                                      resetRowToWaiting(modelId);
                                                      status->setText(
                                                          QStringLiteral("正在取消下载…"));
                                                  });
                             }
                            // 模型行放进自己家族的小组里：小组第一次出现时建，
                             // 组标题一行（家族名 + “同组选一个就行”），
                             // 下面是该组的模型行；小组之间留空，别挤在一起。
                             // 小组是视觉上的子分组，不是再套一层大卡片。
                             QVBoxLayout *groupBody = groupBodies.value(family, nullptr);
                             if (!groupBody) {
                                 // 不同家族之间加分割线（CC 2026-12-11 14:55）：
                                 // 同一张卡里已经有别的小组时，先放一条模板
                                 // Separator 细线（设置页同款强度 0.4，别太亮）
                                 // 再放新小组；同一家族内部的不同尺寸/版本
                                 // 之间不用分割线。
                                 auto *cardLayout = cardFor(module);
                                 if (cardsWithGroup.contains(cardLayout)) {
                                     auto *divider = new Separator(
                                         Qt::Horizontal, cardLayout->parentWidget());
                                     divider->setStrength(0.4);
                                     cardLayout->addWidget(divider);
                                 }
                                 cardsWithGroup.insert(cardLayout);
                                 auto *groupWidget = new QWidget;
                                 auto *groupLayout = new QVBoxLayout(groupWidget);
                                 groupLayout->setContentsMargins(0, 2, 0, 0);
                                 groupLayout->setSpacing(1);
                                 auto *header = new QLabel(
                                     QStringLiteral("%1 · 同组选一个就行")
                                         .arg(familyTitle(family)),
                                     groupWidget);
                                 header->setFont(Theme::font(Theme::auxiliaryFontPixels(), QFont::DemiBold));
                                 // CorridorKey 绿/蓝同组无分隔线：
                                 // 不是版本二选一，是按幕布颜色选一个。
                                 header->setToolTip(
                                     family == QStringLiteral("corridorkey")
                                         ? QStringLiteral(
                                               "绿幕下绿幕模型、蓝幕下蓝幕"
                                               "模型，按幕布颜色选一个就行，"
                                               "不用两个都下。")
                                         : familyTip());
                                 groupLayout->addWidget(header);
                                 groupBody = new QVBoxLayout;
                                 groupBody->setContentsMargins(0, 0, 0, 0);
                                 groupBody->setSpacing(1);
                                 groupLayout->addLayout(groupBody);
                                 groupBodies.insert(family, groupBody);
                                 cardLayout->addWidget(groupWidget);
                             }
                             groupBody->addWidget(rowWidget);
                         }
                         status->setText(QStringLiteral("共 %1 个模型。同组选一个下载就行，"
                                                        "不用全下；点每行自己的“下载”就下，"
                                                        "可以同时下多个；关了窗口下载还在后台跑。")
                                             .arg(models.size()));
                         // 行建好了，问一次进行中的下载状态：重开弹窗时
                         // 把后台还在下的进度补回来（见上面 dlReqId 分支）。
                         *dlReqId = bridge->sendQueryRequest(QStringLiteral("getDownloadStatus"), {});
                         // 缓存先画时下载状态也先用缓存补上，
                         // 查询回来了 dlReqId 分支再补一次新的。
                         if (*shownFromCache && bridge->hasCachedDownloadStatus()) {
                             (*applyDownloadStatus)(bridge->cachedDownloadStatus());
                         }
    };

    // 底部只剩“导出日志”一个按钮（CC 2026-12-11）：单独的“取消”
    // 删了（每行下载时有自己的暂停/取消小图标），“关闭”右上角已有
    // ×，底部这个也删了。导出日志是 CC 2026-12-10 定过的“每个窗口
    // 都要有导出日志按钮”。
    // 提示文字单独占一行（完整显示，不裁切、不被卡片压住），
    // 按钮单独放下一行右对齐。
    layout->addWidget(status);
    auto *bottomRow = new QHBoxLayout();
    bottomRow->addStretch(1);
    auto *exportLogButton = PageShared::makeButton(
        nullptr, QStringLiteral("导出日志"),
        QStringLiteral("导出这个窗口的出错日志（只导错的，成功的日志不导）。\n"
                       "这个窗口一条出错日志都没有时，会提示“这个窗口没有出错日志”，\n"
                       "不会导出空文件。文件名是“窗口名_错误日志_日期时间.log”。"),
        true, body);
    QObject::connect(exportLogButton, &ActionButton::clicked, body,
                     [body, status] {
                         PageShared::exportLogFor(QStringLiteral("model"), body, status);
                     });
    bottomRow->addWidget(exportLogButton);
    layout->addLayout(bottomRow);
    {
        // 先用缓存画列表（有的话）：长任务跑着打开模型管理也能
        // 立刻看列表和下载状态；然后发并发查询刷新（短查询不被
        // 长任务挡，见 MatteboxBridgeClient::sendQueryRequest）。
        if (bridge->hasCachedModelStatus()) {
            *shownFromCache = true;
            (*applyModelStatus)(bridge->cachedModelStatus());
            status->setText(QStringLiteral(
                "先显示上次读到的列表，正在刷新…任务跑着也能看，下载状态照常更新。"));
        }
        QJsonObject params;
        params[QStringLiteral("window")] = QStringLiteral("模型管理");
        *reqId = bridge->sendQueryRequest(QStringLiteral("getModelStatus"), params);
        if (*reqId == -1 && !*shownFromCache) {
            status->setText(QStringLiteral("模型列表没读到：桥没起来，等一下关了窗口重开再试。"));
        }
    }
    return body;
}

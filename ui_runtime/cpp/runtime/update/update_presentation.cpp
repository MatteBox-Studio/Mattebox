#include "update_presentation.h"
#include <QtMath>
#include <cmath>
#include <QRegularExpression>
namespace UpdateProtocol {
namespace {
QString text(const char16_t *value) { return QString::fromUtf16(value); }
QString remaining(double seconds) {
    const qint64 value = qRound64(std::ceil(qMax(0.0, seconds)));
    if (value <= 0) return {};
    if (value >= 3600) return QString::number(value / 3600) + text(u"\u5c0f\u65f6") + QString::number(value / 60 % 60) + text(u"\u5206");
    if (value >= 60) return QString::number(value / 60) + text(u"\u5206") + QString::number(value % 60) + text(u"\u79d2");
    return QString::number(value) + text(u"\u79d2");
}
}
QString maintenanceMessage(bool detailed) {
    return detailed ? text(u"\u5f00\u53d1\u8005\u6b63\u5728\u8c03\u8bd5\uff0c\u8bf7\u7a0d\u540e\u518d\u8bd5") : text(u"\u5f00\u53d1\u8005\u6b63\u5728\u8c03\u8bd5");
}
QString updateErrorMessage(const QString &detail){
    if(detail.isEmpty())return {};
    const auto value=detail.toLower();
    if(value.contains("signature")||value.contains("identity")||value.contains("payload")||value.contains("inventory"))
        return text(u"\u79bb\u7ebf\u5305\u6821\u9a8c\u672a\u901a\u8fc7\uff0c\u8bf7\u91cd\u65b0\u5bfc\u51fa\u5b8c\u6574\u79bb\u7ebf\u5305\u3002");
    if(value.contains("space"))return text(u"\u78c1\u76d8\u7a7a\u95f4\u4e0d\u8db3\uff0c\u8bf7\u817e\u51fa\u7a7a\u95f4\u540e\u91cd\u8bd5\u3002");
    if(value.contains("not an update"))return text(u"\u79bb\u7ebf\u5305\u4e0e\u5f53\u524d\u7248\u672c\u76f8\u540c\u6216\u66f4\u65e7\uff0c\u65e0\u9700\u66f4\u65b0\u3002");
    static const QRegularExpression english("\\b[A-Za-z]{2,}(?:[ \\t]+[A-Za-z]{2,})+\\b");
    static const QRegularExpression chinese("[\\x{3400}-\\x{9fff}]");
    if(chinese.match(detail).hasMatch()&&!english.match(detail).hasMatch())return detail;
    return text(u"\u66f4\u65b0\u672a\u5b8c\u6210\uff0c\u8bf7\u91cd\u8bd5\uff1b\u5982\u679c\u4ecd\u5931\u8d25\uff0c\u8bf7\u91cd\u65b0\u83b7\u53d6\u79bb\u7ebf\u5305\u3002");
}
QString formatUpdateBytes(double bytes) {
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    bytes = qMax(0.0, bytes); int unit = 0;
    while (bytes >= 1024 && unit < 4) { bytes /= 1024; ++unit; }
    return QString::number(bytes, 'f', unit == 0 ? 0 : bytes >= 100 ? 0 : bytes >= 10 ? 1 : 2) + ' ' + units[unit];
}
UpdatePresentation presentUpdate(const UpdateSnapshot &value) {
    using State = UpdateSnapshot::State; using Command = UpdatePresentation::Command;
    UpdatePresentation result;
    if (value.state == State::Disabled) {
        result.buttonVisible = true;
        result.buttonEnabled = true;
        result.command = Command::Check;
        result.buttonText = text(u"\u68c0\u67e5\u66f4\u65b0");
        result.statusText = value.error.isEmpty() ? text(u"\u66f4\u65b0\u670d\u52a1\u672a\u914d\u7f6e") : updateErrorMessage(value.error);
        return result;
    }
    const auto state = value.state;
    // A release payload is actionable only in a state that owns verified
    // discovery/download evidence. Idle/failed restoration must never revive
    // an old navigation NoticeTip merely because a stale payload survived.
    const bool newer = value.release.updateAvailable &&
        (state==State::Available||state==State::Paused||state==State::Downloading||
         state==State::Verifying||state==State::Checking||state==State::Refreshing);
    const bool downloading = !value.restoringCachedState
        && (state == State::Downloading || state == State::Verifying);
    const bool ready = state == State::Ready;
    const bool checkFailed = value.checkFailed || value.networkFailed;
    result.buttonVisible = true;
    result.buttonEnabled = (!value.busy || state == State::Downloading) && state != State::Verifying;
    if(state==State::Checking&&!value.manualCheckActive)result.buttonEnabled=true;
    result.attention = state != State::Maintenance && (newer || downloading || ready);
    result.actionActivity=value.busy||value.manualCheckActive;
    result.navigationActivity=result.attention&&downloading;
    result.noticeEligible=result.attention&&!downloading&&!ready;
    result.error = checkFailed || state == State::Failed;
    result.progressVisible = result.attention && (downloading || (newer && value.release.asset.size > 0));
    if (ready && !value.error.isEmpty()) result.statusText = updateErrorMessage(value.error);
    else if (state == State::Maintenance) result.statusText = maintenanceMessage();
    else if (state == State::Refreshing) result.statusText = value.offline
        ? text(u"\u6b63\u5728\u6821\u9a8c\u79bb\u7ebf\u66f4\u65b0\u5305")
        : text(u"\u6b63\u5728\u786e\u8ba4\u7ebf\u4e0a\u66f4\u65b0\u5305");
    else if (ready) result.statusText = text(u"\u5df2\u4e0b\u8f7d");
    else if (state == State::Checking && value.manualCheckActive) result.statusText = text(u"\u6b63\u5728\u68c0\u67e5");
    else if ((state == State::Available || state == State::Paused || downloading || state == State::Checking) && newer) {
        auto version = value.release.latestVersion;
        if (!version.startsWith('v', Qt::CaseInsensitive)) version.prepend('v');
        result.statusText = text(u"\u53d1\u73b0\u65b0\u7248 ") + version;
        if (value.release.asset.size > 0) result.statusText += ' ' + formatUpdateBytes(value.release.asset.size);
        if (value.release.asset.kind == AssetKind::Full && value.fullPasswordChanged)
            result.statusText += text(u"\uff08\u5df2\u68c0\u6d4b\u5230\u5b8c\u6574\u5305\u5bc6\u7801\u66f4\u6362\uff0c\u8bf7\u63d0\u524d\u51c6\u5907\u597d\u65b0\u5bc6\u7801\u3002\uff09");
        result.previewVisible = !value.release.notes.trimmed().isEmpty();
    } else if (state == State::Checking) {
        if (!value.release.latestVersion.isEmpty()) result.statusText = text(u"\u5df2\u662f\u6700\u65b0\u7248");
    } else if (state == State::Current) result.statusText = text(u"\u5df2\u662f\u6700\u65b0\u7248");
    else if (value.networkFailed) result.statusText = text(u"\u68c0\u67e5\u5931\u8d25\uff0c\u6ca1\u6709\u7f51\u7edc\u5662\uff5e");
    else if (checkFailed) result.statusText = text(u"\u68c0\u67e5\u5931\u8d25");
    else if (state == State::Failed) result.statusText = value.error.isEmpty() ? text(u"\u66f4\u65b0\u5931\u8d25") : updateErrorMessage(value.error);

    result.command = Command::Check;
    if (state == State::Maintenance) result.buttonText = text(u"\u91cd\u65b0\u68c0\u67e5");
    else if (state == State::Refreshing) result.buttonText = text(u"\u68c0\u67e5\u4e2d");
    else if (ready) { result.buttonText = text(u"\u91cd\u542f\u8f6f\u4ef6\u66f4\u65b0"); result.command = Command::Restart; }
    else if (state == State::Downloading) { result.buttonText = text(u"\u505c\u6b62\u4e0b\u8f7d"); result.command = Command::Stop; }
    else if (state == State::Verifying) result.buttonText = text(u"\u6821\u9a8c\u4e2d");
    else if (state == State::Preparing) result.buttonText = text(u"\u51c6\u5907\u66f4\u65b0\u4e2d");
    else if (state == State::Checking && value.manualCheckActive) result.buttonText = text(u"\u68c0\u67e5\u4e2d");
    else if (checkFailed || state == State::Failed || state == State::Current || (state == State::Checking && !value.release.latestVersion.isEmpty()))
        result.buttonText = text(u"\u91cd\u65b0\u68c0\u67e5");
    else if (!newer && value.release.latestVersion.isEmpty()) result.buttonText = text(u"\u68c0\u67e5\u66f4\u65b0");
    else { result.buttonText = text(u"\u4e0b\u8f7d\u66f4\u65b0"); result.command = Command::Download; }
    if (result.progressVisible) {
        const auto total = value.release.asset.size;
        QString prefix = state == State::Verifying ? text(u"\u6b63\u5728\u6821\u9a8c") :
            (!downloading ? text(u"\u5df2\u505c\u6b62") : formatUpdateBytes(value.bytesPerSecond) + "/s");
        const auto separator = QStringLiteral("  |  ");
        result.detailText = prefix + separator + formatUpdateBytes(value.received) + '/'
            + (total > 0 ? formatUpdateBytes(total) : text(u"\u672a\u77e5"));
        if (state == State::Downloading && value.bytesPerSecond > 0) {
            const auto eta = remaining((total - value.received) / value.bytesPerSecond);
            if (!eta.isEmpty()) result.detailText += separator + text(u"\u5269\u4f59 ") + eta;
        }
    }
    return result;
}
}

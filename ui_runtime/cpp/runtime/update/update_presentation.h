#pragma once
#include "update_controller.h"
namespace UpdateProtocol {
struct UpdatePresentation {
    enum class Command { None, Check, Download, Stop, Restart };
    Command command = Command::None;
    QString buttonText, statusText, detailText;
    bool buttonVisible = false, buttonEnabled = false, previewVisible = false;
    bool progressVisible = false, attention = false, error = false;
    bool actionActivity=false,navigationActivity=false,noticeEligible=false;
};
UpdatePresentation presentUpdate(const UpdateSnapshot &snapshot);
QString formatUpdateBytes(double bytes);
QString maintenanceMessage(bool detailed = false);
QString updateErrorMessage(const QString &detail);
}

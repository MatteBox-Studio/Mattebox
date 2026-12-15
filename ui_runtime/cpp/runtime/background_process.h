#pragma once
#include <QList>
class QProcess;
namespace BackgroundProcess {
struct HelperIdentity {qint64 pid=0;quint64 created=0;};
// Silent helper admission, not the public application/terminal launch route.
void prepare(QProcess &process);
// Stop an owned helper and release its kill-on-close job before QProcess dies.
void retire(QProcess &process,int waitMs=5000);
// Native shell extensions share Explorer's address-compatibility contract.
bool prepareShellExtensions(QProcess &process,bool releaseLaunchedApplications=false);
// Visible native picker in a disposable, parent-owned process.
bool prepareNativeDialog(QProcess &process);
// Live helpers hosted by this product image. External tools are excluded.
QList<qint64> productHelperProcessIds();
QList<HelperIdentity> productHelperIdentities();
bool productHelperIdentityLive(const HelperIdentity &identity);
}

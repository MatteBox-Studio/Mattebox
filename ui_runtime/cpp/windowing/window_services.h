#pragma once
#include <QObject>
#include <QHash>
class QWidget;
#include "window_hierarchy.h"
#include "imported/external_shadow_controller.h"

class WindowServices final : public QObject {
public:
    static WindowServices *instance();
    WindowHierarchy hierarchy;
    ExternalShadowController shadows;
private:
    explicit WindowServices(QObject *parent);
    bool eventFilter(QObject *,QEvent *) override;
    void requestDirtySubmission(QWidget *);
    // One small state entry/destruction subscription per live Qt top-level.
    // No per-control observers, pixels, timer, worker or hidden widget cache.
    struct DirtySubmission {bool queued=false,dispatching=false;};
    QHash<QWidget *,DirtySubmission> m_dirtySubmissions;
};

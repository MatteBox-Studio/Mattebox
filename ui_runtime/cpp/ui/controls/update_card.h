#pragma once
#include "surface.h"
class QLabel;
class ElidedLabel;
class QAction;
class TaskProgress;
class ActionButton;
namespace UpdateProtocol { class UpdateController; }
class UpdateCard final : public Surface {
    Q_OBJECT
public:
    explicit UpdateCard(QWidget *parent = nullptr, UpdateProtocol::UpdateController *controller = nullptr);
private:
    void refresh();
    UpdateProtocol::UpdateController *m_controller;
    QLabel *m_version, *m_status;
    ElidedLabel *m_detail;
    QAction *m_action, *m_rollback, *m_preview;
    ActionButton *m_actionButton, *m_previewButton;
    TaskProgress *m_progress;
};

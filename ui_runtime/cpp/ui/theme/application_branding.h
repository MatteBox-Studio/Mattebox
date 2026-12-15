#pragma once
#include <QIcon>
class QWidget;
namespace ApplicationBranding {
QIcon icon();
void initialize();
void setDesktopIdentity(bool source);
void watchWindow(QWidget *);
}

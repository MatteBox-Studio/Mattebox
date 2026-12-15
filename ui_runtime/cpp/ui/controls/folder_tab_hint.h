#pragma once
#include "runtime/browser_hints.h"
#include <QRect>
#include <functional>
class QAbstractItemView;
class QModelIndex;
namespace FolderTabHint {
void install(QAbstractItemView *,BrowserHints::Kind,std::function<QRect(const QModelIndex &)> targetGeometry={});
}

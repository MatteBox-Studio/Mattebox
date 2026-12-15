#pragma once
#include <QImage>
#include <QString>
#include <QVariantMap>

// Header-only metadata; called only in the disposable helper.
QSize fileExrImageSize(const QString &path);

// Called only inside the existing disposable file-shell helper.
QImage fileExrThumbnail(const QString &path,int side,QVariantMap *diagnostics=nullptr);

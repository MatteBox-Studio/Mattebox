#pragma once
#include <QByteArray>
#include <QString>

// The receipt is owned by one file-operation transaction, not the view.
namespace FileTrash {
struct Receipt {
    QString original,path;
    QByteArray nativeItem;
    bool restorable()const{return !path.isEmpty()||!nativeItem.isEmpty();}
};
QString move(const QString &source,Receipt &receipt);
QString restore(const Receipt &receipt);
}

#pragma once
#include <QString>
#include <QStringList>
#include <system_error>

namespace FileMutation {
enum class Action { Rename, Copy, Move, Remove, Trash, Restore, Create, Archive };
enum class Reason { Unknown, Busy, Denied, Missing, Exists, InvalidPath, NoSpace, ReadOnly };
struct Failure { Reason reason=Reason::Unknown; int nativeCode=0; QStringList occupants; };
// No replacement and no mutation fallback on a sharing/permission failure.
std::error_code rename(const QString &before,const QString &after);
Failure inspect(Action,const QString &path,const std::error_code &error={});
QString describe(Action,const QString &path,const std::error_code &error={},const QString &context={},Failure *classified=nullptr);
}

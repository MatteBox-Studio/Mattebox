#pragma once
#include <QDateTime>

namespace UpdateProtocol {
int millisecondsUntilNextUpdateHour(const QDateTime &now);
}

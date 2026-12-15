#pragma once
#include <QVariantMap>
#include <memory>
#include <atomic>
#include <functional>
class QObject;
class QThreadPool;

namespace FilePathRequest {
// Transport safety bound, not a three-second UI access verdict.
constexpr int HelperTimeoutMs=120000;
using Cancellation=std::shared_ptr<std::atomic_bool>;
using Work=std::function<QVariantMap(const Cancellation &)>;
using Receipt=std::function<void(QVariantMap)>;
// Slow probes remain asynchronous. Owner death/cancellation retires receipts.
Cancellation start(QThreadPool *,QObject *owner,Work,Receipt,std::function<void()> retired={});
}

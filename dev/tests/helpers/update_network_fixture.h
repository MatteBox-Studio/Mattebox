#pragma once
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QNetworkProxy>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>

namespace UpdateFixture {
struct Response {
    int status = 200;
    QByteArray body, range;
    QNetworkReply::NetworkError error = QNetworkReply::NoError;
    bool hold = false;
    std::function<void()> afterRead;
    QUrl redirect;
    int readyDelayMs = 0;
    qint64 heldBytes = 5;
    QList<QPair<QByteArray,QByteArray>> headers;
};
struct Script {
    QList<Response> responses;
    QList<QNetworkRequest> requests;
    QList<QNetworkProxy> proxies;
    std::atomic_int managers{0}, replies{0};
};
class Reply final : public QNetworkReply {
    Response m_response;
    qint64 m_pos = 0;
    std::shared_ptr<Script> m_script;
public:
    Reply(QNetworkRequest request, Response response, std::shared_ptr<Script> script, QObject *parent)
        : QNetworkReply(parent), m_response(std::move(response)), m_script(std::move(script)) {
        ++m_script->replies;
        setRequest(request); setUrl(request.url());
        if (m_response.status) setAttribute(QNetworkRequest::HttpStatusCodeAttribute, m_response.status);
        if (!m_response.range.isEmpty()) setRawHeader("Content-Range", m_response.range);
        for(const auto &header:m_response.headers)setRawHeader(header.first,header.second);
        if (!m_response.redirect.isEmpty()) setAttribute(QNetworkRequest::RedirectionTargetAttribute, m_response.redirect);
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        const auto deliver=[this] {
            emit metaDataChanged(); emit readyRead();
            if (!m_response.hold) {
                if (m_response.error != NoError) setError(m_response.error, "simulated failure");
                setFinished(true); emit finished();
            }
        };
        if(m_response.readyDelayMs>0)QTimer::singleShot(m_response.readyDelayMs,this,deliver);
        else QMetaObject::invokeMethod(this,deliver,Qt::QueuedConnection);
    }
    ~Reply() override { --m_script->replies; }
    qint64 bytesAvailable() const override {
        return qMax<qint64>(0, (m_response.hold ? qMin<qint64>(m_response.heldBytes, m_response.body.size()) : m_response.body.size()) - m_pos);
    }
    bool isSequential() const override { return true; }
    void abort() override {
        if (isFinished()) return;
        setError(OperationCanceledError, "Cancelled"); setFinished(true); emit finished();
    }
protected:
    qint64 readData(char *data, qint64 maximum) override {
        const auto count = qMin(maximum, bytesAvailable());
        if (count <= 0) return -1;
        memcpy(data, m_response.body.constData() + m_pos, size_t(count)); m_pos += count;
        if (m_response.afterRead) { auto callback = std::move(m_response.afterRead); callback(); }
        return count;
    }
};
class Network final : public QNetworkAccessManager {
    std::shared_ptr<Script> m_script;
public:
    explicit Network(std::shared_ptr<Script> script) : m_script(std::move(script)) { ++m_script->managers; }
    ~Network() override { --m_script->managers; }
protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override {
        m_script->requests.append(request);
        m_script->proxies.append(proxy());
        Response response;
        if (m_script->responses.isEmpty()) { response.status = 0; response.error = QNetworkReply::HostNotFoundError; }
        else response = m_script->responses.takeFirst();
        return new Reply(request, std::move(response), m_script, this);
    }
};
}

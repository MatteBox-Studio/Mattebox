#pragma once
#include <QNetworkProxy>
#include <QObject>
#include <QSettings>

namespace ProxySettings {
class Notifier final : public QObject {
    Q_OBJECT
signals:
    void changed();
};
Notifier *notifier();
struct Configuration {
    QString protocol = "socks5";
    QString address = "127.0.0.1";
    quint16 port = 1080;
    bool operator==(const Configuration &other) const {
        return protocol==other.protocol && address==other.address && port==other.port;
    }
};
struct Entry {
    Configuration configuration;
    bool enabled = true;
    bool operator==(const Entry &other) const { return enabled==other.enabled && configuration==other.configuration; }
};
struct Settings {
    bool enabled = true;
    QList<Entry> entries{{}};
    bool operator==(const Settings &other) const { return enabled==other.enabled && entries==other.entries; }
};
enum class SaveResult { Unchanged, Saved, Invalid, Failed };
Configuration read(QSettings &settings);
SaveResult save(QSettings &settings, const Configuration &configuration);
Settings readSettings(QSettings &settings);
SaveResult saveSettings(QSettings &settings, const Settings &value);
QList<QNetworkProxy> routes();
QNetworkProxy route();
}

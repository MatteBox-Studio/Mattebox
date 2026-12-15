#include "proxy_settings.h"
#include "runtime_paths.h"
#include <QHostAddress>

namespace ProxySettings {
Notifier *notifier(){static Notifier owner;return &owner;}
namespace {
bool valid(const Configuration &value) {
    QHostAddress address;
    return (value.protocol=="http" || value.protocol=="socks5") && value.port>0 &&
        address.setAddress(value.address) && !address.isNull() &&
        address!=QHostAddress::Any && address!=QHostAddress::AnyIPv4 && address!=QHostAddress::AnyIPv6;
}
}
Configuration read(QSettings &settings) {
    if(settings.contains("network/proxyRoutes"))return readSettings(settings).entries.value(0).configuration;
    const auto values=settings.value("network/proxy").toMap();
    if(values.isEmpty())return {};
    bool ok=false;const int port=values.value("port").toInt(&ok);
    Configuration value{values.value("protocol").toString(),values.value("address").toString(),
        quint16(ok && port>0 && port<=65535?port:0)};
    // A corrupt stored route must never silently select a different route.
    return value;
}
SaveResult save(QSettings &settings,const Configuration &value) {
    if(settings.contains("network/proxyRoutes")){
        auto current=readSettings(settings);if(current.entries.isEmpty())current.entries.append(Entry{});
        current.entries[0].configuration=value;return saveSettings(settings,current);
    }
    if(!valid(value))return SaveResult::Invalid;
    if(read(settings)==value)return SaveResult::Unchanged;
    const auto previous=settings.value("network/proxy");
    settings.setValue("network/proxy",QVariantMap{{"protocol",value.protocol},
        {"address",value.address},{"port",value.port}});
    settings.sync();
    if(settings.status()==QSettings::NoError){emit notifier()->changed();return SaveResult::Saved;}
    if(previous.isValid())settings.setValue("network/proxy",previous);
    else settings.remove("network/proxy");
    return SaveResult::Failed;
}
Settings readSettings(QSettings &settings) {
    if(!settings.contains("network/proxyRoutes"))return {true,{{read(settings),true}}};
    const auto stored=settings.value("network/proxyRoutes").toMap();
    Settings result;result.enabled=stored.value("enabled",true).toBool();result.entries.clear();
    const auto entries=stored.value("entries").toList();
    if(entries.size()>32)return result;
    for(const auto &item:entries){
        const auto row=item.toMap();bool ok=false;const int port=row.value("port").toInt(&ok);
        result.entries.append({{row.value("protocol").toString(),row.value("address").toString(),
            quint16(ok&&port>0&&port<=65535?port:0)},row.value("enabled",true).toBool()});
    }
    return result;
}
SaveResult saveSettings(QSettings &settings,const Settings &value) {
    if(value.entries.isEmpty()||value.entries.size()>32)return SaveResult::Invalid;
    for(const auto &entry:value.entries)if(!valid(entry.configuration))return SaveResult::Invalid;
    if(readSettings(settings)==value)return SaveResult::Unchanged;
    QVariantList rows;for(const auto &entry:value.entries)rows.append(QVariantMap{
        {"enabled",entry.enabled},{"protocol",entry.configuration.protocol},
        {"address",entry.configuration.address},{"port",entry.configuration.port}});
    const auto previous=settings.value("network/proxyRoutes");
    settings.setValue("network/proxyRoutes",QVariantMap{{"enabled",value.enabled},{"entries",rows}});
    settings.sync();
    if(settings.status()==QSettings::NoError){emit notifier()->changed();return SaveResult::Saved;}
    if(previous.isValid())settings.setValue("network/proxyRoutes",previous);else settings.remove("network/proxyRoutes");
    return SaveResult::Failed;
}
QList<QNetworkProxy> routes() {
    auto settings=RuntimePaths::settings();const auto value=readSettings(settings);
    if(!value.enabled)return {QNetworkProxy(QNetworkProxy::NoProxy)};
    QList<QNetworkProxy> result;
    for(const auto &entry:value.entries)if(entry.enabled&&valid(entry.configuration)){
        const auto &v=entry.configuration;
        result.append(QNetworkProxy(v.protocol=="http"?QNetworkProxy::HttpProxy:QNetworkProxy::Socks5Proxy,v.address,v.port));
    }
    return result;
}
QNetworkProxy route() {
    return routes().value(0,QNetworkProxy(QNetworkProxy::NoProxy));
}
}

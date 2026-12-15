#include "browser_hints.h"
#include "runtime_paths.h"
#include <QCoreApplication>
#include <QPointer>
#include <QTimer>
namespace {const char *keyFor(BrowserHints::Kind kind){switch(kind){case BrowserHints::Kind::ViewTabs:return "fileBrowser/viewTabHintCompleted";case BrowserHints::Kind::MenuTabs:return "fileBrowser/menuTabHintCompleted";case BrowserHints::Kind::StarSearch:return "fileBrowser/starSearchHintCompleted";case BrowserHints::Kind::Preview:return "fileBrowser/previewHintCompleted";default:return "fileBrowser/toolbarHintCompleted";}}}
BrowserHints *BrowserHints::instance(){static QPointer<BrowserHints> owner;if(!owner)owner=new BrowserHints(QCoreApplication::instance());return owner;}
BrowserHints::BrowserHints(QObject *parent,int delay):QObject(parent){
    if(completed(Kind::Toolbar)&&completed(Kind::ViewTabs)&&completed(Kind::MenuTabs)&&completed(Kind::StarSearch)&&completed(Kind::Preview))return;
    QTimer::singleShot(qMax(0,delay),this,[this]{m_ready=true;emit changed();});
}
bool BrowserHints::completed(Kind kind)const{return RuntimePaths::settings().value(keyFor(kind),false).toBool();}
bool BrowserHints::shouldShow(Kind kind)const{return (kind==Kind::MenuTabs||m_ready)&&!completed(kind);}
bool BrowserHints::complete(Kind kind){
    const auto key=keyFor(kind);
    auto settings=RuntimePaths::settings();if(!settings.value(key,false).toBool()){settings.setValue(key,true);settings.sync();if(settings.status()!=QSettings::NoError){settings.setValue(key,false);settings.sync();return false;}}
    emit changed();return true;
}

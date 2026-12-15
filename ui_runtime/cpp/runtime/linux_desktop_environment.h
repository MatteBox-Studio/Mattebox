#pragma once
#include <QStringList>

namespace LinuxDesktopEnvironment {
enum class Family { Unknown, Gnome, Xfce, Kde, Cinnamon, Mate };
struct Token { const char *name; Family family; };
inline const QList<Token> &tokens(){
    static const QList<Token> value{{"gnome",Family::Gnome},{"xfce",Family::Xfce},{"kde",Family::Kde},
        {"plasma",Family::Kde},{"cinnamon",Family::Cinnamon},{"mate",Family::Mate}};
    return value;
}
struct Facts {
    QStringList values;
    QString joined()const{return values.join(';').toLower();}
    bool supportsCustomChrome(QString extra)const{
        const auto desktop=joined();for(const auto &token:tokens())if(desktop.contains(QLatin1String(token.name)))return true;
        extra=extra.toLower();extra.replace(';',' ');extra.replace(',',' ');extra.replace('|',' ');
        for(const auto &token:extra.split(' ',Qt::SkipEmptyParts))if(desktop.contains(token))return true;
        return false;
    }
    Family family()const{
        // Prefer the first specific desktop token, rather than an incidental
        // compatibility token in a later desktop or session variable.
        for(const auto &value:values)for(const auto &part:value.toLower().split(':',Qt::SkipEmptyParts)){
            for(const auto &token:tokens())if(part.contains(QLatin1String(token.name)))return token.family;
        }
        return Family::Unknown;
    }
};
inline Facts current(){
    Facts facts;for(const char *name:{"XDG_CURRENT_DESKTOP","XDG_SESSION_DESKTOP","DESKTOP_SESSION","WINDOW_MANAGER"})facts.values.append(qEnvironmentVariable(name).toLower());
    return facts;
}
}

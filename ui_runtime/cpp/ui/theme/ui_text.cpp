#include "localized_text.h"
#include <QApplication>
#include <QTranslator>
#include <QRegularExpression>
#include <QDebug>

static void initializeTranslationResource(){Q_INIT_RESOURCE(chinese_translation);}

QString UiText::notification(const QString &source,const QString &fallback){
    const auto translated=text(source);
    static const QRegularExpression chinese(QStringLiteral("[\\x{3400}-\\x{9fff}]"));
    static const QRegularExpression prose(QStringLiteral("\\b[A-Za-z]{2,}(?:[ \\t]+[A-Za-z]{2,})+\\b"));
    static const QRegularExpression path(QStringLiteral("^(?:[A-Za-z]:[/\\\\]|[/\\\\])"));
    static const QRegularExpression embeddedPath(QStringLiteral("[A-Za-z]:[/\\\\]|[/\\\\]{2}"));
    bool localized=false;
    for(const auto &line:translated.split('\n')){
        const auto value=line.trimmed();if(value.isEmpty())continue;
        // Original file names and process identities are data, never translated.
        if(value.startsWith(QString::fromUtf16(u"\u8def\u5f84\uff1a"))||value.startsWith(QString::fromUtf16(u"\u76f8\u5173\u5360\u7528\u8fdb\u7a0b\uff1a"))||path.match(value).hasMatch()){localized=true;continue;}
        auto message=value;const auto pathStart=embeddedPath.match(message);if(pathStart.hasMatch())message.truncate(pathStart.capturedStart());
        if(!chinese.match(message).hasMatch()||prose.match(message).hasMatch()){
            qWarning().noquote()<<"Untranslated notification rejected:"<<source;
            return fallback;
        }
        localized=true;
    }
    if(localized)return translated;
    qWarning().noquote()<<"Untranslated notification rejected:"<<source;return fallback;
}

QString UiText::text(const QString &source) {
    if(source=="OK")return QString::fromUtf16(u"\u786e\u5b9a");
    if(source=="Cancel")return QString::fromUtf16(u"\u53d6\u6d88");
    static const struct {const char *source;const char16_t *translation;} entries[]={
        {"Open in new window",u"\u5728\u65b0\u7a97\u53e3\u6253\u5f00"},
        {"Network drive",u"\u7f51\u7edc\u9a71\u52a8\u5668"},
        {"Removable drive",u"\u53ef\u79fb\u52a8\u78c1\u76d8"},
        {"Optical drive",u"\u5149\u9a71"},
        {"RAM drive",u"\u5185\u5b58\u78c1\u76d8"},
        {"Local disk",u"\u672c\u5730\u78c1\u76d8"},
        {"Archive",u"\u538b\u7f29\u5305"},{"Archive test",u"\u538b\u7f29\u5305\u6d4b\u8bd5\u7ed3\u679c"},
        {"Archive integrity verified",u"\u6d4b\u8bd5\u901a\u8fc7\uff0c\u538b\u7f29\u5305\u5185\u5bb9\u5b8c\u6574\u3002"},
        {"Files: %1",u"\u6587\u4ef6\u6570\uff1a%1"},{"Folders: %1",u"\u6587\u4ef6\u5939\u6570\uff1a%1"},
        {"Original size: %1",u"\u539f\u59cb\u5927\u5c0f\uff1a%1"},{"Archive size: %1",u"\u538b\u7f29\u5305\u5927\u5c0f\uff1a%1"},
        {"Type",u"\u7c7b\u578b"},{"Up",u"\u4e0a\u4e00\u7ea7"},{"Filter name",u"\u7b5b\u9009\u540d\u79f0"},{"Browse",u"\u6d4f\u89c8"},
        {"7z archive (*.7z);;zip archive (*.zip)",u"7z \u538b\u7f29\u5305 (*.7z);;zip \u538b\u7f29\u5305 (*.zip)"},
        {"Select archive files",u"\u8bf7\u9009\u62e9\u538b\u7f29\u5305\u6587\u4ef6\u3002"},
        {"Select one archive to open",u"\u8bf7\u4e00\u6b21\u6253\u5f00\u4e00\u4e2a\u538b\u7f29\u5305\u3002"},
        {"Invalid archive request",u"\u538b\u7f29\u9009\u9879\u65e0\u6548\uff0c\u8bf7\u91cd\u65b0\u9009\u62e9\u6587\u4ef6\u548c\u76ee\u6807\u4f4d\u7f6e\u3002"},
        {"Invalid extraction directory",u"\u89e3\u538b\u76ee\u5f55\u65e0\u6548\uff0c\u8bf7\u91cd\u65b0\u9009\u62e9\u3002"},
        {"Invalid extraction parent",u"\u89e3\u538b\u4f4d\u7f6e\u4e0d\u53ef\u7528\uff0c\u8bf7\u66f4\u6362\u76ee\u5f55\u3002"},
        {"Cannot create extraction directory",u"\u65e0\u6cd5\u521b\u5efa\u89e3\u538b\u76ee\u5f55\uff0c\u8bf7\u68c0\u67e5\u6743\u9650\u548c\u78c1\u76d8\u7a7a\u95f4\u3002"},
        {"Unsafe or malformed archive listing",u"\u538b\u7f29\u5305\u7684\u6587\u4ef6\u76ee\u5f55\u5f02\u5e38\uff0c\u65e0\u6cd5\u5b89\u5168\u8bfb\u53d6\u3002"},
        {"Selected archives resolve to the same folder",u"\u591a\u4e2a\u538b\u7f29\u5305\u5c06\u63d0\u53d6\u5230\u540c\u4e00\u6587\u4ef6\u5939\uff0c\u8bf7\u8c03\u6574\u540d\u79f0\u6216\u5206\u522b\u89e3\u538b\u3002"},
        {"Named extraction targets contain conflicting paths",u"\u76ee\u6807\u6587\u4ef6\u5939\u7684\u8def\u5f84\u4e92\u76f8\u91cd\u53e0\uff0c\u5b58\u5728\u5b9e\u9645\u91cd\u540d\u6587\u4ef6\uff0c\u8bf7\u5206\u522b\u89e3\u538b\u3002"},
        {"Selected archives contain conflicting names",u"\u591a\u4e2a\u538b\u7f29\u5305\u5185\u6709\u540c\u540d\u6587\u4ef6\uff0c\u8bf7\u5206\u522b\u89e3\u538b\u3002"},
        {"Unsafe extraction path or file/directory conflict",u"\u76ee\u6807\u4f4d\u7f6e\u5b58\u5728\u6587\u4ef6\u4e0e\u6587\u4ef6\u5939\u51b2\u7a81\uff0c\u8bf7\u66f4\u6362\u76ee\u5f55\u3002"},
        {"Archive file/directory conflict",u"\u538b\u7f29\u5305\u5185\u7684\u6587\u4ef6\u548c\u6587\u4ef6\u5939\u540d\u79f0\u51b2\u7a81\u3002"},
        {"Archive expansion exceeds supported bound",u"\u538b\u7f29\u5305\u89e3\u538b\u540e\u8fc7\u5927\uff0c\u8d85\u51fa\u652f\u6301\u8303\u56f4\u3002"},
        {"Insufficient extraction space",u"\u76ee\u6807\u78c1\u76d8\u7a7a\u95f4\u4e0d\u8db3\uff0c\u8bf7\u6e05\u7406\u7a7a\u95f4\u6216\u66f4\u6362\u76ee\u5f55\u3002"},
        {"Archive contains links or special files",u"\u538b\u7f29\u5305\u5305\u542b\u6682\u4e0d\u652f\u6301\u7684\u94fe\u63a5\u6216\u7279\u6b8a\u6587\u4ef6\u3002"},
        {"Missing extracted files",u"\u89e3\u538b\u7ed3\u679c\u4e0d\u5b8c\u6574\uff0c\u538b\u7f29\u5305\u53ef\u80fd\u5df2\u635f\u574f\u3002"},
        {"Unexpected extracted file",u"\u89e3\u538b\u5185\u5bb9\u4e0e\u538b\u7f29\u5305\u76ee\u5f55\u4e0d\u4e00\u81f4\uff0c\u64cd\u4f5c\u5df2\u53d6\u6d88\u3002"},
        {"Invalid output archive path",u"\u538b\u7f29\u5305\u4fdd\u5b58\u8def\u5f84\u65e0\u6548\uff0c\u8bf7\u91cd\u65b0\u9009\u62e9\u3002"},
        {"Select sources on the same filesystem root",u"\u8de8\u78c1\u76d8\u9009\u62e9\u7684\u6587\u4ef6\u8bf7\u5206\u522b\u538b\u7f29\u3002"},
        {"Archive sources contain unsupported links or special files",u"\u6240\u9009\u5185\u5bb9\u5305\u542b\u6682\u4e0d\u652f\u6301\u7684\u94fe\u63a5\u6216\u7279\u6b8a\u6587\u4ef6\u3002"},
        {"Output archive cannot be inside a selected source",u"\u8bf7\u5c06\u538b\u7f29\u5305\u4fdd\u5b58\u5230\u6240\u9009\u6587\u4ef6\u5939\u4e4b\u5916\u3002"},
        {"Archive source no longer exists or is unsafe",u"\u6240\u9009\u6587\u4ef6\u5df2\u4e0d\u5b58\u5728\uff0c\u6216\u65e0\u6cd5\u5b89\u5168\u8bfb\u53d6\u3002"},
        {"Bundled archive tool is unavailable",u"\u968f\u5305\u538b\u7f29\u5de5\u5177\u7f3a\u5931\uff0c\u8bf7\u91cd\u65b0\u5b89\u88c5\u8f6f\u4ef6\u3002"},
        {"Bundled archive tool integrity mismatch",u"\u538b\u7f29\u5de5\u5177\u6821\u9a8c\u5931\u8d25\uff0c\u8bf7\u91cd\u65b0\u5b89\u88c5\u8f6f\u4ef6\u3002"},
        {"Archive statistics are unavailable",u"\u6821\u9a8c\u5df2\u5b8c\u6210\uff0c\u4f46\u672a\u80fd\u8bfb\u53d6\u7edf\u8ba1\u6570\u636e\u3002"},
        {"Archive operation could not be completed",u"\u538b\u7f29\u64cd\u4f5c\u672a\u5b8c\u6210\u3002\u8bf7\u68c0\u67e5\u6587\u4ef6\u662f\u5426\u635f\u574f\u6216\u88ab\u5360\u7528\uff0c\u4ee5\u53ca\u76ee\u6807\u76ee\u5f55\u662f\u5426\u53ef\u5199\u3002"},
        {"Share",u"\u5171\u4eab"},{"Copy link",u"\u590d\u5236\u94fe\u63a5"},
        {"Delete",u"\u5220\u9664"},{"Download",u"\u4e0b\u8f7d"},
        {"Duplicate",u"\u521b\u5efa\u526f\u672c"},{"Move to",u"\u79fb\u52a8\u5230"},
        {"Copy to",u"\u590d\u5236\u5230"},{"Details",u"\u8be6\u60c5"},
        {"Rename",u"\u91cd\u547d\u540d"},{"Create or upload",u"\u65b0\u5efa\u6216\u4e0a\u4f20"},
        {"More actions",u"\u66f4\u591a\u64cd\u4f5c"},{"Files",u"\u6587\u4ef6"},
        {"Shared",u"\u5df2\u5171\u4eab"},{"Private",u"\u672a\u5171\u4eab"},
        {"Apps",u"\u5e94\u7528"},{"Recent",u"\u6700\u8fd1"},{"Folder",u"\u6587\u4ef6\u5939"},
        {"Manage sharing",u"\u7ba1\u7406\u5171\u4eab"},{"List view",u"\u5217\u8868\u89c6\u56fe"},
        {"Compact view",u"\u7d27\u51d1\u89c6\u56fe"},{"View",u"\u89c6\u56fe"},
        {"Help",u"\u5e2e\u52a9"},{"Sign in",u"\u767b\u5f55"},{"Account",u"\u8d26\u6237"},
        {"Upload files",u"\u4e0a\u4f20\u6587\u4ef6"},{"New folder",u"\u65b0\u5efa\u6587\u4ef6\u5939"},
        {"Name",u"\u540d\u79f0"},{"Modified",u"\u4fee\u6539\u65f6\u95f4"},
        {"File size",u"\u6587\u4ef6\u5927\u5c0f"},{"Sharing",u"\u5171\u4eab\u72b6\u6001"},
        {"Yesterday",u"\u6628\u5929"},{"About an hour ago",u"\u7ea6\u4e00\u5c0f\u65f6\u524d"},
        {"Just now",u"\u521a\u521a"},{"Today",u"\u4eca\u5929"},
        {"Copy of ",u"\u526f\u672c - "},{"1 selected",u"\u5df2\u9009\u62e9 1 \u9879"},
        {"Selected %1 items",u"\u5df2\u9009\u62e9 %1 \u9879"},
        {"Copy",u"\u590d\u5236"},{"Select All",u"\u5168\u9009"},
        {"Cut",u"\u526a\u5207"},{"Paste",u"\u7c98\u8d34"},{"Undo",u"\u64a4\u9500"},{"Redo",u"\u91cd\u505a"},
        {"Palette",u"\u4e3b\u9898\u5916\u89c2"},
        {"Theme",u"\u4e3b\u9898"},{"Switch theme",u"\u5207\u6362\u4e3b\u9898"},
        {"Pin",u"\u7f6e\u9876"},{"Minimize",u"\u6700\u5c0f\u5316"},
        {"Maximize",u"\u6700\u5927\u5316"},{"Restore",u"\u8fd8\u539f"},{"Close",u"\u5173\u95ed"},
        {"Save a copy",u"\u4fdd\u5b58\u526f\u672c"},{"Add local files",u"\u6dfb\u52a0\u672c\u5730\u6587\u4ef6"},
        {"Expand or collapse %1",u"\u5c55\u5f00\u6216\u6298\u53e0 %1"},
        {"This visual demo does not move remote files.",u"\u6b64\u6a21\u677f\u793a\u4f8b\u4e0d\u6267\u884c\u8fdc\u7a0b\u6587\u4ef6\u79fb\u52a8\u3002"},
        {"Qt Widgets desktop demonstration.",u"Qt Widgets \u684c\u9762\u6a21\u677f\u793a\u4f8b\u3002"},
        {"This standalone visual demo does not connect to Microsoft or collect credentials.",u"\u6b64\u72ec\u7acb\u6a21\u677f\u4e0d\u8fde\u63a5 Microsoft\uff0c\u4e5f\u4e0d\u6536\u96c6\u8d26\u6237\u51ed\u636e\u3002"},
        {"The reference rows are sample metadata, not remote files. Add a local file first to save a copy.",u"\u5217\u8868\u4e2d\u7684\u6570\u636e\u662f\u793a\u4f8b\uff0c\u5e76\u975e\u8fdc\u7a0b\u6587\u4ef6\u3002\u8bf7\u5148\u6dfb\u52a0\u672c\u5730\u6587\u4ef6\uff0c\u518d\u4fdd\u5b58\u526f\u672c\u3002"},
        {"Could not save the copy. Existing files are not overwritten.",u"\u65e0\u6cd5\u4fdd\u5b58\u526f\u672c\uff0c\u672a\u8986\u76d6\u5df2\u6709\u6587\u4ef6\u3002"}
    };
    for(const auto &entry:entries)
        if(source==QLatin1StringView(entry.source))return QString::fromUtf16(entry.translation);
    return source;
}
void UiText::initialize(QApplication &application) {
    initializeTranslationResource();
    if(application.property("chineseUiInstalled").toBool())return;
    auto *translator=new QTranslator(&application);
    if(!translator->load(":/translations/qtbase_zh_CN.qm"))qFatal("Chinese Qt translation missing");
    application.installTranslator(translator);
    application.setProperty("chineseUiInstalled",true);
}

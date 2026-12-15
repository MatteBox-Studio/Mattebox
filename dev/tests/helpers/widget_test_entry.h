#pragma once
#include <QtTest>
#include <QTemporaryDir>
#include "runtime/runtime_paths.h"
#include "ui/controls/scroll_style.h"
#include "ui/theme/localized_text.h"
#include "ui/theme/theme.h"
#include "ui/models/system_file_icons.h"

// Unit fixtures may choose their own data/theme, but not a different UI style.
namespace WidgetTestEnvironment {
inline void install(QApplication &app){
    app.setProperty("nativeFileOperationRecordUndo",false);
    app.setProperty("nativeFileOperationInteractive",false);
    static QTemporaryDir data;
    if(!data.isValid()||!RuntimePaths::initialize(data.path(),false))qFatal("Widget tests require isolated runtime data");
    UiText::initialize(app);
    Theme::applyApplicationDefaults();
    if(!ScrollStyle::install())qFatal("Widget tests require the shared application style");
}
struct ApplicationResources final {
    ~ApplicationResources(){SystemFileIcons::retireApplicationResources();}
};
}
#define FRAME_WIDGET_TEST_MAIN(TestObject) \
    QTEST_MAIN_WRAPPER(TestObject, QTEST_MAIN_SETUP() WidgetTestEnvironment::ApplicationResources resources; WidgetTestEnvironment::install(app);)

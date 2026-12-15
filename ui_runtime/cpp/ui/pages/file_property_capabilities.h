#pragma once
#include <QStringView>

// A field is admitted only by an explicit capability rule. Unknown fields are
// hidden until their applicability and evidence have an owner here.
namespace FilePropertyCapabilities {
inline bool visible(QStringView field,bool confirmedImages=false){
    if(field==u"propertiesName"||field==u"propertiesFiles"||field==u"propertiesFolders"||
       field==u"propertiesSize"||field==u"propertiesAllocated")return true;
    if(field==u"propertiesDimensions")return confirmedImages;
    // Shortcut controls are separately admitted by the async shortcut receipt.
    if(field==u"propertiesShortcutTarget"||field==u"propertiesShortcutWorking")return false;
    return false;
}
}

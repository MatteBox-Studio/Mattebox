#pragma once
#include "document_preview.h"
namespace DocumentPreview {
bool readOffice(const QString &path,const Cancellation &,Result *,const Receipt &,int initialCharacters);
}

#pragma once
#include <QImage>

namespace NativeBitmapImage {
QImage fromHandle(void *handle,int maximumSide);
}

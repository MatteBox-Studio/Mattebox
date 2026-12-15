#pragma once

class QWindow;

bool syncX11TransientOwner(QWindow *window, QWindow *desiredOwner);
bool stackX11WindowBelow(QWindow *window, QWindow *sibling);

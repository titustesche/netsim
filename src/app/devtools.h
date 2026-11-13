#pragma once

#include <QString>

class QQuickWindow;

// Developer aid for checking the UI without a display: replays a small input script
// against the window, then saves a screenshot and quits.
//
// Script commands, separated by ';':
//   click X Y | dblclick X Y | drag X1 Y1 X2 Y2 | type TEXT | key NAME (enter, tab, escape, delete, backspace, up, down, c)
//   wheel X Y PIXELDX PIXELDY ANGLEDX ANGLEDY [ctrl]
//   eval JAVASCRIPT (prints the value) | wait MS | shot FILE.png
void runInputScript(QQuickWindow *window, const QString &script, const QString &finalScreenshot);

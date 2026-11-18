#pragma once

#include <QString>
#include <QStringList>

class QQuickWindow;

// Developer aid for checking the UI without a display: replays a small input script
// against the window, then saves a screenshot and quits.
//
// Script commands, separated by ';':
//   click X Y | rclick X Y | dblclick X Y | drag X1 Y1 X2 Y2 | type TEXT | key NAME (enter, tab, escape, delete, backspace, up, down, c)
//   slowdrag X1 Y1 X2 Y2 (spread over ~200 ms) | press X Y | move X Y | release X Y
//   `type` sends letters, digits and spaces with their key codes, so they reach shortcuts.
//   wheel X Y PIXELDX PIXELDY ANGLEDX ANGLEDY [ctrl]
//   eval JAVASCRIPT (prints the value) | wait MS | shot FILE.png
void runInputScript(QQuickWindow *window, const QString &script, const QString &finalScreenshot);

// Packet Tracer file tools, run before any window exists. `args` are the arguments after the
// option: {"--pkt-decode", IN.pkt, OUT.xml} writes the file's XML; {"--pkt-diff", A, B} prints
// the differences between two files (.pkt or raw XML); {"--pkt-library-build", SOURCE_DIR, OUT_DIR,
// "--base", FILE.pkt} builds the template library (ptBuildLibrary), one line per written file.
// Returns the process exit code: 0 on success or equal files, 1 on an error (on stderr) or when
// the files differ.
int runPktTool(const QStringList &args);

#include "app/devtools.h"

#include "core/pktfile.h"
#include "core/ptxml.h"

#include <QCoreApplication>
#include <QFile>
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlContext>
#include <QQmlExpression>
#include <QWheelEvent>
#include <QQuickWindow>
#include <QTimer>
#include <memory>

namespace {

void mouse(QQuickWindow *window, QEvent::Type type, QPointF pos, Qt::MouseButton button, Qt::MouseButtons buttons)
{
    QMouseEvent event(type, pos, window->mapToGlobal(pos), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &event);
}

void key(QQuickWindow *window, int code, const QString &text = {})
{
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier, text);
    QCoreApplication::sendEvent(window, &press);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier, text);
    QCoreApplication::sendEvent(window, &release);
}

struct Script {
    QQuickWindow *window;
    QStringList commands;
    QString finalScreenshot;
};

void next(std::shared_ptr<Script> script)
{
    QQuickWindow *window = script->window;
    if (script->commands.isEmpty()) {
        QTimer::singleShot(400, window, [script] {
            if (!script->finalScreenshot.isEmpty())
                script->window->grabWindow().save(script->finalScreenshot);
            QCoreApplication::exit(0); // not quit(): unsaved changes would veto the close
        });
        return;
    }
    const QString command = script->commands.takeFirst().trimmed();
    const QString name = command.section(' ', 0, 0);
    const QString rest = command.section(' ', 1);
    const QStringList args = rest.split(' ', Qt::SkipEmptyParts);
    int pause = 120;

    if (name == "click" && args.size() == 2) {
        const QPointF p(args[0].toDouble(), args[1].toDouble());
        mouse(window, QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton);
        mouse(window, QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        mouse(window, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
    } else if (name == "dblclick" && args.size() == 2) {
        const QPointF p(args[0].toDouble(), args[1].toDouble());
        mouse(window, QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton);
        mouse(window, QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        mouse(window, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
        mouse(window, QEvent::MouseButtonDblClick, p, Qt::LeftButton, Qt::LeftButton);
        mouse(window, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
    } else if (name == "drag" && args.size() == 4) {
        const QPointF a(args[0].toDouble(), args[1].toDouble()), b(args[2].toDouble(), args[3].toDouble());
        mouse(window, QEvent::MouseMove, a, Qt::NoButton, Qt::NoButton);
        mouse(window, QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
        for (int i = 1; i <= 8; ++i)
            mouse(window, QEvent::MouseMove, a + (b - a) * i / 8.0, Qt::NoButton, Qt::LeftButton);
        mouse(window, QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
    } else if (name == "wheel" && args.size() >= 6) {
        // wheel X Y PIXELDX PIXELDY ANGLEDX ANGLEDY [ctrl]
        const QPointF p(args[0].toDouble(), args[1].toDouble());
        QWheelEvent event(p, window->mapToGlobal(p), QPoint(args[2].toInt(), args[3].toInt()),
                          QPoint(args[4].toInt(), args[5].toInt()), Qt::NoButton,
                          args.value(6) == "ctrl" ? Qt::ControlModifier : Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &event);
        pause = 20;
    } else if (name == "cursor" && args.size() == 1) {
        // Sets a cursor shape on the window (to find shapes the platform cannot create).
        printf("cursor %d\n", args[0].toInt());
        fflush(stdout);
        window->setCursor(QCursor(Qt::CursorShape(args[0].toInt())));
        QCoreApplication::processEvents();
        pause = 60;
    } else if (name == "eval") {
        // Evaluates JavaScript in the main window's scope and prints the result.
        QQmlExpression expression(qmlContext(window), window, rest);
        const QVariant value = expression.evaluate();
        if (expression.hasError())
            qWarning("%s", qPrintable(expression.error().toString()));
        else
            printf("%s = %s\n", qPrintable(rest), qPrintable(value.toString()));
        fflush(stdout);
    } else if (name == "type") {
        for (QChar c : rest)
            key(window, c == QChar('?') ? Qt::Key_Question : 0, QString(c));
    } else if (name == "key") {
        static const QHash<QString, int> keys = {
            {"enter", Qt::Key_Return}, {"tab", Qt::Key_Tab}, {"escape", Qt::Key_Escape},
            {"delete", Qt::Key_Delete}, {"backspace", Qt::Key_Backspace}, {"up", Qt::Key_Up}, {"down", Qt::Key_Down}, {"c", Qt::Key_C}};
        if (rest.size() == 1) // a letter key, e.g. a single-key shortcut
            key(window, rest.toUpper().at(0).unicode(), rest);
        else
            key(window, keys.value(rest, 0));
    } else if (name == "wait") {
        pause = rest.toInt();
    } else if (name == "shot") {
        window->grabWindow().save(rest);
    } else if (!command.isEmpty()) {
        qWarning("input script: unknown command '%s'", qPrintable(command));
    }
    QTimer::singleShot(pause, window, [script] { next(script); });
}

} // namespace

void runInputScript(QQuickWindow *window, const QString &script, const QString &finalScreenshot)
{
    auto state = std::make_shared<Script>();
    state->window = window;
    state->commands = script.split(';', Qt::SkipEmptyParts);
    state->finalScreenshot = finalScreenshot;
    QTimer::singleShot(600, window, [state] { next(state); });
}

namespace {

bool readFile(const QString &path, QByteArray *data)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        fprintf(stderr, "Cannot read %s: %s\n", qPrintable(path), qPrintable(file.errorString()));
        return false;
    }
    *data = file.readAll();
    return true;
}

} // namespace

int runPktTool(const QStringList &args)
{
    if (args.size() != 3) {
        fprintf(stderr, "Usage: --pkt-decode IN.pkt OUT.xml | --pkt-diff A B\n");
        return 1;
    }
    QByteArray first;
    if (!readFile(args[1], &first))
        return 1;
    if (args[0] == "--pkt-decode") {
        QByteArray xml;
        const sim::Result decoded = sim::decodePktFile(first, &xml);
        if (!decoded.ok) {
            fprintf(stderr, "%s: %s\n", qPrintable(args[1]), qPrintable(decoded.error));
            return 1;
        }
        QFile out(args[2]);
        if (!out.open(QIODevice::WriteOnly) || out.write(xml) != xml.size()) {
            fprintf(stderr, "Cannot write %s: %s\n", qPrintable(args[2]), qPrintable(out.errorString()));
            return 1;
        }
        return 0;
    }
    QByteArray second;
    if (!readFile(args[2], &second))
        return 1;
    QString error;
    const QString differences = sim::ptxml::diffPktFiles(first, second, &error);
    if (!error.isEmpty()) {
        fprintf(stderr, "%s\n", qPrintable(error));
        return 1;
    }
    if (differences.isEmpty())
        return 0;
    fprintf(stdout, "%s\n", qPrintable(differences));
    return 1;
}

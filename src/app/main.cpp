#include "app/devtools.h"
#include "app/simulationcontroller.h"
#include "app/snaphelper.h"
#include "app/topologycontroller.h"
#include "app/uisettings.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>

int main(int argc, char *argv[])
{
    // Packet Tracer file tools never open a window.
    if (argc >= 2
        && (qstrcmp(argv[1], "--pkt-decode") == 0 || qstrcmp(argv[1], "--pkt-diff") == 0
            || qstrcmp(argv[1], "--pkt-library-build") == 0)) {
        QCoreApplication tool(argc, argv);
        return runPktTool(tool.arguments().mid(1));
    }

    QGuiApplication app(argc, argv);
    app.setOrganizationName("NetSim");
    app.setApplicationName("NetSim");
    app.setApplicationDisplayName("NetSim");
    app.setApplicationVersion(QStringLiteral(NETSIM_VERSION));
    // Stock controls (switches, pop-up buttons, sliders, dialogs, scroll bars) use the
    // platform's own look where Qt has one. QT_QUICK_CONTROLS_STYLE overrides this.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
#if defined(Q_OS_MACOS)
        // The native style draws with AppKit, which needs the real window system.
        QQuickStyle::setStyle(QGuiApplication::platformName() == "cocoa" ? "macOS" : "Basic");
#elif defined(Q_OS_WIN)
        QQuickStyle::setStyle("FluentWinUI3");
#else
        QQuickStyle::setStyle("Fusion");
#endif
    }

    QCommandLineParser parser;
    parser.setApplicationDescription("Network simulator");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("file", "Packet Tracer file to open (*.pkt)", "[file]");
    // Developer option: renders the window to an image and exits. Used to check the UI
    // without a display; "--eval" runs a line of JavaScript on the window first.
    QCommandLineOption shotOption("screenshot", "Save a screenshot of the window and exit.", "png");
    QCommandLineOption evalOption("eval", "JavaScript to run on the main window before the screenshot.", "js");
    QCommandLineOption delayOption("delay", "Milliseconds to wait before the screenshot.", "ms", "1200");
    QCommandLineOption inputOption("input", "Input script to replay (see devtools.h), then screenshot and exit.", "script");
    parser.addOptions({shotOption, evalOption, delayOption, inputOption});
    parser.process(app);

    TopologyController topology;
    SimulationController simulation(&topology);

    UiSettings uiSettings;
    SnapHelper snapper;

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("topology", &topology);
    engine.rootContext()->setContextProperty("simulation", &simulation);
    engine.rootContext()->setContextProperty("uiSettings", &uiSettings);
    engine.rootContext()->setContextProperty("snapper", &snapper);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, []() { QCoreApplication::exit(-1); },
                     Qt::QueuedConnection);

    const QStringList files = parser.positionalArguments();
    if (!files.isEmpty()) {
        const QString error = topology.load(QUrl::fromLocalFile(files.first()));
        if (!error.isEmpty())
            qWarning("Could not open %s: %s", qPrintable(files.first()), qPrintable(error));
    }

    engine.loadFromModule("packettracer", "Main");

    if (parser.isSet(inputOption) && !engine.rootObjects().isEmpty()) {
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first()))
            runInputScript(window, parser.value(inputOption), parser.value(shotOption));
    } else if (parser.isSet(shotOption) && !engine.rootObjects().isEmpty()) {
        QObject *root = engine.rootObjects().first();
        if (parser.isSet(evalOption)) {
            QQmlExpression expression(qmlContext(root), root, parser.value(evalOption));
            expression.evaluate();
            if (expression.hasError())
                qWarning("%s", qPrintable(expression.error().toString()));
        }
        const QString path = parser.value(shotOption);
        QTimer::singleShot(parser.value(delayOption).toInt(), &app, [root, path] {
            if (auto *window = qobject_cast<QQuickWindow *>(root))
                window->grabWindow().save(path);
            QCoreApplication::exit(0); // not quit(): unsaved changes would veto the close
        });
    }

    return QGuiApplication::exec();
}

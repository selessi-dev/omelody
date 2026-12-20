// Omelody — offline-first native Linux music player.

#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include "backend.h"
#include "cli.h"
#include "theme.h"
#include "translator.h"
#include "visualizeritem.h"

namespace {
constexpr const char *kAppVersion = "1.1.0";
}

int main(int argc, char *argv[]) {
    QStringList rawArgs;
    rawArgs.reserve(argc);
    for (int i = 0; i < argc; ++i)
        rawArgs.append(QString::fromLocal8Bit(argv[i]));

    const Cli::ParsedArgs parsed = Cli::parse(rawArgs);
    const bool isHeadlessCli =
        parsed.command != Cli::Command::LaunchGui && parsed.command != Cli::Command::Open;

    if (isHeadlessCli) {
        QCoreApplication cliApp(argc, argv);
        cliApp.setApplicationName(QStringLiteral("omelody"));
        cliApp.setApplicationVersion(QString::fromLatin1(kAppVersion));
        return Cli::runHeadless(parsed, QString::fromLatin1(kAppVersion));
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("omelody");
    app.setApplicationVersion(kAppVersion);

    // Single-instance activation: if Omelody is already running on this session bus,
    // forward any file/folder argument and raise its window instead of opening a duplicate.
    // Bypass when taking offscreen screenshots via `omarchy agent look app`.
    const bool lookShot = !qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT").isEmpty();
    if (!lookShot
        && Cli::tryActivateExistingInstance(parsed.command == Cli::Command::Open ? parsed.path : QString())) {
        return 0;
    }

    // Bound image decoder memory once at startup across all threads.
    QImageReader::setAllocationLimit(64);

    // Matches the window to omelody.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("omelody");
    app.setWindowIcon(QIcon::fromTheme("omelody", QIcon(":/omelody.svg")));

    QQuickStyle::setStyle("Material");
    qmlRegisterType<VisualizerItem>("Omelody", 1, 0, "VisualizerView");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (parsed.command == Cli::Command::Open && !parsed.path.isEmpty()) {
        QTimer::singleShot(0, &backend, [&backend, path = parsed.path] { backend.openExternalPath(path); });
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2) {
            const int w = qBound(100, size[0].toInt(), 7680);
            const int h = qBound(100, size[1].toInt(), 7680);
            window->resize(w, h);
        }
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}

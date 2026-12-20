#include "cli.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

#include <cstdio>

namespace {

constexpr const char *kDbusService = "org.mpris.MediaPlayer2.omelody";
constexpr const char *kDbusPath = "/org/mpris/MediaPlayer2";
constexpr const char *kMprisRootIface = "org.mpris.MediaPlayer2";
constexpr const char *kMprisPlayerIface = "org.mpris.MediaPlayer2.Player";
constexpr const char *kControlIface = "org.omelody.Control";

QString resolveInputPath(const QString &raw) {
    if (raw.isEmpty())
        return {};
    QString p = raw;
    if (p.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive))
        p = QUrl(p).toLocalFile();
    const QFileInfo fi(p);
    if (fi.exists()) {
        const QString canon = fi.canonicalFilePath();
        return canon.isEmpty() ? fi.absoluteFilePath() : canon;
    }
    return fi.absoluteFilePath();
}

QString formatMmSs(double seconds) {
    if (seconds < 0.0)
        return QStringLiteral("0:00");
    const int total = static_cast<int>(seconds);
    const int mins = total / 60;
    const int secs = total % 60;
    return QStringLiteral("%1:%2").arg(mins).arg(secs, 2, 10, QLatin1Char('0'));
}

bool serviceRunning(QDBusConnection &bus) {
    if (!bus.isConnected())
        return false;
    QDBusConnectionInterface *iface = bus.interface();
    return iface && iface->isServiceRegistered(QString::fromLatin1(kDbusService));
}

} // namespace

namespace Cli {

ParsedArgs parse(const QStringList &arguments) {
    ParsedArgs out;
    // arguments[0] is program name.
    QStringList args;
    for (int i = 1; i < arguments.size(); ++i)
        args.append(arguments[i]);

    if (args.isEmpty()) {
        out.command = Command::LaunchGui;
        return out;
    }

    const QString first = args.first();
    if (first == QStringLiteral("-h") || first == QStringLiteral("--help") || first == QStringLiteral("help")) {
        out.command = Command::Help;
        return out;
    }
    if (first == QStringLiteral("-v") || first == QStringLiteral("--version") || first == QStringLiteral("version")) {
        out.command = Command::Version;
        return out;
    }
    if (first == QStringLiteral("play")) {
        out.command = Command::Play;
        return out;
    }
    if (first == QStringLiteral("pause")) {
        out.command = Command::Pause;
        return out;
    }
    if (first == QStringLiteral("toggle") || first == QStringLiteral("play-pause")) {
        out.command = Command::Toggle;
        return out;
    }
    if (first == QStringLiteral("stop")) {
        out.command = Command::Stop;
        return out;
    }
    if (first == QStringLiteral("next")) {
        out.command = Command::Next;
        return out;
    }
    if (first == QStringLiteral("prev") || first == QStringLiteral("previous")) {
        out.command = Command::Prev;
        return out;
    }
    if (first == QStringLiteral("favorite") || first == QStringLiteral("fav")) {
        out.command = Command::Favorite;
        return out;
    }
    if (first == QStringLiteral("status")) {
        out.command = Command::Status;
        for (int i = 1; i < args.size(); ++i) {
            if (args[i] == QStringLiteral("--json") || args[i] == QStringLiteral("-j")) {
                out.json = true;
            } else {
                out.command = Command::Invalid;
                out.error = QStringLiteral("Unknown option for status: %1").arg(args[i]);
                return out;
            }
        }
        return out;
    }
    if (first == QStringLiteral("open")) {
        if (args.size() < 2) {
            out.command = Command::Invalid;
            out.error = QStringLiteral("Usage: omelody open <file|folder>");
            return out;
        }
        out.command = Command::Open;
        out.path = resolveInputPath(args[1]);
        return out;
    }

    // Bare path / file:// URI passed by desktop launcher (`Exec=omelody %f`) or shell.
    if (!first.startsWith('-')) {
        out.command = Command::Open;
        out.path = resolveInputPath(first);
        return out;
    }

    out.command = Command::Invalid;
    out.error = QStringLiteral("Unknown option: %1").arg(first);
    return out;
}

QString helpText() {
    return QStringLiteral(
        "Omelody — offline-first native Linux music player\n"
        "\n"
        "Usage:\n"
        "  omelody                     Launch Omelody (or raise running window)\n"
        "  omelody open <file|folder>  Play an audio file, import a playlist, or scan a folder\n"
        "  omelody play                Resume playback\n"
        "  omelody pause               Pause playback\n"
        "  omelody toggle              Toggle play/pause\n"
        "  omelody stop                Stop playback\n"
        "  omelody next                Skip to next track\n"
        "  omelody prev                Go to previous track\n"
        "  omelody favorite            Toggle favorite on current track\n"
        "  omelody status [--json]     Print current playback status\n"
        "  omelody --version           Show version\n"
        "  omelody --help              Show this help\n");
}

int runHeadless(const ParsedArgs &parsed, const QString &appVersion) {
    if (parsed.command == Command::Help) {
        std::fputs(helpText().toUtf8().constData(), stdout);
        return 0;
    }
    if (parsed.command == Command::Version) {
        std::fprintf(stdout, "omelody %s\n", appVersion.toUtf8().constData());
        return 0;
    }
    if (parsed.command == Command::Invalid) {
        std::fprintf(stderr, "%s\n", parsed.error.toUtf8().constData());
        return 2;
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    const bool running = serviceRunning(bus);

    if (parsed.command == Command::Status) {
        if (!running) {
            if (parsed.json) {
                QJsonObject obj;
                obj.insert(QStringLiteral("running"), false);
                obj.insert(QStringLiteral("status"), QStringLiteral("stopped"));
                std::fputs(QJsonDocument(obj).toJson(QJsonDocument::Compact).constData(), stdout);
                std::fputc('\n', stdout);
            } else {
                std::fputs("Omelody is not running\n", stdout);
            }
            return 0;
        }

        QDBusMessage call = QDBusMessage::createMethodCall(QString::fromLatin1(kDbusService),
                                                           QString::fromLatin1(kDbusPath),
                                                           QString::fromLatin1(kControlIface),
                                                           QStringLiteral("Status"));
        QDBusReply<QVariantMap> reply = bus.call(call, QDBus::Block, 1500);
        if (!reply.isValid()) {
            std::fprintf(stderr, "Failed to query Omelody status: %s\n",
                         reply.error().message().toUtf8().constData());
            return 1;
        }
        const QVariantMap map = reply.value();
        if (parsed.json) {
            QJsonObject obj = QJsonObject::fromVariantMap(map);
            obj.insert(QStringLiteral("running"), true);
            std::fputs(QJsonDocument(obj).toJson(QJsonDocument::Compact).constData(), stdout);
            std::fputc('\n', stdout);
        } else {
            const QString status = map.value(QStringLiteral("status")).toString();
            const QString title = map.value(QStringLiteral("title")).toString();
            const QString artist = map.value(QStringLiteral("artist")).toString();
            const double pos = map.value(QStringLiteral("position")).toDouble();
            const double dur = map.value(QStringLiteral("duration")).toDouble();
            if (title.isEmpty()) {
                std::fprintf(stdout, "Omelody: %s\n", status.toUtf8().constData());
            } else {
                const QString who = artist.isEmpty() ? title : (title + QStringLiteral(" — ") + artist);
                std::fprintf(stdout, "%s: %s (%s / %s)\n", status.toUtf8().constData(), who.toUtf8().constData(),
                             formatMmSs(pos).toUtf8().constData(), formatMmSs(dur).toUtf8().constData());
            }
        }
        return 0;
    }

    if (!running) {
        std::fputs("Omelody is not running.\n", stderr);
        return 1;
    }

    if (parsed.command == Command::Favorite) {
        QDBusMessage call = QDBusMessage::createMethodCall(QString::fromLatin1(kDbusService),
                                                           QString::fromLatin1(kDbusPath),
                                                           QString::fromLatin1(kControlIface),
                                                           QStringLiteral("ToggleFavorite"));
        QDBusReply<bool> reply = bus.call(call, QDBus::Block, 1500);
        if (!reply.isValid()) {
            std::fprintf(stderr, "D-Bus error: %s\n", reply.error().message().toUtf8().constData());
            return 1;
        }
        return 0;
    }

    QString method;
    switch (parsed.command) {
    case Command::Play:
        method = QStringLiteral("Play");
        break;
    case Command::Pause:
        method = QStringLiteral("Pause");
        break;
    case Command::Toggle:
        method = QStringLiteral("PlayPause");
        break;
    case Command::Stop:
        method = QStringLiteral("Stop");
        break;
    case Command::Next:
        method = QStringLiteral("Next");
        break;
    case Command::Prev:
        method = QStringLiteral("Previous");
        break;
    default:
        return 2;
    }

    QDBusMessage call = QDBusMessage::createMethodCall(QString::fromLatin1(kDbusService),
                                                       QString::fromLatin1(kDbusPath),
                                                       QString::fromLatin1(kMprisPlayerIface), method);
    QDBusMessage reply = bus.call(call, QDBus::Block, 1500);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        std::fprintf(stderr, "D-Bus error: %s\n", reply.errorMessage().toUtf8().constData());
        return 1;
    }
    return 0;
}

bool tryActivateExistingInstance(const QString &openPath) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!serviceRunning(bus))
        return false;

    if (!openPath.isEmpty()) {
        QDBusMessage call = QDBusMessage::createMethodCall(QString::fromLatin1(kDbusService),
                                                           QString::fromLatin1(kDbusPath),
                                                           QString::fromLatin1(kControlIface),
                                                           QStringLiteral("OpenPath"));
        call << openPath;
        QDBusMessage reply = bus.call(call, QDBus::Block, 2000);
        return reply.type() != QDBusMessage::ErrorMessage;
    }

    QDBusMessage call = QDBusMessage::createMethodCall(QString::fromLatin1(kDbusService),
                                                       QString::fromLatin1(kDbusPath),
                                                       QString::fromLatin1(kMprisRootIface),
                                                       QStringLiteral("Raise"));
    QDBusMessage reply = bus.call(call, QDBus::Block, 1500);
    return reply.type() != QDBusMessage::ErrorMessage;
}

} // namespace Cli

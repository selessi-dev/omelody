#pragma once

#include <QString>
#include <QStringList>

namespace Cli {

enum class Command {
    LaunchGui,
    Help,
    Version,
    Play,
    Pause,
    Toggle,
    Stop,
    Next,
    Prev,
    Favorite,
    Status,
    Open,
    Invalid,
};

struct ParsedArgs {
    Command command = Command::LaunchGui;
    QString path;
    bool json = false;
    QString error;
};

ParsedArgs parse(const QStringList &arguments);
QString helpText();

// Executes headless CLI commands (play/pause/toggle/stop/next/prev/status/help/version)
// using only QCoreApplication + D-Bus (no GUI/Wayland needed).
int runHeadless(const ParsedArgs &parsed, const QString &appVersion);

// If an existing Omelody instance already owns org.mpris.MediaPlayer2.omelody on
// the session bus, forwards optional `openPath` + raises it and returns true.
bool tryActivateExistingInstance(const QString &openPath = {});

} // namespace Cli

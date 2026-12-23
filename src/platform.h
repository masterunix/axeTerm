// axeTerm - the few things that differ between Linux and macOS. GPL-3.0-or-later.
#pragma once
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace Platform {
QString loginShell();
// Adds what a shell needs to report prompts, exit codes and directories.
void injectShellIntegration(const QString &shell, QStringList &args, QHash<QString, QString> &env);
QString claudePlugin(); // the folder with the plugin for Claude Code
QString python(); // the folder of our module
void notify(const QString &title, const QString &body);
}

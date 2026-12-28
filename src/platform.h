// axeTerm - the few things that differ between Linux and macOS. GPL-3.0-or-later.
#pragma once
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace Platform {
QString loginShell();
bool isShell(const QString &program); // by its name; yours is one in any case
// Like QProcess::splitCommand, but "" is a word as well, and the way back.
QStringList splitWords(const QString &command);
QString joinWords(const QStringList &words);
// Adds what a shell needs to report prompts, exit codes and directories.
void injectShellIntegration(const QString &shell, QStringList &args, QHash<QString, QString> &env);
QString claudePlugin(); // the folder with the plugin for Claude Code
QString python(); // the folder of our module
void notify(const QString &title, const QString &body);
}

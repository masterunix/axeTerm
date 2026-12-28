// axeTerm - the few things that differ between Linux and macOS. GPL-3.0-or-later.
#pragma once
#include <thread>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace Platform {
QString loginShell();
bool isShell(const QString &program); // by its name; yours is one in any case
bool isPrompt(const QStringList &commandLine); // a shell that waits for you, and not one with something to do, as in "bash -lc make" or "sh build.sh"
// Like QProcess::splitCommand, but "" is a word as well, and the way back.
QStringList splitWords(const QString &command);
QString joinWords(const QStringList &words);
// Adds what a shell needs to report prompts, exit codes and directories.
void injectShellIntegration(const QString &shell, QStringList &args, QHash<QString, QString> &env);
QString claudePlugin(); // the folder with the plugin for Claude Code
QString python(); // the folder of our module
void notify(const QString &title, const QString &body);
qint64 peer(const QLocalSocket &socket); // the process at the other end, or 0
// An app that somebody opens with the mouse on a Mac is told neither the language nor where programs are. For the start of main().
void completeEnvironment();
QString searchPath(const QString &now, const QString &etc, const QStringList &more); // PATH as a login shell there puts it together, and those of the others that exist
std::thread fetchDrivers(); // those for drawing are large. Somebody else gets them from the disk while the program starts
}

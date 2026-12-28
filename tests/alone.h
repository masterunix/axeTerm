// axeTerm - keeps the tests away from the desktop of whoever runs them. GPL-3.0-or-later.
// They run every command there is, and some open file dialogs, folders and web pages, ring bells or
// send notifications. Hiding the window is not enough: those go to the desktop by other ways. Nor
// may they write into anybody's home folder, or talk to an axeTerm that somebody works with.
#pragma once
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTest>
#include <sys/resource.h>
#ifdef Q_OS_MACOS
#include <climits>
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <unistd.h>
#endif

// A computer may be very slow, as those of GitHub are at times. When all goes well, waiting longer costs nothing.
#undef QTRY_VERIFY
#define QTRY_VERIFY(expr) QTRY_VERIFY_WITH_TIMEOUT((expr), 20000)
#undef QTRY_COMPARE
#define QTRY_COMPARE(expr, expected) QTRY_COMPARE_WITH_TIMEOUT((expr), expected, 20000)

namespace Alone {
inline QString folder() { static const QString d = QDir::tempPath() + "/axeterm-alone-" + QString::number(QCoreApplication::applicationPid()); return d; }
// What would have been opened or played, one call in a line
inline QByteArray calls() { QFile f(folder() + "/calls"); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }

// Made before main(), so that Qt never sees the session.
struct Guard {
    Guard()
    {
        // Some desktops tell of every program that crashes. A limit of one byte is Linux's way to let it end in silence.
        if (rlimit dumps{}; getrlimit(RLIMIT_CORE, &dumps) == 0) { dumps.rlim_cur = qMin<rlim_t>(1, dumps.rlim_max); setrlimit(RLIMIT_CORE, &dumps); }
        qputenv("QT_QPA_PLATFORM", "offscreen"); // also for who starts a test by hand and does not think of it
        if (!qEnvironmentVariableIsSet("QSG_RHI_BACKEND")) qputenv("QSG_RHI_BACKEND", "null");
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent"); // portals: file dialogs, open, inhibit
        qputenv("QT_NO_XDG_DESKTOP_PORTAL", "1");
        qputenv("WEZTERM_SHELL_SKIP_ALL", "1"); // its script in /etc/profile.d runs a program at every prompt of a login shell, which then is what runs there
        for (const char *k : {"WAYLAND_DISPLAY", "HYPRLAND_INSTANCE_SIGNATURE", "SWAYSOCK", "XDG_CURRENT_DESKTOP", "QT_QPA_PLATFORMTHEME", "BROWSER"}) qunsetenv(k);
        // Over ssh, or from a timer, there may be no language, and then tmux and the shells take letters beyond English apart.
        if (qEnvironmentVariableIsEmpty("LC_ALL") && qEnvironmentVariableIsEmpty("LC_CTYPE") && qEnvironmentVariableIsEmpty("LANG"))
#ifdef Q_OS_MACOS
            qputenv("LANG", "en_US.UTF-8");
#else
            qputenv("LANG", "C.UTF-8");
#endif
        // Settings, logs, pictures and downloads go to a home of our own. The tests choose another one where it matters.
        const QByteArray home = QFile::encodeName(folder() + "/home");
        QDir().mkpath(folder() + "/home");
        qputenv("HOME", home);
        for (const char *k : {"XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"}) qunsetenv(k);
#ifdef Q_OS_MACOS
        // A Mac's own libraries do not ask for HOME, but for this, and only once, while the program is loaded: so it starts again.
        if (qgetenv("CFFIXED_USER_HOME") != home) {
            QDir().mkpath(folder() + "/home/Library/Application Support");
            qputenv("CFFIXED_USER_HOME", home);
            char me[PATH_MAX];
            uint32_t room = sizeof me;
            if (_NSGetExecutablePath(me, &room) == 0) execv(me, *_NSGetArgv());
            qFatal("cannot keep the tests out of the home folder");
        }
#endif
        for (const char *name : {"xdg-open", "gio", "kde-open", "gnome-open", "notify-send", "pw-play", "paplay", "canberra-gtk-play", "hyprctl", "lp", "code", "osascript", "open", "afplay", "security"}) {
            QFile f(folder() + '/' + name);
            if (!f.open(QIODevice::WriteOnly)) continue;
            f.write("#!/bin/sh\necho \"" + QByteArray(name) + " $*\" >> '" + QFile::encodeName(folder()) + "/calls'\n");
            f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        qputenv("PATH", QFile::encodeName(folder()) + ':' + qgetenv("PATH"));
    }
    ~Guard() { QDir(folder()).removeRecursively(); }
};
inline const Guard guard;
}

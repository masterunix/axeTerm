// axeTerm - keeps the tests away from the desktop of whoever runs them. GPL-3.0-or-later.
// They run every command there is, and some open file dialogs, folders and web pages, ring bells or
// send notifications. Hiding the window is not enough: those go to the desktop by other ways.
#pragma once
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>

namespace Alone {
inline QString folder() { static const QString d = QDir::tempPath() + "/axeterm-alone-" + QString::number(QCoreApplication::applicationPid()); return d; }
// What would have been opened or played, one call in a line
inline QByteArray calls() { QFile f(folder() + "/calls"); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }

// Made before main(), so that Qt never sees the session.
struct Guard {
    Guard()
    {
        qputenv("QT_QPA_PLATFORM", "offscreen"); // also for who starts a test by hand and does not think of it
        if (!qEnvironmentVariableIsSet("QSG_RHI_BACKEND")) qputenv("QSG_RHI_BACKEND", "null");
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent"); // portals: file dialogs, open, inhibit
        qputenv("QT_NO_XDG_DESKTOP_PORTAL", "1");
        for (const char *k : {"WAYLAND_DISPLAY", "HYPRLAND_INSTANCE_SIGNATURE", "SWAYSOCK", "XDG_CURRENT_DESKTOP", "QT_QPA_PLATFORMTHEME", "BROWSER"}) qunsetenv(k);
        QDir().mkpath(folder());
        for (const char *name : {"xdg-open", "gio", "kde-open", "gnome-open", "notify-send", "pw-play", "paplay", "canberra-gtk-play", "hyprctl", "lp", "code", "osascript", "open", "afplay"}) {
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

// axeTerm - where our windows are on KDE, and how to put them there again. GPL-3.0-or-later.
#pragma once
#include <QJsonObject>
#include <QList>
#include <QObject>

// On Wayland no program knows where its windows are. KWin tells its scripts, so one of ours runs there as long as we do, and reports.
class KWin : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.masterunix.axeterm.Windows")
public:
    static KWin *there(); // nothing if that is not the desktop
    ~KWin() override;
    QList<QJsonObject> windows() const { return m_windows; } // ours, in the order in which they appeared
    // Puts windows where others were: by their id, what windows() said. focus: the id of the one that has the keyboard then, or nothing.
    void place(const QJsonObject &wanted, const QString &focus);
signals:
    void changed();
public slots:
    Q_SCRIPTABLE void told(const QString &what);
private:
    KWin();
    void run(const QString &script, const QString &name);
    void listen();
    QList<QJsonObject> m_windows;
    QStringList m_files; // the scripts, until KWin has read them
    int m_count = 0;
};

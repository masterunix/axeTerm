// axeTerm - windows, shortcuts, remote control. GPL-3.0-or-later.
#pragma once
#include "api.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyCombination>
#include <QLocalServer>
#include <QObject>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QDesktopServices>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <QQuickWindow>

// The scale a window is really drawn at. With fractional scaling, the screen's
// own devicePixelRatio says something else on Wayland.
class PixelRatio : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(double ratio READ ratio NOTIFY ratioChanged)
public:
    double ratio() const { return m_ratio; }
signals:
    void ratioChanged();
protected:
    void itemChange(ItemChange change, const ItemChangeData &data) override
    {
        QQuickItem::itemChange(change, data);
        if (change == ItemSceneChange) {
            disconnect(m_frames);
            // The real scale can arrive after the window did, without a word
            // from Qt, so look before every frame.
            if (data.window) m_frames = connect(data.window, &QQuickWindow::afterAnimating, this, &PixelRatio::look);
        }
        look();
    }
private:
    void look()
    {
        const double r = window() ? window()->effectiveDevicePixelRatio() : 1;
        if (r != m_ratio) { m_ratio = r; emit ratioChanged(); }
    }
    QMetaObject::Connection m_frames;
    double m_ratio = 1;
};

class App : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool quiet READ quiet NOTIFY quietChanged)
public:
    App(QQmlEngine *engine, class Config *config);
    ~App() override;
    QVariantMap firstWindow; // what the command line says about it
    static QString socketName();
    static QString ownSocket(); // the one this process answers on; what runs in a pane is told
    void listen();
    void toggleDropDown();
    void restoreOrOpen(const QString &dir, const QString &command, const QJsonObject &start = {}, bool special = false);
    bool takeOver(const QString &id, bool crashed = false); // the windows of an axeTerm that has ended, or only waits for ours
    static void heed();                      // is there one that waits?
    void rememberDropDown();
    QStringList sockets() const;             // every one we answer on
    void remember();                         // from now on, without bringing anything back
    void alsoListen(const QStringList &sockets); // where programs we took over expect us
    void trimAddresses();                    // no longer where none does
    QVariantList allWindows() const { QVariantList l; for (const auto &w : m_windows) if (w) l << QVariant::fromValue(w.data()); return l; }
    QJsonObject waitingDropDown() const { return m_dropState; }
    void forget(QQuickWindow *w) { m_windows.removeIf([&](const auto &p) { return !p || p == w; }); }
    bool eventFilter(QObject *o, QEvent *e) override;

    Q_INVOKABLE void newWindow(const QString &dir = {}, const QString &command = {}, const QVariant &state = {});
    Q_INVOKABLE void windowClosed(QQuickWindow *w, bool ended = false, bool killed = false); // ended: with its last program
    Q_INVOKABLE void touch();                // something about windows, tabs or splits changed
    Q_INVOKABLE bool reopenWindow();
    Q_INVOKABLE bool restartApp(const QString &with = {});           // what runs in the panes goes on
    Q_INVOKABLE void gather(QQuickWindow *into, bool alone); // the windows of all other axeTerms: their tabs come into this one, with what runs in them
    // Windows a tab could go to: { panes, title, tabs, workspace, address }, the last if it is not one of ours. then(those)
    Q_INVOKABLE void otherWindows(QQuickWindow *than, const QJSValue &then);
    // Tabs on their way to another window, with the desktop's own drag and drop. then(somebody took them)
    Q_INVOKABLE void carry(QQuickWindow *from, const QStringList &panes, const QString &title, const QJSValue &then);
    Q_INVOKABLE bool ours(double process) const { return qint64(process) == QCoreApplication::applicationPid(); }
    Q_INVOKABLE bool special() const; // opened for a program, or with a title of its own
    Q_INVOKABLE void askFor(const QString &address, const QStringList &panes, const QVariantMap &to, const QJSValue &then); // tabs of another axeTerm, which takes over our window for that
    Q_INVOKABLE void offer(const QString &address, const QStringList &panes, const QStringList &to, int at, const QJSValue &then); // tabs of ours, for that one to fetch
    void takeTabs(const QVariantMap &from, const QStringList &to, int at, QString *wrong);
    void sendTabs(const QStringList &panes, const QVariantMap &to, QString *wrong);
    Q_INVOKABLE void join(const QString &address, const QJSValue &then); // the windows of another axeTerm become ours, where they are. then(what went wrong)
    bool quiet() const { return m_quiet; }
    Q_INVOKABLE void blurBehind(QQuickWindow *window, bool on);
    Q_INVOKABLE void quitAll();
    Q_INVOKABLE void openConfig();
    Q_INVOKABLE QQuickWindow *frontWindow() const { return front(); }
    Q_INVOKABLE void openFolder(const QString &path);
    Q_INVOKABLE void openFile(const QString &path) { openFolder(path); }
    Q_INVOKABLE QStringList sshHosts() const; // from ~/.ssh/config
    Q_INVOKABLE QString sshCommand(const QString &host) const;
    Q_INVOKABLE QString clipboardText() const;
    // Asks GitHub what is new since this version. then({ state: "newer" or "current", count, changes: the latest first } or { wrong }).
    // One that was downloaded asks for the latest release instead: { state, version, changes: what its notes say, page }
    Q_INVOKABLE void checkForUpdates(const QJSValue &then);
    Q_INVOKABLE QString updateCommand() const;      // what brings the newest version, for a tab; nothing if that cannot be done here
    void lookForUpdates();                          // once a day, if the settings want that
    Q_INVOKABLE static QString version();           // and what it was built from
    void given(const QUrl &url);                    // a folder or a file for us, from the Finder or the Dock, or a link
    // Whether the desktop opens axeTerm where it wants a terminal, and to have it so, or not any more
    Q_INVOKABLE bool isDefaultTerminal() const;
    Q_INVOKABLE bool makeDefaultTerminal(bool ours);
    void updatesFrom(const QUrl &answer, const QString &source, bool release = false) { m_updates = answer; m_source = source; m_release = release; } // for the tests
    Q_INVOKABLE void copyText(const QString &text, const QString &html = {});
    Q_INVOKABLE QString writeText(const QString &file, const QString &text); // what went wrong
    Q_INVOKABLE bool place(QQuickWindow *w, const QString &where); // centered; top, bottom, left, right: at that edge, with full- before it all along it. False where the desktop decides that
    Q_INVOKABLE bool arrangeWindows(const QString &how);           // row, cascade
    Q_INVOKABLE void playBell(const QString &sound); // "system" or a file
    Q_INVOKABLE void countBells();                   // on the icon: those of all windows that nobody has seen yet
    // Shadertoy-style GLSL to something the GPU takes. The path, or "" with the reason in shaderError().
    Q_INVOKABLE QString compileShader(const QString &file);
    Q_INVOKABLE QString shaderError() const { return m_shaderError; }
    // Window arrangements, by name
    Q_INVOKABLE void saveArrangement(const QString &name, const QJSValue &then = {}, QQuickWindow *only = nullptr); // those of other axeTerms as well. then(what went wrong, how many)
    Q_INVOKABLE bool restoreArrangement(const QString &name);
    Q_INVOKABLE bool openArrangement(const QString &file); // whatever is saved under a name like that
    using Saved = std::function<void(const QString &wrong, qsizetype windows)>; // -1 windows: a later one under that name took its place
    void saveWindows(const QString &name, const Saved &done, QQuickWindow *only = nullptr);
    Q_INVOKABLE QStringList arrangements() const;
    // A pane that belongs to no tab, so that it can move to another one, or another window.
    Q_INVOKABLE QQuickItem *createPane(QQuickItem *page, const QVariantMap &properties);
    Q_INVOKABLE void movePane(QQuickItem *pane, QQuickItem *page) { pane->setParent(page); pane->setParentItem(page); }
    // Folders worked in, the latest first
    Q_INVOKABLE void visited(const QString &dir);
    Q_INVOKABLE QStringList folders();
    void remote(const QString &line); // a line from another axeTerm, or from a key of the desktop
    Q_INVOKABLE QString notes();
    Q_INVOKABLE QStringList history(const QString &kind) const;
    Q_INVOKABLE QStringList shellHistory() const; // of bash, zsh and fish on this computer, the latest first
    // "clips" and "commands", the latest first. All windows share them; on the disk is what was added while save-history was on.
    Q_INVOKABLE QStringList recent(const QString &kind);
    Q_INVOKABLE void addRecent(const QString &kind, const QString &entry);
    Q_INVOKABLE void clearRecent();           // all of it, on the disk as well
    Q_INVOKABLE QStringList pictures(const QString &path) const; // a picture, or those in a folder
    Q_INVOKABLE void setAwake(bool on); // no sleep while this is on
    Q_INVOKABLE bool awake() const { return m_awake; }
    Q_INVOKABLE QString newScript(const QString &title); // its file
    Q_INVOKABLE QVariantMap readRecording(const QString &file) const; // grid, events
    Q_INVOKABLE QVariantList windows() const { QVariantList l; for (const auto &w : m_windows) if (w && w != m_dropDown) l << QVariant::fromValue(w.data()); return l; }
    Q_INVOKABLE void setNotes(const QString &text); // seen everywhere at once, written a moment later
    Q_INVOKABLE QObject *webProfile(); // for web pages in panes
    Q_INVOKABLE void openOutside(const QString &url) { QDesktopServices::openUrl(QUrl(url)); }
    // In the system's keychain; only their names are known here
    Q_INVOKABLE QStringList passwords() const;
    Q_INVOKABLE void storePassword(const QString &name, const QString &secret, QObject *asker);
    Q_INVOKABLE void forgetPassword(const QString &name);
    static QString sessionFile();
    // For the status bar
    Q_INVOKABLE QString gitBranch(const QString &dir) const;
    Q_INVOKABLE QVariantMap system(); // load, memory (%), battery (%), charging; what the system tells. The battery a moment later, see systemSeen()
    // What is changed in a folder under git: branch, files, added, removed, ahead, behind. Empty until
    // git has answered, which changesSeen() tells.
    Q_INVOKABLE QVariantMap changes(const QString &dir);
    Q_INVOKABLE QString hostName() const;
    Q_INVOKABLE QString homePath() const;
    Q_INVOKABLE QString userName() const;
    // While a window records a shortcut its key presses arrive as captured(). Null ends it.
    Q_INVOKABLE void capture(QQuickWindow *w) { m_capture = w; }
    Q_INVOKABLE void notify(const QString &title, const QString &body);
    Q_INVOKABLE void screenshot(QQuickWindow *w, const QString &path);

signals:
    void quietChanged();
    void changesSeen(const QString &dir);
    void systemSeen();
    void recentChanged(const QString &kind);
    void notesChanged();
    void action(QQuickWindow *window, const QString &spec);
    void captured(QQuickWindow *window, int key, int modifiers);

private:
    QList<QQuickWindow *> open(const QVariantList &states, bool exactly = false, const std::function<void()> &done = {}); // which is called when they can be seen
    QJsonArray places() const;
    QJsonArray windowStates() const;         // for an arrangement
    bool openWindows(const QByteArray &arrangement);
    struct Saving { quint64 number = 0; QByteArray text; QList<std::function<void()>> then; }; // no text: others are still being asked for their windows
    QHash<QString, Saving> m_saving;         // by file, what is not on the disk yet
    quint64 m_savings = 0;
    static QString stateDir();
    QQuickWindow *front() const;
    QQmlComponent m_component, m_pane;
    QObject *m_webProfile = nullptr;
    class QProcess *m_awake = nullptr;
    void askForUpdates(const std::function<void(const QVariantMap &)> &tell);
    class QNetworkAccessManager *m_net = nullptr;
    QUrl m_updates;
    bool m_release = false;
    QString m_source;
    // These files are written in the background, and other axeTerms write them as well
    QStringList m_visited; // folders, since the list was last written
    static QString foldersFile();
    void writeFolders();
    QTimer m_foldersTimer;
    QHash<QString, QStringList> m_recent;
    struct Fresh { QStringList entries; qint64 written = 0; }; // the oldest first, and how many went before them
    QHash<QString, Fresh> m_fresh;           // of m_recent, not on the disk yet
    QString m_notes, m_notesOnDisk;
    bool m_notesOnWay = false;
    QTimer m_notesTimer;
    void writeNotes();
    void writeAll();                         // and wait for it
    struct Changes { QVariantMap seen; QElapsedTimer age; bool busy = false; };
    QHash<QString, Changes> m_changes;
    struct { qint64 busy = 0, all = 0, in = 0, out = 0; QElapsedTimer since; QVariantMap last; } m_load;
    struct { bool busy = false; QElapsedTimer age; QVariantMap is; } m_battery;
    QList<QPointer<QQuickWindow>> m_windows;
    QLocalServer m_server;
    QPointer<QQuickWindow> m_capture;
    QList<QKeyCombination> m_typed; // the first chords of a longer binding
    QPointer<QQuickItem> m_typedIn; // and where
    int m_typedAsOf = 0;            // and with which bindings
    QElapsedTimer m_lastBell;
    int m_badge = 0;
    QString m_shaderError;
    class Session *m_session = nullptr;
    QJsonObject m_dropState;                 // of a drop-down window nobody has asked for yet
    QList<QLocalServer *> m_moreServers;
    // Another axeTerm takes over, the next one or one that gathers all windows. Ours stay until theirs are there, or until it
    // is clear that they will not come.
    bool putAway();                          // everything is on the disk, for whoever comes
    void retire(const QString &otherwise);   // and what to say if nobody does
    QString handOver(class QLocalSocket *to, const QString &config, bool byHand, QString *error);
    bool receive(const Api::Answer &from, QVariantList *windows, QString *wrong); // the other side of that: true if it is ours now
    void heard(char what);                   // t: it has our terminals, s: and its windows show, 0: it is gone
    void goOn();
    static void tell(char what);             // the one that waits
    bool m_retired = false, m_taken = false, m_gathering = false;
    QString m_otherwise;
    QStringList m_were;                      // where we answered until then
    bool m_quiet = false;                    // and they come without taking the keyboard
    void setQuiet(bool on) { if (on != m_quiet) { m_quiet = on; emit quietChanged(); } }
    void serve(QLocalServer *server);
    bool m_remapping = false;
    QPointer<QQuickWindow> m_dropDown;
};

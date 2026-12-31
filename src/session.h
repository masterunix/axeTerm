// axeTerm - remembers the windows, and brings them back. GPL-3.0-or-later.
#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QQuickWindow>
#include <QSet>
#include <QSocketNotifier>
#include <QTimer>
#include <QVariant>
#include <sys/types.h>
#include <functional>
#include <mutex>

class App;
class TerminalView;

// Every axeTerm keeps a folder with what is open in it, always up to date, so that it does not
// matter how it ends:
//   <state>/axeterm/sessions/<number>/   lock        held as long as that axeTerm lives
//                                        state.json  windows, tabs, splits, what runs
//                                        <pane>      the text in a pane, <pane>.alt that of a full-screen program
// The next one takes over what belonged together at the end. Terminals themselves survive a crash
// or a restart with the help of "axectl keep", see keep.h.
class Session : public QObject {
    Q_OBJECT
public:
    enum Kind { Plain, Own, Drop }; // the user's windows, one opened for some program, the drop-down
    struct Found {
        bool any = false;           // there was something to take over
        QVariantList windows;
        QVariant drop;              // the drop-down window, for when it is asked for
        QList<QJsonObject> elsewhere; // { id, class }: need an axeTerm of their own
        QStringList sockets;        // where the programs taken over expect us
    };
    // What to type, or to run instead of a shell, to go on with the chat in this process.
    struct Resume { QString typed, direct; };

    explicit Session(App *app);
    ~Session() override;
    static Session *instance() { return s_self; }
    static QString root();
    static bool await(const QString &id);   // until the axeTerm that has it is gone
    static bool left(const QString &id);    // nobody has it
    static void heedSignals();
    static QJsonObject peek(const QString &id);
    static Resume resume(pid_t front, const QString &chat);

    void begin(Kind kind, const QJsonObject &start); // from now on we are remembered
    bool on() const { return m_lock >= 0; }
    Kind kind() const { return m_kind; }
    void becomePlain() { if (m_kind == Own) { m_kind = Plain; touch(); } }
    QString id() const { return m_id; }
    Found claim(Kind kind, const QString &only = {});
    QVariant reopen(QStringList *sockets);  // the window that was closed last, or nothing
    void closed(QQuickWindow *w, bool ended, bool killed);
    QJsonObject look(QQuickWindow *w, bool full = true); // a window as it is now. full: to go on with it, and not only to have another one like it
    void touch();                           // tabs, splits or windows changed
    void stir() { if (on() && !m_tick.isActive()) m_tick.start(); } // something was printed
    void saveText(TerminalView *t, bool last = true); // last: there may be no other chance
    void flush(bool texts);                 // now
    bool leave();                           // everything is safe for the next one, which may start
    void release();                         // the next one may have it
    bool resume();                          // nobody came. False if somebody did
    bool handsOver() const { return m_handsOver; } // to one that goes on at once: nothing is read or written until then
    bool quietly();                         // new windows with the title "axeterm-next" do not take the keyboard. False if the desktop does not know how
    // False if the desktop does not let us; otherwise `done` is called when they are where they belong.
    bool arrange(const QList<QQuickWindow *> &windows, const QVariantList &states, bool exactly, const std::function<void()> &done = {});

    // For the panes
    struct Past { QByteArray text, alternate, pictures; };
    Past past(const QString &pane);         // once
    bool alive(const QString &pane, int *fd, pid_t *pid); // once
    void hold(const QString &pane, int fd, pid_t pid);
    void holdAll();                         // once more, for everything that runs
    bool allKept();                         // the keeper is there and has them all
    void keeperGone();
    void letGo(const QString &pane);

private:
    struct Alive { int fd; pid_t pid; };
    void tick();                            // text goes to the disk when a pane falls quiet, and now and then while it does not
    void save();
    QJsonObject state() const;              // as it is written down
    bool put(QJsonObject state, quint64 number, bool sure); // from any thread, see session.cpp
    void store(const QJsonObject &state);   // without waiting for it
    QHash<QQuickWindow *, QJsonObject> places() const;
    void takeOver(const QString &dir, bool texts) const; // it is empty and gone afterwards
    void write(const QString &name, const std::function<QByteArray()> &what, const std::function<void(bool)> &then = {}); // a file of a pane. Empty: it is to go
    QJsonArray took() const;                // see session.cpp
    QHash<QString, QString> taken() const;
    void trimGone();
public:
    static QVariantMap sane(const QVariantMap &window); // a record of a window as it has to be, whatever happened to the file
private:
    void fetch(const QString &path);
    QStringList addresses(const QJsonArray &all) const;
    void end(bool forget);
    void dropTexts();
    bool m_begun = false, m_again = false, m_handsOver = false, m_released = false, m_quiet = false;
    QString file(const QString &name) const { return m_dir + '/' + name; }

    static Session *s_self;
    App *m_app;
    QString m_id, m_dir, m_keepPath;
    int m_lock = -1, m_keeper = -1;
    pid_t m_keeperPid = 0; // while it is a child of ours
    Kind m_kind = Plain;
    QJsonObject m_start;
    bool m_trouble = false; // something could not be written: try again, but not all the time
    QList<QPair<QString, int>> m_heritage;  // records of others, and their locks, until ours is on the disk and theirs are gone
    QList<QJsonObject> m_open, m_gone;      // windows as last seen; the closed ones, the latest last
    QByteArray m_written;                   // or on its way to the disk
    quint64 m_number = 0, m_put = 0;        // of the last one that was to be written, and of the last one that was
    std::mutex m_putting;
    struct Soon { int number = 0; std::function<QByteArray()> what; };
    QHash<QString, Soon> m_soon;            // files of panes that are on their way, for whoever asks for them before they are there
    int m_soonCount = 0;
    QHash<QString, Alive> m_alive;
    QSet<QString> m_held;                   // the keeper has these
    QTimer m_tick;
    QSocketNotifier *m_keeperEnds = nullptr;
    QElapsedTimer m_keeperAge;
    int m_quickEnds = 0;
    int m_lines = 0;                        // restore-lines, as the saved texts have it
    QElapsedTimer m_lastSave, m_lastPlaces;
    QHash<QQuickWindow *, QJsonObject> m_places;
    bool m_changed = false, m_placesOld = false;
    int m_arranging = 0; // windows are on their way to where they belong, and that is what counts
    bool placesDue() const;
};

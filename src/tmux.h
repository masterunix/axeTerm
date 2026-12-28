// axeTerm - tmux's control mode: its windows are our tabs, its panes our panes. GPL-3.0-or-later.
#pragma once
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QVariantMap>
#include <functional>
#include <utility>

class TerminalView;

// Lives while "tmux -CC" runs in a pane, the gateway. See "CONTROL MODE" in tmux(1).
class Tmux : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString session READ session NOTIFY sessionChanged)
    Q_PROPERTY(QString status MEMBER m_status NOTIFY statusChanged) // what its own line would say, after askStatus()
    Q_PROPERTY(bool resumed READ resumed CONSTANT)
public:
    explicit Tmux(TerminalView *gateway);
    QString session() const { return m_session; }
    bool resumed() const { return m_resumed; }
    Q_INVOKABLE QObject *gateway() const;
    // Takes what the gateway prints. Returns what comes after the end, if it ended.
    QByteArray read(const QByteArray &data);
    bool ended() const { return m_ended; }
    void abandon() { if (!std::exchange(m_ended, true)) emit finished({}); } // nothing more will come from there
    // Goes on with a connection that another axeTerm began. Nobody knows how far that one had read.
    void resume();

    void adopt(const QString &pane, TerminalView *view);
    void type(const QString &pane, const QByteArray &bytes);

    Q_INVOKABLE void run(const QString &command) { send(command.toUtf8(), {}); }
    Q_INVOKABLE void resize(int columns, int rows);
    Q_INVOKABLE void rename(const QString &window, const QString &name);
    Q_INVOKABLE void restart(const QString &pane); // what it began with, once more
    Q_INVOKABLE void askStatus();
    Q_INVOKABLE void listAll();                  // answers with listed
    Q_INVOKABLE void go(const QString &session, const QString &window);
    Q_INVOKABLE void newSession(const QString &name);
    Q_INVOKABLE void endSession(const QString &name);
    Q_INVOKABLE void detach() { run("detach-client"); }
    // { pane, columns, rows } or { across, ratio, a, b }
    static QVariantMap parseLayout(const QByteArray &layout);
    static QByteArray unescape(const QByteArray &text);
    struct Said { int first = 0; QString tty, program, folder; }; // of a pane: the process it began with, its terminal, what is in front, and where

signals:
    void sessionChanged();
    void statusChanged();
    void copied(const QString &text);
    void windowAdded(const QString &window, const QString &name, const QVariantMap &layout, bool active, const QString &pane); // the one in use there
    void windowChanged(const QString &window, const QVariantMap &layout);
    void windowClosed(const QString &window);
    void windowRenamed(const QString &window, const QString &name);
    void paneChosen(const QString &window, const QString &pane);
    void windowChosen(const QString &window);
    void listed(const QVariantList &windows);    // of all sessions: session, id, index, name, panes, here, active
    void finished(const QString &reason);

private:
    using Answer = std::function<void(const QList<QByteArray> &lines, bool ok)>;
    void send(const QByteArray &command, Answer then);
    void line(const QByteArray &l);
    void notice(const QByteArray &l);
    void listWindows(const QString &only = {});
    void fill(const QString &pane);

    TerminalView *m_gateway;
    QByteArray m_buffer;
    QList<Answer> m_waiting;
    QList<QByteArray> m_block;
    QByteArray m_blockId;
    QByteArray m_marker; // until it comes back, what we hear was meant for the one before us
    bool m_resumed = false, m_inBlock = false, m_ours = false, m_started = false, m_ended = false;
    QString m_session, m_reason, m_status;
    QSize m_size;
    struct Pane { QPointer<TerminalView> view; bool filled = false; };
    QHash<QString, Pane> m_panes;
    QHash<QString, Said> m_said; // often before there is a view for it, and only once
    void tell(const QString &pane);
    QHash<QString, QByteArray> m_windows; // id -> layout
};

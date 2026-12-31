// axeTerm - what scripts and plugins can ask for, and what they are told. GPL-3.0-or-later.
#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QVariantList>
#include <functional>

class TerminalView;
class QLocalSocket;

// Requests are {"id", "method", "params"}, answers {"id", "result"} or {"id", "error"},
// events {"event", ...}; one JSON object per line. docs/plugins.md has the list.
class Api : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList agents READ agents NOTIFY agentsChanged)
    Q_PROPERTY(QVariantList commands READ commands NOTIFY commandsChanged)   // plugins' own, for the palette
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)  // plugins' own, for the status bar
    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY pluginsChanged)
    Q_PROPERTY(bool claudeConnected READ claudeConnected NOTIFY claudeChanged)
    Q_PROPERTY(bool claudeInstalled READ claudeInstalled CONSTANT)
public:
    static Api *instance();
    explicit Api(QObject *parent = nullptr);
    ~Api() override;

    // Whoever runs in a pane may speak about that pane. Everything else is for
    // plugins, and for scripts if the configuration says so.
    enum Trust { Pane, Full };
    QJsonObject call(const QString &method, const QJsonObject &params, Trust trust, const QString &plugin, QString *error);
    void socketLine(QLocalSocket *socket, const QByteArray &line);
    void adopt(TerminalView *pane);
    void tell(const QString &event, QJsonObject what);

    QVariantList agents() const;
    QVariantList commands() const { return m_commands; }
    QString statusText() const;
    QVariantList plugins() const;
    bool claudeConnected() const;
    bool claudeInstalled() const;
    static QString pluginDir();

    // Python scripts in ~/.config/axeterm/scripts, without .py
    Q_INVOKABLE QStringList scripts() const;
    Q_INVOKABLE void runScript(const QString &name);
    void autostart();
    // Every other axeTerm is asked the same, each once, however many addresses it has. One that hangs holds up nobody.
    struct Answer { qint64 process = 0; QString address; QJsonObject result; QString error; QPointer<QLocalSocket> socket; }; // which is closed after `then`
    void askAll(const QString &method, const QJsonObject &params, int patience, const std::function<void(const QList<Answer> &)> &then);
    void askOne(const QString &address, const QString &method, const QJsonObject &params, int patience, const std::function<bool(qint64 process)> &wanted, const std::function<void(const Answer &)> &then); // whoever asks closes the socket
    std::function<void(const QVariantMap &from, const QStringList &to, int at, QString *wrong)> takeTabs; // which another axeTerm offers
    std::function<void(const QStringList &panes, const QVariantMap &to, QString *wrong)> sendTabs; // tabs of ours, to a window of another axeTerm
    std::function<QString(QLocalSocket *, const QString &config, bool byHand, QString *error)> handOver; // all our windows, to who asks. The record it finds them in
    std::function<QJsonArray(const QString &config)> places; // our windows in a few words, for whoever has a tab to give away
    static constexpr QLatin1StringView silence{"no answer"}; // the error of an axeTerm that is there and says nothing
    std::function<void(const QString &name, const std::function<void(const QString &wrong, qsizetype windows)> &)> saveWindows; // for axeterm --save-arrangement
    std::function<QJsonArray(const QString &config)> arrangement; // our windows, for one of all of them
    std::function<void(const QString &folder, const QString &command, const QString &title, bool hold)> openTab; // for axeterm --tab
    std::function<QJsonObject()> standing;       // which of several is meant: when it was used last, whether it has the drop-down window
    std::function<QVariantList(const QString &)> finder; // lines with that in it, in all our windows
    std::function<QVariantList()> outline;       // windows, tabs and panes
    std::function<TerminalView *()> inFront;
    Q_INVOKABLE void found() { m_found = true; } // a window says: that pane is one of mine
    Q_INVOKABLE void setPlugin(const QString &name, bool on);
    Q_INVOKABLE void runCommand(const QString &plugin, const QString &id, const QString &pane);
    Q_INVOKABLE void reveal(const QString &pane, const QString &look = {}, const QString &line = {}, int same = 0);
    // Every window may be an axeTerm of its own, as on Omarchy: what the agents of the others do is asked while somebody wants to know.
    Q_INVOKABLE void askOthers() { ask({}); }
    Q_INVOKABLE void forgetOthers();
    Q_INVOKABLE void visit(const QVariantMap &what); // a pane, wherever its window is. look: search for that there
    Q_INVOKABLE void find(const QString &text);      // in all other axeTerms, see foundElsewhere()
    Q_INVOKABLE void visitNext();
    QVariantMap nextAgent() const; // who waits longest: asking first, then finished
    Q_INVOKABLE void connectClaude(bool on);

signals:
    void agentsChanged();
    void commandsChanged();
    void statusTextChanged();
    void pluginsChanged();
    void claudeChanged();
    void said(const QString &text);          // for the person in front
    void revealPane(QObject *pane, const QString &look, const QString &line, int same);
    void foundElsewhere(const QString &text, const QVariantList &hits);
    void performIn(QObject *pane, const QString &action);

private:
    struct Plugin { QProcess *process = nullptr; int crashes = 0; bool stopping = false; QString error; };
    void syncPlugins();
    void startPlugin(const QString &name);
    void stopPlugin(const QString &name);
    void pluginLine(const QString &name, const QByteArray &line);
    void forget(const QString &plugin);
    static QString programOf(const QString &plugin);
    QJsonObject describe(TerminalView *t) const;
    QVariantList ownAgents() const;
    void ask(const std::function<void()> &then);
    QMap<qint64, QVariantList> m_others; // by process
    QMap<QString, Plugin> m_plugins;
    QVariantList m_commands;
    QMap<QString, QString> m_status;
    void startScript(const QString &file);
    QSet<QString> m_cookies;            // handed out, and not used yet
    QSet<QLocalSocket *> m_trusted;     // scripts we started
    QHash<QLocalSocket *, QSet<QString>> m_listeners; // empty set: everything
    QString m_made;      // the pane that came last
    bool m_found = false;
};

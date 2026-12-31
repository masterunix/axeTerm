// axeTerm - what scripts and plugins can ask for, and what they are told. GPL-3.0-or-later.
#include "ai.h"
#include "api.h"
#include "app.h"
#include "config.h"
#include "platform.h"
#include "terminalview.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <unistd.h>

static Api *g_api = nullptr;
Api *Api::instance() { return g_api; }

Api::Api(QObject *parent) : QObject(parent)
{
    g_api = this;
    connect(Config::instance(), &Config::changed, this, &Api::syncPlugins);
    QTimer::singleShot(0, this, &Api::syncPlugins);
}

Api::~Api()
{
    for (const QString &n : m_plugins.keys()) stopPlugin(n);
    g_api = nullptr;
}

static QByteArray line(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'; }

// ---- requests -------------------------------------------------------------------

QJsonObject Api::describe(TerminalView *t) const
{
    return {{"pane", t->paneId()}, {"title", t->title()}, {"folder", t->currentDirectory()}, {"process", t->process()},
            {"focused", t->hasActiveFocus()}, {"last_focus", t->lastFocus()}, {"columns", t->gridSize().width()}, {"rows", t->gridSize().height()},
            {"running", t->running()}, {"host", t->sshHost()}, {"agent", QJsonObject::fromVariantMap(t->agent())}};
}

QJsonObject Api::call(const QString &method, const QJsonObject &p, Trust trust, const QString &plugin, QString *error)
{
    auto fail = [&](const QString &why) { *error = why; return QJsonObject(); };
    const QJsonObject ok{{"ok", true}};
    const QString id = p.value("pane").toString(), text = p.value("text").toString();
    TerminalView *t = TerminalView::panes().value(id);

    static const QStringList forPanes = {"hook", "status", "title", "badge", "tab_color", "notify", "ssh"};
    if (forPanes.contains(method)) {
        if (!t) return fail("no such pane");
        if (method == "hook") t->agentHook(p.value("agent").toString(), p.value("event").toObject());
        else if (method == "status") {
            static const QStringList states = {"idle", "working", "waiting", "done", "failed", "none"};
            const QString s = p.value("state").toString();
            if (!states.contains(s)) return fail("state is one of " + states.join(", "));
            t->agentStatus(p.value("agent").toString("agent").left(30), s, text.left(200), p.value("task").toString().left(80));
        }
        else if (method == "ssh") {
            QStringList args;
            for (const QJsonValue &a : p.value("args").toArray()) args << a.toString();
            t->setSsh(p.value("host").toString(), args);
        }
        else if (method == "title") t->setProperty("givenTitle", text.simplified().left(200));
        else if (method == "badge") t->setProperty("givenBadge", text.simplified().left(100));
        else if (method == "tab_color") {
            if (!text.isEmpty() && !QColor::isValidColorName(text)) return fail("not a color");
            t->setProperty("givenColor", text);
        }
        else emit t->notification(p.value("title").toString("axeTerm").left(100), p.value("body").toString().left(500));
        return ok;
    }

    if (trust != Full) return fail("not allowed: set \"api = true\" in the configuration to let scripts do this");
    if (method == "list") {
        // As they are in the windows and tabs, then what is hidden
        QStringList order;
        if (outline) for (const QVariant &w : outline())
            for (const QVariant &tab : w.toMap()["tabs"].toList()) order << tab.toMap()["panes"].toStringList();
        QStringList rest = TerminalView::panes().keys();
        rest.sort();
        for (const QString &id : std::as_const(rest)) if (!order.contains(id)) order << id;
        QJsonArray l;
        for (const QString &id : std::as_const(order)) if (auto *v = TerminalView::panes().value(id)) l << describe(v);
        return {{"panes", l}};
    }
    if (method == "windows") return {{"windows", outline ? QJsonArray::fromVariantList(outline()) : QJsonArray()}};
    if (method == "option") {
        const QString name = p.value("name").toString();
        auto *cfg = Config::instance();
        if (!cfg->value(name).isValid()) return fail("no such option");
        if (p.contains("value")) cfg->set(name, p.value("value").toVariant());
        return {{"value", QJsonValue::fromVariant(cfg->value(name))}};
    }
    if (method == "log") { qInfo("%s: %s", qPrintable(plugin), qPrintable(text)); return ok; }
    if (method == "say") { emit said(text.left(300)); return ok; }
    if (method == "command") { // an entry in the command palette
        if (plugin.isEmpty()) return fail("only plugins have commands");
        const QString own = p.value("id").toString(), title = p.value("title").toString();
        if (own.isEmpty() || title.isEmpty()) return fail("needs id and title");
        m_commands.removeIf([&](const QVariant &c) { return c.toMap()["plugin"] == plugin && c.toMap()["id"] == own; });
        m_commands << QVariantMap{{"plugin", plugin}, {"id", own}, {"title", title.left(100)}};
        emit commandsChanged();
        return ok;
    }
    if (method == "status_bar") {
        if (plugin.isEmpty()) return fail("only plugins have a place in the status bar");
        m_status[plugin] = text.simplified().left(80);
        emit statusTextChanged();
        return ok;
    }
    if (method == "action") {
        const QString what = p.value("action").toString();
        if (what.isEmpty()) return fail("needs action");
        if (!id.isEmpty() && !t) return fail("no such pane");
        // A new pane is the answer, wherever the focus is by now: a new window gets it later.
        m_made.clear();
        m_found = !t;
        emit performIn(t, what);
        if (!m_found) return fail("the pane is in no window");
        auto *now = inFront ? inFront() : nullptr;
        return {{"ok", true}, {"pane", !m_made.isEmpty() ? m_made : now ? now->paneId() : QString()}};
    }
    auto hide = [&](const QString &s) { return p.value("redact").toBool() && Config::instance()->value("ai-redact").toBool() ? Ai::redact(s) : s; };
    if (!t) return fail(QStringList{"text", "send", "focus", "last_run"}.contains(method) ? "no such pane" : "unknown method " + method);
    if (method == "text") {
        const QString what = p.value("what").toString("all");
        QString out = what == "selection" ? t->selectedText() : t->screenText();
        if (what == "screen") out = t->visibleRows().join('\n');
        return {{"text", hide(out)}};
    }
    if (method == "last_run") {
        QVariantMap r = t->lastRun();
        for (const char *k : {"command", "output"}) r[k] = hide(r.value(k).toString());
        return QJsonObject::fromVariantMap(r);
    }
    if (method == "send") {
        if (!(p.value("paste").toBool() ? t->pasteText(text, true) : t->sendBytes(text.toUtf8()))) return fail(t->ended() ? "the pane takes no input: its program has ended" : "the pane takes no input: it is read-only, or the one tmux talks to us through");
        return ok;
    }
    if (method == "focus") {
        m_found = false;
        emit revealPane(t, {}, {}, 0);
        return m_found ? ok : fail("the pane is in no window");
    }
    return fail("unknown method " + method);
}

void Api::socketLine(QLocalSocket *s, const QByteArray &raw)
{
    QJsonParseError bad;
    const QJsonObject in = QJsonDocument::fromJson(raw, &bad).object();
    QJsonObject out;
    if (in.contains("id")) out["id"] = in["id"];
    QString error;
    const Trust trust = m_trusted.contains(s) || Config::instance()->value("api").toBool() ? Full : Pane;
    if (bad.error != QJsonParseError::NoError) error = bad.errorString();
    else if (in.value("method").toString() == "hello") { // a script of ours: its cookie is good for one connection
        if (m_cookies.remove(in.value("params").toObject().value("cookie").toString())) {
            m_trusted << s;
            connect(s, &QObject::destroyed, this, [this, s] { m_trusted.remove(s); });
            out["result"] = QJsonObject{{"ok", true}};
        } else error = "not a cookie of mine";
    }
    else if (const QString what = in.value("method").toString(); QStringList{"agents", "visit", "find", "standing", "places", "hand_over", "arrangement", "send_tabs", "take_tabs", "open_tab"}.contains(what)) { // between axeTerms
        const QJsonObject p = in.value("params").toObject();
        if (Pty::processName(pid_t(Platform::peer(*s))) != Pty::processName(getpid())) error = "only another axeTerm may ask that";
        else if (what == "agents") out["result"] = QJsonObject{{"process", qint64(getpid())}, {"agents", QJsonArray::fromVariantList(ownAgents())}};
        else if (what == "places") out["result"] = QJsonObject{{"windows", places(p.value("config").toString())}};
        else if (what == "arrangement") out["result"] = QJsonObject{{"windows", arrangement(p.value("config").toString())}};
        else if (what == "hand_over") out["result"] = QJsonObject{{"session", handOver(s, p.value("config").toString(), p.value("byHand").toBool(), &error)}};
        else if (what == "take_tabs") { const auto texts = [&](const char *k) { QStringList l; for (const QJsonValue &v : p.value(QLatin1StringView(k)).toArray()) l << v.toString(); return l; }; takeTabs({{"address", p.value("address").toString()}, {"process", 0}, {"panes", texts("panes")}}, texts("to"), p.value("at").toInt(-1), &error); out["result"] = QJsonObject{{"ok", true}}; }
        else if (what == "send_tabs") { QStringList panes; for (const QJsonValue &v : p.value("panes").toArray()) panes << v.toString(); sendTabs(panes, p.value("to").toObject().toVariantMap(), &error); out["result"] = QJsonObject{{"ok", true}}; }
        else if (what == "standing") out["result"] = standing();
        else if (what == "open_tab") { openTab(p.value("folder").toString(), p.value("command").toString(), p.value("title").toString(), p.value("hold").toBool()); out["result"] = QJsonObject{{"ok", true}}; }
        else if (what == "find") out["result"] = QJsonObject{{"hits", QJsonArray::fromVariantList(finder(p.value("text").toString()))}};
        else { reveal(p.value("pane").toString(), p.value("look").toString(), p.value("line").toString(), p.value("same").toInt()); out["result"] = QJsonObject{{"ok", true}}; }
    }
    else if (in.value("method").toString() == "save_arrangement") { // the answer comes when it is done
        if (Pty::processName(pid_t(Platform::peer(*s))) != Pty::processName(getpid())) error = "only another axeTerm may ask that";
        else {
            saveWindows(in.value("params").toObject().value("name").toString(), [out, to = QPointer(s)](const QString &wrong, qsizetype windows) mutable {
                if (!to) return;
                if (wrong.isEmpty()) out["result"] = QJsonObject{{"windows", windows}}; else out["error"] = wrong;
                to->write(line(out));
                to->flush();
            });
            return;
        }
    }
    else if (in.value("method").toString() == "subscribe") {
        if (trust != Full) error = "not allowed: set \"api = true\" in the configuration to let scripts do this";
        else {
            QSet<QString> want;
            for (const QJsonValue &v : in.value("params").toObject().value("events").toArray()) want << v.toString();
            if (!m_listeners.contains(s)) connect(s, &QObject::destroyed, this, [this, s] { m_listeners.remove(s); });
            m_listeners[s] = want;
            out["result"] = QJsonObject{{"ok", true}};
        }
    } else {
        out["result"] = call(in.value("method").toString(), in.value("params").toObject(), trust, {}, &error);
    }
    if (!error.isEmpty()) { out.remove("result"); out["error"] = error; }
    s->write(line(out));
    s->flush();
}

// ---- scripts ---------------------------------------------------------------------

static QString scriptDir() { return QFileInfo(Config::instance()->path()).absolutePath() + "/scripts"; }

QStringList Api::scripts() const
{
    QStringList l;
    for (const QFileInfo &i : QDir(scriptDir()).entryInfoList({"*.py"}, QDir::Files, QDir::Name)) l << i.completeBaseName();
    return l;
}

void Api::runScript(const QString &name)
{
    if (scripts().contains(name)) startScript(scriptDir() + '/' + name + ".py");
    else emit said(tr("There is no script %1 in %2").arg(name, scriptDir()));
}

void Api::autostart()
{
    for (const QFileInfo &i : QDir(scriptDir() + "/autostart").entryInfoList({"*.py"}, QDir::Files, QDir::Name)) startScript(i.absoluteFilePath());
}

void Api::startScript(const QString &file)
{
    auto *p = new QProcess(this);
    auto env = QProcessEnvironment::systemEnvironment();
    const QString cookie = QUuid::createUuid().toString(QUuid::Id128) + QUuid::createUuid().toString(QUuid::Id128);
    m_cookies << cookie;
    env.insert("AXETERM_COOKIE", cookie);
    env.insert("AXETERM_SOCKET", App::ownSocket());
    env.insert("PYTHONPATH", Platform::python() + (env.contains("PYTHONPATH") ? ':' + env.value("PYTHONPATH") : QString()));
    p->setProcessEnvironment(env);
    p->setWorkingDirectory(QFileInfo(file).absolutePath());
    p->setStandardInputFile(QProcess::nullDevice());
    const QString name = QFileInfo(file).completeBaseName();
    connect(p, &QProcess::finished, this, [this, p, name, cookie](int code) {
        m_cookies.remove(cookie);
        const QString why = QString::fromUtf8(p->readAllStandardError()).trimmed().section('\n', -1);
        if (code) emit said(tr("The script %1 failed: %2").arg(name, why.right(200)));
        p->deleteLater();
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) { emit said(tr("Python 3 is not installed")); p->deleteLater(); } });
    p->start("python3", {file});
}

// ---- events ---------------------------------------------------------------------

void Api::tell(const QString &event, QJsonObject what)
{
    if (m_plugins.isEmpty() && m_listeners.isEmpty()) return;
    what["event"] = event;
    const QByteArray l = line(what);
    for (const Plugin &p : std::as_const(m_plugins))
        // One that does not read is not allowed to fill our memory.
        if (p.process && p.process->state() == QProcess::Running && p.process->bytesToWrite() < (1 << 20)) p.process->write(l);
    for (auto it = m_listeners.cbegin(); it != m_listeners.cend(); ++it)
        if ((it.value().isEmpty() || it.value().contains(event)) && it.key()->bytesToWrite() < (1 << 20)) { it.key()->write(l); it.key()->flush(); }
}

void Api::adopt(TerminalView *t)
{
    const QString id = t->paneId();
    m_made = id;
    tell("pane_opened", {{"pane", id}});
    connect(t, &QObject::destroyed, this, [this, id] { tell("pane_closed", {{"pane", id}}); emit agentsChanged(); });
    connect(t, &TerminalView::titleChanged, this, [this, t, id] { tell("title", {{"pane", id}, {"title", t->title()}}); });
    connect(t, &TerminalView::cwdChanged, this, [this, t, id] { tell("folder", {{"pane", id}, {"folder", t->cwd()}}); });
    connect(t, &TerminalView::processChanged, this, [this, t, id] { tell("process", {{"pane", id}, {"process", t->process()}}); });
    connect(t, &TerminalView::bell, this, [this, id] { tell("bell", {{"pane", id}}); });
    connect(t, &TerminalView::commandStarted, this, [this, id](const QString &c) { tell("command_started", {{"pane", id}, {"command", c}}); });
    connect(t, &TerminalView::commandFinished, this, [this, id](int code, int secs, const QString &command) {
        tell("command_finished", {{"pane", id}, {"command", command}, {"exit_code", code}, {"seconds", secs}});
    });
    connect(t, &QQuickItem::activeFocusChanged, this, [this, id](bool on) { if (on) tell("focus", {{"pane", id}}); });
    connect(t, &TerminalView::agentChanged, this, [this, t, id] {
        tell("agent", {{"pane", id}, {"agent", QJsonObject::fromVariantMap(t->agent())}});
        emit agentsChanged();
    });
}

QVariantList Api::ownAgents() const
{
    QVariantList l;
    for (auto *t : TerminalView::panes()) {
        QVariantMap a = t->agent();
        if (a.isEmpty()) continue;
        a["pane"] = t->paneId();
        a["folder"] = t->folder();
        a["path"] = t->sshHost().isEmpty() ? t->currentDirectory() : QString();
        a["title"] = t->title();
        a["focused"] = t->hasActiveFocus();
        l << a;
    }
    return l;
}

QVariantList Api::agents() const
{
    static const QStringList order = {"waiting", "failed", "done", "working", "idle"};
    QVariantList l = ownAgents();
    for (const QVariantList &theirs : m_others) l << theirs;
    std::sort(l.begin(), l.end(), [&](const QVariant &x, const QVariant &y) {
        const QVariantMap a = x.toMap(), b = y.toMap();
        const auto i = order.indexOf(a["state"].toString()), j = order.indexOf(b["state"].toString());
        return i != j ? i < j : a["since"].toLongLong() < b["since"].toLongLong();
    });
    return l;
}

QVariantMap Api::nextAgent() const
{
    for (const QVariant &v : agents()) {
        const QVariantMap a = v.toMap();
        const QString s = a["state"].toString();
        if (!a["focused"].toBool() && (s == "waiting" || ((s == "done" || s == "failed") && a["unseen"].toBool()))) return a;
    }
    return {};
}

void Api::askOne(const QString &address, const QString &method, const QJsonObject &params, int patience, const std::function<bool(qint64)> &wanted, const std::function<void(const Answer &)> &then)
{
    auto *s = new QLocalSocket(this);
    const auto answer = std::make_shared<Answer>();
    answer->address = address;
    const auto done = [s, answer, then](const QString &error, const QJsonObject &result = {}) {
        if (s->property("done").toBool()) return;
        s->setProperty("done", true);
        answer->error = error;
        answer->result = result;
        if (error.isEmpty()) answer->socket = s;
        else s->deleteLater();
        then(*answer);
    };
    connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
    connect(s, &QLocalSocket::connected, s, [s, answer, wanted, done, method, params] {
        answer->process = Platform::peer(*s);
        if (wanted && !wanted(answer->process)) { answer->process = 0; done("not wanted"); return; }
        s->write(line({{"id", 1}, {"method", method}, {"params", params}}));
    });
    connect(s, &QLocalSocket::readyRead, s, [s, done] {
        if (s->property("done").toBool() || !s->canReadLine()) return;
        const QJsonObject r = QJsonDocument::fromJson(s->readLine()).object();
        done(r.value("error").toString(), r.value("result").toObject());
    });
    connect(s, &QLocalSocket::errorOccurred, s, [answer, done] { done(answer->process ? "it is gone" : "nobody is there"); });
    QTimer::singleShot(patience, s, [done] { done(silence); });
    s->connectToServer(address);
}

void Api::askAll(const QString &method, const QJsonObject &params, int patience, const std::function<void(const QList<Answer> &)> &then)
{
    struct Round { int left = 1; QSet<qint64> asked{getpid()}; QList<Answer> got; };
    const auto round = std::make_shared<Round>();
    const auto one = [round, then] {
        if (--round->left) return;
        then(round->got);
        for (const Answer &a : std::as_const(round->got)) if (a.socket) a.socket->disconnectFromServer();
    };
    const QFileInfo main(App::socketName());
    for (const QString &name : main.dir().entryList({main.fileName() + '*'}, QDir::System | QDir::Files)) {
        const QString path = main.dir().filePath(name);
        if (path == App::ownSocket()) continue;
        ++round->left;
        askOne(path, method, params, patience, [round](qint64 process) {
            if (process > 0 && round->asked.contains(process)) return false;
            round->asked << process;
            return true;
        }, [round, one](const Answer &a) { if (a.process) round->got << a; one(); });
    }
    one();
}

void Api::ask(const std::function<void()> &then)
{
    askAll("agents", {}, 300, [this, then](const QList<Answer> &all) {
        QMap<qint64, QVariantList> got;
        for (const Answer &o : all) {
            QVariantList l;
            for (const QJsonValue &v : o.result.value("agents").toArray()) { QVariantMap a = v.toObject().toVariantMap(); a["address"] = o.address; a["focused"] = false; l << a; }
            if (!l.isEmpty()) got[o.process] = l;
        }
        if (got != m_others) { m_others = got; emit agentsChanged(); }
        if (then) then();
    });
}

void Api::forgetOthers() { if (!m_others.isEmpty()) { m_others.clear(); emit agentsChanged(); } }

void Api::visit(const QVariantMap &what)
{
    const QString pane = what["pane"].toString(), look = what["look"].toString(), path = what["address"].toString(), said = what["line"].toString();
    const int same = what["same"].toInt();
    if (path.isEmpty()) { reveal(pane, look, said, same); return; }
    auto *s = new QLocalSocket(this);
    connect(s, &QLocalSocket::connected, s, [s, pane, look, said, same] { s->write(line({{"id", 1}, {"method", "visit"}, {"params", QJsonObject{{"pane", pane}, {"look", look}, {"line", said}, {"same", same}}}})); });
    connect(s, &QLocalSocket::readyRead, s, &QObject::deleteLater);
    connect(s, &QLocalSocket::errorOccurred, s, &QObject::deleteLater);
    QTimer::singleShot(3000, s, &QObject::deleteLater);
    s->connectToServer(path);
}

void Api::visitNext()
{
    ask([this] {
        const QVariantMap a = nextAgent();
        if (a.isEmpty()) emit said(tr("No agent needs you"));
        else visit(a);
        forgetOthers();
    });
}

void Api::reveal(const QString &pane, const QString &look, const QString &line, int same) { if (auto *t = TerminalView::panes().value(pane)) emit revealPane(t, look, line, same); }

void Api::find(const QString &text)
{
    if (text.isEmpty()) return;
    askAll("find", {{"text", text}}, 2000, [this, text](const QList<Answer> &all) {
        QVariantList l;
        for (const Answer &a : all)
            for (const QJsonValue &v : a.result.value("hits").toArray()) { QVariantMap h = v.toObject().toVariantMap(); h["address"] = a.address; l << h; }
        if (!l.isEmpty()) emit foundElsewhere(text, l);
    });
}

// ---- plugins ----------------------------------------------------------------------

QString Api::pluginDir() { return QFileInfo(Config::instance()->path()).absolutePath() + "/plugins"; }

// A plugin is an executable file, or a folder with an executable called "main" in it.
QString Api::programOf(const QString &name)
{
    if (name.isEmpty() || name.contains('/') || name.startsWith('.')) return {};
    const QDir dir(pluginDir());
    const QFileInfo own(dir.filePath(name));
    if (own.isFile()) return own.isExecutable() ? own.absoluteFilePath() : QString();
    for (const QFileInfo &i : QDir(own.absoluteFilePath()).entryInfoList({"main", "main.*"}, QDir::Files))
        if (i.isExecutable()) return i.absoluteFilePath();
    return {};
}

QVariantList Api::plugins() const
{
    QStringList names;
    for (const QFileInfo &i : QDir(pluginDir()).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) names << i.fileName();
    const QStringList on = Config::instance()->list("plugin");
    for (const QString &n : on) if (!names.contains(n)) names << n;
    QVariantList l;
    for (const QString &n : std::as_const(names)) {
        const Plugin p = m_plugins.value(n);
        l << QVariantMap{{"name", n}, {"on", on.contains(n)}, {"running", p.process && p.process->state() == QProcess::Running},
                         {"error", !p.error.isEmpty() ? p.error : programOf(n).isEmpty() ? tr("nothing executable there") : QString()}};
    }
    return l;
}

void Api::setPlugin(const QString &name, bool on)
{
    if (on && m_plugins.contains(name) && !m_plugins[name].process) m_plugins.remove(name); // forget old failures
    Config::instance()->setListed("plugin", name, on);
}

void Api::syncPlugins()
{
    const QStringList want = Config::instance()->list("plugin");
    bool changed = false;
    for (const QString &n : m_plugins.keys())
        if (!want.contains(n)) { stopPlugin(n); changed = true; }
    for (const QString &n : want)
        if (!m_plugins.contains(n)) { startPlugin(n); changed = true; }
    if (changed) emit pluginsChanged();
}

void Api::startPlugin(const QString &name)
{
    Plugin &p = m_plugins[name];
    const QString program = programOf(name);
    if (program.isEmpty()) { p.error = tr("nothing executable called that in %1").arg(pluginDir()); return; }
    p.stopping = false;
    p.process = new QProcess(this);
    QProcess *proc = p.process;
    proc->setWorkingDirectory(QFileInfo(program).absolutePath());
    proc->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    connect(proc, &QProcess::readyReadStandardOutput, this, [this, name, proc] {
        while (proc->canReadLine()) pluginLine(name, proc->readLine());
        if (proc->bytesAvailable() > (8 << 20)) proc->kill(); // that is no line
    });
    connect(proc, &QProcess::started, this, &Api::pluginsChanged);
    auto ended = [this, name, proc] {
        if (m_plugins.value(name).process != proc) return;
        Plugin &p = m_plugins[name];
        p.process = nullptr;
        forget(name);
        proc->deleteLater();
        if (p.stopping) return;
        if (++p.crashes < 3) {
            p.error = tr("ended, starting it again");
            QTimer::singleShot(1000 * p.crashes, this, [this, name] { if (m_plugins.contains(name) && !m_plugins[name].process) startPlugin(name); });
        } else {
            p.error = tr("ended three times, given up");
            emit said(tr("The plugin %1 keeps ending").arg(name));
        }
        emit pluginsChanged();
    };
    connect(proc, &QProcess::finished, this, ended);
    connect(proc, &QProcess::errorOccurred, this, [ended](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) ended(); });
    p.error.clear();
    proc->start(program, QStringList());
    proc->write(line({{"event", "hello"}, {"version", AXETERM_VERSION}, {"name", name}, {"folder", QFileInfo(program).absolutePath()}}));
}

void Api::stopPlugin(const QString &name)
{
    const Plugin p = m_plugins.take(name);
    forget(name);
    if (!p.process) return;
    p.process->disconnect(this);
    p.process->closeWriteChannel(); // the polite way: end of input
    p.process->terminate();
    if (!p.process->waitForFinished(300)) p.process->kill();
    p.process->waitForFinished(200);
    p.process->deleteLater();
}

void Api::forget(const QString &plugin)
{
    if (m_commands.removeIf([&](const QVariant &c) { return c.toMap()["plugin"] == plugin; })) emit commandsChanged();
    if (m_status.remove(plugin)) emit statusTextChanged();
}

void Api::pluginLine(const QString &name, const QByteArray &raw)
{
    const QJsonObject in = QJsonDocument::fromJson(raw).object();
    if (in.isEmpty()) return;
    QString error;
    QJsonObject out, result = call(in.value("method").toString(), in.value("params").toObject(), Full, name, &error);
    if (!in.contains("id") && error.isEmpty()) return;
    if (in.contains("id")) out["id"] = in["id"];
    if (error.isEmpty()) out["result"] = result;
    else out["error"] = error;
    if (auto *p = m_plugins.value(name).process) p->write(line(out));
}

void Api::runCommand(const QString &plugin, const QString &id, const QString &pane)
{
    if (auto *p = m_plugins.value(plugin).process) p->write(line({{"event", "command"}, {"id", id}, {"pane", pane}}));
}

QString Api::statusText() const
{
    QStringList l;
    for (const QString &s : m_status) if (!s.isEmpty()) l << s;
    return l.join("  ");
}

// ---- Claude Code -------------------------------------------------------------------

static QString claudeDir()
{
    const QString d = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
    return d.isEmpty() ? QDir::homePath() + "/.claude" : d;
}

bool Api::claudeInstalled() const { return !QStandardPaths::findExecutable("claude").isEmpty(); }

bool Api::claudeConnected() const
{
    QFile f(claudeDir() + "/settings.json");
    return f.open(QIODevice::ReadOnly) && QJsonDocument::fromJson(f.readAll()).object().value("enabledPlugins").toObject().value("axeterm@axeterm").toBool();
}

// Claude Code's own plugin commands do the work, so that its settings are never
// edited from outside and "claude plugin" can undo it.
void Api::connectClaude(bool on)
{
    const QString claude = QStandardPaths::findExecutable("claude");
    if (claude.isEmpty()) { emit said(tr("Claude Code is not installed")); return; }
    QList<QStringList> steps;
    if (on) steps = {{"plugin", "marketplace", "add", Platform::claudePlugin()}, {"plugin", "install", "axeterm@axeterm"}};
    else steps = {{"plugin", "uninstall", "axeterm@axeterm"}, {"plugin", "marketplace", "remove", "axeterm"}};
    auto *p = new QProcess(this);
    p->setProcessChannelMode(QProcess::MergedChannels);
    p->setStandardInputFile(QProcess::nullDevice());
    p->setWorkingDirectory(QDir::homePath());
    auto left = std::make_shared<QList<QStringList>>(steps);
    auto next = [this, p, left, claude, on](int code) {
        if (code != 0) {
            const QString why = QString::fromUtf8(p->readAll()).simplified();
            emit said(tr("Claude Code said: %1").arg(why.right(200)));
        } else if (!left->isEmpty()) {
            p->start(claude, left->takeFirst());
            return;
        } else {
            emit said(on ? tr("Connected. Claude sessions started from now on report here") : tr("Disconnected from Claude Code"));
        }
        p->deleteLater();
        emit claudeChanged();
    };
    connect(p, &QProcess::finished, this, [next](int code) { next(code); });
    p->start(claude, left->takeFirst());
}

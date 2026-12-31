// axeTerm - windows, shortcuts, remote control. GPL-3.0-or-later.
#include "unit.h"
#include "ai.h"
#include "api.h"
#include "app.h"
#ifdef Q_OS_MACOS
#include "macmenu.h"
#endif
#include "blur.h"
#include "config.h"
#include "fonts.h"
#include "platform.h"
#include "session.h"
#include "terminalview.h"
#include "writer.h"
#include <QClipboard>
#include <QCryptographicHash>
#include <QDrag>
#include <QMimeData>
#include <QPainter>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLockFile>
#include <QLibraryInfo>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
#include <QCursor>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef AXETERM_LAYER_SHELL
#include <LayerShellQt/Window>
#endif

App::App(QQmlEngine *engine, Config *config) : m_component(engine), m_pane(engine)
{
    m_session = new Session(this);
    m_notesTimer.setSingleShot(true);
    m_notesTimer.setInterval(500);
    connect(&m_notesTimer, &QTimer::timeout, this, &App::writeNotes);
    connect(Config::instance(), &Config::changed, this, [this] { countBells(); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { writeAll(); if (m_badge) qGuiApp->setBadgeNumber(0); });
    m_foldersTimer.setSingleShot(true);
    connect(&m_foldersTimer, &QTimer::timeout, this, &App::writeFolders);
    qmlRegisterType<PixelRatio>("AxeTerm", 1, 0, "PixelRatio");
    qmlRegisterType<TerminalView>("AxeTerm", 1, 0, "TerminalView");
    qmlRegisterSingletonInstance("AxeTerm", 1, 0, "Config", config);
    qmlRegisterSingletonInstance("AxeTerm", 1, 0, "App", this);
    qmlRegisterSingletonInstance("AxeTerm", 1, 0, "Api", new Api(this));
    Api::instance()->inFront = [this]() -> TerminalView * { auto *w = front(); return w ? qobject_cast<TerminalView *>(w->property("term").value<QObject *>()) : nullptr; };
    Api::instance()->outline = [this] {
        QVariantList l;
        for (const auto &w : std::as_const(m_windows)) {
            QVariant v;
            if (w && QMetaObject::invokeMethod(w, "outline", Q_RETURN_ARG(QVariant, v))) l << (v.canConvert<QJSValue>() ? v.value<QJSValue>().toVariant() : v);
        }
        return l;
    };
    Api::instance()->standing = [this] {
        double used = 0;
        bool active = false;
        for (const auto &w : std::as_const(m_windows)) if (w) { used = qMax(used, w->property("used").toDouble()); active |= w->isActive(); }
        return QJsonObject{{"used", used}, {"active", active}, {"drop", m_dropDown || !m_dropState.isEmpty()}, {"special", special()}};
    };
    Api::instance()->openTab = [this](const QString &folder, const QString &command, const QString &title, bool hold) {
        QQuickWindow *best = nullptr; // the one used last, and the drop-down only if there is no other
        const auto rank = [this](QQuickWindow *w) { return std::pair(w != m_dropDown, w->isActive() ? 1e15 : w->property("used").toDouble()); };
        for (const auto &w : std::as_const(m_windows)) if (w && (!best || rank(w) > rank(best))) best = w;
        if (!best || best == m_dropDown) { firstWindow = {{"fixedTitle", title}, {"hold", hold}}; newWindow(folder, command); return; }
        QMetaObject::invokeMethod(best, "openProgram", Q_ARG(QVariant, folder), Q_ARG(QVariant, command), Q_ARG(QVariant, title), Q_ARG(QVariant, hold));
    };
    Api::instance()->finder = [this](const QString &text) {
        QVariantList l;
        for (const QVariant &w : windows()) {
            QVariant v;
            if (QMetaObject::invokeMethod(w.value<QQuickWindow *>(), "findAll", Q_RETURN_ARG(QVariant, v), Q_ARG(QVariant, text))) l << (v.canConvert<QJSValue>() ? v.value<QJSValue>().toVariant() : v).toList();
        }
        return l;
    };
    Api::instance()->handOver = [this](QLocalSocket *to, const QString &config, bool byHand, QString *error) { return handOver(to, config, byHand, error); };
    Api::instance()->takeTabs = [this](const QVariantMap &from, const QStringList &to, int at, QString *wrong) { takeTabs(from, to, at, wrong); };
    Api::instance()->sendTabs = [this](const QStringList &panes, const QVariantMap &to, QString *wrong) { sendTabs(panes, to, wrong); };
    Api::instance()->places = [this](const QString &config) { return m_session->on() && m_session->kind() != Session::Drop && config == Config::instance()->path() ? places() : QJsonArray(); };
    Api::instance()->saveWindows = [this](const QString &name, const Saved &done) { saveWindows(name, done); };
    Api::instance()->arrangement = [this](const QString &config) { return m_session->kind() == Session::Plain && config == Config::instance()->path() ? windowStates() : QJsonArray(); };
    TerminalView::installAccess();
    qmlRegisterType<Ai>("AxeTerm", 1, 0, "Ai");
    connect(Api::instance(), &Api::performIn, this, [this](QObject *pane, const QString &what) {
        if (auto *w = front(); w && !pane) emit action(w, what); // the windows see to the others themselves
    });
    Fonts::fallback();

    qApp->installEventFilter(this);
    serve(&m_server);
#ifdef Q_OS_MACOS
    // After the first window, which nobody should wait for
    if (QGuiApplication::platformName() == "cocoa") QTimer::singleShot(0, this, [this, engine] { new MacMenu(engine, this); });
#endif
}

void App::serve(QLocalServer *server)
{
    connect(server, &QLocalServer::newConnection, this, [this, server] {
        while (QLocalSocket *s = server->nextPendingConnection()) {
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            auto read = [this, s] {
                while (s->canReadLine()) {
                    const QByteArray line = s->readLine();
                    if (line.startsWith('{')) Api::instance()->socketLine(s, line);
                    else remote(QString::fromUtf8(line).trimmed());
                }
            };
            connect(s, &QLocalSocket::readyRead, this, read);
            read();
        }
    });
}

void App::alsoListen(const QStringList &sockets)
{
    for (const QString &name : sockets) {
        if (!name.startsWith('/') || name == ownSocket()) continue;
        struct stat st{};
        if (lstat(QFile::encodeName(name).constData(), &st) == 0 && !S_ISSOCK(st.st_mode)) continue; // "env = AXETERM_SOCKET=..." may say anything
        QLocalSocket probe;
        probe.connectToServer(name);
        if (probe.waitForConnected(100)) continue; // somebody else is there
        auto *server = new QLocalServer(this);
        server->setSocketOptions(QLocalServer::UserAccessOption);
        QLocalServer::removeServer(name);
        if (server->listen(name)) { serve(server); m_moreServers << server; }
        else delete server;
    }
}

void App::trimAddresses()
{
    QSet<QString> known{socketName()}; // the desktop asks there
    for (const TerminalView *t : std::as_const(TerminalView::panes())) {
        if (!t->tmuxPane().isEmpty() || t->ended()) continue;
        if (!t->alive() || t->address().isEmpty()) return; // it has yet to begin, or is from before anybody wrote that down
        known << t->address();
    }
    m_moreServers.removeIf([&](QLocalServer *s) {
        if (known.contains(s->fullServerName())) return false;
        s->close();
        s->deleteLater();
        return true;
    });
}

QString App::socketName()
{
    const QString over = qEnvironmentVariable("AXETERM_SOCKET");
    if (!over.isEmpty()) return over;
    QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty()) dir = QDir::tempPath();
    return dir + "/axeterm.sock";
}

static QString g_ownSocket;
QString App::ownSocket() { return g_ownSocket.isEmpty() ? socketName() : g_ownSocket; }

void App::listen()
{
    if (m_server.isListening()) return;
    m_server.setSocketOptions(QLocalServer::UserAccessOption); // it can type into shells
    // One after the other: two that start at once would both find it free, and the first one would lose it.
    const QFileInfo main(socketName());
    QLockFile turn(main.path() + "/." + main.fileName() + ".lock");
    turn.tryLock(5000);
    // Ask first: with that option Qt moves its socket over whatever is there, and an
    // axeTerm that was reachable would not be any more.
    QLocalSocket probe;
    probe.connectToServer(socketName());
    if (probe.waitForConnected(200)) { // another axeTerm answers already; our own panes still need us
        g_ownSocket = socketName() + '-' + QString::number(QCoreApplication::applicationPid());
        QLocalServer::removeServer(g_ownSocket);
        m_server.listen(g_ownSocket);
        return;
    }
    QLocalServer::removeServer(socketName());
    m_server.listen(socketName());
}

QQuickWindow *App::front() const
{
    // Dialogs that Qt makes itself are windows as well. One of those stands for the window it belongs to: handed to the
    // interface, which takes what belongs to nobody for its own, it would be thrown away while Qt still uses it.
    for (const QWindow *f = qGuiApp->focusWindow(); f; f = f->transientParent())
        for (const auto &w : m_windows) if (w == f) return w;
    return m_windows.isEmpty() ? nullptr : m_windows.last().data();
}

void App::remote(const QString &line)
{
    if (line == "drop-down") toggleDropDown();
    else if (line.startsWith("arrangement ")) saveArrangement(line.mid(12)); // from an axeterm before 0.1.2, which does not wait for an answer
    else if (line == "toggle") {
        // The drop-down has a key of its own.
        QList<QQuickWindow *> own;
        for (const auto &w : std::as_const(m_windows)) if (w && w != m_dropDown) own << w;
        if (own.isEmpty()) { newWindow(); return; } // kept running without one
        const bool shown = std::any_of(own.cbegin(), own.cend(), [](QQuickWindow *w) { return w->isVisible(); });
        for (QQuickWindow *w : std::as_const(own)) {
            w->setVisible(!shown);
            if (!shown) { w->raise(); w->requestActivate(); }
        }
    } else if (line.startsWith("action ")) {
        const QString what = line.mid(7);
        if (auto *w = front()) {
            // Bound to a key of the desktop, asking has to work from anywhere.
            if (what.startsWith("ai_") || what == "agents") QMetaObject::invokeMethod(w, "comeForward");
            emit action(w, what);
        }
        // Without a window, see "keep-running"
        else if (what == "new_window" || what == "new_tab") newWindow();
        else if (what.startsWith("restart_axeterm") || what == "quit") QTimer::singleShot(0, qApp, &QCoreApplication::quit); // there is nothing to keep: whoever wants one next gets the new version
    }
}

void App::given(const QUrl &url)
{
    if (!url.isValid()) return; // Qt leaves out what is wrong with one, and what is left may mean something else
    QVariantMap what;
    const auto ask = [&](const QString &question, const QString &about, const QString &verb) { what["question"] = question; what["about"] = about; what["verb"] = verb; };
    // Any web page may have a link for us, and these words go into a command.
    static const QRegularExpression name("^[A-Za-z0-9_][A-Za-z0-9._+-]*$"), address("^[0-9A-Fa-f:.]+$"), page("^[A-Za-z0-9_][A-Za-z0-9._:+-]*$");
    if (url.isLocalFile()) {
        const QFileInfo f(url.toLocalFile());
        const QString path = f.absoluteFilePath();
        static const QStringList scripts{"command", "tool", "sh", "bash", "zsh", "fish", "csh"};
        if (!f.exists()) return;
        if (f.isDir()) what["folder"] = path;
        else if (f.suffix() == "cast") what["play"] = path;
        else if ((f.isExecutable() || scripts.contains(f.suffix().toLower())) && TerminalView::harmless(path)) { // it is typed, and nothing in a name may act as a key
            ask(tr("Run this?"), path, tr("Run it"));
            what["type"] = Platform::joinWords({path}) + '\r';
            what["in"] = QDir::homePath();
        } else what["folder"] = f.absolutePath();
    } else if (url.scheme() == "ssh") {
        const QString host = url.host(), user = url.userName();
        if (!(name.match(host).hasMatch() || address.match(host).hasMatch()) || !(user.isEmpty() || name.match(user).hasMatch())) return;
        QStringList words{QCoreApplication::applicationDirPath() + "/axectl", "ssh"};
        if (url.port() > 0) words << "-p" << QString::number(url.port());
        words << (user.isEmpty() ? host : user + '@' + host);
        ask(tr("Log in to %1?").arg(words.last()), tr("A link asks for that."), tr("Log in"));
        what["command"] = Platform::joinWords(words);
    } else if (url.scheme() == "x-man-page") { // x-man-page://ls or x-man-page://3/printf
        const QStringList words = (url.host() + url.path()).split('/', Qt::SkipEmptyParts);
        if (words.isEmpty() || words.size() > 2 || !std::all_of(words.cbegin(), words.cend(), [](const QString &w) { return page.match(w).hasMatch(); })) return;
        what["command"] = Platform::joinWords(QStringList{"man"} + words);
    } else return;
    QQuickWindow *w = front();
    if (!w || w == m_dropDown) { newWindow(); w = m_windows.isEmpty() ? nullptr : m_windows.last().data(); }
    if (w) QMetaObject::invokeMethod(w, "given", Q_ARG(QVariant, what));
}

#ifndef __APPLE__
// What "xdg-terminal-exec" goes by, which more and more desktops ask
static QString terminalsList() { return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/xdg-terminals.list"; }
static QStringList terminals()
{
    QFile f(terminalsList());
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n') : QStringList();
}
static const QString kDesktopEntry = "axeterm.desktop";

bool App::isDefaultTerminal() const
{
    for (const QString &line : terminals()) if (const QString t = line.trimmed(); !t.isEmpty() && !t.startsWith('#')) return t == kDesktopEntry;
    return false;
}

bool App::makeDefaultTerminal(bool ours)
{
    QStringList l = terminals();
    l.removeIf([](const QString &line) { return line.trimmed() == kDesktopEntry; });
    if (ours) l.prepend(kDesktopEntry);
    while (!l.isEmpty() && l.last().trimmed().isEmpty()) l.removeLast();
    const QString path = terminalsList();
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QByteArray all = l.isEmpty() ? QByteArray() : (l.join('\n') + '\n').toUtf8();
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(all) == all.size() && f.commit();
}
#else
bool App::isDefaultTerminal() const { return MacMenu::isDefaultTerminal(); }
bool App::makeDefaultTerminal(bool ours) { return MacMenu::makeDefaultTerminal(ours); }
#endif

bool App::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::FileOpen && !m_retired) { given(static_cast<QFileOpenEvent *>(e)->url()); return true; }
    if (m_retired) switch (e->type()) { // nothing that is done here now would last
    case QEvent::Close: e->ignore(); return true;
    case QEvent::KeyPress: case QEvent::KeyRelease: case QEvent::ShortcutOverride: case QEvent::Shortcut: case QEvent::InputMethod: case QEvent::MouseButtonPress: case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick: case QEvent::Wheel: case QEvent::TouchBegin: case QEvent::TouchUpdate: case QEvent::TouchEnd: case QEvent::DragEnter: case QEvent::Drop: case QEvent::ContextMenu: return true;
    default: break;
    }
    if (e->type() != QEvent::KeyPress && (e->type() != QEvent::KeyRelease || m_remapping)) return false;
    auto *w = qobject_cast<QQuickWindow *>(o);
    if (!w) return false;
    auto *k = static_cast<QKeyEvent *>(e);
    auto *terminal = qobject_cast<TerminalView *>(w->activeFocusItem());
    const Config *config = terminal ? terminal->config() : Config::instance(); // a profile may have its own keys
    if (const auto to = m_remapping ? k->modifiers() : config->remapped(k->modifiers()); to != k->modifiers()) {
        QString text = k->text();
        const bool plain = !(to & (Qt::ControlModifier | Qt::MetaModifier));
        if (k->key() >= 0x20 && k->key() < 0x7f && (text.isEmpty() || text[0] < QChar(0x20)))
            text = plain || !(to & Qt::ShiftModifier) ? QString(QChar(k->key())).toLower() : QString(QChar(k->key()));
        QKeyEvent other(k->type(), k->key(), to, k->nativeScanCode(), k->nativeVirtualKey(), k->nativeModifiers(), text, k->isAutoRepeat(), quint16(k->count()));
        m_remapping = true;
        QCoreApplication::sendEvent(w, &other);
        m_remapping = false;
        return true;
    }
    if (e->type() != QEvent::KeyPress) return false;
    if (w == m_capture) {
        static const QList<int> modifiers = {Qt::Key_Shift, Qt::Key_Control, Qt::Key_Alt, Qt::Key_AltGr, Qt::Key_Meta,
                                             Qt::Key_Super_L, Qt::Key_Super_R, Qt::Key_CapsLock, Qt::Key_NumLock};
        if (!modifiers.contains(k->key())) emit captured(w, k->key(), int(k->modifiers()));
        return true;
    }
    if (w->property("menuOpen").toBool()) {
        QVariant taken;
        QMetaObject::invokeMethod(w, "menuKey", Q_RETURN_ARG(QVariant, taken), Q_ARG(QVariant, k->key()));
        if (taken.toBool()) return true;
    }
    static const QList<int> held = {Qt::Key_Shift, Qt::Key_Control, Qt::Key_Alt, Qt::Key_AltGr, Qt::Key_Meta,
                                    Qt::Key_Super_L, Qt::Key_Super_R, Qt::Key_CapsLock, Qt::Key_NumLock};
    QString spec;
    if (terminal && !held.contains(k->key())) {
        // Begun in another pane, or with keys that have changed since: that is over.
        if (m_typedIn != terminal || m_typedAsOf != config->sequencesAsOf()) m_typed.clear();
        m_typedIn = terminal;
        m_typedAsOf = config->sequencesAsOf();
        const bool begun = !m_typed.isEmpty();
        bool pending = false;
        spec = config->sequenceFor(m_typed, k, &pending);
        if (pending || (begun && spec.isEmpty())) return true; // wait for the rest, or give up on it
    }
    if (spec.isEmpty()) spec = config->actionFor(k);
    if (spec.isEmpty()) return false;
    // "performable:copy" leaves the key to the program when there is nothing to copy.
    if (spec.startsWith("performable:")) {
        spec.remove(0, 12);
        if (spec == "copy") {
            if (!terminal || !terminal->hasSelection()) return false;
            terminal->copy();
            terminal->clearSelection(); // so that the next one reaches the program
            return true;
        }
    }
    // While a text field has the keyboard, editing keys belong to it.
    if (!terminal) {
        static const QStringList editing = {"copy", "paste", "select_all", "paste_selection", "scroll_top", "scroll_bottom"};
        if (editing.contains(spec) || spec.startsWith("text:")) return false;
    }
    emit action(w, spec);
    return true;
}

void App::newWindow(const QString &dir, const QString &command, const QVariant &state)
{
    if (m_component.status() == QQmlComponent::Null) m_component.loadUrl(QUrl("qrc:/axeterm/ui/TerminalWindow.qml"));
    Fonts::settle();
    QVariantMap p{{"startDirectory", dir}, {"command", command}};
    if (const QVariantMap m = state.toMap(); m.contains("tabs")) {
        if (const QVariantMap ok = Session::sane(m); !ok.isEmpty()) p["restoreState"] = ok;
    } else if (state.isValid()) p["restoreState"] = state;
    p.insert(std::exchange(firstWindow, {}));
    // One that came from an axeTerm with another class keeps it: Qt has one for all windows, and looks at it when a window appears.
    const QString usual = QGuiApplication::desktopFileName(), cls = p["restoreState"].toMap()["class"].toString();
    if (!cls.isEmpty()) { QGuiApplication::setDesktopFileName(cls); p["appClass"] = cls; }
    auto *w = qobject_cast<QQuickWindow *>(m_component.createWithInitialProperties(p));
    if (!cls.isEmpty()) QGuiApplication::setDesktopFileName(usual);
    if (!w) {
        qCritical("%s", qPrintable(m_component.errorString()));
        QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(1); });
        return;
    }
    QQmlEngine::setObjectOwnership(w, QQmlEngine::CppOwnership);
    m_windows.append(w);
}

QObject *App::webProfile()
{
    if (!m_webProfile) {
        QQmlComponent c(m_pane.engine(), QUrl("qrc:/axeterm/ui/WebProfile.qml"));
        m_webProfile = c.create();
        if (!m_webProfile) { qWarning("%s", qPrintable(c.errorString())); return nullptr; }
        m_webProfile->setParent(this);
    }
    return m_webProfile;
}

QQuickItem *App::createPane(QQuickItem *page, const QVariantMap &properties)
{
    if (m_pane.status() == QQmlComponent::Null) m_pane.loadUrl(QUrl("qrc:/axeterm/ui/TabPane.qml"));
    QVariantMap p = properties;
    p["page"] = QVariant::fromValue(page);
    p["parent"] = QVariant::fromValue(page);
    auto *o = qobject_cast<QQuickItem *>(m_pane.createWithInitialProperties(p));
    if (!o) { qCritical("%s", qPrintable(m_pane.errorString())); return nullptr; }
    o->setParent(page); // ends with it, if nothing else ends it first
    QQmlEngine::setObjectOwnership(o, QQmlEngine::JavaScriptOwnership); // lets QML destroy it
    return o;
}

App::~App() { Writer::disk().waitForDone(); }

void App::writeAll()
{
    Writer::disk().waitForDone(); // of the notes one after the other
    if (m_notesTimer.isActive()) writeNotes();
    if (m_foldersTimer.isActive()) writeFolders();
    Writer::disk().waitForDone();
}

// Other axeTerms write there as well, see addRecent(). What this one has seen since it last wrote comes first.
QString App::foldersFile() { return QFileInfo(sessionFile()).absolutePath() + "/folders"; }
static QStringList withFolders(QStringList l, const QString &file)
{
    if (QFile f(file); f.open(QIODevice::ReadOnly)) l << QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
    l.removeDuplicates();
    return l.mid(0, 200);
}
QStringList App::folders() { return withFolders(m_visited, foldersFile()); }

void App::visited(const QString &dir)
{
    if (dir.isEmpty() || dir == QDir::homePath() || dir.contains('\n') || folders().value(0) == dir) return;
    m_visited.removeAll(dir);
    m_visited.prepend(dir);
    m_foldersTimer.start(1000);
}

void App::writeFolders()
{
    m_foldersTimer.stop();
    Writer::disk().start([this, mine = m_visited, file = foldersFile()]() -> Writer::Then {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QLockFile lock(file + ".lock");
        if (!lock.tryLock(5000) || !Writer::write(file, withFolders(mine, file).join('\n').toUtf8() + '\n')) return {};
        return [this, mine] { if (m_visited == mine) m_visited.clear(); };
    }, "folders", Writer::Same);
}

// A window that comes out of an edge of the screen, over everything else.
void App::toggleDropDown()
{
    if (!m_dropDown) {
        firstWindow = {{"dropDown", true}};
        newWindow({}, {}, m_dropState.isEmpty() ? QVariant() : QVariant(m_dropState.toVariantMap()));
        m_dropState = {};
        m_dropDown = m_windows.isEmpty() ? nullptr : m_windows.last();
        if (!m_dropDown) return;
    }
    QQuickWindow *w = m_dropDown;
    if (w->isVisible()) { w->hide(); return; }
    auto *cfg = Config::instance();
    const QString edge = cfg->value("drop-down-edge").toString();
    const bool across = edge == "top" || edge == "bottom";
    const QString where = cfg->value("drop-down-screen").toString();
    QScreen *screen = where == "primary" ? QGuiApplication::primaryScreen() : where == "mouse" ? QGuiApplication::screenAt(QCursor::pos()) : nullptr;
    for (QScreen *s : QGuiApplication::screens()) if (s->name() == where) screen = s;
    if (!screen) screen = QGuiApplication::primaryScreen();
    const QSize all = screen->size();
    const int part = qBound(10, cfg->value("drop-down-size").toInt(), 100);
    const QSize size = across ? QSize(all.width(), all.height() * part / 100) : QSize(all.width() * part / 100, all.height());
    w->resize(size);
#ifdef AXETERM_LAYER_SHELL
    if (QGuiApplication::platformName().startsWith("wayland")) {
        using L = LayerShellQt::Window;
        auto *l = L::get(w);
        l->setLayer(L::LayerTop);
        l->setScope("axeterm");
        // sway gives the keyboard to one like this only after a click, unless it insists. Hyprland does right away.
        l->setKeyboardInteractivity(qEnvironmentVariableIsSet("SWAYSOCK") ? L::KeyboardInteractivityExclusive : L::KeyboardInteractivityOnDemand);
        l->setExclusiveZone(0);
        L::Anchors a = across ? L::Anchors(L::AnchorLeft | L::AnchorRight) : L::Anchors(L::AnchorTop | L::AnchorBottom);
        a |= edge == "top" ? L::AnchorTop : edge == "bottom" ? L::AnchorBottom : edge == "left" ? L::AnchorLeft : L::AnchorRight;
        l->setAnchors(a);
        [&](auto *l) { // that of Debian 13 has neither: it goes by the size of the window, and knows the other by an older name
            if constexpr (requires { l->setDesiredSize(QSize()); }) l->setDesiredSize(across ? QSize(0, size.height()) : QSize(size.width(), 0));
            // Only the compositor knows where the mouse is.
            if constexpr (requires { l->setWantsToBeOnActiveScreen(true); }) l->setWantsToBeOnActiveScreen(where == "mouse");
            else l->setScreenConfiguration(where == "mouse" ? std::remove_pointer_t<decltype(l)>::ScreenFromCompositor : std::remove_pointer_t<decltype(l)>::ScreenFromQWindow);
        }(l);
        if (where != "mouse") w->setScreen(screen);
        w->show();
        w->requestActivate();
        return;
    }
#endif
    const QRect g = screen->geometry();
    w->setPosition(edge == "right" ? g.right() - size.width() + 1 : g.x(), edge == "bottom" ? g.bottom() - size.height() + 1 : g.y());
    w->show();
    w->raise();
    w->requestActivate();
}

void App::windowClosed(QQuickWindow *w, bool ended, bool killed)
{
    m_session->closed(w, ended, killed);
    forget(w);
    countBells();
    w->deleteLater();
    // One that was opened for a program ends with that, whatever the settings say
    if (m_windows.isEmpty() && (m_session->kind() == Session::Own || !Config::instance()->value("keep-running").toBool())) QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}

void App::quitAll()
{
    const auto all = m_windows;
    for (const auto &w : all)
        if (w) w->close();
    if (m_windows.isEmpty()) QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}

void App::touch() { m_session->touch(); }
void App::blurBehind(QQuickWindow *window, bool on) { ::blurBehind(window, on); }

bool App::reopenWindow()
{
    QStringList sockets;
    const QVariant state = m_session->reopen(&sockets);
    if (!state.isValid()) return false;
    alsoListen(sockets);
    newWindow({}, {}, state);
    return true;
}

bool App::putAway()
{
    if (!m_session->leave()) return false;
    writeAll();
    Writer::disk().hurry = false;
    Config::instance()->flush(); // what was changed a moment ago
    for (Config *c : Config::instance()->findChildren<Config *>()) c->flush();
    return true;
}

// The new process takes over the terminals, so this works for getting a newer version, too.
// with: another one than this, as when it was installed from a package and there is a newer one in the home folder.
bool App::restartApp(const QString &with)
{
    if (m_retired) return true;
    QString program = QCoreApplication::applicationFilePath();
    if (program.endsWith(" (deleted)")) program.chop(10);
    if (const QFileInfo other(with); other.isAbsolute() && other.isFile() && other.isExecutable() && other.fileName() == QFileInfo(program).fileName()) program = with;
    if (!QFileInfo(program).isExecutable() || !putAway()) return false;
    QStringList args{"--adopt", m_session->id()};
    args << "--class=" + QGuiApplication::desktopFileName() << "--config" << Config::instance()->path();
    int word[2];
    if (pipe(word) != 0) return false;
    fcntl(word[0], F_SETFD, FD_CLOEXEC);
    QProcess next;
    next.setProgram(program);
    next.setArguments(args);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("AXETERM_WAITS", QString::number(word[1]));
    next.setProcessEnvironment(env);
    qint64 pid = 0;
    const bool started = next.startDetached(&pid);
    ::close(word[1]);
    if (!started) { ::close(word[0]); return false; }
    retire(tr("The next axeTerm did not start. This one goes on"));
    auto *hears = new QSocketNotifier(word[0], QSocketNotifier::Read, this);
    connect(hears, &QSocketNotifier::activated, this, [this, hears, word = word[0]] {
        char what = 0;
        const ssize_t n = ::read(word, &what, 1);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
        if (n != 1) { // it has ended before it could begin, as after an update that went wrong
            hears->setEnabled(false);
            hears->deleteLater();
            ::close(word);
        }
        heard(n == 1 ? what : 0);
    });
    QTimer::singleShot(12'000, hears, [this, pid] {
        if (m_taken) heard('s'); // it has everything, but does not say that it shows
        kill(pid_t(pid), SIGKILL); // then the end of it is heard above
    });
    return true;
}

// Without a goodbye: that would end the programs.
[[noreturn]] static void vanish()
{
    fflush(nullptr);
    _exit(0);
}

void App::retire(const QString &otherwise)
{
    m_retired = true;
    m_taken = false;
    m_otherwise = otherwise;
    m_were = sockets();
    for (TerminalView *t : std::as_const(TerminalView::panes())) t->park(true);
    m_session->release();
    m_server.close();
    for (QLocalServer *s : std::exchange(m_moreServers, {})) { s->close(); s->deleteLater(); }
}

void App::heard(char what)
{
    if (!m_retired) return;
    if (what == 't') m_taken = true;
    else if (what || m_taken) vanish();
    else goOn();
}

void App::goOn()
{
    if (!m_session->resume()) vanish(); // somebody has it all, without a word: an axeTerm from before 28 December 2026
    m_retired = false;
    g_ownSocket.clear();
    listen();
    alsoListen(m_were);
    for (TerminalView *t : std::as_const(TerminalView::panes())) t->park(false);
    for (const auto &w : std::as_const(m_windows)) if (w) QMetaObject::invokeMethod(w, "say", Q_ARG(QVariant, m_otherwise));
}

// Somebody wants to have all windows in one. A window that was opened for some program stays, and so does one with other settings.
QString App::handOver(QLocalSocket *to, const QString &config, bool byHand, QString *error)
{
    // For a single tab, which somebody takes by hand, also from a window that was opened for a program.
    if (m_session->kind() == Session::Drop || (m_session->kind() == Session::Own && !byHand) || config != Config::instance()->path()) return {};
    if (m_retired || m_gathering) *error = tr("it is busy itself");
    else if (!putAway()) *error = tr("what runs there could not be kept running");
    if (!error->isEmpty()) return {};
    to->setParent(this); // it came through a server, and those are closed now
    retire(tr("The other axeTerm is gone. This window goes on"));
    connect(to, &QLocalSocket::readyRead, this, [this, to] { for (const char c : to->readAll()) heard(c); });
    connect(to, &QLocalSocket::disconnected, this, [this] { heard(0); });
    QTimer::singleShot(12'000, to, &QLocalSocket::abort);
    return m_session->id();
}

bool App::receive(const Api::Answer &from, QVariantList *windows, QString *wrong)
{
    const QString id = from.result.value("session").toString();
    if (from.error.startsWith("not allowed") || from.error.startsWith("unknown")) *wrong = tr("an older axeTerm, which axeterm --restart renews");
    else if (!from.error.isEmpty()) *wrong = from.error;
    if (id.isEmpty() || !from.socket) return false;
    const Session::Found found = m_session->claim(m_session->kind(), id);
    if (!found.any) { *wrong = tr("it cannot be taken over"); return false; } // it goes on when we hang up
    Unit::leave(pid_t(Platform::peer(*from.socket))); // or what runs in there would end together with that one
    from.socket->write("t");
    from.socket->flush();
    alsoListen(found.sockets);
    alsoListen({socketName()}); // it may have had that
    *windows << found.windows;
    if (found.drop.isValid() && (m_dropDown || !m_dropState.isEmpty())) *windows << found.drop; // one is enough
    else if (found.drop.isValid()) m_dropState = QJsonObject::fromVariantMap(found.drop.toMap());
    return true;
}

void App::gather(QQuickWindow *into, bool alone)
{
    const auto say = [into = QPointer(into)](const QString &what) { if (into) QMetaObject::invokeMethod(into, "say", Q_ARG(QVariant, what)); };
    if (m_gathering || m_retired) return;
    if (!m_session->on()) { // without records nothing changes hands
        Api::instance()->askAll("agents", {}, 300, [say, alone](const QList<Api::Answer> &all) {
            if (!all.isEmpty()) say(tr("Windows of other axeTerms come here only with restore-session = true"));
            else if (alone) say(tr("There is no other window"));
        });
        return;
    }
    m_gathering = true;
    trimAddresses();
    Api::instance()->askAll("hand_over", {{"config", Config::instance()->path()}}, 6000, [this, say, alone, into = QPointer(into)](QList<Api::Answer> all) {
        m_gathering = false;
        std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.process < b.process; });
        QVariantList windows;
        QStringList stay;
        QList<QPointer<QLocalSocket>> taken;
        for (const Api::Answer &a : std::as_const(all)) {
            QString wrong;
            if (receive(a, &windows, &wrong)) taken << a.socket;
            else if (!wrong.isEmpty()) stay << wrong;
        }
        // As they lie on the desktop: one workspace after the other, from left to right
        const auto where = [](const QVariant &w) {
            const QVariantMap p = w.toMap()["place"].toMap();
            const QVariantList at = p["at"].toList();
            bool number = false;
            const QString name = p["workspace"].toString();
            const int n = name.toInt(&number);
            return std::tuple(p.isEmpty(), !number, n, name, at.value(0).toInt(), at.value(1).toInt());
        };
        std::stable_sort(windows.begin(), windows.end(), [&](const QVariant &a, const QVariant &b) { return where(a) < where(b); });
        qsizetype came = 0;
        for (const QVariant &w : std::as_const(windows)) {
            const QVariantMap state = Session::sane(w.toMap());
            if (state.isEmpty()) continue;
            ++came;
            if (into) QMetaObject::invokeMethod(into, "bringIn", Q_ARG(QVariant, state));
            else newWindow({}, {}, state); // closed meanwhile, and they have to be somewhere
        }
        for (const auto &s : std::as_const(taken)) if (s) s->write("s");
        m_session->touch();
        QStringList told;
        if (came) told << (came == 1 ? tr("Another window came here") : tr("%1 other windows came here").arg(came));
        if (!stay.isEmpty()) told << (stay.size() == 1 ? tr("One stays: %1").arg(stay.first()) : tr("%1 stay: %2").arg(stay.size()).arg(stay.first()));
        if (told.isEmpty() && alone) told << tr("There is no other window");
        if (!told.isEmpty()) say(told.join(". "));
    });
}

void App::carry(QQuickWindow *from, const QStringList &panes, const QString &title, const QJSValue &then)
{
    const Config *cfg = Config::instance();
    QFont font(cfg->value("font-family").toString());
    font.setPixelSize(13);
    const QFontMetrics m(font);
    const QString text = m.elidedText(title, Qt::ElideMiddle, 260);
    const double dpr = from ? from->effectiveDevicePixelRatio() : 1;
    const QSize size(m.horizontalAdvance(text) + 28, m.height() + 14);
    QPixmap label(size * dpr);
    label.setDevicePixelRatio(dpr);
    label.fill(Qt::transparent);
    {
        QPainter p(&label);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(cfg->background());
        p.setPen(QPen(cfg->accent(), 1.5));
        p.drawRoundedRect(QRectF(QPointF(), size).adjusted(1, 1, -1, -1), 7, 7);
        p.setFont(font);
        p.setPen(cfg->foreground());
        p.drawText(QRect(QPoint(), size), Qt::AlignCenter, text);
    }
    auto *what = new QMimeData;
    what->setData("application/x-axeterm-tab", QJsonDocument(QJsonObject{{"process", qint64(getpid())}, {"address", ownSocket()}, {"panes", QJsonArray::fromStringList(panes)}}).toJson(QJsonDocument::Compact));
    auto *drag = new QDrag(this); // Qt deletes it
    drag->setMimeData(what);
    drag->setPixmap(label);
    drag->setHotSpot({-10, -14});
    const bool taken = drag->exec(Qt::MoveAction) != Qt::IgnoreAction; // everything goes on meanwhile
    if (then.isCallable()) then.call({taken});
}

void App::join(const QString &address, const QJSValue &then)
{
    const auto done = [then](const QString &wrong) { if (then.isCallable()) then.call({wrong}); };
    if (const QFileInfo main(socketName()), that(address); that.path() != main.path() || !that.fileName().startsWith(main.fileName())) { done(tr("That is no axeTerm")); return; }
    if (m_session->kind() == Session::Drop) { done(tr("The drop-down keeps its tabs")); return; }
    if (m_gathering || m_retired) { done(tr("Not now: windows are on their way")); return; }
    if (!m_session->on()) { done(tr("Windows of other axeTerms come here only with restore-session = true")); return; }
    m_gathering = true;
    trimAddresses();
    Api::instance()->askOne(address, "hand_over", {{"config", Config::instance()->path()}, {"byHand", true}}, 6000, {}, [this, done](const Api::Answer &a) {
        m_gathering = false;
        QVariantList windows;
        QString wrong;
        if (!receive(a, &windows, &wrong)) {
            if (a.socket) a.socket->disconnectFromServer();
            done(wrong.isEmpty() ? tr("That window has other settings, or is the drop-down") : tr("That window stays: %1").arg(wrong));
            return;
        }
        m_session->becomePlain(); // it is one of the user's own now, whatever it was opened for
        setQuiet(m_session->quietly());
        open(windows, true, [s = a.socket, done] {
            if (s) { s->write("s"); s->flush(); s->disconnectFromServer(); }
            done({});
        });
        m_session->touch();
    });
}

// Another axeTerm wants tabs of ours in a window of its own, but we have the user's ordinary windows: so that one comes to us, and they stay where they are.
void App::sendTabs(const QStringList &panes, const QVariantMap &to, QString *wrong)
{
    for (const QVariant &v : windows()) {
        QVariant has;
        auto *w = v.value<QQuickWindow *>();
        if (QMetaObject::invokeMethod(w, "sendPanes", Q_RETURN_ARG(QVariant, has), Q_ARG(QVariant, panes), Q_ARG(QVariant, to)) && has.toBool()) return;
    }
    *wrong = tr("That tab is gone");
}

void App::askFor(const QString &address, const QStringList &panes, const QVariantMap &to, const QJSValue &then)
{
    QVariantMap here = to;
    here["address"] = ownSocket();
    Api::instance()->askOne(address, "send_tabs", {{"panes", QJsonArray::fromStringList(panes)}, {"to", QJsonObject::fromVariantMap(here)}}, 3000, {}, [then](const Api::Answer &a) {
        if (a.socket) a.socket->disconnectFromServer();
        if (then.isCallable()) then.call({a.error.startsWith("unknown") || a.error.startsWith("not allowed") ? tr("That is an older axeTerm, which axeterm --restart renews") : a.error});
    });
}

void App::offer(const QString &address, const QStringList &panes, const QStringList &to, int at, const QJSValue &then)
{
    Api::instance()->askOne(address, "take_tabs", {{"address", ownSocket()}, {"panes", QJsonArray::fromStringList(panes)}, {"to", QJsonArray::fromStringList(to)}, {"at", at}}, 3000, {}, [then](const Api::Answer &a) {
        if (a.socket) a.socket->disconnectFromServer();
        if (then.isCallable()) then.call({a.error.startsWith("unknown") || a.error.startsWith("not allowed") ? tr("That is an older axeTerm, which axeterm --restart renews") : a.error});
    });
}

void App::takeTabs(const QVariantMap &from, const QStringList &to, int at, QString *wrong)
{
    for (const QVariant &v : windows()) {
        QVariant is;
        if (QMetaObject::invokeMethod(v.value<QQuickWindow *>(), "takeOffered", Q_RETURN_ARG(QVariant, is), Q_ARG(QVariant, from), Q_ARG(QVariant, to), Q_ARG(QVariant, at)) && is.toBool()) return;
    }
    *wrong = tr("That window is gone");
}

bool App::special() const { return m_session->kind() == Session::Own; }

QJsonArray App::places() const
{
    QJsonArray l;
    for (const QVariant &v : windows()) {
        auto *w = v.value<QQuickWindow *>();
        QVariant is;
        if (!QMetaObject::invokeMethod(w, "brief", Q_RETURN_ARG(QVariant, is))) continue;
        QJsonObject o = QJsonObject::fromVariantMap((is.canConvert<QJSValue>() ? is.value<QJSValue>().toVariant() : is).toMap());
        o["workspace"] = m_session->look(w, false).value("place").toObject().value("workspace");
        l << o;
    }
    return l;
}

void App::otherWindows(QQuickWindow *than, const QJSValue &then)
{
    Api::instance()->askAll("places", {{"config", Config::instance()->path()}}, 500, [this, then, than = QPointer(than)](const QList<Api::Answer> &all) {
        QVariantList l;
        const QVariantList ours = windows();
        const QJsonArray here = places();
        for (qsizetype i = 0; i < here.size(); ++i) if (ours[i].value<QQuickWindow *>() != than) l << here[i].toObject().toVariantMap();
        for (const Api::Answer &a : all)
            for (const QJsonValue &v : a.result.value("windows").toArray()) { QVariantMap w = v.toObject().toVariantMap(); w["address"] = a.address; l << w; }
        if (than && then.isCallable()) then.call({qmlEngine(than)->toScriptValue(l)});
    });
}

static int g_word = -1;

void App::heed()
{
    bool ok = false;
    const int fd = qEnvironmentVariableIntValue("AXETERM_WAITS", &ok);
    qunsetenv("AXETERM_WAITS"); // no business of the programs in here
    struct stat st{};
    if (!ok || fd < 3 || fstat(fd, &st) != 0 || !S_ISFIFO(st.st_mode)) return;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    g_word = fd;
}

void App::tell(char what)
{
    if (g_word < 0) return;
    signal(SIGPIPE, SIG_IGN); // it may not have waited for that long
    (void)!::write(g_word, &what, 1);
    if (what == 's') ::close(std::exchange(g_word, -1));
}

QString App::sessionFile()
{
    // Qt knows this variable on Linux only. The tests need it on a Mac as well, or they would empty the history of whoever runs them.
    const QString own = qEnvironmentVariable("XDG_STATE_HOME");
    return (own.startsWith('/') ? own : QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)) + "/axeterm/session.json";
}

QJsonArray App::windowStates() const
{
    QJsonArray windows;
    for (const auto &w : std::as_const(m_windows))
        if (const QJsonObject o = w && w != m_dropDown ? m_session->look(w, false) : QJsonObject(); !o.isEmpty()) windows.append(o);
    return windows;
}

// Every name has a file of its own. The name itself is in the file as well, should it be too long for one.
static QString fileFor(const QString &name)
{
    QByteArray b = QUrl::toPercentEncoding(name.trimmed(), " ()[]{}+=,;@!'", "%");
    if (b.startsWith('.')) b.replace(0, 1, "%2E");
    if (b.size() > 180) b = b.left(120) + '~' + QCryptographicHash::hash(name.trimmed().toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    return QString::fromLatin1(b);
}

// Until 2026-12-24 different names could end up in the same file.
static QString oldFileFor(QString name)
{
    static const QRegularExpression odd("[^\\w .-]");
    name = name.trimmed().replace(odd, "-");
    while (name.startsWith('.')) name.remove(0, 1);
    return name.left(80);
}

QString App::stateDir() { return QFileInfo(sessionFile()).absolutePath() + "/arrangements"; }

void App::saveArrangement(const QString &name, const QJSValue &then, QQuickWindow *only)
{
    // Shared, because a value of the script engine may not even be copied in the thread that writes.
    const auto call = std::make_shared<const QJSValue>(then);
    saveWindows(name, [call](const QString &wrong, qsizetype windows) { if (call->isCallable()) call->call({wrong, int(windows)}); }, only);
}

// What is saved is what there was when somebody said so, and of several under one name the one said last.
void App::saveWindows(const QString &name, const Saved &done, QQuickWindow *only)
{
    if (name.trimmed().isEmpty()) { done(tr("It needs a name"), 0); return; }
    if (!QDir().mkpath(stateDir())) { done(tr("Could not make the folder %1").arg(stateDir()), 0); return; }
    const QString file = stateDir() + '/' + fileFor(name) + ".json";
    const quint64 number = ++m_savings;
    m_saving[file].number = number;
    m_saving[file].text.clear();
    const auto finish = [this, file, number, done](const QString &wrong, qsizetype count) {
        if (m_saving.value(file).number != number) { done({}, -1); return; }
        const auto then = m_saving.take(file).then;
        done(wrong, count);
        if (wrong.isEmpty()) for (const auto &f : then) f();
    };
    const auto save = [this, name, file, number, finish](const QJsonArray &windows) {
        if (m_saving.value(file).number != number) { finish({}, 0); return; }
        // Nothing takes the place of what there was
        if (windows.isEmpty()) { finish(tr("There is no window to save. \"Save this window as…\" also takes the drop-down, and one that was opened for a program"), 0); return; }
        const QByteArray text = m_saving[file].text = QJsonDocument(QJsonObject{{"version", 1}, {"name", name.trimmed()}, {"windows", windows}}).toJson();
        Writer::disk().start([file, text, finish, count = windows.size()]() -> Writer::Then {
            QSaveFile f(file);
            if (f.open(QIODevice::WriteOnly)) f.write(text);
            const QString wrong = f.commit() ? QString() : tr("Could not save the windows: %1").arg(f.errorString());
            return [finish, wrong, count] { finish(wrong, count); };
        });
    };
    if (only) { const QJsonObject o = m_session->look(only, false); save(o.isEmpty() ? QJsonArray() : QJsonArray{o}); return; }
    const QJsonArray ours = m_session->kind() == Session::Plain ? windowStates() : QJsonArray(); // the others say it of theirs in the same way
    Api::instance()->askAll("arrangement", {{"config", Config::instance()->path()}}, 2000, [ours, save, finish](const QList<Api::Answer> &all) {
        QJsonArray windows = ours;
        for (const Api::Answer &a : all) {
            if (a.error == Api::silence) { finish(tr("Another axeTerm does not answer, and its windows would be missing. Nothing was saved"), 0); return; }
            for (const QJsonValue &w : a.result.value("windows").toArray()) windows.append(w);
        }
        save(windows);
    });
}

// Panes like those, and not those: they may still be there, in this axeTerm or another one.
static QJsonValue unnumbered(const QJsonValue &v)
{
    if (v.isArray()) { QJsonArray l; for (const QJsonValue &e : v.toArray()) l << unnumbered(e); return l; }
    if (!v.isObject()) return v;
    QJsonObject o;
    for (const QJsonObject from = v.toObject(); const QString &k : from.keys()) if (k != "id") o[k] = unnumbered(from[k]);
    return o;
}

bool App::openWindows(const QByteArray &arrangement)
{
    QVariantList windows = unnumbered(QJsonDocument::fromJson(arrangement).object().value("windows")).toArray().toVariantList();
    windows.removeIf([](const QVariant &w) { return Session::sane(w.toMap()).isEmpty(); }); // nothing in it that can be opened
    // The one used last then is opened last, and so in front.
    std::stable_sort(windows.begin(), windows.end(), [](const QVariant &a, const QVariant &b) { return a.toMap()["used"].toDouble() < b.toMap()["used"].toDouble(); });
    return !windows.isEmpty() && !open(windows).isEmpty();
}

bool App::openArrangement(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) && openWindows(f.readAll());
}

bool App::restoreArrangement(const QString &name)
{
    const QString file = stateDir() + '/' + fileFor(name) + ".json";
    if (const auto now = m_saving.find(file); now != m_saving.end()) { // what is on the disk is older
        if (!now->text.isEmpty()) return openWindows(now->text);
        now->then << [this, name] { restoreArrangement(name); };
        return true;
    }
    if (QFile::exists(file)) return openArrangement(file);
    if (name.startsWith('/')) return openArrangement(name); // a file from anywhere has a path
    // From before every name had a file of its own. Those since then say whose they are.
    QFile f(stateDir() + '/' + oldFileFor(name) + ".json");
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray all = f.readAll();
    const QString whose = QJsonDocument::fromJson(all).object().value("name").toString();
    return (whose.isEmpty() || whose == name.trimmed()) && openWindows(all);
}

QStringList App::arrangements() const
{
    QStringList l;
    for (const QFileInfo &i : QDir(stateDir()).entryInfoList({"*.json"}, QDir::Files | QDir::Hidden, QDir::Name)) {
        QFile f(i.absoluteFilePath());
        const QString name = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object().value("name").toString() : QString();
        l << (name.isEmpty() ? i.completeBaseName() : name);
    }
    return l;
}

QString App::compileShader(const QString &wanted)
{
    m_shaderError.clear();
    QString path = wanted.trimmed();
    if (path.startsWith("~/")) path.replace(0, 1, QDir::homePath());
    path = QDir(QFileInfo(Config::instance()->path()).absolutePath()).absoluteFilePath(path);
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) { m_shaderError = tr("could not read %1").arg(path); return {}; }
    // The names Shadertoy and Ghostty give their shaders.
    const QByteArray source = R"(#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 axeterm_color;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float iTime;
    float iTimeDelta;
    float iFrameRate;
    int iFrame;
    float iTimeCursorChange;
    int iFocus;
    vec3 iResolution;
    vec4 iMouse;
    vec4 iDate;
    vec4 iCurrentCursor;
    vec4 iPreviousCursor;
    vec4 iCurrentCursorColor;
    vec4 iPreviousCursorColor;
    vec3 iBackgroundColor;
    vec3 iForegroundColor;
    vec3 iCursorColor;
    int iCursorVisible;
    int iCurrentCursorStyle;
    int iPreviousCursorStyle;
    float iTimeFocus;
};
layout(binding = 1) uniform sampler2D iChannel0;
#define texture2D texture
#define iSampleRate 44100.0
#define CURSORSTYLE_BLOCK 0
#define CURSORSTYLE_BLOCK_HOLLOW 1
#define CURSORSTYLE_BAR 2
#define CURSORSTYLE_UNDERLINE 3
#define CURSORSTYLE_LOCK 4
#line 1
)" + in.readAll() + R"(
void main() {
    vec4 c = vec4(0.0);
    mainImage(c, qt_TexCoord0 * iResolution.xy);
    axeterm_color = c * qt_Opacity;
}
)";
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/axeterm/shaders";
    const QString base = dir + '/' + QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex().left(24);
    if (QFile::exists(base + ".qsb")) return base + ".qsb";
    QString qsb = QStandardPaths::findExecutable("qsb", {QLibraryInfo::path(QLibraryInfo::BinariesPath), QLibraryInfo::path(QLibraryInfo::LibraryExecutablesPath)});
    if (qsb.isEmpty()) qsb = QStandardPaths::findExecutable("qsb");
    if (qsb.isEmpty()) { m_shaderError = tr("custom-shader needs Qt's \"qsb\" tool (package qt6-shadertools)"); return {}; }
    QDir().mkpath(dir);
    QFile frag(base + ".frag");
    if (!frag.open(QIODevice::WriteOnly)) { m_shaderError = tr("could not write to %1").arg(dir); return {}; }
    frag.write(source);
    frag.close();
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(qsb, {"--glsl", "300 es,330", "--hlsl", "50", "--msl", "12", "-o", base + ".tmp", base + ".frag"});
    if (!p.waitForFinished(10000) || p.exitCode() != 0 || !QFile::exists(base + ".tmp")) {
        const QStringList said = QString::fromUtf8(p.readAll()).split('\n').filter("ERROR");
        m_shaderError = QFileInfo(path).fileName() + ": " + (said.isEmpty() ? tr("does not compile") : said.first().trimmed().left(200));
        return {};
    }
    QFile::rename(base + ".tmp", base + ".qsb");
    return base + ".qsb";
}

QList<QQuickWindow *> App::open(const QVariantList &states, bool exactly, const std::function<void()> &done)
{
    QList<QQuickWindow *> l;
    for (const QVariant &w : states) {
        const auto before = m_windows.size();
        newWindow({}, {}, w);
        if (m_windows.size() > before) l << m_windows.last();
    }
    if (m_session->arrange(l, states, exactly, [this, done] { setQuiet(false); if (done) done(); })) return l;
    setQuiet(false);
    if (!done) return l;
    // When each has drawn itself
    const auto left = std::make_shared<qsizetype>(l.size());
    const auto once = [done, told = std::make_shared<bool>(false)] { if (!std::exchange(*told, true)) done(); };
    for (QQuickWindow *w : std::as_const(l)) connect(w, &QQuickWindow::frameSwapped, this, [left, once] { if (--*left == 0) once(); }, Qt::SingleShotConnection);
    QTimer::singleShot(l.isEmpty() ? 300 : 1500, this, once);
    return l;
}

// special: a window for some purpose, with a class, a title or a program of its own
void App::restoreOrOpen(const QString &dir, const QString &command, const QJsonObject &start, bool special)
{
    m_session->begin(special || !command.isEmpty() ? Session::Own : Session::Plain, start);
    bool restored = false;
    if (!special && command.isEmpty()) {
        const Session::Found found = m_session->claim(Session::Plain);
        alsoListen(found.sockets);
        m_dropState = QJsonObject::fromVariantMap(found.drop.toMap());
        restored = !open(found.windows).isEmpty();
        for (const QJsonObject &e : found.elsewhere)
            QProcess::startDetached(QCoreApplication::applicationFilePath(), {"--adopt", e.value("id").toString(), "--class=" + e.value("class").toString(), "--config", Config::instance()->path()});
    }
    if (!restored) newWindow(dir, command.isEmpty() ? Config::instance()->value("initial-command").toString() : command);
    else if (!dir.isEmpty() && dir != QDir::homePath()) { // somebody wants to be there
        bool there = false;
        for (TerminalView *t : std::as_const(TerminalView::panes())) there |= t->currentDirectory() == dir;
        if (!there) QMetaObject::invokeMethod(m_windows.last(), "newTab", Q_ARG(QVariant, dir), Q_ARG(QVariant, QString()), Q_ARG(QVariant, QVariant()));
    }
    m_session->touch();
}

bool App::takeOver(const QString &id, bool crashed)
{
    const QJsonObject record = Session::peek(id);
    const QString kind = record.value("kind").toString();
    const Session::Kind k = kind == "own" ? Session::Own : kind == "drop" ? Session::Drop : Session::Plain;
    m_session->begin(k, record.value("start").toObject());
    const Session::Found found = m_session->claim(k, id);
    alsoListen(found.sockets);
    m_dropState = QJsonObject::fromVariantMap(found.drop.toMap());
    const QJsonObject start = record.value("start").toObject();
    firstWindow = {{"fixedTitle", start.value("title").toString()}, {"hold", start.value("hold").toBool()}};
    if (!found.windows.isEmpty() || !m_dropState.isEmpty()) tell('t');
    if (g_word >= 0 || crashed) setQuiet(m_session->quietly());
    const QList<QQuickWindow *> opened = open(found.windows, true, [] { tell('s'); });
    const bool any = !opened.isEmpty();
    firstWindow.clear();
    if (!any && !m_dropState.isEmpty() && !crashed) toggleDropDown(); // whoever wants it asks for it
    m_session->touch();
    if (crashed) {
        for (QQuickWindow *w : opened) QTimer::singleShot(600, w, [w] { QMetaObject::invokeMethod(w, "say", Q_ARG(QVariant, tr("axeTerm had crashed. What runs in here has gone on"))); });
        return any || !m_dropState.isEmpty();
    }
    return any || m_dropDown;
}

QStringList App::sockets() const
{
    QStringList l{ownSocket()};
    for (const QLocalServer *s : m_moreServers) l << s->fullServerName();
    return l;
}

void App::remember()
{
    m_session->begin(Session::Plain, {{"class", QGuiApplication::desktopFileName()}});
    m_session->touch();
}

void App::rememberDropDown()
{
    m_session->begin(Session::Drop, {});
    const Session::Found found = m_session->claim(Session::Drop);
    alsoListen(found.sockets);
    m_dropState = QJsonObject::fromVariantMap(found.drop.toMap());
    open(found.windows); // ordinary ones that belonged to the same axeTerm
}

void App::openConfig() { QDesktopServices::openUrl(QUrl::fromLocalFile(Config::instance()->path())); }
void App::openFolder(const QString &path) { QDesktopServices::openUrl(QUrl::fromLocalFile(path)); }
static void readHosts(const QString &file, int depth, QStringList &out)
{
    QFile f(file);
    if (depth > 8 || !f.open(QIODevice::ReadOnly)) return;
    static const QRegularExpression words("[\\s=]+");
    while (!f.atEnd()) {
        QStringList w = QString::fromUtf8(f.readLine()).trimmed().split(words, Qt::SkipEmptyParts);
        if (w.size() < 2) continue;
        const QString key = w.takeFirst().toLower();
        if (key == "host") {
            for (const QString &h : std::as_const(w)) {
                if (h.startsWith('#')) break;
                if (!h.contains('*') && !h.contains('?') && !h.startsWith('!') && !out.contains(h)) out << h;
            }
        } else if (key == "include") {
            for (QString p : std::as_const(w)) {
                p.remove('"');
                if (p.startsWith("~/")) p.replace(0, 1, QDir::homePath());
                else if (!p.startsWith('/')) p = QDir::homePath() + "/.ssh/" + p;
                const QFileInfo i(p);
                for (const QFileInfo &one : i.dir().entryInfoList({i.fileName()}, QDir::Files, QDir::Name)) readHosts(one.filePath(), depth + 1, out);
            }
        }
    }
}

QStringList App::sshHosts() const
{
    QStringList l;
    readHosts(QDir::homePath() + "/.ssh/config", 0, l);
    return l;
}

QString App::sshCommand(const QString &host) const
{
    if (host.isEmpty() || host.startsWith('-')) return {};
    return '"' + QCoreApplication::applicationDirPath() + "/axectl\" ssh \"" + QString(host).remove('"') + '"';
}

QString App::clipboardText() const { return QGuiApplication::clipboard()->text(); }
void App::copyText(const QString &text, const QString &html)
{
    if (html.isEmpty()) { QGuiApplication::clipboard()->setText(text); return; }
    auto *m = new QMimeData;
    m->setText(text);
    m->setHtml(html);
    QGuiApplication::clipboard()->setMimeData(m);
}

QString App::writeText(const QString &file, const QString &text)
{
    QSaveFile f(file);
    const QByteArray data = text.toUtf8();
    if (f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit()) return {};
    return tr("Could not save %1: %2").arg(file, f.errorString());
}

// All of a window, with its frame. That of one whose title bar has just come or gone may only be known once it is there.
static void put(QQuickWindow *w, const QRect &outside)
{
    for (int i = 0; i < 2; ++i) {
        const QMargins frame = w->frameMargins();
        w->setGeometry(outside.marginsRemoved(frame));
        if (w->frameMargins() == frame) break;
    }
}

bool App::place(QQuickWindow *w, const QString &where)
{
    if (!w || !w->screen() || QGuiApplication::platformName().startsWith("wayland")) return false;
    if (w->visibility() != QWindow::Windowed) w->showNormal();
    const QRect all = w->screen()->availableGeometry();
    const bool along = where.startsWith("full-");
    const QString edge = along ? where.mid(5) : where;
    QRect r = w->frameGeometry();
    r.setSize(r.size().boundedTo(all.size()));
    if (along) (edge == "top" || edge == "bottom") ? r.setWidth(all.width()) : r.setHeight(all.height());
    if (edge == "centered") r.moveCenter(all.center());
    else {
        r.moveLeft(edge == "right" ? all.right() - r.width() + 1 : edge == "left" || along ? all.left() : qBound(all.left(), r.left(), all.right() - r.width() + 1));
        r.moveTop(edge == "bottom" ? all.bottom() - r.height() + 1 : edge == "top" || along ? all.top() : qBound(all.top(), r.top(), all.bottom() - r.height() + 1));
    }
    put(w, r);
    return true;
}

bool App::arrangeWindows(const QString &how)
{
    if (QGuiApplication::platformName().startsWith("wayland")) return false;
    QList<QQuickWindow *> l;
    const QQuickWindow *at = front();
    for (const auto &w : std::as_const(m_windows)) if (w && w != m_dropDown && w->isVisible() && at && w->screen() == at->screen()) l << w;
    if (l.isEmpty()) return true;
    const QRect all = l[0]->screen()->availableGeometry();
    for (qsizetype i = 0; i < l.size(); ++i) {
        QQuickWindow *w = l[i];
        if (w->visibility() != QWindow::Windowed) w->showNormal();
        QRect r = w->frameGeometry();
        if (how == "row") r = QRect(all.left() + int(all.width() * i / l.size()), all.top(), int(all.width() / l.size()), all.height());
        else { // each a title bar further down and to the right; from the corner again when there is no more room
            const int step = qMax(22, w->frameMargins().top()), room = qMax(1, (all.height() - qMin(r.height(), all.height())) / step + 1);
            r.moveTo(all.topLeft() + QPoint(step * int(i), step * int(i % room)));
        }
        put(w, r);
        if (how != "row") w->raise();
    }
    return true;
}

void App::countBells()
{
    int n = 0;
    if (Config::instance()->value("bell-count").toBool())
        for (const auto &w : std::as_const(m_windows)) if (w) n += w->property("rung").toInt();
    if (n == m_badge) return;
    m_badge = n;
    qGuiApp->setBadgeNumber(n);
}

void App::playBell(const QString &sound)
{
    const double loud = qBound(0.0, Config::instance()->value("bell-volume").toDouble(), 1.0);
    if (loud <= 0 || sound.isEmpty() || (m_lastBell.isValid() && m_lastBell.elapsed() < 250)) return;
    m_lastBell.start();
    QString file = sound;
    if (file.startsWith("~/")) file.replace(0, 1, QDir::homePath());
#ifdef Q_OS_MACOS
    QProcess::startDetached("afplay", {"-v", QString::number(loud), sound == "system" ? QStringLiteral("/System/Library/Sounds/Tink.aiff") : file});
#else
    if (sound == "system") {
        const QString exe = QStandardPaths::findExecutable("canberra-gtk-play");
        if (!exe.isEmpty() && loud >= 1) { QProcess::startDetached(exe, {"-i", "bell"}); return; }
        file = "/usr/share/sounds/freedesktop/stereo/bell.oga";
    }
    for (const char *player : {"pw-play", "paplay"})
        if (const QString exe = QStandardPaths::findExecutable(player); !exe.isEmpty()) { QProcess::startDetached(exe, {player[1] == 'w' ? "--volume=" + QString::number(loud) : "--volume=" + QString::number(int(loud * 65536)), file}); return; }
#endif
}

QString App::gitBranch(const QString &dir) const
{
    if (dir.isEmpty()) return {};
    for (QDir d(dir);;) {
        QString git = d.filePath(".git");
        if (QFileInfo(git).isFile()) { // a worktree or submodule points elsewhere
            QFile f(git);
            if (!f.open(QIODevice::ReadOnly)) return {};
            git = QDir(d.path()).absoluteFilePath(QString::fromUtf8(f.read(4096)).trimmed().section("gitdir: ", 1));
        }
        if (QFile head(git + "/HEAD"); head.open(QIODevice::ReadOnly)) {
            const QString ref = QString::fromUtf8(head.read(4096)).trimmed();
            return ref.startsWith("ref: refs/heads/") ? ref.mid(16) : ref.left(7);
        }
        if (!d.cdUp()) return {};
    }
}

QVariantMap App::changes(const QString &dir)
{
    if (dir.isEmpty()) return {};
    if (m_changes.size() > 200) m_changes.clear();
    Changes &c = m_changes[dir];
    if (c.busy || (c.age.isValid() && c.age.elapsed() < 3000)) return c.seen;
    c.busy = true;
    // Agents use git at the same time: take no locks. And run nothing that a repository brings along.
    auto ask = [this, dir](const QStringList &what, const std::function<void(const QByteArray &)> &then) {
        auto *p = new QProcess(this);
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("GIT_OPTIONAL_LOCKS", "0");
        p->setProcessEnvironment(env);
        p->setStandardInputFile(QProcess::nullDevice());
        connect(p, &QProcess::finished, this, [p, then](int code) { then(code == 0 ? p->readAllStandardOutput() : QByteArray()); p->deleteLater(); });
        connect(p, &QProcess::errorOccurred, this, [p, then](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) { then({}); p->deleteLater(); } });
        QTimer::singleShot(10000, p, [p] { p->kill(); });
        p->start("git", QStringList{"-C", dir, "-c", "core.fsmonitor=false", "-c", "core.quotePath=false"} + what);
    };
    ask({"status", "--porcelain=v2", "--branch"}, [this, dir, ask](const QByteArray &status) {
        QVariantMap m;
        int files = 0;
        for (const QByteArray &l : status.split('\n')) {
            if (l.startsWith("# branch.head ")) m["branch"] = QString::fromUtf8(l.mid(14));
            else if (l.startsWith("# branch.ab ")) { const auto w = l.split(' '); m["ahead"] = w.value(2).toInt(); m["behind"] = -w.value(3).toInt(); }
            else if (!l.isEmpty() && !l.startsWith('#')) ++files;
        }
        if (!m.isEmpty()) m["files"] = files;
        auto done = [this, dir, m](const QByteArray &numbers) {
            QVariantMap all = m;
            int added = 0, removed = 0;
            for (const QByteArray &l : numbers.split('\n')) { const auto w = l.split('\t'); added += w.value(0).toInt(); removed += w.value(1).toInt(); }
            if (!all.isEmpty()) { all["added"] = added; all["removed"] = removed; }
            Changes &c = m_changes[dir];
            c.busy = false;
            c.age.start();
            const bool news = c.seen != all;
            c.seen = all;
            if (news) emit changesSeen(dir);
        };
        if (files) ask({"diff", "--no-ext-diff", "--no-textconv", "--numstat", "HEAD"}, done);
        else done({});
    });
    return m_changes[dir].seen;
}

QVariantMap App::system()
{
    QVariantMap m;
    if (double load[1]; getloadavg(load, 1) == 1) m["load"] = load[0];
#ifdef Q_OS_LINUX
    if (QFile f("/proc/meminfo"); f.open(QIODevice::ReadOnly)) {
        double total = 0, free = 0;
        for (const QByteArray &line : f.readAll().split('\n')) {
            if (line.startsWith("MemTotal:")) total = line.simplified().split(' ').value(1).toDouble();
            else if (line.startsWith("MemAvailable:")) free = line.simplified().split(' ').value(1).toDouble();
        }
        if (total > 0) m["memory"] = 100 * (total - free) / total;
    }
    // Rates, measured since somebody last asked. Several bars may ask at once.
    if (!m_load.since.isValid() || m_load.since.elapsed() > 900) {
        qint64 busy = 0, all = 0, in = 0, out = 0;
        if (QFile f("/proc/stat"); f.open(QIODevice::ReadOnly)) {
            const auto w = f.readLine().simplified().split(' ');
            for (int i = 1; i < qMin<int>(9, int(w.size())); ++i) { all += w[i].toLongLong(); if (i != 4 && i != 5) busy += w[i].toLongLong(); }
        }
        if (QFile f("/proc/net/dev"); f.open(QIODevice::ReadOnly))
            for (const QByteArray &line : f.readAll().split('\n')) {
                const qsizetype at = line.indexOf(':');
                if (at < 0 || !QFileInfo::exists("/sys/class/net/" + QString::fromLatin1(line.left(at).trimmed()) + "/device")) continue; // real ones only
                const auto w = line.mid(at + 1).simplified().split(' ');
                in += w.value(0).toLongLong();
                out += w.value(8).toLongLong();
            }
        if (m_load.since.isValid()) {
            const double secs = qMax(0.001, m_load.since.elapsed() / 1000.0);
            m_load.last["cpu"] = all > m_load.all ? 100.0 * double(busy - m_load.busy) / double(all - m_load.all) : 0.0;
            m_load.last["received"] = qMax(0.0, double(in - m_load.in) / secs);
            m_load.last["sent"] = qMax(0.0, double(out - m_load.out) / secs);
        }
        m_load.busy = busy; m_load.all = all; m_load.in = in; m_load.out = out;
        m_load.since.start();
    }
    m.insert(m_load.last);
    // Some laptops take a hundredth of a second to say how full they are, so somebody else asks.
    if (!m_battery.busy && (!m_battery.age.isValid() || m_battery.age.elapsed() > 2500)) {
        m_battery.busy = true;
        Writer::disk().start([this]() -> Writer::Then {
            QVariantMap is;
            for (const QString &b : QDir("/sys/class/power_supply").entryList({"BAT*"})) {
                const QString at = "/sys/class/power_supply/" + b;
                QFile c(at + "/capacity"), s(at + "/status");
                if (!c.open(QIODevice::ReadOnly)) continue;
                is["battery"] = c.readAll().trimmed().toInt();
                is["charging"] = s.open(QIODevice::ReadOnly) && s.readAll().trimmed() == "Charging";
                break;
            }
            return [this, is] {
                m_battery.busy = false;
                m_battery.age.start();
                if (std::exchange(m_battery.is, is) != is) emit systemSeen();
            };
        });
    }
    m.insert(m_battery.is);
#endif
    return m;
}

QString App::hostName() const { return QSysInfo::machineHostName().section('.', 0, 0); }
QString App::homePath() const { return QDir::homePath(); }
QString App::userName() const { return qEnvironmentVariable("USER"); }
void App::notify(const QString &t, const QString &b) { Platform::notify(t, b); }

void App::screenshot(QQuickWindow *w, const QString &path)
{
    QString out = path;
    if (out.isEmpty())
        out = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + "/axeTerm-"
            + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".png";
    w->grabWindow().save(out);
}

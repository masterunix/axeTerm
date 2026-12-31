// axeTerm - remembers the windows, and brings them back. GPL-3.0-or-later.
#include "session.h"
#include "platform.h"
#include "app.h"
#include "config.h"
#include "keep.h"
#include "kwin.h"
#include "shellpty.h"
#include "terminalview.h"
#include "writer.h"
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QGuiApplication>
#include <QJSValue>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <spawn.h>
#include <sys/wait.h>

Session *Session::s_self = nullptr;

static constexpr int kGoneTogether = 200;

static constexpr qint64 kTogether = 10'000;               // closed within these ms: one goodbye, not several
static constexpr qint64 kForget = 2LL * 24 * 3600 * 1000; // windows closed on purpose
static constexpr int kSaveEvery = 2000, kTextEvery = 10'000, kQuiet = 700, kGone = 10;

static const char *const kinds[] = {"plain", "own", "drop"};

static qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

static QHash<QString, QString> environment(pid_t pid)
{
    QHash<QString, QString> e;
    if (QFile f(QString("/proc/%1/environ").arg(pid)); f.open(QIODevice::ReadOnly))
        for (const QByteArray &v : f.readAll().split('\0')) if (const auto i = v.indexOf('='); i > 0) e.insert(QString::fromLocal8Bit(v.left(i)), QString::fromLocal8Bit(v.mid(i + 1)));
    return e;
}

static int lockFile(const QString &path, bool wait)
{
    const int fd = open(QFile::encodeName(path).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    while (flock(fd, LOCK_EX | (wait ? 0 : LOCK_NB)) != 0) {
        if (errno == EINTR) continue;
        close(fd);
        return -1;
    }
    return fd;
}

static QJsonObject readState(const QString &dir)
{
    QFile f(dir + "/state.json");
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

static bool writeState(const QString &dir, const QJsonObject &o, bool sure = false, const std::function<bool()> &still = {})
{
    return Writer::write(dir + "/state.json", QJsonDocument(o).toJson(QJsonDocument::Compact), sure, still);
}

// Every pane of a window that shows a terminal
static void eachPane(const QJsonValue &v, const std::function<void(const QJsonObject &)> &f)
{
    if (v.isArray()) { for (const QJsonValue &e : v.toArray()) eachPane(e, f); return; }
    const QJsonObject o = v.toObject();
    if (o.contains("cwd")) f(o);
    for (const char *k : {"tabs", "tree", "floats", "pane", "a", "b"}) if (o.contains(k)) eachPane(o.value(k), f);
}

QString Session::root() { return QFileInfo(App::sessionFile()).absolutePath() + "/sessions"; }

QJsonObject Session::peek(const QString &id) { return readState(root() + '/' + id); }

bool Session::await(const QString &id)
{
    const QString dir = root() + '/' + id;
    if (id.isEmpty() || id.contains('/') || !QFileInfo(dir).isDir()) return false;
    for (int i = 0; i < 200; ++i) {
        if (const int fd = lockFile(dir + "/lock", false); fd >= 0) { close(fd); return true; }
        usleep(50'000);
    }
    return false;
}

bool Session::left(const QString &id)
{
    const QString dir = root() + '/' + id;
    if (id.isEmpty() || id.contains('/') || !QFileInfo(dir).isDir()) return false;
    const int fd = lockFile(dir + "/lock", false);
    if (fd >= 0) close(fd);
    return fd >= 0;
}

Session::Session(App *app) : QObject(app), m_app(app)
{
    s_self = this;
    m_tick.setInterval(500);
    connect(&m_tick, &QTimer::timeout, this, &Session::tick);
    connect(Config::instance(), &Config::changed, this, [this] {
        if (m_released) return;
        const bool wanted = Config::instance()->value("restore-session").toBool();
        if (on() && !wanted) end(true);
        else if (!on() && wanted && m_begun) { // from here on, with everything that is open
            m_open.clear();
            m_gone.clear();
            m_written.clear();
            begin(m_kind, m_start);
            if (!on()) return;
            for (TerminalView *t : std::as_const(TerminalView::panes())) { t->forgetPictures(); t->holdAgain(); t->touchSaved(); }
            touch();
        }
        if (!on()) return;
        const int lines = Config::instance()->value("restore-lines").toInt();
        if (lines <= 0) dropTexts();
        else if (lines != m_lines) { // what is saved already has another number of them
            for (TerminalView *t : std::as_const(TerminalView::panes())) t->touchSaved();
            touch();
        }
        m_lines = lines;
    });
}

Session::~Session()
{
    end(false);
    Writer::disk().waitForDone();
    s_self = nullptr;
}

void Session::begin(Kind kind, const QJsonObject &start)
{
    const bool first = !m_begun;
    m_begun = true;
    m_lines = Config::instance()->value("restore-lines").toInt();
    m_kind = kind;
    m_start = start;
    if (on()) return;
    QDir().mkpath(root());
    QFile::setPermissions(root(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    if (auto *k = first ? KWin::there() : nullptr) connect(k, &KWin::changed, this, [this] { // KDE does tell us
        m_places = places();
        m_lastPlaces.start();
        if (!on()) return;
        m_changed = true;
        stir();
    });
    if (!Config::instance()->value("restore-session").toBool()) { // nothing of it stays on the disk
        for (const QString &d : QDir(root()).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (const int fd = lockFile(root() + '/' + d + "/lock", false); fd >= 0) { QDir(root() + '/' + d).removeRecursively(); close(fd); }
        return;
    }
    Writer::disk().waitForDone(); // of the last one, if somebody switches this off and on
    m_id = QUuid::createUuid().toString(QUuid::Id128);
    m_dir = root() + '/' + m_id;
    if (!QDir().mkdir(m_dir)) return;
    QFile::setPermissions(m_dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    m_lock = lockFile(file("lock"), false);
    QString run = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (run.isEmpty()) run = QDir::tempPath();
    m_keepPath = run + "/axeterm-keep-" + m_id.left(12);
    if (size_t(m_keepPath.toUtf8().size()) >= sizeof(sockaddr_un::sun_path)) { // a folder of our own where names are short
        const QByteArray mine = "/tmp/axeterm-" + QByteArray::number(getuid());
        mkdir(mine.constData(), 0700);
        struct stat st{};
        const bool safe = lstat(mine.constData(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid() && !(st.st_mode & 077);
        m_keepPath = safe ? QString::fromLatin1(mine) + "/keep-" + m_id.left(12) : QString();
    }
    // Whoever starts in the next moment has to see that we are here.
    put({{"version", 2}, {"kind", kinds[m_kind]}, {"start", m_start}, {"keep", m_keepPath}, {"windows", QJsonArray()}}, ++m_number, false);
}

// forget: the user does not want to be remembered. Otherwise what was closed last stays for the next start.
void Session::end(bool forget)
{
    if (!on()) return;
    m_tick.stop();
    if (!forget) Writer::disk().waitForDone(); // until then the programs are not to end
    if (m_keeper >= 0) {
        KeepMessage m;
        m.op = 'q';
        keepSend(m_keeper, m);
    }
    keeperGone();
    Writer::disk().start([dir = m_dir, lock = m_lock, nothing = forget || (m_open.isEmpty() && m_gone.isEmpty())]() -> Writer::Then {
        if (nothing) QDir(dir).removeRecursively();
        close(lock);
        return {};
    });
    m_lock = -1;
}

// ---- what is open ------------------------------------------------------------------

QJsonObject Session::look(QQuickWindow *w, bool full)
{
    QVariant state;
    if (!w || !QMetaObject::invokeMethod(w, "state", Q_RETURN_ARG(QVariant, state), Q_ARG(QVariant, full))) return {};
    QJsonObject o = QJsonObject::fromVariantMap((state.canConvert<QJSValue>() ? state.value<QJSValue>().toVariant() : state).toMap());
    if (full) {
        QString id = w->property("sessionId").toString();
        if (id.isEmpty()) { id = QUuid::createUuid().toString(QUuid::Id128); w->setProperty("sessionId", id); }
        o["id"] = id;
    } else {
        m_places = places();
        m_lastPlaces.start();
    }
    o["used"] = w->property("used").toDouble();
    if (const QString cls = w->property("appClass").toString(); !cls.isEmpty()) o["class"] = cls;
    o["size"] = QJsonArray{w->width(), w->height()};
    if (const auto v = w->visibility(); v == QWindow::Maximized || v == QWindow::FullScreen) o["shown"] = v == QWindow::Maximized ? "maximized" : "fullscreen";
    if (!QGuiApplication::platformName().startsWith("wayland")) o["at"] = QJsonArray{w->x(), w->y()}; // there it is not known
    if (QJsonObject p = m_places.value(w); !p.isEmpty()) {
        if (!full) for (const char *k : {"address", "front"}) p.remove(k); // of today
        o["place"] = p;
    }
    return o;
}

static bool hasPanes(const QJsonObject &w)
{
    const QJsonArray tabs = w.value("tabs").toArray();
    return std::any_of(tabs.begin(), tabs.end(), [](const QJsonValue &t) { return t.isObject(); });
}

void Session::touch()
{
    if (!on()) return;
    m_changed = m_placesOld = true;
    stir();
}

// Nobody tells us when a window is moved or floats. After anything else has changed they are asked for once more a little later,
// or a window that crashed would come back where it was before that.
bool Session::placesDue() const { return !m_lastPlaces.isValid() || m_lastPlaces.elapsed() > (m_placesOld ? 3000 : 10'000); }

void Session::tick()
{
    if (!m_lastSave.isValid() || m_lastSave.elapsed() >= ((m_changed && !m_trouble) || placesDue() ? 400 : kSaveEvery)) save();
    TerminalView *next = nullptr; // one at a time, the one that has waited longest
    bool more = m_changed || m_placesOld;
    for (TerminalView *t : std::as_const(TerminalView::panes())) {
        if (!t->unsaved()) continue;
        more = true;
        if ((t->savedAgo() >= (m_trouble ? kSaveEvery : kTextEvery) || (!m_trouble && t->quietFor() >= kQuiet && t->savedAgo() >= kQuiet)) && (!next || t->savedAgo() > next->savedAgo())) next = t;
    }
    if (next) saveText(next, false);
    if (!more) { save(); if (!m_changed) m_tick.stop(); }
}

void Session::save()
{
    if (!on()) return;
    m_changed = false;
    m_lastSave.start();
    if (placesDue()) { m_places = places(); m_lastPlaces.start(); m_placesOld = false; }
    m_gone.removeIf([](const QJsonObject &w) { return now() - qint64(w.value("closed").toDouble()) > kForget; });
    m_open.clear();
    for (const QVariant &v : m_app->allWindows())
        if (const QJsonObject o = look(v.value<QQuickWindow *>()); hasPanes(o)) m_open << o;
    if (const QJsonObject d = m_app->waitingDropDown(); !d.isEmpty()) m_open << d;
    const QJsonObject o = state();
    const QByteArray all = QJsonDocument(o).toJson(QJsonDocument::Compact);
    if (all == m_written) return;
    m_written = all;
    store(o);
}

QJsonObject Session::state() const
{
    QJsonArray windows;
    for (const auto *l : {&m_open, &m_gone}) for (const QJsonObject &w : *l) windows << w;
    QJsonObject o{{"version", 2}, {"kind", kinds[m_kind]}, {"start", m_start}, {"sockets", QJsonArray::fromStringList(m_app->sockets())}, {"keep", m_keepPath}, {"windows", windows}};
    if (!m_heritage.isEmpty()) o["took"] = took();
    return o;
}

// Those for the disk are written elsewhere and take their time. One that must be there at once overtakes them, and nothing older
// may come after it.
bool Session::put(QJsonObject o, quint64 number, bool sure)
{
    o["saved"] = double(now());
    std::unique_lock<std::mutex> l(m_putting, std::defer_lock);
    return writeState(m_dir, o, sure, [&] { l.lock(); return number > std::exchange(m_put, qMax(number, m_put)); });
}

// Once it is on the disk, the records it replaces can go, and the texts of panes that are gone.
void Session::store(const QJsonObject &o)
{
    QSet<QString> known;
    eachPane(o.value("windows"), [&](const QJsonObject &p) { known << p.value("id").toString(); });
    for (TerminalView *t : std::as_const(TerminalView::panes())) known << t->paneId();
    QStringList theirs;
    for (const auto &h : std::as_const(m_heritage)) theirs << h.first;
    const bool texts = Config::instance()->value("restore-lines").toInt() > 0;
    Writer::disk().start([this, o, known, theirs, texts, number = ++m_number]() -> Writer::Then {
        const bool ok = put(o, number, true);
        if (ok) {
            for (const QString &dir : theirs) takeOver(dir, texts);
            for (const QString &f : QDir(m_dir).entryList(QDir::Files))
                if (f != "lock" && !f.startsWith("state.json") && !known.contains(f.section('.', 0, 0))) QFile::remove(file(f));
        }
        return [this, ok, theirs] {
            m_trouble = !ok;
            if (!ok) { m_written.clear(); m_changed = true; stir(); return; } // the next tick tries again
            const auto gone = [&](const QPair<QString, int> &h) { if (!theirs.contains(h.first)) return false; close(h.second); return true; };
            if (m_heritage.removeIf(gone)) touch(); // ours need not say any more that it took them
        };
    }, "state", Writer::Same);
}

// The records that are ours now. Once this is on the disk their windows belong to us, or to whoever comes after us, and to nobody
// else, although those records are still there. Without it two axeTerms had them when one was killed in just that moment.
QJsonArray Session::took() const
{
    QJsonArray l;
    for (const auto &h : m_heritage) l << QFileInfo(h.first).fileName();
    return l;
}

QHash<QString, QString> Session::taken() const // which record, by which
{
    QHash<QString, QString> l;
    for (const QString &d : QDir(root()).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (d != m_id) for (const QJsonValue &v : readState(root() + '/' + d).value("took").toArray()) l[v.toString()] = d;
    return l;
}

void Session::saveText(TerminalView *t, bool last)
{
    if (!on() || !t->tmuxPane().isEmpty()) { if (t) t->setSaved(); return; }
    t->setSaved();
    if (Config::instance()->value("restore-lines").toInt() <= 0) { dropTexts(); return; }
    bool alternate = false;
    const QByteArray text = t->contents(&alternate);
    const QString id = t->paneId();
    if (QList<TerminalView::Pixels> all; !alternate && t->pictures(&all, last)) write(id + ".img", [all] {
        QJsonArray images;
        QByteArray data;
        for (const auto &p : all) {
            const QByteArray packed = qCompress(p.raw, 1).mid(4); // without the length that Qt puts before it
            images << QJsonObject{{"id", double(p.id)}, {"w", p.width}, {"h", p.height}, {"f", p.depth * 8}, {"size", packed.size()}};
            data += packed;
        }
        return images.isEmpty() ? QByteArray() : QJsonDocument(QJsonObject{{"images", images}}).toJson(QJsonDocument::Compact) + '\n' + data;
    }, [id](bool ok) { if (auto *t = ok ? nullptr : TerminalView::panes().value(id)) t->forgetPictures(); });
    // It counts as saved since it was asked for. If that was wrong, it is due again, also when nothing more is printed.
    write(alternate ? id + ".alt" : id, [text] { return qCompress(text, 3); }, [this, id](bool ok) {
        m_trouble = !ok;
        if (ok) return;
        if (auto *t = TerminalView::panes().value(id)) t->touchSaved();
        stir();
    });
    if (!alternate) write(id + ".alt", [] { return QByteArray(); }); // that program is gone
}

void Session::write(const QString &name, const std::function<QByteArray()> &what, const std::function<void(bool)> &then)
{
    const int number = ++m_soonCount;
    m_soon[name] = {number, what};
    QStringList files{file(name)};
    for (const auto &h : std::as_const(m_heritage)) files << h.first + '/' + name;
    Writer::disk().start([this, name, what, then, number, files]() -> Writer::Then {
        const QByteArray all = what();
        bool ok = true;
        if (all.isEmpty()) for (const QString &f : files) QFile::remove(f);
        else ok = Writer::write(files.first(), all);
        return [this, name, then, number, ok] {
            if (m_soon.value(name).number == number) m_soon.remove(name);
            if (then) then(ok);
        };
    }, files.first());
}

// All of it, that of closed windows as well
void Session::dropTexts()
{
    m_soon.clear();
    for (TerminalView *t : std::as_const(TerminalView::panes())) t->forgetPictures();
    Writer::disk().start([dir = m_dir]() -> Writer::Then {
        for (const QString &f : QDir(dir).entryList(QDir::Files)) if (f != "lock" && !f.startsWith("state.json")) QFile::remove(dir + '/' + f);
        return {};
    }, "texts");
}

void Session::flush(bool texts)
{
    if (!on()) return;
    m_lastPlaces.invalidate();
    if (texts) for (TerminalView *t : std::as_const(TerminalView::panes())) if (t->unsaved()) saveText(t);
    save();
    Writer::disk().waitForDone();
}

// The last ten that were closed, and all that said goodbye together, however many: those come back by themselves.
void Session::trimGone()
{
    const auto at = [&](qsizetype i) { return qint64(m_gone[i].value("closed").toDouble()); };
    qsizetype first = m_gone.size() - 1;
    while (first > 0 && at(first) - at(first - 1) <= kTogether) --first;
    first = qMin(first, qMax<qsizetype>(0, m_gone.size() - kGone));
    m_gone.remove(0, qBound<qsizetype>(0, qMax(first, m_gone.size() - kGoneTogether), m_gone.size()));
}

void Session::closed(QQuickWindow *w, bool ended, bool killed)
{
    if (!on()) return;
    m_places = places();
    m_lastPlaces.start();
    const QString id = w->property("sessionId").toString();
    QJsonObject o = look(w);
    const bool empty = !hasPanes(o);
    // The system ended the programs in it, as when it shuts down: it stays as we saw it last.
    if (empty && killed) for (const QJsonObject &l : std::as_const(m_open)) if (l.value("id") == id) o = l;
    m_app->forget(w);
    if (hasPanes(o) && !(ended && !killed)) {
        QSet<QString> mine;
        eachPane(o, [&](const QJsonObject &p) { mine << p.value("id").toString(); });
        for (const QString &p : std::as_const(mine)) if (auto *t = TerminalView::panes().value(p); t && t->unsaved()) saveText(t);
        o["closed"] = double(now());
        m_gone << o;
        trimGone();
    }
    save();
}

bool Session::leave()
{
    if (!on()) return false;
    if (!allKept()) { // the keeper may have ended since
        holdAll();
        if (!allKept()) return false; // they would not survive
    }
    for (TerminalView *t : std::as_const(TerminalView::panes())) if (t->tmuxPane().isEmpty()) t->touchSaved();
    m_handsOver = Writer::disk().hurry = true;
    flush(true);
    m_handsOver = false; // the writer goes on hurrying until everything else is put away, too
    return true;
}

// Ended on purpose, the windows wait for the next start. Only what a signal handler may call.
static volatile sig_atomic_t g_keeper = -1;
static void endedOnPurpose(int signal)
{
    KeepMessage m;
    m.op = 'r';
    if (g_keeper >= 0) keepSend(g_keeper, m);
    ::signal(signal, SIG_DFL);
    raise(signal);
}

void Session::heedSignals() { for (const int s : {SIGTERM, SIGINT, SIGHUP}) if (::signal(s, endedOnPurpose) == SIG_IGN) ::signal(s, SIG_IGN); }

void Session::release()
{
    m_tick.stop();
    Writer::disk().waitForDone();
    m_released = true;
    KeepMessage m;
    m.op = 'r';
    if (m_keeper >= 0) keepSend(m_keeper, m);
    keeperGone(); // it waits for the next one now
    close(m_lock);
    m_lock = -1;
}

bool Session::resume()
{
    const int all = lockFile(root() + "/lock", true);
    const int lock = taken().contains(m_id) ? -1 : lockFile(file("lock"), false);
    if (all >= 0) close(all);
    if (lock < 0) return false;
    m_lock = lock;
    m_released = false;
    // The keeper has let go of us. Another one takes its place, and we have our terminals still.
    fetch(m_keepPath);
    for (const Alive &a : std::as_const(m_alive)) close(a.fd);
    m_alive.clear();
    holdAll();
    for (TerminalView *t : std::as_const(TerminalView::panes())) t->touchSaved();
    touch();
    return true;
}

// ---- records that are damaged --------------------------------------------------------

// A window that fails halfway leaves you without a terminal. So every value has its type and a sensible size before
// anybody uses it; what makes no sense is left out, and the rest comes back.
static double numberIn(const QVariant &v, double least, double most, double otherwise)
{
    bool ok = v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int || v.typeId() == QMetaType::LongLong;
    const double d = ok ? v.toDouble(&ok) : 0;
    return ok && qIsFinite(d) && d >= least && d <= most ? d : otherwise;
}

static QString textIn(const QVariant &v) { return v.typeId() == QMetaType::QString ? v.toString().remove(QChar(0)) : QString(); }

static QStringList textsIn(const QVariant &v)
{
    QStringList l;
    if (v.typeId() == QMetaType::QVariantList || v.typeId() == QMetaType::QStringList)
        for (const QVariant &t : v.toList()) if (t.typeId() == QMetaType::QString) l << t.toString();
    return l;
}

static QVariantMap mapIn(const QVariant &v) { return v.typeId() == QMetaType::QVariantMap ? v.toMap() : QVariantMap(); }

static QVariantMap saneNode(const QVariant &v, QSet<QString> &seen, int depth = 0)
{
    const QVariantMap n = mapIn(v);
    if (n.isEmpty() || depth > 60) return {};
    if (n.contains("a") || n.contains("b")) {
        const QVariantMap a = saneNode(n["a"], seen, depth + 1), b = saneNode(n["b"], seen, depth + 1);
        if (a.isEmpty() || b.isEmpty()) return a.isEmpty() ? b : a;
        return {{"across", n["across"].typeId() != QMetaType::Bool || n["across"].toBool()}, {"ratio", numberIn(n["ratio"], 0.01, 0.99, 0.5)}, {"a", a}, {"b", b}};
    }
    QVariantMap out;
    for (const char *k : {"cwd", "profile", "ssh", "command", "type", "started", "shown", "log", "jobs", "url", "givenTitle", "givenBadge", "givenColor", "address", "rest", "tail", "unsent", "slow", "bare"})
        if (n.contains(k)) out[k] = textIn(n[k]);
    for (const char *k : {"direct", "hold", "readOnly", "gate", "alert", "noMouse"}) if (n[k].typeId() == QMetaType::Bool) out[k] = n[k];
    if (const double f = numberIn(n["font"], 4, 200, 0); f > 0) out["font"] = f;
    if (const QVariantMap a = mapIn(n["agent"]); !a.isEmpty()) out["agent"] = a; // see Agent::kept()
    if (n.contains("reports")) out["reports"] = n["reports"].typeId() == QMetaType::QVariantList ? n["reports"] : QVariant(QVariantList());
    static const QRegularExpression name("^[\\w-]{1,64}$"); // a file is called like it
    QString id = textIn(n["id"]);
    if (!name.match(id).hasMatch() || seen.contains(id)) id.clear();
    seen << id;
    out["id"] = id;
    return out;
}

static QVariantMap saneTab(const QVariant &v, QSet<QString> &seen)
{
    const QVariantMap t = mapIn(v);
    QVariantMap tree = saneNode(t["tree"], seen);
    QVariantList floats;
    for (const QVariant &f : t["floats"].typeId() == QMetaType::QVariantList ? t["floats"].toList() : QVariantList()) {
        const QVariantMap m = mapIn(f), pane = saneNode(m["pane"], seen);
        if (pane.isEmpty() || pane.contains("a")) continue;
        if (tree.isEmpty()) { tree = pane; continue; } // a tab needs something that does not float
        floats << QVariantMap{{"x", numberIn(m["x"], -1, 1, 0.2)}, {"y", numberIn(m["y"], -1, 1, 0.2)}, {"w", numberIn(m["w"], 0.05, 1, 0.6)}, {"h", numberIn(m["h"], 0.05, 1, 0.6)}, {"pane", pane}};
    }
    if (tree.isEmpty()) return {};
    QString tint = textIn(t["tint"]);
    if (!tint.isEmpty() && !QColor::isValidColorName(tint)) tint.clear();
    QVariantMap out{{"title", textIn(t["title"])}, {"tint", tint}, {"group", textIn(t["group"])}, {"tree", tree}, {"floats", floats}};
    for (const char *k : {"pinned", "hidden", "zoomed", "floatsHidden", "finished", "failed", "attention"}) if (t[k].typeId() == QMetaType::Bool) out[k] = t[k];
    if (t.contains("order")) { out["order"] = textsIn(t["order"]); out["current"] = int(numberIn(t["current"], -1, 10000, -1)); }
    if (t.contains("front")) out["front"] = int(numberIn(t["front"], -1, 10000, -1));
    return out;
}

QVariantMap Session::sane(const QVariantMap &w)
{
    const auto listIn = [&](const char *k) { return w[k].typeId() == QMetaType::QVariantList ? w[k].toList() : QVariantList(); };
    QSet<QString> seen;
    QVariantList tabs, undo;
    int current = int(numberIn(w["current"], 0, 100000, 0)), index = -1; // counts those that are left out as well
    const int front = current;
    for (const QVariant &v : listIn("tabs")) {
        ++index;
        if (const QVariantMap t = saneTab(v, seen); !t.isEmpty()) tabs << t;
        else if (index < front) --current;
    }
    if (tabs.isEmpty()) return {};
    for (const QVariant &v : listIn("undo")) if (const QVariantMap t = saneTab(v, seen); !t.isEmpty()) undo << t;
    QVariantMap out{{"tabs", tabs}, {"undo", undo}, {"current", current}, {"folded", textsIn(w["folded"])}, {"inTmux", w["inTmux"].typeId() == QMetaType::Bool && w["inTmux"].toBool()}};
    if (const QString id = textIn(w["id"]); !id.isEmpty() && id.size() < 100) out["id"] = id;
    if (const double used = numberIn(w["used"], 0, 1e15, 0); used > 0) out["used"] = used;
    if (const int rung = int(numberIn(w["rung"], 1, 99, 0)); rung > 0) out["rung"] = rung;
    if (const QString s = textIn(w["shown"]); !s.isEmpty()) out["shown"] = s;
    if (const QString s = textIn(w["name"]); !s.isEmpty()) out["name"] = s.left(300);
    static const QRegularExpression cls("^[\\w.-]{1,100}$");
    if (const QString s = textIn(w["class"]); cls.match(s).hasMatch()) out["class"] = s;
    auto pair = [&](const char *k, double least, double most) {
        const QVariantList l = w[k].typeId() == QMetaType::QVariantList ? w[k].toList() : QVariantList();
        const double a = numberIn(l.value(0), least, most, 1e9), b = numberIn(l.value(1), least, most, 1e9);
        if (l.size() == 2 && a < 1e9 && b < 1e9) out[k] = QVariantList{a, b};
    };
    pair("size", 60, 30000);
    pair("at", -100000, 100000);
    return out;
}

// ---- what was open -----------------------------------------------------------------

Session::Found Session::claim(Kind kind, const QString &only)
{
    Found found;
    if (!on()) return found;
    const int all = lockFile(root() + "/lock", true); // two may start at once
    struct Record { QString id, dir; int lock; QJsonObject state; };
    QList<Record> records;
    QJsonArray sockets;
    bool others = false; // windows of the user's in another axeTerm
    const QHash<QString, QString> gone = taken(); // of these only the texts and the terminals are left, for whoever gets the record that took them
    for (const QFileInfo &i : QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (i.fileName() == m_id || (!only.isEmpty() && i.fileName() != only && gone.value(i.fileName()) != only)) continue;
        const QString dir = i.absoluteFilePath();
        const int lock = lockFile(dir + "/lock", false);
        if (lock < 0) { others |= readState(dir).value("kind") == "plain"; continue; }
        const QJsonObject s = readState(dir);
        if (s.value("version").toInt() != 2) {
            if (i.lastModified().msecsTo(QDateTime::currentDateTime()) > 60'000) QDir(dir).removeRecursively(); // it never got to saving anything
            close(lock);
            continue;
        }
        bool twice = false; // A copy of one of our panes, with the same number, as arrangements made them until 28 December 2026: one of the two would be lost.
        if (!only.isEmpty()) eachPane(s.value("windows"), [&](const QJsonObject &p) { const QString id = p.value("id").toString(); twice |= m_alive.contains(id) || TerminalView::panes().contains(id); });
        if (twice) { close(lock); continue; }
        records << Record{i.fileName(), dir, lock, s};
        found.any |= only.isEmpty() || i.fileName() == only;
    }
    // Ours are those of this kind, and what they have taken from others before they could clear it away.
    const auto ours = [&](const Record &r) {
        const QString by = gone.value(r.id);
        for (const Record &t : std::as_const(records)) if (t.id == (by.isEmpty() ? r.id : by)) return !only.isEmpty() || t.state.value("kind") == (kind == Drop ? "drop" : "plain");
        return false;
    };

    // Everything open when its axeTerm died comes back. So does what was closed right before all of it ended:
    // closing five windows takes a moment. What was closed on purpose long before does not.
    QList<qint64> ends;
    for (const Record &r : std::as_const(records))
        for (const QJsonValue &w : r.state.value("windows").toArray())
            ends << qint64(w.toObject().value("closed").toDouble(r.state.value("saved").toDouble()));
    std::sort(ends.begin(), ends.end(), std::greater<>());
    qint64 since = ends.value(0);
    for (const qint64 t : std::as_const(ends)) if (since - t <= kTogether) since = t; else break;

    for (Record &r : records) {
        const QString was = r.state.value("kind").toString(), cls = r.state.value("start").toObject().value("class").toString();
        const QJsonArray take = r.state.value("take").toArray();
        const bool alive = !r.state.value("keep").toString().isEmpty() && QFileInfo::exists(r.state.value("keep").toString());
        QJsonArray wanted, rest;
        for (const QJsonValue &v : gone.contains(r.id) ? QJsonArray() : r.state.value("windows").toArray()) {
            QJsonObject w = v.toObject();
            const qint64 at = qint64(w.value("closed").toDouble());
            bool yes = !at || (only.isEmpty() && !others && at >= since); // of one that goes on nothing is over but what was closed
            if (!only.isEmpty() && !take.isEmpty()) yes = take.contains(w.value("id"));
            // A program that somebody opened a window for runs again only if it goes on where it was.
            if (yes && was == "own" && !(alive && !at)) {
                bool goesOn = false;
                eachPane(w, [&](const QJsonObject &p) { goesOn |= !p.value("direct").toBool() || !p.value("command").toString().isEmpty() || !p.value("ssh").toString().isEmpty(); });
                if (!goesOn) continue;
            }
            if (yes) wanted << w;
            else if (now() - at < kForget) rest << w;
        }
        if (!ours(r)) {
            if (gone.contains(r.id)) continue;
            if (kind == Plain && was == "own" && !wanted.isEmpty()) {
                QJsonArray ids;
                for (const QJsonValue &w : std::as_const(wanted)) ids << w.toObject().value("id");
                r.state["take"] = ids;
                writeState(r.dir, r.state);
                found.elsewhere << QJsonObject{{"id", r.id}, {"class", cls}};
            }
            if (wanted.isEmpty() && rest.isEmpty()) QDir(r.dir).removeRecursively();
            continue;
        }
        for (const QJsonValue &v : std::as_const(wanted)) {
            QJsonObject w = v.toObject();
            w.remove("closed");
            if (!only.isEmpty() && !cls.isEmpty() && !w.contains("class") && cls != QGuiApplication::desktopFileName()) w["class"] = cls; // the desktop knows it by that
            m_open << w;
            if (w.value("dropDown").toBool()) found.drop = w.toVariantMap();
            else found.windows << w.toVariantMap();
        }
        for (const QJsonValue &w : std::as_const(rest)) m_gone << w.toObject();
        for (const QJsonValue &s : r.state.value("sockets").toArray()) sockets << s;
        if (r.state.contains("socket")) sockets << r.state.value("socket"); // written before 2026-12-24
    }
    std::sort(m_gone.begin(), m_gone.end(), [](const QJsonObject &a, const QJsonObject &b) { return a.value("closed").toDouble() < b.value("closed").toDouble(); });
    trimGone();
    // First ours is on the disk, then we take their terminals, then theirs goes. Whatever happens in between, nothing is lost, and
    // nobody else has it. If ours cannot be written, because the disk is full, theirs stays until it can.
    for (const Record &r : std::as_const(records)) {
        if (ours(r)) m_heritage << QPair(r.dir, r.lock);
        else close(r.lock);
    }
    if (!m_heritage.isEmpty()) put(state(), ++m_number, false);
    for (const Record &r : std::as_const(records)) if (ours(r)) fetch(r.state.value("keep").toString());
    found.sockets = addresses(sockets);
    // Programs in panes that were too new to be written down get a tab each.
    QSet<QString> known;
    for (const QJsonObject &w : std::as_const(m_open)) eachPane(w, [&](const QJsonObject &p) { known << p.value("id").toString(); });
    QJsonArray strays;
    for (auto it = m_alive.cbegin(); it != m_alive.cend(); ++it)
        if (!known.contains(it.key())) strays << QJsonObject{{"title", ""}, {"tree", QJsonObject{{"id", it.key()}, {"cwd", QString::fromStdString(Pty::processCwd(it->pid))}}}};
    if (!strays.isEmpty()) {
        QJsonObject w = found.windows.isEmpty() ? QJsonObject{{"id", QUuid::createUuid().toString(QUuid::Id128)}, {"current", 0}} : QJsonObject::fromVariantMap(found.windows.last().toMap());
        QJsonArray tabs = w.value("tabs").toArray();
        for (const QJsonValue &t : std::as_const(strays)) tabs << t;
        w["tabs"] = tabs;
        if (found.windows.isEmpty()) found.windows << w.toVariantMap(); else found.windows.last() = w.toVariantMap();
        m_open.removeIf([&](const QJsonObject &o) { return o.value("id") == w.value("id"); });
        m_open << w;
    }
    // The one used last is opened last, and so in front.
    std::stable_sort(found.windows.begin(), found.windows.end(), [](const QVariant &a, const QVariant &b) { return a.toMap()["used"].toDouble() < b.toMap()["used"].toDouble(); });

    if (!m_heritage.isEmpty()) store(state());
    if (all >= 0) close(all);
    return found;
}

QVariant Session::reopen(QStringList *sockets)
{
    if (!on()) return {};
    // Windows are often an axeTerm each: look at those that ended, too.
    const int all = lockFile(root() + "/lock", true);
    QString best;
    double at = m_gone.isEmpty() ? 0 : m_gone.last().value("closed").toDouble();
    const QHash<QString, QString> gone = taken();
    for (const QString &d : QDir(root()).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (d == m_id || gone.contains(d)) continue;
        const int lock = lockFile(root() + '/' + d + "/lock", false);
        if (lock < 0) continue;
        const QJsonObject s = readState(root() + '/' + d);
        if (s.value("kind") == "plain")
            for (const QJsonValue &w : s.value("windows").toArray())
                if (const double t = w.toObject().value("closed").toDouble(s.value("saved").toDouble()); t > at) { at = t; best = d; }
        close(lock);
    }
    if (!best.isEmpty()) {
        const QString dir = root() + '/' + best;
        if (const int lock = lockFile(dir + "/lock", false); lock >= 0) {
            const QJsonObject s = readState(dir);
            for (const QJsonValue &v : s.value("windows").toArray()) {
                QJsonObject w = v.toObject();
                if (!w.contains("closed")) w["closed"] = s.value("saved");
                m_gone << w;
            }
            std::sort(m_gone.begin(), m_gone.end(), [](const QJsonObject &a, const QJsonObject &b) { return a.value("closed").toDouble() < b.value("closed").toDouble(); });
            m_heritage << QPair(dir, lock);
            put(state(), ++m_number, false); // in the same order as above
            fetch(s.value("keep").toString());
            store(state());
            *sockets = addresses(s.value("sockets").toArray());
        }
    }
    if (all >= 0) close(all);
    if (m_gone.isEmpty()) return {};
    QJsonObject w = m_gone.takeLast();
    w.remove("closed");
    m_open << w;
    return w.toVariantMap();
}

// In the writer's thread
void Session::takeOver(const QString &dir, bool texts) const
{
    for (const QString &f : QDir(dir).entryList(QDir::Files)) // what we wrote since is newer
        if (texts && f != "lock" && !f.startsWith("state.json") && !QFile::exists(file(f))) QFile::rename(dir + '/' + f, file(f));
    QDir(dir).removeRecursively();
}

// The terminals of an axeTerm that is no more
void Session::fetch(const QString &path)
{
    const QByteArray p = QFile::encodeName(path);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (p.isEmpty() || size_t(p.size()) >= sizeof a.sun_path || !QFileInfo::exists(path)) return;
    memcpy(a.sun_path, p.constData(), size_t(p.size()) + 1);
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);
    const timeval limit{8, 0}; // with too much to do the computer lets it wait. Without it these programs would go on unseen
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    fcntl(s, F_SETFD, FD_CLOEXEC);
    if (s >= 0 && ::connect(s, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0) {
        QHash<QString, Alive> got;
        KeepMessage m;
        int fd = -1;
        bool whole = false;
        while (!whole && keepReceive(s, m, &fd)) {
            if (m.op == 'a' && fd >= 0) { fcntl(fd, F_SETFD, FD_CLOEXEC); got.insert(QString::fromLatin1(m.id), {fd, pid_t(m.pid)}); }
            whole = m.op == 'e';
        }
        if (whole) {
            for (auto it = got.cbegin(); it != got.cend(); ++it) { hold(it.key(), it->fd, it->pid); m_alive.insert(it.key(), it.value()); }
            KeepMessage k;
            k.op = 'k';
            keepSend(s, k);
        } else for (const Alive &l : std::as_const(got)) close(l.fd); // the keeper still has them
    } else if (errno == ECONNREFUSED) QFile::remove(path);
    if (s >= 0) close(s);
}

// Where the programs that go on expect us: each knows the axeTerm it was started in, which may have been long before the
// last one. An address that none of them knows is dropped, or there would be one more with every restart.
QStringList Session::addresses(const QJsonArray &all) const
{
    QHash<QString, QString> told;
    for (const auto *l : {&m_open, &m_gone})
        for (const QJsonObject &w : *l) eachPane(w, [&](const QJsonObject &p) { told[p.value("id").toString()] = p.value("address").toString(); });
    QStringList needed;
    bool sure = true;
    for (auto it = m_alive.cbegin(); it != m_alive.cend(); ++it) {
        QString a = told.value(it.key());
        if (a.isEmpty()) a = environment(it->pid).value("AXETERM_SOCKET"); // too new to be written down, or older than 28 December 2026
        if (a.isEmpty()) sure = false; // a Mac does not tell
        else needed << a;
    }
    if (!sure) for (const QJsonValue &s : all) needed << s.toString();
    needed.removeDuplicates();
    return needed;
}

Session::Past Session::past(const QString &pane)
{
    Past p;
    if (!on() || Config::instance()->value("restore-lines").toInt() <= 0) return p;
    QStringList dirs{m_dir};
    for (const auto &h : std::as_const(m_heritage)) dirs << h.first;
    dirs << m_dir; // again: just now it may be on the way from there to here
    auto read = [&](const QString &name, bool packed = true) {
        const auto open = [packed](const QByteArray &all) { return packed && !all.isEmpty() ? qUncompress(all) : all; };
        if (const auto it = m_soon.constFind(name); it != m_soon.cend()) return open(it->what()); // of a window closed a moment ago
        for (const QString &d : std::as_const(dirs)) {
            QFile f(d + '/' + name);
            if (f.open(QIODevice::ReadOnly)) return open(f.readAll());
        }
        return QByteArray();
    };
    p.text = TerminalView::lastLines(read(pane), Config::instance()->value("restore-lines").toInt()); // which may have been more then
    p.alternate = read(pane + ".alt");
    p.pictures = read(pane + ".img", false);
    if (!m_alive.contains(pane)) write(pane + ".alt", [] { return QByteArray(); }); // it may not print anything before the next one has to know
    return p;
}

bool Session::alive(const QString &pane, int *fd, pid_t *pid)
{
    const auto it = m_alive.constFind(pane);
    if (it == m_alive.cend()) return false;
    *fd = it->fd;
    *pid = it->pid;
    m_alive.erase(it);
    return true;
}

void Session::holdAll()
{
    for (TerminalView *t : std::as_const(TerminalView::panes())) t->holdAgain();
}

void Session::keeperGone()
{
    if (m_keeperPid > 0) { // or it stays in the list of processes
        auto *again = new QTimer(qApp);
        connect(again, &QTimer::timeout, again, [again, pid = std::exchange(m_keeperPid, 0), left = 40]() mutable { if (waitpid(pid, nullptr, WNOHANG) != 0 || --left <= 0) again->deleteLater(); });
        again->start(100);
    }
    if (m_keeperEnds) { m_keeperEnds->setEnabled(false); m_keeperEnds->deleteLater(); m_keeperEnds = nullptr; }
    g_keeper = -1;
    if (m_keeper >= 0) close(m_keeper);
    m_keeper = -1;
    m_held.clear();
}

bool Session::allKept()
{
    const auto &panes = TerminalView::panes();
    const auto needs = [](const TerminalView *t) { return t->tmuxPane().isEmpty() && t->alive(); };
    if (std::none_of(panes.cbegin(), panes.cend(), needs)) return true;
    if (m_keeper < 0) return false;
    KeepMessage m;
    m.op = 'c';
    int fd = -1;
    if (!keepSend(m_keeper, m) || !keepReceive(m_keeper, m, &fd)) {
        m.op = 'q'; // should it only be slow: another one takes its place
        keepSend(m_keeper, m);
        keeperGone();
        return false;
    }
    return m.op == 'c' && m.pid >= m_held.size() && std::all_of(panes.cbegin(), panes.cend(), [&](const TerminalView *t) { return !needs(t) || m_held.contains(t->paneId()); });
}

void Session::hold(const QString &pane, int fd, pid_t pid)
{
    if (!on() || m_keepPath.isEmpty()) return;
    if (m_keeper < 0) {
        const QByteArray program = QFile::encodeName(QCoreApplication::applicationDirPath() + "/axectl"), path = QFile::encodeName(m_keepPath);
        int s[2];
        if (!QFileInfo(QFile::decodeName(program)).isExecutable() || socketpair(AF_UNIX, SOCK_STREAM, 0, s) != 0) { m_keepPath.clear(); return; }
        for (const int e : s) fcntl(e, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
        const int quiet = 1; // should the keeper be gone, that is no reason to go as well
        setsockopt(s[0], SOL_SOCKET, SO_NOSIGPIPE, &quiet, sizeof quiet);
#endif
        QList<QByteArray> line{"axectl", "keep", path};
        if (Config::instance()->value("restore-at-once").toBool()) { // how to start us again after a crash
            QString me = QCoreApplication::applicationFilePath();
            if (me.endsWith(" (deleted)")) me.chop(10);
            line << QFile::encodeName(me) << "--revive" << m_id.toLatin1() << "--class=" + QGuiApplication::desktopFileName().toLocal8Bit() << "--config" << QFile::encodeName(Config::instance()->path());
        }
        std::vector<char *> argv;
        for (QByteArray &a : line) argv.push_back(a.data());
        argv.push_back(nullptr);
#ifdef __linux__
        // Copies nothing of our memory, see Pty::spawn(). It is our child then, and somebody has to hear of its end: keeperGone().
        pid_t child = -1;
        posix_spawn_file_actions_t files;
        posix_spawnattr_t how;
        posix_spawn_file_actions_init(&files);
        posix_spawnattr_init(&how);
        sigset_t none, all;
        sigemptyset(&none);
        sigfillset(&all);
        posix_spawnattr_setsigmask(&how, &none);
        posix_spawnattr_setsigdefault(&how, &all);
        posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
        posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDWR, 0);
        for (int i = 1; i < 3; ++i) posix_spawn_file_actions_adddup2(&files, 0, i);
        posix_spawn_file_actions_adddup2(&files, s[1], 3); // also if it is 3 already: then it only stays open
        posix_spawn_file_actions_addclosefrom_np(&files, 4);
        posix_spawn_file_actions_addchdir_np(&files, "/");
        if (posix_spawn(&child, program.constData(), &files, &how, argv.data(), environ) != 0) child = -1;
        posix_spawn_file_actions_destroy(&files);
        posix_spawnattr_destroy(&how);
        close(s[1]);
        if (child < 0) { close(s[0]); return; }
        m_keeperPid = child;
#else
        const pid_t child = fork(); // only plain system calls until exec
        if (child == 0) {
            setsid();
            if (fork() != 0) _exit(0); // not ours to wait for
            const int null = ::open("/dev/null", O_RDWR);
            for (int i = 0; i < 3; ++i) dup2(null, i);
            if (s[1] == 3) fcntl(3, F_SETFD, 0); else dup2(s[1], 3);
            for (int i = 4; i < 1024; ++i) close(i);
            if (chdir("/") != 0) _exit(1);
            execv(program.constData(), argv.data());
            _exit(127);
        }
        close(s[1]);
        if (child < 0) { close(s[0]); return; }
        while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
#endif
        g_keeper = m_keeper = s[0];
        const timeval limit{3, 0};
        setsockopt(m_keeper, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        m_keeperAge.start();
        // It says nothing unless it is asked, so this is its end. Another one follows, unless they all end at once.
        m_keeperEnds = new QSocketNotifier(m_keeper, QSocketNotifier::Read, this);
        connect(m_keeperEnds, &QSocketNotifier::activated, this, [this] {
            char c;
            const ssize_t n = m_keeper < 0 ? 1 : recv(m_keeper, &c, 1, MSG_PEEK | MSG_DONTWAIT);
            if (n > 0 || (n < 0 && (errno == EAGAIN || errno == EINTR))) return;
            m_quickEnds = m_keeperAge.elapsed() > 5000 ? 0 : m_quickEnds + 1;
            keeperGone();
            if (m_quickEnds < 4) QTimer::singleShot(m_quickEnds * 1000, this, [this] { if (on()) holdAll(); });
        });
    }
    KeepMessage m;
    m.op = 'a';
    m.pid = int32_t(pid);
    qstrncpy(m.id, pane.toLatin1().constData(), sizeof m.id);
    if (keepSend(m_keeper, m, fd)) m_held << pane;
    else {
        keeperGone();
        if (!std::exchange(m_again, true)) holdAll(); // a new one, for all of them
        m_again = false;
    }
}

void Session::letGo(const QString &pane)
{
    m_held.remove(pane);
    if (m_keeper < 0) return;
    KeepMessage m;
    m.op = 'd';
    qstrncpy(m.id, pane.toLatin1().constData(), sizeof m.id);
    keepSend(m_keeper, m);
}

// ---- where windows are -------------------------------------------------------------

// Wayland keeps that from us. Hyprland tells who asks.
static QByteArray hyprland(const QByteArray &request)
{
    const QString instance = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (instance.isEmpty()) return {};
    QLocalSocket s;
    s.connectToServer(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + instance + "/.socket.sock");
    if (!s.waitForConnected(200)) return {};
    s.write(request);
    s.flush();
    QByteArray all;
    while (s.waitForReadyRead(300)) all += s.readAll();
    return all + s.readAll();
}

static QJsonArray clients() { return QJsonDocument::fromJson(hyprland("j/clients")).array(); }

// Our windows there, in the order they appeared
static QList<QJsonObject> ours(const QJsonArray &all)
{
    QList<QJsonObject> l;
    for (const QJsonValue &v : all)
        if (v.toObject().value("pid").toInteger() == QCoreApplication::applicationPid()) l << v.toObject();
    auto order = [](const QJsonObject &o) { return o.value("stableId").toString().toULongLong(nullptr, 16); };
    std::sort(l.begin(), l.end(), [&](const QJsonObject &a, const QJsonObject &b) { return order(a) < order(b); });
    return l;
}

QHash<QQuickWindow *, QJsonObject> Session::places() const
{
    QHash<QQuickWindow *, QJsonObject> p;
    if (auto *k = m_begun ? KWin::there() : nullptr) {
        if (m_arranging) return m_places;
        const QList<QJsonObject> there = k->windows();
        QList<QQuickWindow *> shown;
        for (const QVariant &v : m_app->windows()) if (auto *w = v.value<QQuickWindow *>(); w && w->isVisible()) shown << w;
        if (there.size() != shown.size()) return m_places;
        for (qsizetype i = 0; i < there.size(); ++i) {
            QJsonObject o = there[i];
            if (const QString name = o.take("name").toString(); !name.isEmpty()) o["workspace"] = name;
            o["kwin"] = true;
            p[shown[i]] = o;
        }
        return p;
    }
    const QJsonArray all = clients();
    const QList<QJsonObject> l = ours(all);
    QList<QQuickWindow *> shown;
    for (const QVariant &v : m_app->windows()) if (auto *w = v.value<QQuickWindow *>(); w && w->isVisible()) shown << w;
    if (l.size() != shown.size()) return m_places; // some are on their way
    QJsonValue front; // whichever has the keyboard, ours or not
    for (const QJsonValue &v : all) if (v["focusHistoryID"].toInt(-1) == 0) front = v["address"];
    for (qsizetype i = 0; i < l.size(); ++i) {
        QJsonObject &o = p[shown[i]] = {{"workspace", l[i].value("workspace").toObject().value("name")}, {"front", front}};
        for (const char *k : {"floating", "at", "size", "address", "fullscreen", "pinned"}) o[k] = l[i].value(k);
    }
    return p;
}

// Several axeTerms may be renewed at the same time, and whose window came last would have the keyboard.
bool Session::quietly()
{
    return m_quiet = hyprland("eval hl.window_rule({ name = \"axeterm-next\", match = { initial_title = \"^axeterm-next$\" }, no_initial_focus = true })").startsWith("ok");
}

// One window opens where you are. Several go back to where they were, and you to the one used last.
// exactly: they were never really gone, so they go back and nothing else happens. The windows of the axeTerm before are
// still there then: each of ours trades places with one of them, so that all others stay where they are, too.
bool Session::arrange(const QList<QQuickWindow *> &windows, const QVariantList &states, bool exactly, const std::function<void()> &done)
{
    if (windows.isEmpty()) return false;
    const bool alone = windows.size() < 2 && !exactly; // it opens where you are
    if (auto *k = KWin::there()) {
        QList<QVariantMap> places;
        for (const QVariant &s : states) places << s.toMap()["place"].toMap();
        if (std::none_of(places.cbegin(), places.cend(), [](const QVariantMap &p) { return p["kwin"].toBool(); })) return false; // from another desktop
        ++m_arranging; // should we crash now, the next one has to know it as well
        for (qsizetype i = 0; i < windows.size() && i < places.size(); ++i) if (!places[i].isEmpty()) m_places[windows[i]] = QJsonObject::fromVariantMap(places[i]);
        const qsizetype before = m_app->windows().size() - windows.size(), all = m_app->windows().size(); // these stay where they are
        auto *wait = new QTimer(this);
        const auto go = [this, k, wait, places, before, all, exactly, alone, done](bool late) {
            const QList<QJsonObject> there = k->windows();
            if (there.size() < all && !late) return;
            wait->stop();
            wait->deleteLater();
            QJsonObject wanted;
            QString focus = exactly && !places.isEmpty() ? places.last()["front"].toString() : QString(); // whoever has the keyboard keeps it, or else the one that comes in its place
            const auto pair = [](const QVariant &v, int least) { const QVariantList l = v.toList(); return QJsonArray{qBound(least, l.value(0).toInt(), 100000), qBound(least, l.value(1).toInt(), 100000)}; };
            for (qsizetype i = 0; i < places.size() && before + i < there.size(); ++i) {
                const QVariantMap &p = places[i];
                if (!p["kwin"].toBool()) continue;
                const QString id = there[before + i].value("id").toString();
                if (p["id"].toString() == focus) focus = id;
                wanted[id] = QJsonObject{{"at", pair(p["at"], -100000)}, {"size", pair(p["size"], 60)}, {"desktops", QJsonArray::fromVariantList(p["desktops"].toList())}, {"here", alone}, {"output", p["output"].toString()},
                                         {"max", p["max"].toBool()}, {"full", p["full"].toBool()}, {"above", p["above"].toBool()}};
            }
            k->place(wanted, focus);
            QTimer::singleShot(120, this, [done] { if (done) done(); }); // the old ones stay until these are there
            QTimer::singleShot(800, this, [this] { --m_arranging; touch(); }); // KWin has told us by then where they are
        };
        connect(k, &KWin::changed, wait, [go] { go(false); });
        wait->setSingleShot(true);
        connect(wait, &QTimer::timeout, wait, [go] { go(true); });
        wait->start(3000);
        QTimer::singleShot(0, wait, [go] { go(false); });
        return true;
    }
    if (alone || hyprland("version").isEmpty()) return false;
    auto *t = new QTimer(this);
    QElapsedTimer age;
    age.start();
    const QList<QPointer<QQuickWindow>> guarded(windows.cbegin(), windows.cend());
    QSet<QString> before; // these stay where they are; the new ones have yet to appear
    if (m_app->windows().size() > windows.size()) for (const QJsonObject &o : ours(clients())) before << o.value("address").toString();
    connect(t, &QTimer::timeout, this, [this, t, age, guarded, states, exactly, done, before] {
        const QJsonArray all = clients();
        QList<QJsonObject> l = ours(all);
        l.removeIf([&](const QJsonObject &o) { return before.contains(o.value("address").toString()); });
        if (l.size() < guarded.size()) { if (age.elapsed() > 5000) { t->deleteLater(); if (done) done(); } return; }
        t->stop();
        t->deleteLater();
        const bool lua = hyprland("dispatch hl.dsp.no_op()").startsWith("ok"); // newer ones take Lua
        const auto send = [&](const QString &old, const QString &now) { if (!(lua ? now : old).isEmpty()) hyprland("dispatch " + (lua ? now : old).toUtf8()); };
        static const QRegularExpression number("^\\d+$"), odd("[\"\\\\\\n;]"), hex("^0x[0-9a-f]+$");
        QHash<QString, QString> instead; // of each old window: the new one
        const auto known = [&](const QString &address) { for (const QJsonValue &v : all) if (v["address"] == address) return v.toObject(); return QJsonObject(); };
        const auto window = [](const QString &address) { return QString("window = \"address:%1\"").arg(address); };
        for (qsizetype i = 0; i < guarded.size(); ++i) {
            const QVariantMap place = states[i].toMap()["place"].toMap();
            const QString name = place["workspace"].toString(), address = l[i].value("address").toString(), before = place["address"].toString();
            if (name.isEmpty() || !hex.match(address).hasMatch() || name.contains(odd)) continue;
            if (hex.match(before).hasMatch()) instead[before] = address; // also if it is gone, as after a crash: the one with the keyboard has it again
            const auto pair = [&](const char *key) { const QVariantList v = place[key].toList(); return QPoint(qBound(-100000, v.value(0).toInt(), 100000), qBound(-100000, v.value(1).toInt(), 100000)); };
            const QPoint at = pair("at"), size = pair("size");
            const bool floats = place["floating"].toBool();
            const int full = place["fullscreen"].toInt();
            const auto fill = [&](const QString &which, int how, const char *action) {
                if (how == 1 || how == 2) send({}, QString("hl.dsp.window.fullscreen({ mode = \"%1\", action = \"%2\", %3 })").arg(how == 1 ? "maximized" : "fullscreen", action, window(which)));
            };
            const QJsonObject there = lua && exactly && hex.match(before).hasMatch() ? known(before) : QJsonObject();
            if (!there.isEmpty() && there.value("pid") != l[i].value("pid")) {
                fill(before, there.value("fullscreen").toInt(), "unset");
                fill(address, l[i].value("fullscreen").toInt(), "unset");
                send({}, QString("hl.dsp.window.swap({ %1, target = \"address:%2\" })").arg(window(address), before));
            } else {
                const QString where = number.match(name).hasMatch() || name.startsWith("special") ? name : "name:" + name;
                if (l[i].value("workspace").toObject().value("name").toString() != name)
                    send(QString("movetoworkspacesilent %1,address:%2").arg(where, address), QString("hl.dsp.window.move({ workspace = \"%1\", %2, follow = false })").arg(where, window(address)));
                if (floats != l[i].value("floating").toBool())
                    send(QString("%1 address:%2").arg(floats ? "setfloating" : "settiled", address), QString("hl.dsp.window.float({ action = \"%1\", %2 })").arg(floats ? "enable" : "disable", window(address)));
            }
            if (floats) {
                if (size.x() > 50 && size.y() > 50)
                    send(QString("resizewindowpixel exact %1 %2,address:%3").arg(size.x()).arg(size.y()).arg(address), QString("hl.dsp.window.resize({ x = %1, y = %2, %3 })").arg(size.x()).arg(size.y()).arg(window(address)));
                bool visible = false; // that screen may be gone
                for (const QJsonValue &m : QJsonDocument::fromJson(hyprland("j/monitors")).array())
                    visible |= QRect(m["x"].toInt(), m["y"].toInt(), m["width"].toInt(), m["height"].toInt()).contains(at);
                if (visible)
                    send(QString("movewindowpixel exact %1 %2,address:%3").arg(at.x()).arg(at.y()).arg(address), QString("hl.dsp.window.move({ x = %1, y = %2, %3 })").arg(at.x()).arg(at.y()).arg(window(address)));
                if (place["pinned"].toBool()) send("pin address:" + address, QString("hl.dsp.window.pin({ %1 })").arg(window(address)));
            }
            fill(address, full, "set");
            if (i == guarded.size() - 1 && !exactly) send("focuswindow address:" + address, QString("hl.dsp.focus({ %1 })").arg(window(address)));
        }
        // It rounds, and may be a pixel off, which would add up
        const QJsonArray again = clients();
        for (qsizetype i = 0; lua && i < guarded.size(); ++i) {
            const QVariantMap place = states[i].toMap()["place"].toMap();
            const QJsonArray at = QJsonArray::fromVariantList(place["at"].toList()), size = QJsonArray::fromVariantList(place["size"].toList());
            if (!place["floating"].toBool() || at.size() != 2 || size.size() != 2) continue;
            for (const QJsonValue &v : again) {
                if (v["address"] != l[i].value("address")) continue;
                const auto off = [&](const char *key, const QJsonArray &want, int k) { return want[k].toInt() - v[key][k].toInt(); };
                const auto near = [&](const char *key, const QJsonArray &want) { return (off(key, want, 0) || off(key, want, 1)) && std::abs(off(key, want, 0)) < 3 && std::abs(off(key, want, 1)) < 3; };
                const bool resized = near("size", size);
                if (resized) send({}, QString("hl.dsp.window.resize({ x = %1, y = %2, relative = true, %3 })").arg(off("size", size, 0)).arg(off("size", size, 1)).arg(window(v["address"].toString())));
                if (resized || near("at", at)) send({}, QString("hl.dsp.window.move({ x = %1, y = %2, %3 })").arg(at[0].toInt()).arg(at[1].toInt()).arg(window(v["address"].toString())));
            }
        }
        if (const QString front = exactly && !states.isEmpty() ? states.last().toMap()["place"].toMap()["front"].toString() : QString(); hex.match(front).hasMatch())
            if (const QString now = instead.value(front, m_quiet ? QString() : front); !known(now).isEmpty()) send("focuswindow address:" + now, QString("hl.dsp.focus({ %1 })").arg(window(now)));
        if (done) done();
    });
    t->start(exactly ? 15 : 100);
    return true;
}

// ---- chats -------------------------------------------------------------------------

namespace {
QStringList arguments(pid_t pid)
{
    QStringList l;
    for (const std::string &a : Pty::commandLine(pid)) l << QString::fromLocal8Bit(a);
    return l;
}

QString shellQuoted(const QString &s)
{
    static const QRegularExpression plain("^[\\w@%+=:,./-]+$");
    return plain.match(s).hasMatch() ? s : "'" + QString(s).replace('\'', "'\\''") + "'";
}

// Which of the options it was started with still make sense. The first question, for one, would be asked again.
QStringList kept(const QStringList &args, const QStringList &alone, const QStringList &withValue)
{
    QStringList l;
    for (qsizetype i = 1; i < args.size(); ++i) {
        const QString &a = args[i];
        if (alone.contains(a) || (a.contains('=') && withValue.contains(a.section('=', 0, 0)))) l << a;
        else if (withValue.contains(a) && i + 1 < args.size()) l << a << args[++i];
    }
    return l;
}

// The program with the keyboard, or one it has started
pid_t agentIn(pid_t pid, QString *name, int depth = 0)
{
    QStringList names{QString::fromStdString(Pty::processName(pid))};
    if (const QStringList a = arguments(pid); !a.isEmpty()) names << a.first().section('/', -1);
    for (const QString &n : {QStringLiteral("claude"), QStringLiteral("codex")}) if (names.contains(n)) { *name = n; return pid; }
    if (depth > 2) return 0;
    if (QFile f(QString("/proc/%1/task/%1/children").arg(pid)); f.open(QIODevice::ReadOnly))
        for (const QByteArray &c : f.readAll().simplified().split(' '))
            if (const pid_t child = c.toInt(); child > 0) if (const pid_t found = agentIn(child, name, depth + 1)) return found;
    return 0;
}

QString codexChat(pid_t pid)
{
    static const QRegularExpression record("/rollout-[^/]*\\.jsonl$");
    QDateTime newest;
    QString id;
    const QString fds = QString("/proc/%1/fd").arg(pid);
    for (const QString &fd : QDir(fds).entryList(QDir::Files | QDir::System)) {
        const QString path = QFile::symLinkTarget(fds + '/' + fd);
        QFile f(path);
        if (!record.match(path).hasMatch() || !f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject meta = QJsonDocument::fromJson(f.readLine()).object().value("payload").toObject();
        if (!meta.value("source").isString()) continue; // of a helper
        if (const QDateTime at = QFileInfo(path).lastModified(); !newest.isValid() || at > newest) { newest = at; id = meta.value("id").toString(); }
    }
    return id;
}
}

Session::Resume Session::resume(pid_t front, const QString &chat)
{
    QString name;
    const pid_t pid = front > 0 ? agentIn(front, &name) : 0;
    if (!pid) return {};
    const QHash<QString, QString> env = environment(pid);
    const QStringList args = arguments(pid);
    QStringList words{name}, account;
    static const QRegularExpression number("^[\\w-]{8,64}$");
    if (name == "claude") {
        const QString home = env.value("CLAUDE_CONFIG_DIR"), dir = home.isEmpty() ? QDir::homePath() + "/.claude" : home;
        QString id = chat;
        if (QFile f(dir + QString("/sessions/%1.json").arg(pid)); f.open(QIODevice::ReadOnly)) // the hooks may not be there
            id = QJsonDocument::fromJson(f.readAll()).object().value("sessionId").toString(id);
        bool written = false; // before the first question there is nothing to go back to
        if (number.match(id).hasMatch())
            for (const QString &p : QDir(dir + "/projects").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) written |= QFile::exists(dir + "/projects/" + p + '/' + id + ".jsonl");
        words += kept(args, {"--dangerously-skip-permissions", "--allow-dangerously-skip-permissions", "--chrome", "--no-chrome"},
                      {"--permission-mode", "--model", "--effort", "--agent", "--settings", "--mcp-config", "--append-system-prompt"});
        if (written) words << "--resume" << id;
        if (!home.isEmpty()) account << "CLAUDE_CONFIG_DIR=" + home;
        else if (env.contains("OMARCHY_AGENT_CLAUDE_HOME")) account << "OMARCHY_AGENT_CLAUDE_HOME="; // its main account, whichever is chosen now
    } else {
        const QString id = codexChat(pid), home = env.value("CODEX_HOME");
        const bool known = number.match(id).hasMatch();
        if (known) words << "resume";
        words += kept(args, {"--full-auto", "--search", "--dangerously-bypass-approvals-and-sandbox", "--no-alt-screen"},
                      {"--model", "-m", "--sandbox", "-s", "--ask-for-approval", "-a", "--profile", "-p"});
        if (known) words << id;
        if (!home.isEmpty()) account << "CODEX_HOME=" + home;
        else if (env.contains("OMARCHY_AGENT_CODEX_HOME")) account << "OMARCHY_AGENT_CODEX_HOME=";
    }
    Resume r;
    QStringList typed;
    for (const QString &a : std::as_const(account)) typed << a.section('=', 0, 0) + '=' + (a.section('=', 1).isEmpty() ? QString() : shellQuoted(a.section('=', 1)));
    for (const QString &w : std::as_const(words)) typed << shellQuoted(w);
    r.typed = typed.join(' ');
    r.direct = Platform::joinWords(account.isEmpty() ? words : QStringList{"env"} + account + words);
    return r;
}

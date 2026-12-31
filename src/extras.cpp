// axeTerm - marks with notes, replay, passwords, coprocesses, special copy and paste. GPL-3.0-or-later.
#include "app.h"
#include "config.h"
#include "session.h"
#include "terminalview.h"
#include "writer.h"
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMimeData>
#include <QProcess>
#include <QPdfWriter>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QTextDocument>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <termios.h>

// ---- marks and notes --------------------------------------------------------------

void TerminalView::addMark(const QString &note)
{
    setMark();
    if (!m_marks.empty() && m_marks.back().manual) m_marks.back().note = note.simplified().left(200);
    damage(true);
}

QVariantList TerminalView::marks() const
{
    QVariantList l;
    for (const Mark &m : m_marks) {
        GhosttyPointCoordinate at{};
        if (!m.manual || ghostty_tracked_grid_ref_point(m.ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) continue;
        GhosttyPoint from{}, to{};
        from.tag = to.tag = GHOSTTY_POINT_TAG_SCREEN;
        from.value.coordinate = {0, at.y};
        to.value.coordinate = {uint16_t(m_cols - 1), at.y};
        GhosttySelection s{};
        QString text;
        if (ghostty_terminal_grid_ref(m_term, from, &s.start) == GHOSTTY_SUCCESS && ghostty_terminal_grid_ref(m_term, to, &s.end) == GHOSTTY_SUCCESS)
            text = selectionText(&s).simplified();
        l.prepend(QVariantMap{{"note", m.note}, {"text", text}, {"row", at.y}});
    }
    return l;
}

void TerminalView::forgetMarks()
{
    for (auto it = m_marks.begin(); it != m_marks.end();) {
        if (!it->manual) { ++it; continue; }
        drop(*it);
        it = m_marks.erase(it);
    }
    damage(true);
}

bool TerminalView::showSelection()
{
    GhosttySelection s{};
    GhosttyPointCoordinate at{};
    if (!m_hasSelection || ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &s) != GHOSTTY_SUCCESS
        || ghostty_terminal_point_from_grid_ref(m_term, &s.start, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) return false;
    scrollToRow(int(at.y));
    return true;
}

void TerminalView::scrollToRow(int row) { scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW, qMax(0, row - m_rows / 3)); }

// ---- what the text holds ----------------------------------------------------------

// Punctuation at the end is the sentence's, unless it closes a bracket: http://[::1] is whole.
QString TerminalView::trimmedLink(QString m)
{
    while (!m.isEmpty() && (QStringLiteral(".,;:!?").contains(m.back()) || (m.back() == ')' && m.count('(') < m.count(')')) || (m.back() == ']' && m.count('[') < m.count(']')))) m.chop(1);
    return m;
}

QStringList TerminalView::links() const
{
    static const QRegularExpression re(R"((?i:https?://|mailto:)[^\s<>"'`│┃║]+)");
    QStringList l;
    for (auto it = re.globalMatch(screenText()); it.hasNext();) {
        const QString m = trimmedLink(it.next().captured());
        l.removeAll(m);
        l.prepend(m); // the newest first
    }
    return l;
}

// ---- special copy and paste -------------------------------------------------------

QByteArray TerminalView::formatted(GhosttyFormatterFormat how, const GhosttySelection &s) const
{
    GhosttyFormatter f = nullptr;
    if (ghostty_formatter_terminal_new(nullptr, &f, m_term) != GHOSTTY_SUCCESS) return {};
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_EMIT, &how);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_SELECTION, &s);
    uint8_t *p = nullptr;
    size_t n = 0;
    QByteArray out;
    if (ghostty_formatter_format_alloc(f, nullptr, &p, &n) == GHOSTTY_SUCCESS) {
        out = QByteArray(reinterpret_cast<const char *>(p), qsizetype(n));
        ghostty_free(nullptr, p, n);
    }
    ghostty_formatter_free(f);
    return out;
}

bool TerminalView::copyAs(const QString &how)
{
    GhosttySelection s{};
    if (!m_hasSelection || ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &s) != GHOSTTY_SUCCESS) return false;
    const QString plain = selectionText(nullptr);
    if (how == "codes") put(QString::fromUtf8(formatted(GHOSTTY_FORMATTER_FORMAT_VT, s)));
    else if (how == "line") put(plain.simplified());
    else if (how == "base64") put(plain.toUtf8().toBase64());
    else {
        const QString html = QString::fromUtf8(formatted(GHOSTTY_FORMATTER_FORMAT_HTML, s));
        if (how == "html") put(html); // the source
        else {
            auto *m = new QMimeData;
            m->setHtml(html);
            m->setText(plain);
            QGuiApplication::clipboard()->setMimeData(m);
            emit copied(plain);
        }
    }
    return true;
}

QString TerminalView::pasteAs(const QString &how, const QString &file)
{
    QString t = QGuiApplication::clipboard()->text();
    if (how == "file") {
        QFile f(file);
        if (!f.open(QIODevice::ReadOnly) || f.size() > 16 * 1024 * 1024) return tr("%1 cannot be pasted").arg(QFileInfo(file).fileName());
        t = QString::fromLatin1(f.readAll().toBase64());
    }
    else if (t.isEmpty()) return tr("Nothing to paste");
    else if (how == "line") t = t.simplified();
    else if (how == "spaces") t.replace('\t', QString(qBound(1, config()->value("paste-tab-width").toInt(), 16), ' '));
    else if (how == "base64") t = QString::fromLatin1(t.toUtf8().toBase64());
    else if (how == "decoded") t = QString::fromUtf8(QByteArray::fromBase64(t.toLatin1()));
    else if (how == "plain") {
        static const QRegularExpression odd("[\\x00-\\x08\\x0b\\x0c\\x0e-\\x1f\\x7f\\x{200b}-\\x{200f}\\x{202a}-\\x{202e}\\x{feff}]");
        t.remove(odd).replace(QChar(0xa0), ' ').replace(QChar(0x2018), '\'').replace(QChar(0x2019), '\'')
            .replace(QChar(0x201c), '"').replace(QChar(0x201d), '"').replace(QChar(0x2013), '-').replace(QChar(0x2014), "--");
    }
    pasteText(t);
    return {};
}

// ---- the program of the pane ------------------------------------------------------

void TerminalView::restart()
{
    if (!m_tmuxPane.isEmpty() || !m_font) return;
    m_startDir = currentDirectory();
    ++m_run; // what the old one still has to say is about the past
    delete std::exchange(m_readable, nullptr);
    delete std::exchange(m_writable, nullptr);
    if (auto *s = Session::instance()) s->letGo(m_id);
    m_pty.reset();
    m_slowTimer.stop(); // what was meant for the old one
    m_slow.clear();
    m_line.clear();
    m_answered = false;
    m_asking.stop();
    if (Tmux *gate = std::exchange(m_gate, nullptr)) { gate->abandon(); gate->deleteLater(); }
    m_out.clear();
    m_tail.clear();
    m_exited = m_waitKey = false;
    setSsh({}, {});
    m_reports.clear();
    m_shellJobs.clear();
    changeAgent({});
    if (std::exchange(m_commandRunning, false)) emit runningChanged();
    // Whatever modes it left behind go, the text stays.
    static const char clean[] = "\x1b[!p\x1b[?1049l\x1b[?2004l\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1006l\x1b[=0u\x1b[0m\r\n\x1b[2m[restarted]\x1b[0m\r\n";
    vt(clean, sizeof clean - 1);
    start();
    damage(true);
}

// iTerm2's coprocess: reads what the pane prints, and what it says is typed.
bool TerminalView::startCoprocess(const QString &command)
{
    stopCoprocess();
    if (command.trimmed().isEmpty()) return false;
    m_co = new QProcess(this);
    auto *co = m_co;
    co->setWorkingDirectory(currentDirectory());
    co->setProcessChannelMode(QProcess::SeparateChannels);
    connect(co, &QProcess::readyReadStandardOutput, this, [this, co] { const QByteArray b = co->readAllStandardOutput(); if (co == m_co) writeUser(b); });
    connect(co, &QProcess::readyReadStandardError, this, [co] { co->readAllStandardError(); });
    auto gone = [this, co] {
        co->deleteLater();
        if (co != m_co) return;
        m_co = nullptr;
        emit flagsChanged();
        emit said(tr("The coprocess has ended"));
    };
    connect(co, &QProcess::finished, this, gone);
    connect(co, &QProcess::errorOccurred, this, [this, gone](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) gone(); });
    co->start("/bin/sh", {"-c", command});
    emit flagsChanged();
    return true;
}

void TerminalView::stopCoprocess()
{
    if (auto *co = std::exchange(m_co, nullptr)) {
        co->disconnect(this);
        co->setParent(nullptr); // it may outlive the pane for a moment
        connect(co, &QProcess::finished, co, &QObject::deleteLater);
        co->closeWriteChannel();
        co->terminate();
        QTimer::singleShot(1500, co, [co] { co->kill(); });
        emit flagsChanged();
    }
}

void TerminalView::tellCoprocess(const char *data, size_t len)
{
    // One that does not listen must not make us grow without end.
    if (m_co && m_co->bytesToWrite() < 4 * 1024 * 1024) m_co->write(data, qint64(len));
}

void TerminalView::listJobs()
{
    if (m_listing) return;
    QString tty = m_pty ? QString::fromLocal8Bit(ptsname(m_pty->fd())) : m_tty;
    if (tty.isEmpty()) { emit jobsListed({}); return; }
    if (tty.startsWith("/dev/")) tty.remove(0, 5);
    m_listing = true;
    auto *p = new QProcess(this);
    const int shell = int(mainPid()), around = int(m_first); // these are the pane, and no jobs
    connect(p, &QProcess::finished, this, [this, p, shell, around] {
        m_listing = false;
        p->deleteLater();
        QVariantList l;
        m_jobs.clear();
        for (const QString &line : QString::fromLocal8Bit(p->readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)) {
            const QStringList w = line.simplified().split(' ');
            const int pid = w.value(0).toInt();
            if (pid <= 1 || pid == shell || pid == around || w.size() < 3) continue;
            m_jobs << pid;
            l << QVariantMap{{"pid", pid}, {"cpu", int(std::lround(w[1].toDouble()))}, {"name", w.mid(2).join(' ').left(200)}};
        }
        emit jobsListed(l);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) { m_listing = false; p->deleteLater(); } });
    p->start("ps", {"-o", "pid=,pcpu=,args=", "-t", tty});
}

void TerminalView::endJob(int pid) { if (m_jobs.contains(pid)) kill(pid, SIGTERM); }

// ---- passwords --------------------------------------------------------------------
// They live in the system's keychain. Only their names are in a file of ours.

static QString namesFile() { return QFileInfo(App::sessionFile()).absolutePath() + "/passwords"; }

static QStringList lookup(const QString &name)
{
#ifdef Q_OS_MACOS
    return {"security", "find-generic-password", "-s", "axeTerm", "-a", name, "-w"};
#else
    return {"secret-tool", "lookup", "application", "axeterm", "name", name};
#endif
}

static QStringList readNames(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
}

QStringList App::passwords() const
{
    QStringList l = readNames(namesFile());
    l.sort(Qt::CaseInsensitive);
    return l;
}

QString App::newScript(const QString &title)
{
    const QString dir = QFileInfo(Config::instance()->path()).absolutePath() + "/scripts";
    QString name = title.simplified().toLower();
    name.replace(QRegularExpression("[^a-z0-9_-]+"), "-");
    if (name.isEmpty()) return {};
    QDir().mkpath(dir);
    QFile f(dir + '/' + name + ".py");
    if (!f.exists() && f.open(QIODevice::WriteOnly))
        f.write("import axeterm\n\n\nasync def main(app):\n    pane = await app.pane()  # the one in use\n    await app.say(f\"Hello from {pane.title}\")\n\n\naxeterm.run(main)\n");
    return f.fileName();
}

// "commands" or "clips": the latest first, texts of several lines included.
QStringList App::shellHistory() const
{
    QStringList l;
    auto lines = [](const QString &file) {
        QFile f(file);
        if (!f.open(QIODevice::ReadOnly)) return QList<QByteArray>();
        if (f.size() > (2 << 20)) f.seek(f.size() - (2 << 20)); // the end of it is enough
        return f.readAll().split('\n');
    };
    const QString home = QDir::homePath(), own = qEnvironmentVariable("XDG_DATA_HOME"), data = own.isEmpty() ? home + "/.local/share" : own; // fish does so on a Mac as well
    const QString shell = qEnvironmentVariable("SHELL").section('/', -1);
    if (shell == "fish") { for (const QByteArray &b : lines(data + "/fish/fish_history")) if (b.startsWith("- cmd: ")) {
        QString c; // a line break is \\n there, and a backslash two
        const QString raw = QString::fromUtf8(b.mid(7));
        for (qsizetype i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 1 < raw.size() && (raw[i + 1] == 'n' || raw[i + 1] == '\\')) c += raw[++i] == 'n' ? QChar('\n') : QChar('\\');
            else c += raw[i];
        }
        l << c;
    } }
    else if (shell == "zsh") {
        static const QRegularExpression stamp("^: \\d+:\\d+;");
        const QString own = qEnvironmentVariable("HISTFILE");
        QString open; // a command of several lines has a backslash at the end of each
        for (const QByteArray &b : lines(own.isEmpty() ? home + "/.zsh_history" : own)) {
            QByteArray plain; // zsh writes some bytes as 0x83 and the byte with one bit turned over
            for (qsizetype i = 0; i < b.size(); ++i) plain += uchar(b[i]) == 0x83 && i + 1 < b.size() ? char(b[++i] ^ 32) : b[i];
            QString c = QString::fromUtf8(plain);
            if (open.isEmpty()) c.remove(stamp); else c = std::exchange(open, {}) + '\n' + c;
            if (c.endsWith('\\')) { c.chop(1); open = c; } else l << c;
        }
    } else for (const QByteArray &b : lines(home + "/.bash_history")) if (!b.startsWith('#')) l << QString::fromUtf8(b);
    std::reverse(l.begin(), l.end());
    l.removeAll({});
    l.removeDuplicates();
    return l.mid(0, 5000);
}

static QString historyFile(const QString &kind) { return QFileInfo(App::sessionFile()).absolutePath() + '/' + kind + ".json"; }
static QStringList readHistory(const QString &file)
{
    QFile f(file);
    QStringList l;
    if (f.open(QIODevice::ReadOnly)) for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array()) l << v.toString();
    return l;
}

QStringList App::history(const QString &kind) const
{
    Writer::disk().waitFor("history " + kind);
    return readHistory(historyFile(kind));
}

QStringList App::recent(const QString &kind)
{
    if (!m_recent.contains(kind)) m_recent[kind] = Config::instance()->value("save-history").toBool() ? history(kind) : QStringList();
    return m_recent[kind];
}

void App::clearRecent()
{
    for (const char *kind : {"clips", "commands"}) {
        Fresh &f = m_fresh[kind];
        f.written += f.entries.size();
        f.entries.clear();
        Writer::disk().start([file = historyFile(kind)]() -> Writer::Then { QFile::remove(file); return {}; }, QString("history ") + kind);
        m_recent[kind] = QStringList();
        emit recentChanged(kind);
    }
}

void App::addRecent(const QString &kind, const QString &entry)
{
    const qsizetype most = kind == "clips" ? 30 : 500;
    const auto add = [most](QStringList l, const QString &one) { l.removeAll(one); l.prepend(one); return l.mid(0, most); };
    m_recent[kind] = add(recent(kind), entry);
    emit recentChanged(kind);
    if (!Config::instance()->value("save-history").toBool()) return;
    Fresh &fresh = m_fresh[kind];
    fresh.entries << entry;
    if (fresh.entries.size() > most) { fresh.entries.removeFirst(); ++fresh.written; }
    // What could not be written goes with the next one.
    Writer::disk().start([this, kind, add, file = historyFile(kind), mine = fresh.entries, upTo = fresh.written + fresh.entries.size()]() -> Writer::Then {
        // Other axeTerms write there as well: take what is there now, one after the other.
        QDir().mkpath(QFileInfo(file).absolutePath());
        QLockFile lock(file + ".lock");
        if (!lock.tryLock(5000)) return {};
        QStringList all = readHistory(file);
        for (const QString &one : mine) all = add(all, one);
        if (!Writer::write(file, QJsonDocument(QJsonArray::fromStringList(all)).toJson(QJsonDocument::Compact))) return {};
        return [this, kind, upTo] { for (Fresh &f = m_fresh[kind]; f.written < upTo; ++f.written) f.entries.removeFirst(); };
    }, "history " + kind, Writer::Same);
}

QStringList App::pictures(const QString &path) const
{
    QString p = path;
    if (p.startsWith("~/")) p.replace(0, 1, QDir::homePath());
    if (!QFileInfo(p).isDir()) return {p};
    QStringList l;
    for (const QFileInfo &i : QDir(p).entryInfoList({"*.png", "*.jpg", "*.jpeg", "*.webp", "*.gif", "*.bmp"}, QDir::Files, QDir::Name)) l << i.absoluteFilePath();
    return l;
}

void App::setAwake(bool on)
{
    if (on == awake()) return;
    if (!on) { m_awake->disconnect(this); m_awake->kill(); m_awake->deleteLater(); m_awake = nullptr; return; }
    // Ends with us, however we end.
    const QStringList wait{"/bin/sh", "-c", QString("while kill -0 %1 2>/dev/null; do sleep 5; done").arg(QCoreApplication::applicationPid())};
    m_awake = new QProcess(this);
    auto gone = [this, p = m_awake] { p->deleteLater(); if (m_awake == p) m_awake = nullptr; };
    connect(m_awake, &QProcess::finished, this, gone);
#ifdef Q_OS_MACOS
    m_awake->start("caffeinate", QStringList{"-di"} + wait);
#else
    m_awake->start("systemd-inhibit", QStringList{"--what=idle:sleep", "--who=axeTerm", "--why=You asked for it"} + wait);
#endif
    if (!m_awake->waitForStarted(1000)) gone();
}

static QString notesFile() { return QFileInfo(App::sessionFile()).absolutePath() + "/notes.txt"; }
static QString readNotes()
{
    QFile f(notesFile());
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString App::notes()
{
    if (!m_notesTimer.isActive() && !m_notesOnWay) m_notes = m_notesOnDisk = readNotes();
    return m_notes;
}

void App::setNotes(const QString &text)
{
    if (text == m_notes) return;
    if (!m_notesTimer.isActive() && !m_notesOnWay) m_notesOnDisk = readNotes() == m_notes ? m_notes : m_notesOnDisk;
    m_notes = text;
    m_notesTimer.start(500); // first: while it runs, notes() does not look at the file
    emit notesChanged();
}

void App::writeNotes()
{
    m_notesTimer.stop();
    if (m_notesOnWay) { m_notesTimer.start(500); return; } // the next one has to know what this one has left there
    m_notesOnWay = true;
    Writer::disk().start([this, mine = m_notes, before = m_notesOnDisk, file = notesFile()]() -> Writer::Then {
        // Another axeTerm may have written in the meantime. Its lines are kept.
        const QString there = readNotes();
        QStringList theirs;
        if (there != before) {
            const QStringList l = mine.split('\n'), old = before.split('\n');
            for (const QString &t : there.split('\n')) if (!t.trimmed().isEmpty() && !l.contains(t) && !old.contains(t)) theirs << t;
        }
        const auto with = [theirs](const QString &text) { return theirs.isEmpty() ? text : text + (text.isEmpty() || text.endsWith('\n') ? "" : "\n") + theirs.join('\n'); };
        const QString all = with(mine);
        const bool ok = Writer::write(file, all.toUtf8());
        return [this, ok, all, with, more = !theirs.isEmpty()] {
            m_notesOnWay = false;
            if (!ok) { if (!m_notesTimer.isActive()) m_notesTimer.start(5000); return; } // once more
            m_notesOnDisk = all;
            if (!more) return;
            m_notes = with(m_notes); // somebody may have gone on writing
            emit notesChanged(); // whoever hears this reads the file
        };
    });
}

static void changeNames(const QString &name, bool there)
{
    Writer::disk().start([name, there, file = namesFile()]() -> Writer::Then {
        QStringList l = readNames(file);
        l.removeAll(name);
        if (there) l << name;
        Writer::write(file, l.join('\n').toUtf8() + '\n');
        return {};
    });
}

void App::storePassword(const QString &wanted, const QString &secret, QObject *asker)
{
    const QString name = wanted.simplified();
    auto *p = new QProcess(this);
    QPointer<QObject> who(asker);
    auto done = [this, p, name, who](bool ok) {
        p->deleteLater();
        if (ok) changeNames(name, true);
        if (who) QMetaObject::invokeMethod(who, "say", Q_ARG(QVariant, ok ? tr("Saved the password %1").arg(name) : tr("The system's keychain did not take the password")));
    };
    connect(p, &QProcess::finished, this, [done](int code) { done(code == 0); });
    connect(p, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) done(false); });
    // Never as an argument: those are visible to every program.
#ifdef Q_OS_MACOS
    auto q = [](QString s) { return '"' + s.replace('\\', "\\\\").replace('"', "\\\"") + '"'; };
    p->start("security", {"-i"});
    p->write(("add-generic-password -U -s axeTerm -a " + q(name) + " -w " + q(secret) + "\n").toUtf8());
#else
    p->start("secret-tool", {"store", "--label=axeTerm: " + name, "application", "axeterm", "name", name});
    p->write(secret.toUtf8());
#endif
    p->closeWriteChannel();
}

void App::forgetPassword(const QString &name)
{
    changeNames(name, false);
#ifdef Q_OS_MACOS
    QProcess::startDetached("security", {"delete-generic-password", "-s", "axeTerm", "-a", name});
#else
    QProcess::startDetached("secret-tool", {"clear", "application", "axeterm", "name", name});
#endif
}

// A program that wants a secret hides what is typed but still reads whole lines.
// A shell's own editing hides it too, but reads letter by letter.
bool TerminalView::asksForSecret() const
{
    termios t{};
    return m_pty && tcgetattr(m_pty->fd(), &t) == 0 && !(t.c_lflag & ECHO) && (t.c_lflag & ICANON);
}

void TerminalView::typePassword(const QString &name, bool anyway)
{
    if (!anyway && !asksForSecret()) { emit passwordDoubtful(name); return; }
    QStringList args = lookup(name);
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p, name, run = m_run](int code) {
        QByteArray secret = p->readAllStandardOutput();
        p->deleteLater();
#ifdef Q_OS_MACOS
        if (secret.endsWith('\n')) secret.chop(1);
#endif
        if (run != m_run) { secret.fill(0); return; } // another program by now
        if (code != 0 || secret.isEmpty()) { emit said(tr("The system's keychain has no password %1").arg(name)); return; }
        writeUser(secret + '\r'); // only here: other panes do not get it when typing goes to all
        secret.fill(0);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        emit said(tr("There is no keychain: secret-tool is missing"));
    });
    const QString program = args.takeFirst();
    p->start(program, args);
}

// ---- instant replay ---------------------------------------------------------------

qsizetype TerminalView::framesLimit(const Config *c) { return qsizetype(qBound(0, c->value("instant-replay").toInt(), 1024)) << 20; }

void TerminalView::forgetFrames()
{
    m_frameTimer.stop(); // what it would take down is from before
    m_framesSize = 0;
    if (m_frames.empty()) return;
    m_framesGone += m_frames.size();
    m_frames.clear();
    emit framesForgotten();
}

void TerminalView::keepFrames(qsizetype limit)
{
    for (; m_framesSize > limit && m_frames.size() > 1; ++m_framesGone) { m_framesSize -= m_frames.front().packed.size() + 64; m_frames.pop_front(); }
}

void TerminalView::remember()
{
    m_frameTimer.stop();
    const qsizetype limit = framesLimit(config());
    if (!limit) { forgetFrames(); return; }
    GhosttyPoint from{}, to{};
    from.tag = to.tag = GHOSTTY_POINT_TAG_ACTIVE;
    from.value.coordinate = {0, 0};
    to.value.coordinate = {uint16_t(m_cols - 1), uint32_t(m_rows - 1)};
    GhosttySelection s{};
    if (ghostty_terminal_grid_ref(m_term, from, &s.start) != GHOSTTY_SUCCESS || ghostty_terminal_grid_ref(m_term, to, &s.end) != GHOSTTY_SUCCESS) return;
    uint16_t x = 0, y = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &x);
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
    QByteArray text = formatted(GHOSTTY_FORMATTER_FORMAT_VT, s) + "\x1b[" + QByteArray::number(y + 1) + ';' + QByteArray::number(x + 1) + 'H';
    const size_t sum = qHash(text);
    if (!m_frames.empty() && sum == m_lastFrame && m_frames.back().grid == QSize(m_cols, m_rows)) return;
    m_lastFrame = sum;
    m_frames.push_back({QDateTime::currentMSecsSinceEpoch(), {m_cols, m_rows}, qCompress(text, 1)});
    m_framesSize += m_frames.back().packed.size() + 64;
    keepFrames(limit);
}

QVariantMap TerminalView::frame(int i) const
{
    if (i < 0 || i >= int(m_frames.size())) return {};
    const Frame &f = m_frames[size_t(i)];
    return {{"at", f.at}, {"grid", f.grid}, {"data", qUncompress(f.packed)}};
}

void TerminalView::showFrame(const QByteArray &data)
{
    ghostty_terminal_reset(m_term);
    applyColors();
    vt("\x1b[H", 3);
    vt(data.constData(), size_t(data.size()));
    damage(true);
}

// ---- whose output is this -----------------------------------------------------------

void TerminalView::lookForSticky()
{
    QString command;
    qint64 row = -1;
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    if (screen == GHOSTTY_TERMINAL_SCREEN_PRIMARY && config()->value("sticky-command").toBool()) {
        GhosttyTerminalScrollbar bar{};
        ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar);
        for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
            GhosttyPointCoordinate at{};
            if (it->manual || ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS || qint64(at.y) >= qint64(bar.offset)) continue;
            // Prompts of several lines begin above the command.
            if (!it->command.isEmpty() && qint64(bar.offset) - qint64(at.y) > 1) { command = it->command.simplified(); row = at.y; }
            break;
        }
    }
    m_stickyRow = row;
    if (command != m_sticky) { m_sticky = command; QMetaObject::invokeMethod(this, &TerminalView::stickyChanged, Qt::QueuedConnection); }
}

// ---- double-clicking what belongs together --------------------------------------------

bool TerminalView::smartSelect(int column, int row)
{
    const Line line = lineAt(row);
    const int at = unitAt(line, row * m_cols + column);
    if (at < 0) return false;
    static const QStringList known = {
        R"([a-zA-Z][a-zA-Z0-9+.-]*://[^\s<>"'`│┃║]+)", R"([\w.+-]+@[\w-]+(?:\.[\w-]+)+)",
        R"((?:~|\.{1,2})?/?[\w.+@%-]+(?:/[\w.+@%-]+)+/?(?::\d+)*)", R"re("([^"]+)")re", R"((?<!\w)'([^']+)'(?!\w))", R"(`([^`]+)`)"};
    const QStringList own = config()->list("smart-select");
    for (qsizetype i = 0; i < own.size() + known.size(); ++i) {
        const bool ours = i >= own.size();
        const QString rule = ours ? known[i - own.size()] : own[i];
        for (auto it = QRegularExpression(rule, ours ? QRegularExpression::UseUnicodePropertiesOption : QRegularExpression::NoPatternOption).globalMatch(line.text.first(line.written)); it.hasNext();) { // "$" is behind the last letter
            const auto m = it.next();
            const int part = ours ? m.lastCapturedIndex() : 0; // what is quoted, without the quotes
            const int from = int(m.capturedStart(part)), to = from + int(ours && rule == known[0] ? trimmedLink(m.captured()).size() : m.capturedLength(part)) - 1;
            if (to < from || at < from || at > to) continue;
            GhosttySelection s{};
            GhosttyPoint a{}, b{};
            a.tag = b.tag = GHOSTTY_POINT_TAG_VIEWPORT;
            const int begin = line.cells[from].first, end = line.cells[to].second;
            a.value.coordinate = {uint16_t(begin % m_cols), uint32_t(begin / m_cols)};
            b.value.coordinate = {uint16_t(end % m_cols), uint32_t(end / m_cols)};
            if (ghostty_terminal_grid_ref(m_term, a, &s.start) != GHOSTTY_SUCCESS || ghostty_terminal_grid_ref(m_term, b, &s.end) != GHOSTTY_SUCCESS) return false;
            setSelection(&s);
            return true;
        }
    }
    return false;
}

// ---- logs -----------------------------------------------------------------------------

// Without codes, and with what was written later in the place of what stood there. A tab stays a tab.
QString TerminalView::shownLine(const QByteArray &raw) const
{
    static const QRegularExpression codes("\x1b\\[([0-9;]*)([@CDGJKPX`])|\x1b(?:\\[[0-?]*[ -/]*[@-~]|\\][^\x07\x1b]*(?:\x07|\x1b\\\\)|[PX^_][^\x1b]*\x1b\\\\|[ -/]*[0-~])|[\\x00-\\x09\\x0b\\x0c\\x0d\\x0e-\\x1f]");
    static const QRegularExpression moves("[\\x08\r]|\x1b\\[[0-9;]*[@CDGPX`]|\x1b\\[[1-3][JK]"), other("[\\x00-\\x08\\x0b\\x0c\\x0e-\\x1f]");
    QString line = QString::fromUtf8(raw);
    while (line.endsWith('\r')) line.chop(1);
    if (!line.contains(moves)) { // most of them
        if (line.contains('\x1b')) { // tabs are matched as well, and stay
            QString out;
            qsizetype from = 0;
            for (auto it = codes.globalMatch(line); it.hasNext();) {
                const auto m = it.next();
                out += QStringView(line).sliced(from, m.capturedStart() - from);
                if (m.capturedView() == u"\t") out += '\t';
                from = m.capturedEnd();
            }
            out += QStringView(line).sliced(from);
            return out;
        }
        return line.remove(other);
    }
    QStringList cells; // what stands in each; the rest of one that takes several is empty
    qsizetype at = 0;
    bool full = false;
    const auto cut = [&](qsizetype i) { // of a wide one that goes in part, nothing is left
        if (i <= 0 || i >= cells.size() || !cells[i].isEmpty()) return;
        qsizetype from = i, to = i;
        while (from > 0 && cells[from].isEmpty()) --from;
        while (to < cells.size() && cells[to].isEmpty()) ++to;
        for (qsizetype k = from; k < to; ++k) cells[k] = QStringLiteral(" ");
    };
    const auto blank = [&](qsizetype from, qsizetype to) {
        cut(from);
        cut(to);
        for (qsizetype k = from; k < qMin(to, cells.size()); ++k) cells[k] = QStringLiteral(" ");
    };
    const auto put = [&](const QString &text, int width) {
        while (cells.size() < at) cells << QStringLiteral(" ");
        cut(at);
        cut(at + width);
        while (cells.size() < at + width) cells << QString();
        cells[at] = text;
        for (int k = 1; k < width; ++k) cells[at + k].clear();
        at += width;
    };
    const auto write = [&](QStringView text) {
        const QList<uint> u = text.toUcs4();
        for (qsizetype i = 0; i < u.size();) {
            uint8_t width = 0;
            const auto n = qsizetype(ghostty_unicode_grapheme_width(u.constData() + i, size_t(u.size() - i), &width));
            const QString one = QString::fromUcs4(reinterpret_cast<const char32_t *>(u.constData() + i), n);
            i += n;
            if (width) put(one, width);
            else if (at > 0 && at <= cells.size()) { // an accent that comes by itself
                qsizetype k = at - 1;
                while (k > 0 && cells[k].isEmpty()) --k;
                cells[k] += one;
            }
        }
    };
    const auto last = [&](qsizetype begin) { return cells.size() <= begin + m_cols; }; // nothing below this row
    const auto clear = [&](qsizetype a, qsizetype b, qsizetype begin) { // up to the end of the row there is nothing any more
        if (b >= begin + m_cols && last(begin)) { cut(a); if (a < cells.size()) cells.resize(a); } else blank(a, b);
    };
    qsizetype from = 0;
    for (auto it = codes.globalMatch(line); it.hasNext();) {
        const auto m = it.next();
        write(QStringView(line).sliced(from, m.capturedStart() - from));
        const bool edge = at > 0 && at % m_cols == 0 && (m.capturedStart() > from || full); // it stays in the last column until the next letter comes
        from = m.capturedEnd();
        const QChar c = m.capturedView()[0], what = m.hasCaptured(2) ? m.capturedView(2)[0] : QChar();
        const qsizetype given = m.capturedView(1).toString().section(';', 0, 0).toInt(), n = qBound(1, given, 9999), now = edge ? at - 1 : at, begin = now / m_cols * m_cols, end = begin + m_cols;
        full = false;
        if (c == '\r') at = begin;
        else if (c == '\b') at = qMax(begin, now - 1);
        else if (c == '\t') { if (at >= cells.size()) put(QStringLiteral("\t"), int(8 - (at - begin) % 8)); else at = qMin(end - 1, begin + ((now - begin) / 8 + 1) * 8); }
        else if (what.isNull()) full = edge; // colors and the like move nothing
        else if (what == 'C') at = qMin(now + n, end - 1);
        else if (what == 'D') at = qMax(begin, now - n);
        else if (what == 'G' || what == '`') at = begin + qMin<qsizetype>(n, m_cols) - 1;
        else if (what == 'X') { blank(now, qMin(now + n, end)); at = now; }
        else if (what == 'P' || what == '@') {
            at = now;
            if (now >= cells.size()) continue;
            const qsizetype stop = qMin(cells.size(), end), count = qMin(n, stop - now);
            cut(now);
            if (what == 'P') {
                cut(now + count);
                cut(stop);
                cells.remove(now, count);
                if (stop == end && cells.size() > stop - count) cells.insert(stop - count, count, QStringLiteral(" "));
            } else {
                const qsizetype more = qMin(n, end - now), over = qMax<qsizetype>(0, stop + more - end);
                cut(stop - over);
                cells.remove(stop - over, over);
                cells.insert(now, more, QStringLiteral(" "));
            }
        }
        else if (what == 'K') { given == 0 ? clear(now, end, begin) : given == 1 ? blank(begin, now + 1) : clear(begin, end, begin); at = now; full = edge; }
        else if (given == 0) { cut(now); if (now < cells.size()) cells.resize(now); at = now; } // J: the rest of the screen
        else if (given == 1) { blank(0, now + 1); at = now; }
        else { cells.clear(); at = now; }
    }
    write(QStringView(line).sliced(from));
    return cells.join(QString());
}

// Where a code or a character begins of which the end is still to come
static qsizetype wholeUntil(const QByteArray &b)
{
    qsizetype end = b.size();
    for (qsizetype esc = b.lastIndexOf('\x1b'), next = b.size(); esc >= 0; next = esc, esc = esc ? b.lastIndexOf('\x1b', esc - 1) : -1) {
        const QByteArrayView code = QByteArrayView(b).sliced(esc + 1, next - esc - 1);
        bool whole = !code.isEmpty();
        if (whole && code[0] == '[') whole = std::any_of(code.begin() + 1, code.end(), [](char c) { return c >= '@' && c <= '~'; });
        else if (whole && code[0] == ']') whole = code.contains('\x07');
        else if (whole && QByteArrayView("PX^_").contains(code[0])) whole = false;
        else if (whole) whole = std::any_of(code.begin(), code.end(), [](char c) { return c >= '0' && c <= '~'; });
        if (whole) break;
        end = esc;
        if (!code.isEmpty()) break; // a lone one may be the end of what began before it
    }
    for (int back = 1; back <= 3 && back <= end; ++back) {
        const uchar c = uchar(b[end - back]);
        if ((c & 0xC0) == 0x80) continue;
        if (c >= 0xC0 && back < (c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2)) end -= back;
        break;
    }
    return end;
}

// Part of a line, or the rest of it
void TerminalView::logLine(QByteArray b, bool whole)
{
    while (b.endsWith('\r')) b.chop(1);
    if (m_logPart && b.contains('\r')) m_log.write("\n"); // what is there already stays
    m_log.write(shownLine(b).toUtf8());
    if (whole) m_log.write("\n");
    m_logPart = !whole;
}

void TerminalView::logSize(int cols, int rows)
{
    if (!m_log.isOpen() || m_logFormat != "asciinema") return;
    m_log.write(QJsonDocument(QJsonArray{double(m_logClock.elapsed()) / 1000, "r", QString("%1x%2").arg(cols).arg(rows)}).toJson(QJsonDocument::Compact) + '\n');
    logHolds();
}

// Whether all of it has reached the file. If not, that is the end of it, and somebody has to know: they count on it.
bool TerminalView::logHolds()
{
    if (m_log.flush() && m_log.error() == QFileDevice::NoError) return true;
    const QString why = tr("Stopped recording into %1: %2").arg(m_log.fileName(), m_log.errorString());
    m_logLine.clear();
    m_logPart = false;
    m_log.close();
    QMetaObject::invokeMethod(this, [this, why] { emit said(why); emit flagsChanged(); }, Qt::QueuedConnection);
    if (auto *s = Session::instance()) s->touch();
    return false;
}

void TerminalView::writeLog(const char *data, size_t len)
{
    if (m_logFormat == "asciinema") {
        const QString text = m_logText(QByteArrayView(data, qsizetype(len)));
        if (!text.isEmpty()) m_log.write(QJsonDocument(QJsonArray{double(m_logClock.elapsed()) / 1000, "o", text}).toJson(QJsonDocument::Compact) + '\n');
    } else if (m_logFormat == "plain") {
        qsizetype from = m_logLine.size(), begin = 0;
        m_logLine.append(data, qsizetype(len));
        for (qsizetype nl; (nl = m_logLine.indexOf('\n', from)) >= 0; from = begin = nl + 1) logLine(m_logLine.mid(begin, nl - begin), true);
        m_logLine.remove(0, begin);
        if (m_logLine.size() > (1 << 20)) { // it goes there in pieces
            qsizetype end = wholeUntil(m_logLine);
            while (end > 0 && m_logLine[end - 1] == '\r') --end; // the end of the line, or it is painted over
            const qsizetype again = end > 0 ? m_logLine.lastIndexOf('\r', end - 1) : -1;
            if (again >= 0 && !m_logPart) m_logLine.remove(0, again + 1);
            else if (end > 0) { logLine(m_logLine.first(end), false); m_logLine.remove(0, end); }
            else if (m_logLine.size() > (64 << 20)) m_logLine.clear(); // a picture, at best
        }
    } else m_log.write(data, qint64(len));
    logHolds(); // a log is for when things go wrong
}

void TerminalView::closeLog()
{
    if (!m_log.isOpen()) return;
    // The last line may well have no end yet.
    if (m_logFormat == "plain" && (m_logPart || !shownLine(m_logLine).isEmpty())) logLine(m_logLine, true);
    m_logLine.clear();
    if (logHolds()) m_log.close();
}

void TerminalView::archive() const
{
    QString dir = Config::instance() ? config()->value("archive-directory").toString() : QString();
    if (dir.isEmpty() || !m_tmuxPane.isEmpty() || !m_term) return;
    const QString text = screenText().trimmed();
    if (text.isEmpty()) return;
    if (dir.startsWith('~')) dir.replace(0, 1, QDir::homePath());
    QDir().mkpath(dir);
    QFile f(dir + "/axeTerm-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz") + '-' + m_id.right(4) + ".txt");
    if (!f.open(QIODevice::WriteOnly)) return;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    f.write(text.toUtf8() + '\n');
}

// ---- a time for every line ----------------------------------------------------------

// Called before something is printed. One a second is as fine as it is shown.
void TerminalView::stampTime()
{
    // Whether they show or not: who turns them on wants to know about what is there already.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_times.empty() && now - m_times.back().at < 1000) return;
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    if (screen != GHOSTTY_TERMINAL_SCREEN_PRIMARY) return; // full-screen programs have no lines
    GhosttyPoint pt{};
    pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
    uint16_t y = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
    pt.value.coordinate = {0, y};
    Stamp s{nullptr, now};
    if (ghostty_terminal_grid_ref_track(m_term, pt, &s.ref) != GHOSTTY_SUCCESS) return;
    m_times.push_back(s);
    if (m_times.size() > 3000) { ghostty_tracked_grid_ref_free(m_times.front().ref); m_times.pop_front(); }
}

// asciinema's format, version 2, so that others can play it.
QString TerminalView::saveRecording(const QString &wanted)
{
    if (m_frameTimer.isActive()) remember(); // up to now
    if (m_frames.empty()) return {};
    QString path = wanted;
    if (path.isEmpty()) {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        QDir().mkpath(dir);
        // Its own name, whoever else saves one in this second
        const QString base = dir + "/axeTerm-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        for (int i = 1; i < 1000; ++i) {
            path = base + (i > 1 ? '-' + QString::number(i) : QString()) + ".cast";
            QFile mine(path);
            if (mine.open(QIODevice::WriteOnly | QIODevice::NewOnly) || !mine.exists()) break;
        }
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    auto put = [&](const auto &json) { f.write(QJsonDocument(json).toJson(QJsonDocument::Compact) + '\n'); };
    const qint64 start = m_frames.front().at;
    QSize grid = m_frames.front().grid;
    put(QJsonObject{{"version", 2}, {"width", grid.width()}, {"height", grid.height()}, {"timestamp", start / 1000}});
    for (const Frame &one : m_frames) {
        const double at = double(one.at - start) / 1000;
        if (one.grid != grid) { grid = one.grid; put(QJsonArray{at, "r", QString("%1x%2").arg(grid.width()).arg(grid.height())}); }
        put(QJsonArray{at, "o", "\x1b[0m\x1b[2J\x1b[H" + QString::fromUtf8(qUncompress(one.packed))});
    }
    return f.commit() ? path : QString();
}

QVariantMap App::readRecording(const QString &file) const
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 256 * 1024 * 1024) return {};
    const QJsonObject head = QJsonDocument::fromJson(f.readLine()).object();
    if (head.value("version").toInt() != 2) return {};
    QVariantList l;
    while (!f.atEnd()) {
        const QJsonArray e = QJsonDocument::fromJson(f.readLine()).array();
        if (e.size() == 3 && (e[1] == QString("o") || e[1] == QString("r"))) l << QVariantMap{{"at", e[0].toDouble()}, {"kind", e[1].toString()}, {"data", e[2].toString().toUtf8()}, {"text", e[1] == QString("r") ? e[2].toString() : QString()}};
    }
    return {{"grid", QSize(qBound(2, head.value("width").toInt(80), 1000), qBound(1, head.value("height").toInt(24), 1000))}, {"events", l}};
}

// ---- what programs switch -------------------------------------------------------------

static const QList<std::tuple<QString, GhosttyMode, QByteArray>> &switches()
{
    static const QList<std::tuple<QString, GhosttyMode, QByteArray>> l = {
        {"Alternate screen", GHOSTTY_MODE_ALT_SCREEN_SAVE_CURSOR_CLEAR_ENTER, "1049"}, {"Bracketed paste", GHOSTTY_MODE_BRACKETED_PASTE, "2004"},
        {"Mouse clicks", GHOSTTY_MODE_MOUSE_EVENT_NORMAL, "1000"}, {"Mouse drags", GHOSTTY_MODE_MOUSE_EVENT_BUTTON, "1002"}, {"Mouse movement", GHOSTTY_MODE_MOUSE_EVENT_ANY, "1003"},
        {"Focus reports", GHOSTTY_MODE_FOCUS_EVENT, "1004"}, {"Application cursor keys", GHOSTTY_MODE_CURSOR_KEYS, "1"},
        {"Application keypad", GHOSTTY_MODE_KEYPAD_KEYS, "66"}, {"Cursor visible", GHOSTTY_MODE_CURSOR_VISIBLE, "25"},
        {"Wrap long lines", GHOSTTY_MODE_WRAPAROUND, "7"}, {"Reverse colors", GHOSTTY_MODE_REVERSE_COLORS, "5"}};
    return l;
}

QVariantList TerminalView::modes() const
{
    QVariantList l;
    for (const auto &[name, id, code] : switches()) l << QVariantMap{{"name", name}, {"on", mode(id)}, {"code", code}};
    return l;
}

void TerminalView::setMode(const QString &wanted, bool on)
{
    for (const auto &[name, id, code] : switches())
        if (name == wanted) { insert("\x1b[?" + code + (on ? 'h' : 'l')); damage(true); }
}

void TerminalView::printPaper(const QString &what)
{
    const QString text = what == "selection" ? selectedText() : what == "screen" ? visibleRows().join('\n') : screenText();
    if (text.trimmed().isEmpty()) { emit said(tr("Nothing to print")); return; }
    if (what == "color") {
        // As HTML, on paper: dark text where it is light on the screen
        GhosttySelection all{};
        if (m_hasSelection ? ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &all) != GHOSTTY_SUCCESS : ghostty_terminal_select_all(m_term, &all) != GHOSTTY_SUCCESS) return;
        QString html = QString::fromUtf8(formatted(GHOSTTY_FORMATTER_FORMAT_HTML, all));
        static const QRegularExpression ground("background-color:[^;\"]*;?"), ink("(?<![-\\w])color:\\s*(#[0-9a-fA-F]{6}|rgb\\([^)]*\\))");
        html.remove(ground);
        QString onPaper;
        qsizetype at = 0;
        for (auto it = ink.globalMatch(html); it.hasNext();) {
            const auto m = it.next();
            static const QRegularExpression number("\\d+");
            QColor c(m.captured(1));
            if (!c.isValid()) { QList<int> v; for (auto n = number.globalMatch(m.captured(1)); n.hasNext();) v << n.next().captured().toInt(); if (v.size() >= 3) c = QColor(qMin(255, v[0]), qMin(255, v[1]), qMin(255, v[2])); }
            if (c.isValid() && c.lightnessF() > 0.45f) c = QColor::fromHslF(c.hslHueF() < 0 ? 0 : c.hslHueF(), c.hslSaturationF(), c.hslSaturationF() < 0.2f ? 0.f : 0.35f);
            onPaper += QStringView(html).mid(at, m.capturedStart() - at) % "color:" % c.name();
            at = m.capturedEnd();
        }
        onPaper += QStringView(html).mid(at);
        auto *file = new QTemporaryFile(QDir::tempPath() + "/axeterm-XXXXXX.pdf", this);
        if (!file->open()) return;
        QPdfWriter pdf(file);
        pdf.setPageMargins(QMarginsF(12, 12, 12, 12), QPageLayout::Millimeter);
        QTextDocument doc;
        QFont font(config()->value("font-family").toString());
        font.setPointSizeF(8);
        doc.setDefaultFont(font);
        doc.setHtml("<body style='white-space:pre-wrap'>" + onPaper + "</body>");
        doc.print(&pdf);
        file->close();
        auto *p = new QProcess(this);
        connect(p, &QProcess::finished, this, [this, p, file](int code) { emit said(code ? tr("Printing failed: %1").arg(QString::fromUtf8(p->readAllStandardError()).simplified().right(160)) : tr("Sent to the printer")); p->deleteLater(); file->deleteLater(); });
        connect(p, &QProcess::errorOccurred, this, [this, p, file](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) { emit said(tr("lp is not installed")); p->deleteLater(); file->deleteLater(); } });
        p->start("lp", {"-t", "axeTerm", file->fileName()});
        return;
    }
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p](int code) { emit said(code ? tr("Printing failed: %1").arg(QString::fromUtf8(p->readAllStandardError()).simplified().right(160)) : tr("Sent to the printer")); p->deleteLater(); });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) { emit said(tr("lp is not installed")); p->deleteLater(); } });
    p->start("lp", {"-t", "axeTerm"});
    p->write(text.toUtf8() + '\n');
    p->closeWriteChannel();
}

QString TerminalView::pretty(const QString &how) const
{
    const QByteArray t = selectedText().toUtf8().trimmed();
    if (how == "json") {
        const auto d = QJsonDocument::fromJson(t);
        return d.isNull() ? QString() : QString::fromUtf8(d.toJson()).trimmed();
    }
    if (how == "encoded") return QString::fromLatin1(t.toBase64());
    QByteArray packed = t;
    const auto r = QByteArray::fromBase64Encoding(packed.replace('\n', ""), QByteArray::AbortOnBase64DecodingErrors);
    return r ? QString::fromUtf8(*r) : QString();
}

// ---- triggers ---------------------------------------------------------------------

// \0 is all that matched, \1 to \9 what the parentheses did.
static QString filled(QString s, const QRegularExpressionMatch &m)
{
    QString out;
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size() && s[i + 1].isDigit()) out += m.captured(s[++i].digitValue());
        else out += s[i];
    }
    return out;
}

bool TerminalView::pull(const Trigger &t, const QRegularExpressionMatch &m, const QString &line)
{
    auto later = [this](auto f) { QMetaObject::invokeMethod(this, f, Qt::QueuedConnection); };
    // Whoever asked has to be there still.
    auto answer = [this, later](auto f) { later([this, f, run = m_run] { if (run == m_run && !m_exited) f(); }); };
    if (t.kind == "stop") return false;
    if (t.kind == "capture") { later([this, line] { emit captured(line.left(500)); }); return true; }
    if (t.kind == "title") { const QString s = filled(t.text, m).left(200); later([this, s] { m_givenTitle = s; emit givenChanged(); }); return true; }
    // A flood of the rest is one event, or a program could keep the machine busy.
    qint64 &last = m_pulled[t.kind + t.text];
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - last < (t.kind == "send" || t.kind == "password" ? kAnswerRest : 1000)) return true;
    last = now;
    if (t.kind == "mark") { addMark(filled(t.text, m)); } // the line is not finished yet, so this is it
    else if (t.kind == "bell") later([this] { emit bell(); });
    else if (t.kind == "notify") { const QString s = t.text.isEmpty() ? line.left(300) : filled(t.text, m); later([this, s] { emit notification(title(), s); }); }
    else if (t.kind == "send") { // what was printed is not to be trusted with control codes
        static const QRegularExpression odd("[\\x00-\\x1f\\x7f]");
        QStringList part{QString()};
        for (int i = 0; i < 10; ++i) part << m.captured(i).remove(odd);
        const QString s = t.text;
        answer([this, s, part] {
            QString out;
            for (qsizetype i = 0; i < s.size(); ++i) {
                if (s[i] == '\\' && i + 1 < s.size() && s[i + 1].isDigit()) out += QString(part.value(s[++i].digitValue() + 1)).replace('\\', "\\\\");
                else out += s[i];
            }
            sendEscaped(out);
        });
    }
    else if (t.kind == "password") { const QString s = t.text; answer([this, s] { typePassword(s); }); }
    else if (t.kind == "run") { // the matches are arguments, so that no output can become a command
        QStringList args{"-c", t.text};
        for (int i = 0; i < 10; ++i) args << m.captured(i);
        const QString dir = currentDirectory();
        later([args, dir] { QProcess::startDetached("/bin/sh", args, dir); });
    }
    return true;
}

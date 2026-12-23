// axeTerm - marks with notes, replay, passwords, coprocesses, special copy and paste. GPL-3.0-or-later.
#include "app.h"
#include "config.h"
#include "terminalview.h"
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QMimeData>
#include <QProcess>
#include <QSaveFile>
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
        ghostty_tracked_grid_ref_free(it->ref);
        it = m_marks.erase(it);
    }
    damage(true);
}

void TerminalView::scrollToRow(int row) { scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW, qMax(0, row - m_rows / 3)); }

// ---- what the text holds ----------------------------------------------------------

QStringList TerminalView::links() const
{
    static const QRegularExpression re(R"((?:https?://|mailto:)[^\s<>"'`│┃║]+)");
    QStringList l;
    for (auto it = re.globalMatch(screenText()); it.hasNext();) {
        QString m = it.next().captured();
        while (!m.isEmpty() && (QStringLiteral(".,;:!?]").contains(m.back()) || (m.back() == ')' && m.count('(') < m.count(')')))) m.chop(1);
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
    m_pty.reset();
    m_out.clear();
    m_tail.clear();
    m_exited = m_waitKey = false;
    setSsh({}, {});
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
    if (!m_pty || m_listing) { if (!m_pty) emit jobsListed({}); return; }
    QString tty = QString::fromLocal8Bit(ptsname(m_pty->fd()));
    if (tty.startsWith("/dev/")) tty.remove(0, 5);
    if (tty.isEmpty()) return;
    m_listing = true;
    auto *p = new QProcess(this);
    const int shell = int(m_pty->pid());
    connect(p, &QProcess::finished, this, [this, p, shell] {
        m_listing = false;
        p->deleteLater();
        QVariantList l;
        m_jobs.clear();
        for (const QString &line : QString::fromLocal8Bit(p->readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)) {
            const QStringList w = line.simplified().split(' ');
            const int pid = w.value(0).toInt();
            if (pid <= 1 || pid == shell || w.size() < 3) continue;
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

QStringList App::passwords() const
{
    QFile f(namesFile());
    if (!f.open(QIODevice::ReadOnly)) return {};
    QStringList l = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
    l.sort(Qt::CaseInsensitive);
    return l;
}

QString App::notes() const
{
    QFile f(QFileInfo(sessionFile()).absolutePath() + "/notes.txt");
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

void App::setNotes(const QString &text)
{
    const QString file = QFileInfo(sessionFile()).absolutePath() + "/notes.txt";
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    f.write(text.toUtf8());
    f.commit();
}

static bool writeNames(const QStringList &l)
{
    QDir().mkpath(QFileInfo(namesFile()).absolutePath());
    QSaveFile f(namesFile());
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    f.write(l.join('\n').toUtf8() + '\n');
    return f.commit();
}

void App::storePassword(const QString &wanted, const QString &secret, QObject *asker)
{
    const QString name = wanted.simplified();
    auto *p = new QProcess(this);
    QPointer<QObject> who(asker);
    auto done = [this, p, name, who](bool ok) {
        p->deleteLater();
        if (ok) { QStringList l = passwords(); if (!l.contains(name)) writeNames(l << name); }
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
    QStringList l = passwords();
    l.removeAll(name);
    writeNames(l);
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
    connect(p, &QProcess::finished, this, [this, p, name](int code) {
        QByteArray secret = p->readAllStandardOutput();
        p->deleteLater();
#ifdef Q_OS_MACOS
        if (secret.endsWith('\n')) secret.chop(1);
#endif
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

void TerminalView::remember()
{
    const qsizetype limit = qsizetype(qBound(0, config()->value("instant-replay").toInt(), 1024)) << 20;
    if (!limit) { m_frames.clear(); m_framesSize = 0; return; }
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
    if (!m_frames.empty() && sum == m_lastFrame) return;
    m_lastFrame = sum;
    m_frames.push_back({QDateTime::currentMSecsSinceEpoch(), {m_cols, m_rows}, qCompress(text, 1)});
    m_framesSize += m_frames.back().packed.size() + 64;
    while (m_framesSize > limit && m_frames.size() > 1) { m_framesSize -= m_frames.front().packed.size() + 64; m_frames.pop_front(); }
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

// ---- a time for every line ----------------------------------------------------------

// Called before something is printed. One a second is as fine as it is shown.
void TerminalView::stampTime()
{
    if (!m_look.lineTimes) return;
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
    if (m_times.size() > 5000) { ghostty_tracked_grid_ref_free(m_times.front().ref); m_times.pop_front(); }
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
    if (t.kind == "stop") return false;
    if (t.kind == "capture") { later([this, line] { emit captured(line.left(500)); }); return true; }
    if (t.kind == "title") { const QString s = filled(t.text, m).left(200); later([this, s] { m_givenTitle = s; emit givenChanged(); }); return true; }
    // A flood of the rest is one event, or a program could keep the machine busy.
    qint64 &last = m_pulled[t.kind + t.text];
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - last < (t.kind == "send" || t.kind == "password" ? 200 : 1000)) return true;
    last = now;
    if (t.kind == "mark") { const QString s = filled(t.text, m); later([this, s] { addMark(s); }); }
    else if (t.kind == "bell") later([this] { emit bell(); });
    else if (t.kind == "notify") { const QString s = t.text.isEmpty() ? line.left(300) : filled(t.text, m); later([this, s] { emit notification(title(), s); }); }
    else if (t.kind == "send") { // what was printed is not to be trusted with control codes
        static const QRegularExpression odd("[\\x00-\\x1f\\x7f]");
        QStringList part{QString()};
        for (int i = 0; i < 10; ++i) part << m.captured(i).remove(odd);
        const QString s = t.text;
        later([this, s, part] {
            QString out;
            for (qsizetype i = 0; i < s.size(); ++i) {
                if (s[i] == '\\' && i + 1 < s.size() && s[i + 1].isDigit()) out += QString(part.value(s[++i].digitValue() + 1)).replace('\\', "\\\\");
                else out += s[i];
            }
            sendEscaped(out);
        });
    }
    else if (t.kind == "password") { const QString s = t.text; later([this, s] { typePassword(s); }); }
    else if (t.kind == "run") { // the matches are arguments, so that no output can become a command
        QStringList args{"-c", t.text};
        for (int i = 0; i < 10; ++i) args << m.captured(i);
        const QString dir = currentDirectory();
        later([args, dir] { QProcess::startDetached("/bin/sh", args, dir); });
    }
    return true;
}

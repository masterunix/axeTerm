// axeTerm - the shell side of a pane: process, escape codes, prompts. GPL-3.0-or-later.
#include "terminalview.h"
#include "app.h"
#include "platform.h"
#include "session.h"
#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextBoundaryFinder>
#include <QUrl>
#include <cmath>
#include <poll.h>
#include <sys/un.h>
#include <cstring>

static QByteArray bytes(GhosttyString s) { return QByteArray(reinterpret_cast<const char *>(s.ptr), qsizetype(s.len)); }
static TerminalView *self(void *ud) { return static_cast<TerminalView *>(ud); }

void TerminalView::installCallbacks()
{
    auto set = [&](GhosttyTerminalOption o, auto fn) { ghostty_terminal_set(m_term, o, reinterpret_cast<const void *>(fn)); };
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_USERDATA, this);
    // All of these run inside ghostty_terminal_vt_write(), so none of them may
    // touch the terminal. They only record what happened.
    set(GHOSTTY_TERMINAL_OPT_WRITE_PTY, +[](GhosttyTerminal, void *u, const uint8_t *d, size_t n) {
        if (self(u)->m_tmuxPane.isEmpty()) // tmux answers for its panes
            self(u)->writePty(QByteArray(reinterpret_cast<const char *>(d), qsizetype(n)));
    });
    set(GHOSTTY_TERMINAL_OPT_BELL, +[](GhosttyTerminal, void *u) {
        QMetaObject::invokeMethod(self(u), &TerminalView::bell, Qt::QueuedConnection);
    });
    set(GHOSTTY_TERMINAL_OPT_TITLE_CHANGED, +[](GhosttyTerminal, void *u) { self(u)->m_metaDirty = true; });
    set(GHOSTTY_TERMINAL_OPT_PWD_CHANGED, +[](GhosttyTerminal, void *u) { self(u)->m_metaDirty = self(u)->m_pwdFresh = true; });
    set(GHOSTTY_TERMINAL_OPT_XTVERSION, +[](GhosttyTerminal, void *u) -> GhosttyString {
        static const char v[] = "axeTerm " AXETERM_VERSION;
        return {reinterpret_cast<const uint8_t *>(v), sizeof v - 1};
    });
    set(GHOSTTY_TERMINAL_OPT_ENQUIRY, +[](GhosttyTerminal, void *u) -> GhosttyString {
        static QByteArray answer;
        answer = self(u)->config()->value("enquiry-response").toString().toUtf8();
        return {reinterpret_cast<const uint8_t *>(answer.constData()), size_t(answer.size())};
    });
    set(GHOSTTY_TERMINAL_OPT_CLIPBOARD_READ, +[](GhosttyTerminal, void *u, const GhosttyClipboardRead *r) {
        auto reply = GHOSTTY_INIT_SIZED(GhosttyClipboardReadReply);
        reply.result = GHOSTTY_CLIPBOARD_READ_RESULT_DENIED;
        QByteArray text;
        static const char mime[] = "text/plain";
        const GhosttyString type{reinterpret_cast<const uint8_t *>(mime), sizeof mime - 1};
        GhosttyClipboardContent content{};
        if (self(u)->config()->value("clipboard-read").toBool()) {
            const auto where = r->location == GHOSTTY_CLIPBOARD_LOCATION_STANDARD ? QClipboard::Clipboard : QClipboard::Selection;
            text = QGuiApplication::clipboard()->text(where).toUtf8();
            content.mime = type;
            content.data = {reinterpret_cast<const uint8_t *>(text.constData()), size_t(text.size())};
            reply.result = GHOSTTY_CLIPBOARD_READ_RESULT_SUCCESS;
            reply.contents = &content;
            reply.contents_len = 1;
            reply.available = &type;
            reply.available_len = 1;
        }
        r->reply(r, &reply);
    });
    set(GHOSTTY_TERMINAL_OPT_SIZE, +[](GhosttyTerminal, void *u, GhosttySizeReportSize *s) {
        auto *t = self(u);
        s->rows = uint16_t(t->m_rows);
        s->columns = uint16_t(t->m_cols);
        s->cell_width = uint32_t(t->m_font->cellWidth());
        s->cell_height = uint32_t(t->m_font->cellHeight());
        return true;
    });
    set(GHOSTTY_TERMINAL_OPT_COLOR_SCHEME, +[](GhosttyTerminal, void *u, GhosttyColorScheme *s) {
        *s = self(u)->config()->dark() ? GHOSTTY_COLOR_SCHEME_DARK : GHOSTTY_COLOR_SCHEME_LIGHT;
        return true;
    });
    const size_t most = 256 * 1024, half = 16 << 20;
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_UNKNOWN_MAX_BYTES, &most);
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_CONTINUATION_MAX_BYTES, &half); // see halfway()
    // Agents on a server have no other way to reach us. It is only believed about
    // their own state: anything a pane prints could contain this.
    set(GHOSTTY_TERMINAL_OPT_UNKNOWN_SEQUENCE, +[](GhosttyTerminal, void *u, const GhosttyTerminalUnknownSequence *s) {
        if (s->tag != GHOSTTY_TERMINAL_UNKNOWN_SEQUENCE_OSC || s->value.osc.truncated) return;
        const QByteArray b = bytes(s->value.osc.content);
        if (b == "7717;end") { self(u)->m_outputEnds = true; return; } // what the shell writes now is not from the command, though its end is only told later
        if (b.startsWith("7717;command;")) { self(u)->m_longCommand = QByteArray::fromPercentEncoding(b.mid(13)); return; } // too long for the mark that follows
        if (b.startsWith("7717;jobs;")) { // from our shell integration, see unfinished()
            self(u)->setShellJobs(QString::fromLatin1(b.mid(10)));
            if (auto *s = Session::instance()) s->touch();
            return;
        }
        if (!b.startsWith("7717;hook;")) return;
        QMetaObject::invokeMethod(self(u), [t = self(u), b] {
            t->agentHook("claude", QJsonDocument::fromJson(QByteArray::fromBase64(b.mid(10))).object());
        }, Qt::QueuedConnection);
    });
    set(GHOSTTY_TERMINAL_OPT_RENDER_HOLD, +[](GhosttyTerminal, void *u, bool held) { self(u)->holdPicture(held); });
    set(GHOSTTY_TERMINAL_OPT_SEMANTIC_PROMPT, +[](GhosttyTerminal, void *u, const GhosttyTerminalSemanticPrompt *p) {
        if (self(u)->m_replaying) return;
        GhosttyTerminalSemanticPrompt copy = *p;
        self(u)->m_promptCommands.append(bytes(p->command));
        copy.command = copy.error = {}; // borrowed memory
        self(u)->m_prompts.append(copy);
    });
    set(GHOSTTY_TERMINAL_OPT_DESKTOP_NOTIFICATION, +[](GhosttyTerminal, void *u, const GhosttyTerminalDesktopNotification *n) {
        if (!self(u)->config()->value("desktop-notifications").toBool()) return;
        if ((self(u)->m_agent.hooked || self(u)->m_agent.reported) && self(u)->config()->value("ai-notify").toBool()) return; // we tell that ourselves
        const QString title = QString::fromUtf8(bytes(n->title)), body = QString::fromUtf8(bytes(n->body));
        if (const QString no = self(u)->config()->value("ignore-notifications").toString(); !no.isEmpty()) {
            const QRegularExpression re(no, QRegularExpression::CaseInsensitiveOption);
            if (re.isValid() && (re.match(title).hasMatch() || re.match(body).hasMatch())) return;
        }
        QMetaObject::invokeMethod(self(u), [t = self(u), title, body] { emit t->notification(title, body); }, Qt::QueuedConnection);
    });
    set(GHOSTTY_TERMINAL_OPT_PROGRESS_REPORT, +[](GhosttyTerminal, void *u, const GhosttyTerminalProgressReport *r) {
        auto *t = self(u);
        t->m_progressError = r->state == GHOSTTY_TERMINAL_PROGRESS_STATE_ERROR;
        t->m_progress = r->state == GHOSTTY_TERMINAL_PROGRESS_STATE_REMOVE ? -1
            : r->state == GHOSTTY_TERMINAL_PROGRESS_STATE_INDETERMINATE    ? 101
                                                                           : qBound(0, int(r->progress), 100);
        QMetaObject::invokeMethod(t, [t] { t->m_progress >= 0 ? t->m_progressTimer.start() : t->m_progressTimer.stop(); emit t->progressChanged(); }, Qt::QueuedConnection);
    });
    // Having this makes the core answer programs that ask whether we understand it.
    set(GHOSTTY_TERMINAL_OPT_PROGRAM_STATUS, +[](GhosttyTerminal, void *u, const GhosttyTerminalProgramStatus *s) {
        static const char *const states[] = {"idle", "working", "done", "waiting", "failed"};
        static const char *const kinds[] = {"", "permission", "question", "auth"};
        auto text = [](GhosttyString t) { return QString::fromUtf8(bytes(t)).simplified(); };
        Report r;
        if (size_t(s->state) < std::size(states)) r.state = states[s->state];
        else if (s->state != GHOSTTY_PROGRAM_STATUS_STATE_CLEAR) return;
        if (size_t(s->kind) < std::size(kinds)) r.kind = kinds[s->kind];
        r.app = text(s->app);
        r.title = text(s->title);
        r.message = text(s->message).left(400);
        r.progress = s->progress;
        QMetaObject::invokeMethod(self(u), [t = self(u), id = text(s->id), r] { t->programStatus(id, r); }, Qt::QueuedConnection);
    });
    set(GHOSTTY_TERMINAL_OPT_CLIPBOARD_WRITE, +[](GhosttyTerminal, void *u, const GhosttyClipboardWrite *w) {
        auto reply = GHOSTTY_INIT_SIZED(GhosttyClipboardWriteReply);
        reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_DENIED;
        if (self(u)->config()->value("clipboard-write").toBool()) {
            reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_UNSUPPORTED;
            for (size_t i = 0; i < w->contents_len; ++i) {
                if (!bytes(w->contents[i].mime).startsWith("text/plain")) continue;
                const auto where = w->location == GHOSTTY_CLIPBOARD_LOCATION_STANDARD ? QClipboard::Clipboard : QClipboard::Selection;
                QGuiApplication::clipboard()->setText(QString::fromUtf8(bytes(w->contents[i].data)), where);
                reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_SUCCESS;
                break;
            }
        }
        w->reply(w, &reply);
    });
}

static QString findProgram(const QString &name)
{
    if (name.contains('/')) return name;
    return QStandardPaths::findExecutable(name);
}

void TerminalView::printed(const QByteArray &b)
{
    stampTime();
    if (m_co) tellCoprocess(b.constData(), size_t(b.size()));
    feed(b.constData(), size_t(b.size()));
    if (m_metaDirty) updateMeta();
    else if (!m_agent.name.isEmpty()) watchAgent();
    if (!m_metaTimer.isActive()) m_metaTimer.start();
    if (!m_frameTimer.isActive()) m_frameTimer.start();
    damage();
}

void TerminalView::start()
{
    if (!m_tmuxPane.isEmpty()) return;
    auto *cfg = config();
    auto *session = Session::instance();
    if (session && session->on() && !m_run) {
        const Session::Past past = session->past(m_id);
        int fd = -1;
        pid_t pid = 0;
        const bool lives = session->alive(m_id, &fd, &pid);
        if (!past.text.isEmpty() || !past.alternate.isEmpty()) showPast(past.text, past.alternate, past.pictures, lives);
        else if (lives && !m_before.bare.isEmpty()) resumeBare(QJsonDocument::fromJson(m_before.bare).object());
        if (lives) { if (m_cwd.isEmpty()) m_cwd = m_startDir; takeUp(fd, pid); return; }
    }
    QString command = m_command.isEmpty() ? cfg->value("command").toString() : m_command;
    const bool custom = !command.isEmpty();
    QStringList args = custom ? Platform::splitWords(command) : QStringList{Platform::loginShell()};
    PtyOptions o;
    o.program = findProgram(args.value(0)).toStdString();
    if (o.program.empty()) o.program = args.value(0).toStdString();

    QHash<QString, QString> env;
    for (const QString &e : QProcess::systemEnvironment()) env.insert(e.section('=', 0, 0), e.section('=', 1));
    for (const char *k : {"COLUMNS", "LINES", "TERMCAP", "VTE_VERSION", "WINDOWID", "KITTY_WINDOW_ID", "KITTY_PID",
                          "GHOSTTY_BIN_DIR", "GHOSTTY_SURFACE_ID", "ITERM_SESSION_ID", "TMUX", "TMUX_PANE", "STY",
                          "ALACRITTY_WINDOW_ID", "WEZTERM_PANE", "QT_QPA_PLATFORM_AXETERM"})
        env.remove(k);
    env["TERM"] = cfg->value("term").toString();
    env["COLORTERM"] = "truecolor";
    env["AXETERM_PANE"] = m_id;
    env["AXETERM_SOCKET"] = App::ownSocket();
    env["AXETERM_CTL"] = QCoreApplication::applicationDirPath() + "/axectl";
    env["TERM_PROGRAM"] = "axeTerm";
    env["TERM_PROGRAM_VERSION"] = AXETERM_VERSION;
    for (const QString &e : cfg->list("env")) env.insert(e.section('=', 0, 0).trimmed(), e.section('=', 1).trimmed());
    m_address = env.value("AXETERM_SOCKET");

    const QString shell = QFileInfo(args.value(0)).fileName();
    // Without a shell the program of this pane is all there will ever be in it.
    m_direct = custom && !Platform::isPrompt(args);
    env["AXETERM_SSH_WRAP"] = cfg->value("ssh-integration").toBool() ? "1" : "0";
    if (cfg->value("shell-integration").toBool()) Platform::injectShellIntegration(shell, args, env);

    for (const QString &a : std::as_const(args)) o.argv.push_back(a.toStdString());
#ifdef Q_OS_MACOS
    if (!custom) o.argv[0] = "-" + shell.toStdString(); // Terminal.app starts login shells
#endif
    for (auto it = env.cbegin(); it != env.cend(); ++it) o.env.push_back((it.key() + '=' + it.value()).toStdString());

    QString dir = m_startDir.isEmpty() ? cfg->value("working-directory").toString() : m_startDir;
    if (dir.startsWith('~')) dir.replace(0, 1, QDir::homePath());
    if (dir.isEmpty() || !QFileInfo(dir).isDir()) dir = QDir::homePath();
    o.cwd = dir.toStdString();
    m_cwd = dir;
    QMetaObject::invokeMethod(this, &TerminalView::cwdChanged, Qt::QueuedConnection);
    o.cols = m_cols;
    o.rows = m_rows;
    o.widthPx = m_cols * m_font->cellWidth();
    o.heightPx = m_rows * m_font->cellHeight();

    std::string error;
    QPointer<TerminalView> guard(this);
    m_pty = Pty::spawn(o, [guard, run = m_run](int code) {
        // On a helper thread: hop over, and let the pointer be checked there.
        QMetaObject::invokeMethod(qApp, [guard, code, run] { if (guard && guard->m_run == run) guard->childExited(code); }, Qt::QueuedConnection);
    }, error);
    m_age.start();
    if (!m_pty) {
        const std::string msg = "\x1b[31m" + error + "\x1b[0m\r\n\r\n\x1b[0;2m[press any key to close]\x1b[0m";
        vt(msg.data(), msg.size());
        m_waitKey = m_exited = true;
        damage();
        return;
    }
    if (session) { session->hold(m_id, m_pty->fd(), m_pty->pid()); session->touch(); }
    if (!m_later.isEmpty()) QTimer::singleShot(2000, this, &TerminalView::typeLater); // a shell that does not tell us about prompts
    listenToPty();
    if (const QString d = cfg->value("log-directory").toString(); !d.isEmpty()) openLog(d, shell);
    if (const QString t = cfg->value("initial-text").toString(); !t.isEmpty() && !custom) sendEscaped(t);
    if (!m_out.isEmpty()) m_writable->setEnabled(true);
}

void TerminalView::listenToPty()
{
    m_readable = new QSocketNotifier(m_pty->fd(), QSocketNotifier::Read, this);
    connect(m_readable, &QSocketNotifier::activated, this, &TerminalView::readPty);
    m_writable = new QSocketNotifier(m_pty->fd(), QSocketNotifier::Write, this);
    m_writable->setEnabled(false);
    connect(m_writable, &QSocketNotifier::activated, this, &TerminalView::flushPty);
    m_metaTimer.start(); // what runs here is known even if it never prints anything
}

// True if there may be more.
bool TerminalView::readPty()
{
    if (!m_pty) return false;
    static thread_local char buf[1 << 16];
    stampTime();
    bool more = true;
    QElapsedTimer budget; // leave room for drawing while a command floods us
    budget.start();
    do {
        const ssize_t n = m_pty->read(buf, sizeof buf);
        if (n < 0) { more = false; break; }
        if (n == 0) { m_readable->setEnabled(false); more = false; break; }
        if (m_co) tellCoprocess(buf, size_t(n));
        feed(buf, size_t(n));
    } while (budget.nsecsElapsed() < 6'000'000);
    if (m_metaDirty) updateMeta();
    else if (!m_agent.name.isEmpty()) watchAgent();
    if (!m_metaTimer.isActive()) m_metaTimer.start();
    if (!m_frameTimer.isActive()) m_frameTimer.start();
    if (config()->value("scroll-on-output").toBool()) scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM, 0);
    damage();
    return more;
}

QByteArray TerminalView::halfway() const
{
    size_t n = 0;
    if (ghostty_terminal_continuation_buf(m_term, nullptr, 0, &n) != GHOSTTY_OUT_OF_SPACE) return {};
    QByteArray b(qsizetype(n), Qt::Uninitialized);
    return ghostty_terminal_continuation_buf(m_term, reinterpret_cast<uint8_t *>(b.data()), n, &n) == GHOSTTY_SUCCESS ? b.first(qsizetype(n)) : QByteArray();
}

// Programs are read in pieces, and one may end in the middle of a code. Ours would end that one, and its rest would show as
// text; so it is begun again after them. Half a character, or half of what a string says, cannot be taken back: the rest of
// those is waited for, it is on its way as a rule.
QByteArray TerminalView::setAside()
{
    QElapsedTimer patience;
    patience.start();
    for (;;) {
        const QByteArray half = halfway();
        const bool code = half.startsWith('\x1b'), waits = !half.isEmpty() && (!code || (half.size() > 1 && strchr("]P_X^", half[1])));
        if (!waits || m_feeding || !m_pty || !m_readable->isEnabled() || patience.elapsed() > 50) return code ? half : QByteArray();
        pollfd p{m_pty->fd(), POLLIN, 0};
        if (poll(&p, 1, 5) > 0) readPty();
    }
}

void TerminalView::insert(const QByteArray &codes)
{
    const QByteArray all = codes + setAside();
    ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(all.constData()), size_t(all.size()));
}

// iTerm2 inline images (OSC 1337) are the one protocol the core leaves out.
// They are lifted out of the stream here and handed over as Kitty images.
static qsizetype toOtherScreen(QByteArrayView all, qsizetype *half = nullptr);
void TerminalView::feed(const char *data, size_t len)
{
    const bool within = std::exchange(m_feeding, true);
    const auto done = qScopeGuard([&] { m_feeding = within; });
    m_unsaved = true;
    m_unechoed = false;
    m_printedAt.start();
    m_news |= !m_disturbed.isValid() || m_disturbed.hasExpired(1000);
    if (m_search && !m_searchTimer.isActive()) m_searchTimer.start(); // there may be more to find, or less
    if (auto *s = Session::instance()) s->stir();
    static const QByteArray intro = "\x1b]1337;", control = "\x1bP1000p";
    if (m_gate) { // tmux speaks, not a program
        const QByteArray rest = m_gate->read(QByteArray(data, qsizetype(len)));
        if (!m_gate->ended()) return;
        m_gate->deleteLater();
        m_gate = nullptr;
        static const char bye[] = "\x1b[0;2m[detached from tmux]\x1b[0m\r\n";
        vt(bye, sizeof bye - 1);
        if (!rest.isEmpty()) feed(rest.constData(), size_t(rest.size()));
        return;
    }
    QByteArray joined;
    if (!m_tail.isEmpty()) {
        joined = m_tail + QByteArray(data, qsizetype(len));
        m_tail.clear();
        data = joined.constData();
        len = size_t(joined.size());
    }
    const QByteArrayView all(data, qsizetype(len));
    qsizetype pos = 0;
    if (const qsizetype at = m_tmuxPane.isEmpty() ? all.indexOf(control) : -1; at >= 0) {
        const QByteArray rest = all.sliced(at + control.size()).toByteArray();
        if (at > 0) vt(data, size_t(at));
        static const char hello[] = "\r\n\x1b[0;1mtmux is attached.\x1b[0m Its windows are tabs now. Close this one, or press Ctrl+C here, to detach.\r\n";
        vt(hello, sizeof hello - 1);
        openGate();
        if (!rest.isEmpty()) feed(rest.constData(), size_t(rest.size()));
        return;
    }
    while (pos < all.size()) {
        const qsizetype at = all.indexOf(intro, pos);
        if (at < 0) {
            // An introducer may be split across two reads.
            qsizetype keep = 0;
            for (qsizetype k = qMin(intro.size() - 1, all.size() - pos); k > 0 && !keep; --k)
                if (intro.startsWith(all.last(k)) || (m_tmuxPane.isEmpty() && control.startsWith(all.last(k)))) keep = k;
            if (qsizetype half = -1; !keep) { toOtherScreen(all.sliced(pos), &half); if (half >= 0) keep = all.size() - pos - half; }
            vt(data + pos, size_t(all.size() - pos - keep));
            m_tail = all.last(keep).toByteArray();
            return;
        }
        if (at > pos) vt(data + pos, size_t(at - pos));
        const QByteArrayView body = all.sliced(at + intro.size());
        static const QByteArrayView names[] = {"File=", "MultipartFile=", "FilePart=", "FileEnd"};
        const bool ours = std::any_of(std::begin(names), std::end(names), [&](QByteArrayView n) { return body.startsWith(n); });
        const bool undecided = !ours && std::any_of(std::begin(names), std::end(names), [&](QByteArrayView n) { return n.startsWith(body); }); // the rest is on its way
        qsizetype end = -1, term = 1;
        if (ours || undecided) {
            for (qsizetype i = 0; i < body.size(); ++i) {
                if (body[i] == '\x07') { end = i; break; }
                if (body[i] == '\x1b' && i + 1 < body.size()) { end = i; term = body[i + 1] == '\\' ? 2 : 0; break; }
            }
            if (end < 0) {
                if (all.size() - at > 64 * 1024 * 1024) return; // give up on absurd payloads
                m_tail = all.sliced(at).toByteArray();
                return;
            }
        }
        if (!ours) {
            vt(data + at, size_t(intro.size()));
            pos = at + intro.size();
            continue;
        }
        const QByteArray content = body.first(end).toByteArray();
        if (content.startsWith("File=")) {
            const qsizetype colon = content.indexOf(':');
            if (colon > 0) inlineImage(content.mid(5, colon - 5), content.mid(colon + 1));
        } else if (content.startsWith("MultipartFile=")) {
            m_itermArgs = content.mid(14);
            m_itermData.clear();
        } else if (content.startsWith("FilePart=")) {
            if (m_itermData.size() < 64 * 1024 * 1024) m_itermData += content.mid(9);
        } else {
            inlineImage(m_itermArgs, m_itermData);
            m_itermData.clear();
        }
        pos = at + intro.size() + end + term;
    }
}

void TerminalView::inlineImage(const QByteArray &args, const QByteArray &base64)
{
    QHash<QByteArray, QByteArray> a;
    for (const QByteArray &kv : args.split(';')) a.insert(kv.left(kv.indexOf('=')), kv.mid(kv.indexOf('=') + 1));
    if (a.value("inline") != "1") return; // a download request: ignored on purpose
    QImage img;
    if (!img.loadFromData(QByteArray::fromBase64(base64)) || img.width() > 10000 || img.height() > 10000) return;
    const double cw = m_font->cellWidth(), ch = m_font->cellHeight();
    auto want = [&](const QByteArray &v, double cell, double total) -> double {
        bool ok = false;
        if (v.endsWith("px")) return v.chopped(2).toDouble() * m_dpr;
        if (v.endsWith('%')) return v.chopped(1).toDouble() / 100 * total;
        const double n = v.toDouble(&ok);
        return ok ? n * cell : 0;
    };
    double w = want(a.value("width"), cw, m_cols * cw), h = want(a.value("height"), ch, m_rows * ch);
    const double ratio = double(img.height()) / img.width();
    if (!w && !h) w = img.width() * m_dpr;
    if (!w) w = h / ratio;
    if (!h) h = w * ratio;
    else if (a.value("preserveAspectRatio") != "0") { const double k = qMin(w, h / ratio); w = k; h = k * ratio; }
    if (w > m_cols * cw) { h *= m_cols * cw / w; w = m_cols * cw; }
    const int cols = qMax(1, int(std::ceil(w / cw))), rows = qMax(1, int(std::ceil(h / ch)));
    // No point in keeping more pixels than will be shown.
    if (img.width() > w * 2) img = img.scaledToWidth(int(w * 2), Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_RGBA8888);
    QByteArray raw;
    raw.reserve(qsizetype(img.width()) * img.height() * 4);
    for (int y = 0; y < img.height(); ++y) raw.append(reinterpret_cast<const char *>(img.constScanLine(y)), img.width() * 4);
    const QByteArray cmd = "\x1b_Ga=T,q=2,f=32,s=" + QByteArray::number(img.width()) + ",v=" + QByteArray::number(img.height())
        + ",c=" + QByteArray::number(cols) + ",r=" + QByteArray::number(rows) + ';' + raw.toBase64() + "\x1b\\";
    vt(cmd.constData(), size_t(cmd.size()));
}

// Where the code is that brings a program to the other screen: one of three numbers, maybe among others. half: where one has begun that the next piece may complete.
static qsizetype toOtherScreen(QByteArrayView all, qsizetype *half)
{
    if (half) {
        *half = -1;
        if (const qsizetype last = all.lastIndexOf('\x1b'); last >= 0 && all.size() - last < 40) {
            const QByteArrayView code = all.sliced(last);
            const bool begun = code.size() < 3 ? QByteArrayView("\x1b[?").startsWith(code) : code.startsWith("\x1b[?") && std::all_of(code.begin() + 3, code.end(), [](char c) { return (c >= '0' && c <= '9') || c == ';'; });
            if (begun) *half = last;
        }
    }
    for (qsizetype at = all.indexOf("\x1b[?"); at >= 0; at = all.indexOf("\x1b[?", at + 3)) {
        qsizetype end = at + 3;
        while (end < all.size() && ((all[end] >= '0' && all[end] <= '9') || all[end] == ';')) ++end;
        if (end >= all.size() || all[end] != 'h') continue;
        for (const QByteArray &n : all.sliced(at + 3, end - at - 3).toByteArray().split(';')) if (n == "1049" || n == "1047" || n == "47") return at;
    }
    return -1;
}

void TerminalView::vt(const char *data, size_t len)
{
    // While a full-screen program runs, the text behind it is out of reach. Save it before.
    if (auto *s = Session::instance(); s && s->on() && m_unsaved && !m_leaving) {
        const qsizetype at = toOtherScreen(QByteArrayView(data, qsizetype(len)));
        GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
        if (at >= 0) ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
        if (at >= 0 && screen == GHOSTTY_TERMINAL_SCREEN_PRIMARY) {
            m_leaving = true;
            if (at) vt(data, size_t(at));
            s->saveText(this);
            m_unsaved = true;
            vt(data + at, len - size_t(at));
            m_leaving = false;
            return;
        }
    }
    // A trigger that marks its line has to act while the cursor is still there: feed it line by line.
    if (!m_byLine && std::any_of(config()->triggers().cbegin(), config()->triggers().cend(), [](const Trigger &t) { return t.kind == "mark"; })) {
        m_byLine = true;
        for (size_t from = 0; from < len;) {
            const auto *nl = static_cast<const char *>(memchr(data + from, '\n', len - from));
            const size_t to = nl ? size_t(nl - data) : len;
            if (to > from) vt(data + from, to - from);
            if (nl) vt("\n", 1);
            from = to + (nl ? 1 : 0);
        }
        m_byLine = false;
        return;
    }
    const auto *p = reinterpret_cast<const uint8_t *>(data);
    if (m_log.isOpen()) writeLog(data, len); // a log is for when things go wrong
    if (!config()->triggers().isEmpty()) watchOutput(data, len);
    // Prompt marks have to be handled with the cursor exactly where the shell
    // put it, so only chunks that contain one are fed step by step.
    const QByteArrayView all(data, qsizetype(len));
    const qsizetype last = all.lastIndexOf('\x1b');
    const bool half = last < 0 ? m_halfCode && !all.contains('\x07') : last + 1 == all.size() || (all[last + 1] == ']' && all.indexOf('\x07', last) < 0);
    if (!all.contains("\x1b]133;") && !all.contains("\x1b]7717;end") && !m_halfCode && m_prompts.isEmpty()) {
        ghostty_terminal_vt_write(m_term, p, len);
    } else {
        while (len > 0) {
            auto stop = GHOSTTY_INIT_SIZED(GhosttyTerminalWriteStop);
            const GhosttyResult r = ghostty_terminal_vt_write_until(m_term, p, len, GHOSTTY_TERMINAL_BOUNDARY_OSC_END, &stop);
            if (r != GHOSTTY_SUCCESS) {
                // NO_VALUE: all of it was written and no boundary came up.
                if (r != GHOSTTY_NO_VALUE) ghostty_terminal_vt_write(m_term, p, len);
                break;
            }
            p += stop.consumed;
            len -= stop.consumed;
            if (std::exchange(m_outputEnds, false)) outputEnds();
            const auto prompts = std::exchange(m_prompts, {});
            for (const auto &e : prompts) afterPrompt(e);
        }
    }
    m_outputEnds = false;
    m_halfCode = half;
    checkSelection();
    const auto prompts = std::exchange(m_prompts, {});
    for (const auto &e : prompts) afterPrompt(e);
}

// Triggers see whole lines, without their escape codes.
void TerminalView::watchOutput(const char *data, size_t len)
{
    m_line.append(data, qsizetype(len));
    qsizetype from = 0;
    for (qsizetype nl; (nl = m_line.indexOf('\n', from)) >= 0; from = nl + 1) {
        if (nl - from > 4096) continue; // no message for a person is this long
        QString line;
        for (const Trigger &t : config()->triggers()) {
            if (t.kind.startsWith("highlight")) continue;
            if (line.isNull()) line = shownLine(m_line.mid(from, nl - from)).trimmed();
            if (line.isEmpty()) break;
            if (m_answered && (t.kind == "send" || t.kind == "password")) continue;
            if (const auto m = t.pattern.match(line); m.hasMatch() && !pull(t, m, line)) break;
        }
        m_answered = false;
    }
    m_line.remove(0, from);
    if (m_line.size() > 65536) m_line.clear();
    if (!m_line.isEmpty() && !m_answered) m_asking.start(150);
}

// Whoever waits for an answer does not end the line. When nothing more comes, look at what there is.
void TerminalView::answerQuestion()
{
    if (m_line.isEmpty() || m_line.size() > 4096 || m_answered) return;
    const QString line = shownLine(m_line).trimmed();
    for (const Trigger &t : config()->triggers()) {
        if (line.isEmpty() || (t.kind != "send" && t.kind != "password" && t.kind != "stop")) continue;
        const auto m = t.pattern.match(line);
        if (!m.hasMatch()) continue;
        if (t.kind == "stop") return;
        // The same answer went out a moment ago. This is another question, which has to wait its turn.
        if (const qint64 wait = m_pulled.value(t.kind + t.text) + kAnswerRest - QDateTime::currentMSecsSinceEpoch(); wait > 0) { m_asking.start(int(qMin(wait, kAnswerRest))); return; }
        m_answered = true;
        pull(t, m, line);
        return;
    }
}

// program: what is about to run here, as long as nobody can say what does
QString TerminalView::openLog(const QString &wanted, const QString &program)
{
    QString dir = wanted;
    if (dir.startsWith('~')) dir.replace(0, 1, QDir::homePath());
    QDir().mkpath(dir);
    static int count = 0; // several panes may start in the same second
    const QDateTime now = QDateTime::currentDateTime();
    QString name = config()->value("log-name").toString();
    for (const auto &[key, value] : std::initializer_list<std::pair<const char *, QString>>{{"{date}", now.toString("yyyyMMdd")}, {"{time}", now.toString("HHmmss")},
             {"{id}", QString::number(QCoreApplication::applicationPid()) + '-' + QString::number(++count)}, {"{folder}", folder()}, {"{process}", m_process.isEmpty() ? program : m_process},
             {"{title}", m_title.isEmpty() && m_process.isEmpty() && !program.isEmpty() ? program : title()}, {"{host}", m_sshHost.isEmpty() ? QSysInfo::machineHostName() : m_sshHost}}) name.replace(key, value);
    static const QRegularExpression odd("[/\\x00-\\x1f]");
    name = name.replace(odd, "-");
    while (name.startsWith('.')) name.remove(0, 1); // neither hidden nor somewhere else
    // A file name has room for 255 bytes, with the number and the ending. Many characters take more than one.
    for (QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme, name); QFile::encodeName(name).size() > 240;) {
        f.setPosition(name.size());
        name.truncate(qMax<qsizetype>(0, f.toPreviousBoundary()));
        f = QTextBoundaryFinder(QTextBoundaryFinder::Grapheme, name);
    }
    if (name.isEmpty()) name = "axeterm";
    closeLog();
    const QString format = config()->value("log-format").toString();
    if (format == "asciinema") { // a recording begins with its size and at zero, so each has its own file
        for (int i = 1; i < 10000 && !m_log.isOpen(); ++i) {
            m_log.setFileName(dir + '/' + name + (i > 1 ? '-' + QString::number(i) : QString()) + ".cast");
            if (!m_log.open(QIODevice::WriteOnly | QIODevice::NewOnly) && !m_log.exists()) break;
        }
    } else {
        m_log.setFileName(dir + '/' + name + ".log");
        m_log.open(QIODevice::WriteOnly | QIODevice::Append);
    }
    if (!m_log.isOpen()) { // nobody should find out only when the log is needed
        const QString why = tr("Could not record into %1: %2").arg(m_log.fileName(), m_log.errorString());
        QMetaObject::invokeMethod(this, [this, why] { emit said(why); }, Qt::QueuedConnection);
        return {};
    }
    m_logFormat = format; // as long as this file is open, whatever the configuration says later
    m_logLine.clear();
    m_logPart = false;
    m_logText.resetState();
    m_logClock.start();
    if (format == "asciinema") m_log.write(QJsonDocument(QJsonObject{{"version", 2}, {"width", m_cols}, {"height", m_rows}, {"timestamp", QDateTime::currentSecsSinceEpoch()}}).toJson(QJsonDocument::Compact) + '\n');
    m_log.setPermissions(QFile::ReadOwner | QFile::WriteOwner); // it may well contain secrets
    if (!logHolds()) return {};
    emit flagsChanged();
    if (auto *s = Session::instance()) s->touch();
    return m_log.fileName();
}

QString TerminalView::toggleLog()
{
    if (m_log.isOpen()) {
        closeLog();
        emit flagsChanged();
        if (auto *s = Session::instance()) s->touch();
        return {};
    }
    const QString dir = config()->value("log-directory").toString();
    return openLog(dir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/axeTerm logs" : dir);
}

QString TerminalView::saveOutput()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    QDir().mkpath(dir);
    QFile f(dir + "/axeTerm-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz") + ".txt");
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    f.write(screenText().toUtf8() + '\n');
    return f.fileName();
}

QVariantMap TerminalView::inspect() const
{
    auto num = [&](GhosttyTerminalData d, auto v) { ghostty_terminal_get(m_term, d, &v); return QVariant::fromValue(qulonglong(v)); };
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    QStringList modes;
    const std::pair<const char *, GhosttyMode> known[] = {{"bracketed paste", GHOSTTY_MODE_BRACKETED_PASTE}, {"focus events", GHOSTTY_MODE_FOCUS_EVENT},
        {"application cursor keys", GHOSTTY_MODE_CURSOR_KEYS}, {"alternate scroll", GHOSTTY_MODE_MOUSE_ALTERNATE_SCROLL}};
    for (const auto &k : known) if (mode(k.second)) modes << k.first;
    bool mouse = false;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, &mouse);
    if (mouse) modes << "mouse";
    return {{"grid", QString("%1 × %2").arg(m_cols).arg(m_rows)}, {"cell", QString("%1 × %2 px").arg(m_font->cellWidth()).arg(m_font->cellHeight())},
            {"cursor", QString("column %1, row %2").arg(num(GHOSTTY_TERMINAL_DATA_CURSOR_X, uint16_t(0)).toInt() + 1).arg(num(GHOSTTY_TERMINAL_DATA_CURSOR_Y, uint16_t(0)).toInt() + 1)},
            {"screen", screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE ? "alternate" : "primary"},
            {"scrollback", num(GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS, size_t(0)).toString() + " lines"}, {"modes", modes.isEmpty() ? "none" : modes.join(", ")},
            {"kitty keyboard", num(GHOSTTY_TERMINAL_DATA_KITTY_KEYBOARD_FLAGS, uint8_t(0)).toString()},
            {"process", QString("%1 (%2)").arg(m_process).arg(std::max(0, int(foreground())))}, {"folder", currentDirectory()}, {"title", m_title},
            {"marks", QString::number(m_marks.size())}, {"last key", m_lastKey}};
}

QString TerminalView::folder() const
{
    if (!m_sshHost.isEmpty()) return m_sshHost.section('@', -1) + (m_remoteDir.isEmpty() ? QString() : ':' + QFileInfo(m_remoteDir).fileName());
    if (m_cwd == QDir::homePath()) return QStringLiteral("~");
    const QString name = QFileInfo(m_cwd).fileName();
    return name.isEmpty() ? m_cwd : name;
}

// Notes and folds are in the same list.
TerminalView::Mark *TerminalView::lastPrompt()
{
    for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) if (!it->manual) return &*it;
    return nullptr;
}

// A program may clear the screen and print something else where prompts were. Those have no place any more; what the last
// one ran is still known.
void TerminalView::dropPlaces()
{
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    if (screen != GHOSTTY_TERMINAL_SCREEN_PRIMARY) return;
    uint32_t next = UINT32_MAX; // the row of the prompt after this one: after "clear" it is in the row where that was typed, or above
    for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
        if (!it->ref || (it->manual && it->fold.isEmpty())) continue; // one's own marks stay
        GhosttyPointCoordinate at{};
        if (ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_ACTIVE, &at) != GHOSTTY_SUCCESS) break; // above the screen, where nothing is cleared
        GhosttyGridRef r{};
        GhosttyRow row = 0;
        GhosttyCell cell = 0;
        uint32_t first = 0;
        GhosttyRowSemanticPrompt kind = GHOSTTY_ROW_SEMANTIC_NONE;
        if (ghostty_tracked_grid_ref_snapshot(it->ref, &r) != GHOSTTY_SUCCESS) continue;
        if (it->manual) { if (ghostty_grid_ref_cell(&r, &cell) == GHOSTTY_SUCCESS) ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &first); }
        else if (ghostty_grid_ref_row(&r, &row) == GHOSTTY_SUCCESS) ghostty_row_get(row, GHOSTTY_ROW_DATA_SEMANTIC_PROMPT, &kind);
        if (it->manual ? first == 0x25b8 : kind != GHOSTTY_ROW_SEMANTIC_NONE && at.y < next) { // see hide() for the first
            if (!it->manual) next = at.y;
            continue;
        }
        ghostty_tracked_grid_ref_free(std::exchange(it->ref, nullptr));
    }
}

void TerminalView::outputEnds()
{
    Mark *now = m_commandRunning ? lastPrompt() : nullptr;
    if (!now || now->end) return; // the first one is right: it comes before the shell and its hooks write anything
    GhosttyPoint pt{};
    pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
    uint16_t x = 0, y = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &x);
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_PENDING_WRAP, &now->whole);
    pt.value.coordinate = {x, y};
    if (ghostty_terminal_grid_ref_track(m_term, pt, &now->end) != GHOSTTY_SUCCESS) now->end = nullptr;
}

void TerminalView::afterPrompt(const GhosttyTerminalSemanticPrompt &p)
{
    const QByteArray command = m_promptCommands.isEmpty() ? QByteArray() : m_promptCommands.takeFirst();
    const bool was = m_commandRunning;
    switch (p.kind) {
    case GHOSTTY_SEMANTIC_PROMPT_PROMPT_START: {
        m_commandRunning = false;
        if (p.prompt_kind != GHOSTTY_SEMANTIC_PROMPT_PROMPT_PRIMARY) break;
        // A program that died may have left the mouse to itself. No shell asks for it.
        if (bool mouse = false; ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, &mouse) == GHOSTTY_SUCCESS && mouse) {
            insert("\x1b[?9l\x1b[?1000l\x1b[?1002l\x1b[?1003l"); // the mark may end with ESC \, of which only the first has been read
        }
        if (!m_later.isEmpty()) QTimer::singleShot(80, this, &TerminalView::typeLater);
        uint16_t y = 0;
        ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
        pt.value.coordinate = {0, y};
        if (const Mark *now = lastPrompt()) { // a redrawn prompt marks the same row again
            GhosttyPointCoordinate last{};
            if (now->exit < 0 && ghostty_tracked_grid_ref_point(now->ref, GHOSTTY_POINT_TAG_ACTIVE, &last) == GHOSTTY_SUCCESS
                && last.y == y)
                break;
        }
        Mark m{};
        if (ghostty_terminal_grid_ref_track(m_term, pt, &m.ref) == GHOSTTY_SUCCESS) m_marks.push_back(m);
        dropPlaces();
        while (m_marks.size() > 2000) {
            drop(m_marks.front());
            m_marks.pop_front();
        }
        break;
    }
    case GHOSTTY_SEMANTIC_PROMPT_OUTPUT_START: {
        const QByteArray ahead = std::exchange(m_longCommand, {});
        const QString said = QString::fromUtf8(command.isEmpty() ? ahead : command).trimmed();
        if (was && (said.isEmpty() || said == m_lastCommand)) break; // fish says it twice: by itself, and through our script
        m_commandRunning = true;
        m_lastCommand = said.isEmpty() ? typedCommand() : said;
        m_lastExit = -1;
        if (!m_lastCommand.isEmpty())
            QMetaObject::invokeMethod(this, [this, command = m_lastCommand] { emit commandStarted(command); }, Qt::QueuedConnection);
        m_commandTimer.start();
        m_ranBefore = 0;
        if (Mark *now = lastPrompt()) { now->at = QDateTime::currentMSecsSinceEpoch(); now->command = m_lastCommand; }
        break;
    }
    case GHOSTTY_SEMANTIC_PROMPT_COMMAND_END: {
        if (!was) break; // an empty line at the prompt
        outputEnds();
        m_commandRunning = false;
        const int code = p.has_exit_code ? p.exit_code : 0;
        const qint64 ran = m_ranBefore + m_commandTimer.elapsed();
        m_lastExit = code & 0xff;
        if (Mark *now = lastPrompt()) {
            now->exit = code & 0xff;
            now->ms = int(qMin<qint64>(ran, INT_MAX));
        }
        const int secs = int(ran / 1000);
        QMetaObject::invokeMethod(this, [this, code, secs, command = m_lastCommand] { emit commandFinished(code, secs, command); }, Qt::QueuedConnection);
        break;
    }
    default: break;
    }
    if (was != m_commandRunning) QMetaObject::invokeMethod(this, &TerminalView::runningChanged, Qt::QueuedConnection);
}

void TerminalView::childExited(int code)
{
    if (m_parked) { m_endedMeanwhile = code; return; } // the next one hears of it, too
    if (m_exited) return;
    if (auto *s = Session::instance()) s->letGo(m_id);
    // Its last words, all of them: readPty() stops early to leave room for drawing. Something it
    // started may go on printing, so there is an end to this as well.
    QElapsedTimer patience;
    patience.start();
    while (m_readable && m_readable->isEnabled() && patience.elapsed() < 1000 && readPty()) {}
    m_exited = true;
    if (m_readable) m_readable->setEnabled(false);
    if (m_writable) m_writable->setEnabled(false);
    // A shell that dies at once deserves an explanation, not a vanished window.
    if (code > 0 && m_age.elapsed() < 1500) {
        const QByteArray msg = "\r\n\x1b[0;2m[process exited with code " + QByteArray::number(code) + " - press any key to close]\x1b[0m";
        vt(msg.constData(), size_t(msg.size()));
        m_waitKey = true;
        damage();
        return;
    }
    if (m_hold || config()->value("wait-after-command").toBool() || config()->value("after-exit").toString() == "keep") {
        const QByteArray msg = "\r\n\x1b[0;2m[finished" + (code < 0 ? QByteArray() : " with code " + QByteArray::number(code)) + " - press any key to close]\x1b[0m";
        vt(msg.constData(), size_t(msg.size()));
        m_waitKey = true;
        damage();
        return;
    }
    if (config()->value("after-exit").toString() == "restart" && m_age.elapsed() > 1500) { restart(); return; }
    // Unknown, and nobody has just typed "exit": then the system ended it, as when it shuts down.
    if (code < 0) code = m_lastInput.isValid() && m_lastInput.elapsed() < 3000 ? 0 : 143;
    emit finished(code);
}

void TerminalView::writePty(const QByteArray &b)
{
    if (!m_tmuxPane.isEmpty()) { if (m_tmux) m_tmux->type(m_tmuxPane, b); return; }
    if (m_exited || b.isEmpty()) return;
    m_out += b;
    if (m_pty) flushPty();
}

bool TerminalView::writeUser(const QByteArray &b)
{
    if (m_readOnly || m_gate) { emit inputBlocked(); return false; } // tmux would take it for a command
    if (ended()) return false;
    if (b.isEmpty()) return true;
    if (!m_line.isEmpty()) { m_answered = true; m_asking.stop(); } // by hand
    m_unechoed = true;
    writePty(b);
    if (m_idle.isActive()) m_idle.start();
    return true;
}

void TerminalView::flushPty()
{
    while (!m_out.isEmpty()) {
        const ssize_t n = m_pty->write(m_out.constData(), size_t(m_out.size()));
        if (n < 0) m_out.clear();
        if (n <= 0) break;
        m_out.remove(0, n);
    }
    if (m_writable) m_writable->setEnabled(!m_out.isEmpty());
}

bool TerminalView::mode(GhosttyMode m) const
{
    GhosttyTerminalModeConfig c{m, false};
    return ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_MODE, &c) == GHOSTTY_SUCCESS && c.value;
}

void TerminalView::updateMeta()
{
    if (const bool now = config()->value("offer-passwords").toBool() && asksForSecret(); now != m_secret) { m_secret = now; if (now) emit secretWanted(); }
    m_metaDirty = false;
    GhosttyString s{};
    const QString oldTitle = title();
    if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_TITLE, &s) == GHOSTTY_SUCCESS) m_title = QString::fromUtf8(bytes(s)).trimmed();
    if (m_pty || m_first > 0)
        if (const QString p = inFront(); p != m_process && (m_pty || !p.isEmpty())) {
            m_process = p;
            emit processChanged();
        }
    if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_PWD, &s) == GHOSTTY_SUCCESS && s.len) {
        const QString raw = QString::fromUtf8(bytes(s));
        // Our scripts for bash and zsh say it as it is, "file://" is an address, in which signs have a meaning
        static const QString plain = "kitty-shell-cwd://";
        const qsizetype slash = raw.startsWith(plain) ? raw.indexOf('/', plain.size()) : -1;
        QUrl url(slash < 0 ? raw : QString());
        if (slash >= 0) { url.setScheme("file"); url.setHost(raw.mid(plain.size(), slash - plain.size())); url.setPath(raw.mid(slash), QUrl::DecodedMode); }
        const auto folder = [](QString s) { while (s.size() > 1 && s.endsWith('/')) s.chop(1); return s; }; // some say "/usr/"
        QString dir = raw.startsWith('/') ? folder(raw) : QString();
        const QString host = url.host();
        if (!m_sshHost.isEmpty()) { // whatever the server is called: it is not this computer
            const QString there = url.scheme().isEmpty() ? dir : folder(url.path(QUrl::FullyDecoded));
            dir.clear();
            if (m_pwdFresh && !there.isEmpty() && there != m_remoteDir) { m_remoteDir = there; emit cwdChanged(); }
        } else if (!url.scheme().isEmpty() && (host.isEmpty() || host == "localhost" || host.compare(QSysInfo::machineHostName(), Qt::CaseInsensitive) == 0))
            dir = folder(url.path(QUrl::FullyDecoded));
        if (!dir.isEmpty() && dir != m_cwd) {
            m_cwd = dir;
            emit cwdChanged();
        }
    }
    watchAgent();
    if (title() != oldTitle) emit titleChanged();
}

// ---- servers -----------------------------------------------------------------------

void TerminalView::setSsh(const QString &host, const QStringList &args)
{
    if (host == m_sshHost && args == m_sshArgs) return;
    m_sshHost = host;
    m_sshArgs = args;
    m_remoteDir.clear();
    m_pwdFresh = false; // the last folder known is still one of the other side
    emit sshChanged();
    emit cwdChanged();
}

QString TerminalView::sshCommand() const
{
    if (m_sshHost.isEmpty()) return {};
    QStringList l{QCoreApplication::applicationDirPath() + "/axectl", "ssh"};
    if (!m_remoteDir.isEmpty()) l << "--axe-dir" << m_remoteDir;
    l << m_sshArgs;
    return Platform::joinWords(l);
}

// What scp needs to go the way our ssh went.
QStringList TerminalView::scpOptions() const
{
    // scp spells two of ssh's options differently, and cannot ask for a password here.
    QStringList args{"-r", "-o", "BatchMode=yes"};
    const QString run = qEnvironmentVariable("XDG_RUNTIME_DIR");
    // As in axectl: a longer path than the system allows for sockets, and nothing works.
    if (!run.isEmpty() && size_t(run.toUtf8().size()) + 13 + 40 + 17 < sizeof(sockaddr_un::sun_path)) args << "-o" << "ControlPath=" + run + "/axeterm-ssh-%C";
    for (qsizetype i = 0; i + 1 < m_sshArgs.size(); ++i) {
        const QString a = m_sshArgs[i];
        if (a.size() < 2 || !QStringLiteral("FiJlop").contains(a[1]) || !a.startsWith('-')) continue;
        const QString value = a.size() > 2 ? a.mid(2) : m_sshArgs[++i];
        if (a[1] == 'l') args << "-o" << "User=" + value;
        else if (a[1] == 'p') args << "-o" << "Port=" + value;
        else args << a.left(2) << value;
    }
    return args << "--";
}

void TerminalView::copyFiles(const QStringList &args, const QString &before, const QString &after, const QString &failed)
{
    auto *p = new QProcess(this);
    p->setProcessChannelMode(QProcess::MergedChannels);
    p->setStandardInputFile(QProcess::nullDevice());
    emit said(before);
    connect(p, &QProcess::finished, this, [this, p, after, failed](int code) {
        emit said(code == 0 ? after : failed + QString::fromUtf8(p->readAll()).simplified().right(160));
        p->deleteLater();
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) { emit said(tr("scp is not installed")); p->deleteLater(); } });
    p->start("scp", args);
}

void TerminalView::upload(const QStringList &files)
{
    if (m_sshHost.isEmpty() || files.isEmpty()) return;
    const QString what = files.size() == 1 ? QFileInfo(files[0]).fileName() : tr("%1 files").arg(files.size());
    copyFiles(scpOptions() << files << m_sshHost + ':' + (m_remoteDir.isEmpty() ? QString() : m_remoteDir + '/'),
              tr("Uploading %1").arg(what), tr("Uploaded %1 to %2").arg(what, m_sshHost), tr("The upload failed: "));
}

void TerminalView::download(const QString &file, const QString &to)
{
    if (m_sshHost.isEmpty() || file.trimmed().isEmpty()) return;
    const QString from = file.startsWith('/') || file.startsWith('~') || m_remoteDir.isEmpty() ? file : m_remoteDir + '/' + file;
    const QString folder = to.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) : to, what = QFileInfo(from).fileName();
    QDir().mkpath(folder);
    if (QFileInfo::exists(folder + '/' + what)) { emit said(tr("%1 is in %2 already").arg(what, folder)); return; } // nothing gets overwritten
    copyFiles(scpOptions() << m_sshHost + ':' + from << folder + '/', tr("Downloading %1").arg(what), tr("Downloaded %1").arg(what), tr("The download failed: "));
}

// ---- agents ------------------------------------------------------------------------

QHash<QString, TerminalView *> &TerminalView::panes()
{
    static QHash<QString, TerminalView *> all;
    return all;
}

void TerminalView::changeAgent(const Agent &to)
{
    const QVariantMap before = m_agent.map();
    const QString was = m_agent.state;
    m_agent = to;
    if (m_agent.map() == before) return;
    if (m_agent.name.isEmpty()) m_agentSigns = false;
    emit agentChanged();
    if (auto *s = Session::instance()) s->touch();
    if (m_agent.state != was) emit agentTurned(was, m_agent.state);
}

void TerminalView::agentHook(const QString &name, const QJsonObject &event)
{
    Agent a = m_agent;
    if (a.name.isEmpty()) a.name = name.left(30);
    a.hook(event);
    if (m_agent.reported) { // what it says itself counts; the hooks add what it is about
        if (a.name.isEmpty()) return; // it will clear its reports, too
        a.reported = true;
        a.state = m_agent.state;
        a.since = m_agent.since;
        a.unseen = m_agent.unseen;
        a.helpers = m_agent.helpers;
        if (a.state == "waiting") a.message = m_agent.message;
    }
    changeAgent(a);
}

void TerminalView::agentStatus(const QString &name, const QString &state, const QString &text, const QString &task)
{
    if (state == "none") { changeAgent(Agent()); return; }
    Agent a = m_agent;
    if (a.name.isEmpty()) a.name = name;
    a.hooked = true;
    (state == "working" || state == "idle" ? a.detail : a.message) = text.simplified();
    if (!task.isEmpty()) a.given = task.simplified();
    a.to(state);
    changeAgent(a);
}

// The program status protocol: one record for each id, "a/b" below "a". A report replaces its record.
void TerminalView::programStatus(const QString &id, const Report &r)
{
    // Somebody else may ask while the first question is still open. That is news as well.
    const bool asked = m_agent.reported && m_agent.state == "waiting" && r.state == "waiting"
        && std::none_of(m_reports.cbegin(), m_reports.cend(), [&](const auto &e) { return e.first == id && e.second.state == "waiting" && e.second.kind == r.kind && e.second.message == r.message; });
    if (r.state.isEmpty()) m_reports.removeIf([&](const auto &e) { return id.isEmpty() || e.first == id || e.first.startsWith(id + '/'); });
    else {
        m_reports.removeIf([&](const auto &e) { return e.first == id; });
        m_reports.append({id, r});
        if (m_reports.size() > 256) m_reports.removeFirst();
    }
    showReports();
    if (asked && m_agent.state == "waiting") {
        m_agent.unseen = true;
        m_agent.since = QDateTime::currentMSecsSinceEpoch();
        emit agentChanged();
        emit agentTurned("waiting", "waiting");
    }
}

void TerminalView::showReports()
{
    if (m_reports.isEmpty()) {
        if (m_agent.reported) changeAgent(Agent());
        return;
    }
    // The most urgent speaks for all, and of those the latest.
    static const QStringList urgency = {"idle", "done", "working", "failed", "waiting"};
    const std::pair<QString, Report> *top = nullptr;
    int helpers = 0;
    for (const auto &e : std::as_const(m_reports)) {
        if (!top || urgency.indexOf(e.second.state) >= urgency.indexOf(top->second.state)) top = &e;
        if (!e.first.isEmpty() && e.second.state == "working") ++helpers;
    }
    QString app; // its own, or that of the nearest one above
    for (QString id = top->first; app.isEmpty(); id = id.contains('/') ? id.section('/', 0, -2) : QString()) {
        for (const auto &e : std::as_const(m_reports)) if (e.first == id) app = e.second.app;
        if (id.isEmpty()) break;
    }
    m_agentQuiet.stop(); // no more guessing
    const Report &r = top->second;
    Agent a = m_agent;
    a.reported = true;
    if (!app.isEmpty()) a.name = app == "claude-code" ? QStringLiteral("claude") : app;
    if (a.name.isEmpty()) a.name = m_process.isEmpty() ? QStringLiteral("program") : m_process.section('/', -1);
    if (a.name != "claude") a.title = r.title; // only what is reported now, not what once was
    if (!a.hooked) { a.message.clear(); a.detail.clear(); }
    if (!Agent::generic(m_title) && Agent::fromTitle(m_title, nullptr).isEmpty() && a.name == "claude") a.title = m_title.left(80);
    a.helpers = helpers;
    QString text = r.message;
    if (r.progress >= 0) text = (text.isEmpty() ? QString() : text + ' ') + QString::number(r.progress) + '%';
    if (r.state == "waiting") {
        a.message = !text.isEmpty() ? text : r.kind == "auth" ? tr("needs you to log in") : r.kind == "question" ? tr("has a question") : tr("needs your permission");
    } else if (r.state == "working") {
        if (!text.isEmpty() || !a.hooked) a.detail = text;
    } else if (!text.isEmpty() || !a.hooked) a.message = text;
    a.to(r.state);
    changeAgent(a);
}

// The shell is back: nothing works or waits any more. What ended well or badly stays until somebody saw it.
bool TerminalView::settleReports()
{
    m_reports.removeIf([](const auto &e) { return e.second.state != "done" && e.second.state != "failed"; });
    if (!m_agent.unseen) m_reports.clear();
    return !m_reports.isEmpty();
}

void TerminalView::agentSeen()
{
    if (!m_agent.unseen) return;
    m_agent.unseen = false;
    emit agentChanged();
}

// For agents that do not report: who is it, and does it seem busy?
void TerminalView::watchAgent()
{
    Agent a = m_agent;
    const QString known = m_process.section('/', -1);
    const bool agent = !known.isEmpty() && config()->value("ai-agents").toString().split(' ', Qt::SkipEmptyParts).contains(known);
    if (a.name.isEmpty()) {
        if (!agent) return;
        a.name = known;
        m_agentAge.start();
        m_agentAsked = false;
        a.to("idle");
        a.unseen = false;
    } else if (!agent && !m_direct && shellJob().isEmpty()) { // back at the shell, however it ended
        if (settleReports()) showReports();
        else changeAgent(Agent());
        return;
    }
    if (a.reported) { // nothing to guess; only the name of the task is in the title
        if (a.name == "claude" && !Agent::generic(m_title) && Agent::fromTitle(m_title, nullptr).isEmpty()) a.title = m_title.left(80);
        changeAgent(a);
        return;
    }
    QString rest;
    const bool codex = a.name == "codex" && !m_title.isEmpty();
    QString sign = codex ? Agent::fromCodexTitle(m_title, &rest) : Agent::fromTitle(m_title, &rest);
    // One that showed a sign while it worked and shows none now is done.
    if (sign.isEmpty() && m_agentSigns) sign = "idle";
    else if (!sign.isEmpty()) {
        m_agentSigns = true;
        if (!Agent::generic(rest)) a.title = rest.left(80);
    }
    if (!a.hooked) {
        if (!sign.isEmpty()) {
            // Starting up looks like work, too, but nobody has asked for anything yet.
            if (m_agentAge.isValid() && m_lastInput.isValid() && m_lastInput.elapsed() < m_agentAge.elapsed()) m_agentAsked = true;
            const bool real = !codex || m_agentAsked || !rest.isEmpty();
            if (sign == "waiting") { if (a.state != "waiting") a.message = tr("needs your permission"); a.to("waiting"); }
            else if (sign == "working") { if (real) a.to("working"); }
            else if (a.state == "working") a.to("done");
            else if (a.state == "waiting") a.to("idle"); // answered with no
        } else if (!m_lastInput.isValid() || m_lastInput.elapsed() > 1000) { // not just an echo
            if (!m_agentOutput.isValid() || m_agentOutput.elapsed() > 1500) m_agentBurst.start();
            m_agentOutput.start();
            if (m_agentBurst.elapsed() > 1500) a.to("working");
            m_agentQuiet.start();
        }
    }
    changeAgent(a);
}

QVariantMap TerminalView::lastRun(bool withOutput) const
{
    QVariantMap m{{"command", m_lastCommand}, {"exit_code", m_lastExit}, {"running", m_commandRunning}};
    if (!withOutput) return m;
    GhosttySelection s{};
    m["output"] = lastOutput(s) ? selectionText(&s) : QString();
    return m;
}

// All of the character in a cell: an accent or a joined emoji is more than one code point.
QString TerminalView::cluster(const GhosttyGridRef &r)
{
    QVarLengthArray<uint32_t, 16> u(16);
    size_t n = 0;
    GhosttyResult ok = ghostty_grid_ref_graphemes(&r, u.data(), size_t(u.size()), &n);
    if (ok == GHOSTTY_OUT_OF_SPACE) { u.resize(qsizetype(n)); ok = ghostty_grid_ref_graphemes(&r, u.data(), size_t(u.size()), &n); }
    return ok == GHOSTTY_SUCCESS ? QString::fromUcs4(reinterpret_cast<const char32_t *>(u.constData()), qsizetype(n)) : QString();
}

// What was typed at the prompt that is just being left. The cells know.
QString TerminalView::typedCommand(bool toCursor) const
{
    const Mark *now = const_cast<TerminalView *>(this)->lastPrompt();
    if (!now) return {};
    // A long one may have begun above what is in view.
    GhosttyPointCoordinate from{}, last{};
    GhosttyPoint cursor{};
    GhosttyGridRef below{};
    cursor.tag = GHOSTTY_POINT_TAG_ACTIVE;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &cursor.value.coordinate.y);
    if (ghostty_tracked_grid_ref_point(now->ref, GHOSTTY_POINT_TAG_SCREEN, &from) != GHOSTTY_SUCCESS || ghostty_terminal_grid_ref(m_term, cursor, &below) != GHOSTTY_SUCCESS
        || ghostty_terminal_point_from_grid_ref(m_term, &below, GHOSTTY_POINT_TAG_SCREEN, &last) != GHOSTTY_SUCCESS) return {};
    const uint32_t to = last.y;
    QString out;
    bool wraps = false;
    for (uint32_t y = from.y; y <= to; ++y) {
        QString line;
        qsizetype kept = 0; // without the cells at its end that nobody wrote to
        const bool goesOn = std::exchange(wraps, false);
        bool wrapped = false;
        uint16_t end = uint16_t(m_cols);
        if (toCursor && y == to) ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &end);
        for (int x = 0; x < end; ++x) {
            GhosttyPoint pt{};
            pt.tag = GHOSTTY_POINT_TAG_SCREEN;
            pt.value.coordinate = {uint16_t(x), y};
            GhosttyGridRef r{};
            GhosttyCell c = 0;
            if (ghostty_terminal_grid_ref(m_term, pt, &r) != GHOSTTY_SUCCESS || ghostty_grid_ref_cell(&r, &c) != GHOSTTY_SUCCESS) continue;
            if (!x) {
                GhosttyRow row = 0;
                if (ghostty_grid_ref_row(&r, &row) == GHOSTTY_SUCCESS) ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &wrapped);
                wraps = wrapped;
            }
            GhosttyCellSemanticContent kind = GHOSTTY_CELL_SEMANTIC_OUTPUT;
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            uint32_t cp = 0;
            ghostty_cell_get(c, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &kind);
            ghostty_cell_get(c, GHOSTTY_CELL_DATA_WIDE, &wide);
            ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
            // A shell may leave the last cell of a full line untouched where a space belongs.
            const bool gap = (goesOn || (wrapped && !line.isEmpty())) && cp <= 0x20;
            if ((kind != GHOSTTY_CELL_SEMANTIC_INPUT && !gap) || wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) continue;
            line += cp >= 0x20 ? cluster(r) : QStringLiteral(" ");
            if (cp >= 0x20) kept = line.size();
        }
        if (toCursor) out += wrapped || y == to || (out.isEmpty() && line.isEmpty()) ? line : line.first(kept) + '\n'; // the prompt may have lines of its own above
        else out += wrapped ? line : line.first(kept) + '\n'; // spaces at the ends of lines may stand between quotes
    }
    return toCursor ? out : out.trimmed();
}

QString TerminalView::title() const
{
    if (!m_title.isEmpty() && !barred("title")) {
        QString rest;
        if (m_agent.name == "codex" && !m_title.isEmpty()) { Agent::fromCodexTitle(m_title, &rest); return rest.isEmpty() ? QStringLiteral("codex") : rest; }
        return m_agent.name.isEmpty() || Agent::fromTitle(m_title, &rest).isEmpty() ? m_title : rest;
    }
    if (!m_process.isEmpty()) return m_process;
    return QStringLiteral("shell");
}

QString TerminalView::shellJob() const
{
    if (m_exited) return {};
    if (const pid_t main = mainPid(); main > 0) {
        const pid_t fg = foreground();
        return fg <= 0 || fg == main || fg == m_first ? QString() : QString::fromStdString(Pty::jobName(fg));
    }
    return Platform::isShell(m_process) ? QString() : m_process; // of a tmux on another computer only the name is known
}

void TerminalView::openGate()
{
    m_gate = new Tmux(this);
    // It may end without a word, and then nothing comes that would let the shell have this pane again.
    connect(m_gate, &Tmux::finished, this, [this, gate = m_gate] { if (m_gate == gate) { m_gate = nullptr; gate->deleteLater(); } }, Qt::QueuedConnection);
    emit tmuxStarted(m_gate); // whoever shows the windows listens from the start
}

static QStringList lineOf(pid_t pid)
{
    QStringList l;
    for (const std::string &a : Pty::commandLine(pid)) l << QString::fromLocal8Bit(a);
    return l;
}

bool TerminalView::leadsToTmux() const
{
    const QStringList line = lineOf(foreground());
    if (QFileInfo(line.value(0)).fileName().startsWith("tmux"))
        return std::any_of(line.begin() + 1, line.end(), [](const QString &a) { return a.startsWith('-') && a.contains("CC"); });
    return m_before.gate && (m_direct || !shellJob().isEmpty()); // behind ssh, or a script of yours
}

pid_t TerminalView::mainPid() const { return m_pty ? m_pty->pid() : Pty::inside(m_first); }
pid_t TerminalView::foreground() const { return m_pty ? m_pty->foregroundPid() : Pty::foregroundOf(m_first); }

// Its name. What tmux put around a program is not what one sees.
QString TerminalView::inFront() const
{
    const pid_t fg = foreground();
    return QString::fromStdString(!m_pty && fg == m_first ? Pty::processName(mainPid()) : Pty::jobName(fg));
}

QString TerminalView::busyProcess() const
{
    const QString job = shellJob();
    if (!job.isEmpty() || m_exited) return job;
    // Without a shell at its prompt the program itself is what would be lost.
    if (m_pty ? !m_direct : m_first <= 0 || Platform::isPrompt(lineOf(mainPid()))) return {};
    const QString name = QString::fromStdString(Pty::processName(mainPid()));
    return name.isEmpty() ? QFileInfo(Platform::splitWords(m_command).value(0)).fileName() : name;
}

void TerminalView::setShellJobs(const QString &numbers)
{
    m_shellJobs.clear();
    for (const QString &n : numbers.split(',')) if (const int pid = n.toInt(); pid > 1 && m_shellJobs.size() < 200) m_shellJobs << pid;
}

QStringList TerminalView::unfinished() const
{
    QStringList l;
    if (const QString front = busyProcess(); !front.isEmpty()) l << front;
    if (m_exited || (m_pty ? m_direct : m_first <= 0 || !Platform::isPrompt(lineOf(mainPid())))) return l;
    // Some prompts keep helpers in the background, and only the shell knows which is which. Nobody suspends a helper.
    for (const Pty::Job &j : Pty::jobsOf(mainPid()))
        if (j.stopped || m_shellJobs.contains(j.group)) l << QString::fromStdString(j.name) + (j.stopped ? tr(" (suspended)") : tr(" (in the background)"));
    return l;
}

void TerminalView::tmuxSays(const Tmux::Said &what)
{
    const QString was = title();
    m_first = what.first;
    m_tty = what.tty;
    QString program = inFront(); // as everywhere, if it is here: a script has its own name
    if (program.isEmpty()) program = what.program;
    if (program != m_process) { m_process = program; emit processChanged(); }
    std::string dir = Pty::processCwd(mainPid());
    if (dir.empty()) dir = what.folder.toStdString();
    const GhosttyString s{reinterpret_cast<const uint8_t *>(dir.data()), dir.size()};
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_PWD, &s);
    updateMeta();
    if (title() != was) emit titleChanged();
}

QString TerminalView::currentDirectory() const
{
    // The process knows best; the escape code covers everything else.
    if (!m_exited) {
        const QString d = QString::fromStdString(Pty::processCwd(mainPid()));
        if (!d.isEmpty()) return d;
    }
    return m_cwd;
}

bool TerminalView::sendBytes(const QByteArray &b) { return writeUser(b); }

void TerminalView::sendEscaped(const QString &text)
{
    QByteArray in = text.toUtf8(), out;
    for (qsizetype i = 0; i < in.size(); ++i) {
        if (in[i] != '\\' || i + 1 >= in.size()) { out += in[i]; continue; }
        const char c = in[++i];
        if (c == 'n') out += '\n';
        else if (c == 'r') out += '\r';
        else if (c == 't') out += '\t';
        else if (c == 'e') out += '\x1b';
        else if (c == 'x' && i + 2 < in.size()) { out += char(in.mid(i + 1, 2).toInt(nullptr, 16)); i += 2; }
        else out += c;
    }
    if (writeUser(out)) emit typed(out);
}

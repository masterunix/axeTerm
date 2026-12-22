// itCRT - the shell side of a pane: process, escape codes, prompts. GPL-3.0-or-later.
#include "terminalview.h"
#include "platform.h"
#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QUrl>
#include <cmath>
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
        self(u)->writePty(QByteArray(reinterpret_cast<const char *>(d), qsizetype(n)));
    });
    set(GHOSTTY_TERMINAL_OPT_BELL, +[](GhosttyTerminal, void *u) {
        QMetaObject::invokeMethod(self(u), &TerminalView::bell, Qt::QueuedConnection);
    });
    set(GHOSTTY_TERMINAL_OPT_TITLE_CHANGED, +[](GhosttyTerminal, void *u) { self(u)->m_metaDirty = true; });
    set(GHOSTTY_TERMINAL_OPT_PWD_CHANGED, +[](GhosttyTerminal, void *u) { self(u)->m_metaDirty = true; });
    set(GHOSTTY_TERMINAL_OPT_XTVERSION, +[](GhosttyTerminal, void *) -> GhosttyString {
        static const char v[] = "itCRT " ITCRT_VERSION;
        return {reinterpret_cast<const uint8_t *>(v), sizeof v - 1};
    });
    set(GHOSTTY_TERMINAL_OPT_SIZE, +[](GhosttyTerminal, void *u, GhosttySizeReportSize *s) {
        auto *t = self(u);
        s->rows = uint16_t(t->m_rows);
        s->columns = uint16_t(t->m_cols);
        s->cell_width = uint32_t(t->m_font->cellWidth());
        s->cell_height = uint32_t(t->m_font->cellHeight());
        return true;
    });
    set(GHOSTTY_TERMINAL_OPT_COLOR_SCHEME, +[](GhosttyTerminal, void *, GhosttyColorScheme *s) {
        *s = Config::instance()->dark() ? GHOSTTY_COLOR_SCHEME_DARK : GHOSTTY_COLOR_SCHEME_LIGHT;
        return true;
    });
    set(GHOSTTY_TERMINAL_OPT_RENDER_HOLD, +[](GhosttyTerminal, void *u, bool held) {
        self(u)->m_held = held;
        if (held) self(u)->m_holdTimer.start();
    });
    set(GHOSTTY_TERMINAL_OPT_SEMANTIC_PROMPT, +[](GhosttyTerminal, void *u, const GhosttyTerminalSemanticPrompt *p) {
        GhosttyTerminalSemanticPrompt copy = *p;
        copy.command = copy.error = {}; // borrowed memory, and not needed later
        self(u)->m_prompts.append(copy);
    });
    set(GHOSTTY_TERMINAL_OPT_DESKTOP_NOTIFICATION, +[](GhosttyTerminal, void *u, const GhosttyTerminalDesktopNotification *n) {
        const QString title = QString::fromUtf8(bytes(n->title)), body = QString::fromUtf8(bytes(n->body));
        QMetaObject::invokeMethod(self(u), [t = self(u), title, body] { emit t->notification(title, body); }, Qt::QueuedConnection);
    });
    set(GHOSTTY_TERMINAL_OPT_PROGRESS_REPORT, +[](GhosttyTerminal, void *u, const GhosttyTerminalProgressReport *r) {
        auto *t = self(u);
        t->m_progressError = r->state == GHOSTTY_TERMINAL_PROGRESS_STATE_ERROR;
        t->m_progress = r->state == GHOSTTY_TERMINAL_PROGRESS_STATE_REMOVE ? -1
            : r->state == GHOSTTY_TERMINAL_PROGRESS_STATE_INDETERMINATE    ? 101
                                                                           : qBound(0, int(r->progress), 100);
        QMetaObject::invokeMethod(t, &TerminalView::progressChanged, Qt::QueuedConnection);
    });
    set(GHOSTTY_TERMINAL_OPT_CLIPBOARD_WRITE, +[](GhosttyTerminal, void *, const GhosttyClipboardWrite *w) {
        auto reply = GHOSTTY_INIT_SIZED(GhosttyClipboardWriteReply);
        reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_DENIED;
        if (Config::instance()->value("clipboard-write").toBool()) {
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

void TerminalView::start()
{
    auto *cfg = Config::instance();
    QString command = m_command.isEmpty() ? cfg->value("command").toString() : m_command;
    const bool custom = !command.isEmpty();
    QStringList args = custom ? QProcess::splitCommand(command) : QStringList{Platform::loginShell()};
    PtyOptions o;
    o.program = findProgram(args.value(0)).toStdString();
    if (o.program.empty()) o.program = args.value(0).toStdString();

    QHash<QString, QString> env;
    for (const QString &e : QProcess::systemEnvironment()) env.insert(e.section('=', 0, 0), e.section('=', 1));
    for (const char *k : {"COLUMNS", "LINES", "TERMCAP", "VTE_VERSION", "WINDOWID", "KITTY_WINDOW_ID", "KITTY_PID",
                          "GHOSTTY_BIN_DIR", "GHOSTTY_SURFACE_ID", "ITERM_SESSION_ID", "TMUX", "TMUX_PANE", "STY",
                          "ALACRITTY_WINDOW_ID", "WEZTERM_PANE", "QT_QPA_PLATFORM_ITCRT"})
        env.remove(k);
    env["TERM"] = "xterm-256color"; // known to every host you may ssh into
    env["COLORTERM"] = "truecolor";
    env["TERM_PROGRAM"] = "itCRT";
    env["TERM_PROGRAM_VERSION"] = ITCRT_VERSION;
    for (const QString &e : cfg->list("env")) env.insert(e.section('=', 0, 0).trimmed(), e.section('=', 1).trimmed());

    const QString shell = QFileInfo(args.value(0)).fileName();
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
    o.cols = m_cols;
    o.rows = m_rows;
    o.widthPx = m_cols * m_font->cellWidth();
    o.heightPx = m_rows * m_font->cellHeight();

    std::string error;
    QPointer<TerminalView> guard(this);
    m_pty = Pty::spawn(o, [guard](int code) {
        // On a helper thread: hop over, and let the pointer be checked there.
        QMetaObject::invokeMethod(qApp, [guard, code] { if (guard) guard->childExited(code); }, Qt::QueuedConnection);
    }, error);
    m_age.start();
    if (!m_pty) {
        const std::string msg = "\x1b[31m" + error + "\x1b[0m\r\n";
        vt(msg.data(), msg.size());
        m_waitKey = m_exited = true;
        return;
    }
    m_readable = new QSocketNotifier(m_pty->fd(), QSocketNotifier::Read, this);
    connect(m_readable, &QSocketNotifier::activated, this, &TerminalView::readPty);
    m_writable = new QSocketNotifier(m_pty->fd(), QSocketNotifier::Write, this);
    m_writable->setEnabled(false);
    connect(m_writable, &QSocketNotifier::activated, this, &TerminalView::flushPty);
    if (!m_out.isEmpty()) m_writable->setEnabled(true);
}

void TerminalView::readPty()
{
    if (!m_pty) return;
    static thread_local char buf[1 << 16];
    QElapsedTimer budget; // leave room for drawing while a command floods us
    budget.start();
    do {
        const ssize_t n = m_pty->read(buf, sizeof buf);
        if (n < 0) break;
        if (n == 0) { m_readable->setEnabled(false); break; }
        feed(buf, size_t(n));
    } while (budget.nsecsElapsed() < 6'000'000);
    if (m_metaDirty) updateMeta();
    if (!m_metaTimer.isActive()) m_metaTimer.start();
    damage();
}

// iTerm2 inline images (OSC 1337) are the one protocol the core leaves out.
// They are lifted out of the stream here and handed over as Kitty images.
void TerminalView::feed(const char *data, size_t len)
{
    static const QByteArray intro = "\x1b]1337;";
    QByteArray joined;
    if (!m_tail.isEmpty()) {
        joined = m_tail + QByteArray(data, qsizetype(len));
        m_tail.clear();
        data = joined.constData();
        len = size_t(joined.size());
    }
    const QByteArrayView all(data, qsizetype(len));
    qsizetype pos = 0;
    while (pos < all.size()) {
        const qsizetype at = all.indexOf(intro, pos);
        if (at < 0) {
            // An introducer may be split across two reads.
            qsizetype keep = 0;
            for (qsizetype k = qMin(intro.size() - 1, all.size() - pos); k > 0 && !keep; --k)
                if (intro.startsWith(all.last(k))) keep = k;
            vt(data + pos, size_t(all.size() - pos - keep));
            m_tail = all.last(keep).toByteArray();
            return;
        }
        if (at > pos) vt(data + pos, size_t(at - pos));
        const QByteArrayView body = all.sliced(at + intro.size());
        const bool ours = body.startsWith("File=") || body.startsWith("MultipartFile=") || body.startsWith("FilePart=")
            || body.startsWith("FileEnd");
        const bool undecided = body.size() < 14 && (QByteArrayView("File=").startsWith(body.first(qMin<qsizetype>(body.size(), 5)))
            || QByteArrayView("MultipartFile=").startsWith(body) || QByteArrayView("FilePart=").startsWith(body.first(qMin<qsizetype>(body.size(), 9))));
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

void TerminalView::vt(const char *data, size_t len)
{
    const auto *p = reinterpret_cast<const uint8_t *>(data);
    // Prompt marks have to be handled with the cursor exactly where the shell
    // put it, so only chunks that contain one are fed step by step.
    if (!QByteArrayView(data, qsizetype(len)).contains("\x1b]133;") && m_prompts.isEmpty()) {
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
            const auto prompts = std::exchange(m_prompts, {});
            for (const auto &e : prompts) afterPrompt(e);
        }
    }
    const auto prompts = std::exchange(m_prompts, {});
    for (const auto &e : prompts) afterPrompt(e);
}

void TerminalView::afterPrompt(const GhosttyTerminalSemanticPrompt &p)
{
    const bool was = m_commandRunning;
    switch (p.kind) {
    case GHOSTTY_SEMANTIC_PROMPT_PROMPT_START: {
        m_commandRunning = false;
        if (p.prompt_kind != GHOSTTY_SEMANTIC_PROMPT_PROMPT_PRIMARY) break;
        uint16_t y = 0;
        ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
        pt.value.coordinate = {0, y};
        if (!m_marks.empty()) { // a redrawn prompt marks the same row again
            GhosttyPointCoordinate last{};
            if (m_marks.back().exit < 0 && ghostty_tracked_grid_ref_point(m_marks.back().ref, GHOSTTY_POINT_TAG_ACTIVE, &last) == GHOSTTY_SUCCESS
                && last.y == y)
                break;
        }
        Mark m{};
        if (ghostty_terminal_grid_ref_track(m_term, pt, &m.ref) == GHOSTTY_SUCCESS) m_marks.push_back(m);
        while (m_marks.size() > 2000) {
            ghostty_tracked_grid_ref_free(m_marks.front().ref);
            m_marks.pop_front();
        }
        break;
    }
    case GHOSTTY_SEMANTIC_PROMPT_OUTPUT_START:
        m_commandRunning = true;
        m_commandTimer.start();
        break;
    case GHOSTTY_SEMANTIC_PROMPT_COMMAND_END: {
        if (!was) break; // an empty line at the prompt
        m_commandRunning = false;
        const int code = p.has_exit_code ? p.exit_code : 0;
        if (!m_marks.empty()) m_marks.back().exit = code & 0xff;
        const int secs = int(m_commandTimer.elapsed() / 1000);
        QMetaObject::invokeMethod(this, [this, code, secs] { emit commandFinished(code, secs); }, Qt::QueuedConnection);
        break;
    }
    default: break;
    }
    if (was != m_commandRunning) QMetaObject::invokeMethod(this, &TerminalView::runningChanged, Qt::QueuedConnection);
}

void TerminalView::childExited(int code)
{
    if (m_exited) return;
    if (m_readable && m_readable->isEnabled()) readPty(); // last words
    m_exited = true;
    if (m_readable) m_readable->setEnabled(false);
    if (m_writable) m_writable->setEnabled(false);
    // A shell that dies at once deserves an explanation, not a vanished window.
    if (code != 0 && m_age.elapsed() < 1500) {
        const QByteArray msg = "\r\n\x1b[0;2m[process exited with code " + QByteArray::number(code) + " - press any key to close]\x1b[0m";
        vt(msg.constData(), size_t(msg.size()));
        m_waitKey = true;
        damage();
        return;
    }
    emit finished(code);
}

void TerminalView::writePty(const QByteArray &b)
{
    if (m_exited || b.isEmpty()) return;
    m_out += b;
    if (m_pty) flushPty();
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
    m_metaDirty = false;
    GhosttyString s{};
    const QString oldTitle = title();
    if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_TITLE, &s) == GHOSTTY_SUCCESS) m_title = QString::fromUtf8(bytes(s)).trimmed();
    if (m_pty) m_process = QString::fromStdString(Pty::processName(m_pty->foregroundPid()));
    if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_PWD, &s) == GHOSTTY_SUCCESS && s.len) {
        const QString raw = QString::fromUtf8(bytes(s));
        const QUrl url(raw);
        QString dir = raw.startsWith('/') ? raw : QString();
        const QString host = url.host();
        if (!url.scheme().isEmpty() && (host.isEmpty() || host == "localhost" || host.compare(QSysInfo::machineHostName(), Qt::CaseInsensitive) == 0))
            dir = url.path(QUrl::FullyDecoded);
        if (!dir.isEmpty() && dir != m_cwd) {
            m_cwd = dir;
            emit cwdChanged();
        }
    }
    if (title() != oldTitle) emit titleChanged();
}

QString TerminalView::title() const
{
    if (!m_title.isEmpty()) return m_title;
    if (!m_process.isEmpty()) return m_process;
    return QStringLiteral("shell");
}

QString TerminalView::busyProcess() const
{
    if (!m_pty || m_exited) return {};
    const pid_t fg = m_pty->foregroundPid();
    if (fg <= 0 || fg == m_pty->pid()) return {};
    return QString::fromStdString(Pty::processName(fg));
}

QString TerminalView::currentDirectory() const
{
    // The process knows best; the escape code covers everything else.
    if (m_pty && !m_exited) {
        const QString d = QString::fromStdString(Pty::processCwd(m_pty->pid()));
        if (!d.isEmpty()) return d;
    }
    return m_cwd;
}

void TerminalView::sendBytes(const QByteArray &b) { writePty(b); }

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
    writePty(out);
    emit typed(out);
}

// axeTerm - what a pane leaves for the next axeTerm, and how it takes that up again. GPL-3.0-or-later.
#include "session.h"
#include "terminalview.h"
#include <QDateTime>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMultiMap>
#include <QProcess>
#include <QRegularExpression>

static const QByteArray kBanner = "\xe2\x94\x80\xe2\x94\x80 restored, last seen "; // "── restored, …"

static QByteArray format(GhosttyTerminal term, GhosttyFormatterExtras extras, bool unwrap, const GhosttySelection *s)
{
    GhosttyFormatter f = nullptr;
    if (ghostty_formatter_terminal_new(nullptr, &f, term) != GHOSTTY_SUCCESS) return {};
    const GhosttyFormatterFormat how = GHOSTTY_FORMATTER_FORMAT_VT;
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_EMIT, &how);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_EXTRAS, &extras);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_UNWRAP, &unwrap);
    if (s) ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_SELECTION, s);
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

void TerminalView::setPaneId(const QString &id)
{
    static const QRegularExpression good("^[\\w-]{8,40}$");
    if (id == m_id || !good.match(id).hasMatch() || panes().contains(id)) return; // it is open: this is a copy
    panes().remove(m_id);
    m_id = id;
    panes().insert(m_id, this);
}

void TerminalView::setBefore(const QVariantMap &pane)
{
    m_before = {pane["direct"].toBool(), pane["shown"].toString(), pane["reports"].toList()};
}

void TerminalView::typeWhenReady(const QString &text)
{
    m_later = text.toUtf8();
}

// At the first prompt. Typed any earlier it would show twice, once from the terminal and once from the shell.
void TerminalView::typeLater()
{
    if (m_later.isEmpty()) return;
    writePty(std::exchange(m_later, {}));
}

// A line of JSON, then the text with its colors. Rows that belong to one line are one line, so that
// it fits a window of any width.
QByteArray TerminalView::contents(bool *alternate) const
{
    auto get = [&](GhosttyTerminalData d, auto v) { ghostty_terminal_get(m_term, d, &v); return v; };
    QJsonObject h{{"cols", m_cols}, {"rows", m_rows}, {"at", double(QDateTime::currentMSecsSinceEpoch())}};
    *alternate = get(GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, GHOSTTY_TERMINAL_SCREEN_PRIMARY) == GHOSTTY_TERMINAL_SCREEN_ALTERNATE;
    if (*alternate) return QJsonDocument(h).toJson(QJsonDocument::Compact) + '\n' + format(m_term, GHOSTTY_FORMATTER_EXTRAS_ALL & ~GHOSTTY_FORMATTER_EXTRA_PALETTE, false, nullptr);

    const uint32_t total = uint32_t(get(GHOSTTY_TERMINAL_DATA_SCROLLBAR, GhosttyTerminalScrollbar{}).total);
    const uint32_t most = uint32_t(qBound(1, config()->value("restore-lines").toInt(), 1000000)), from = total > most ? total - most : 0;
    auto at = [&](GhosttyPointTag tag, int x, uint32_t y, GhosttyGridRef *r) {
        GhosttyPoint p{};
        p.tag = tag;
        p.value.coordinate = {uint16_t(x), y};
        return ghostty_terminal_grid_ref(m_term, p, r) == GHOSTTY_SUCCESS;
    };
    GhosttySelection s{};
    if (!total || !at(GHOSTTY_POINT_TAG_SCREEN, 0, from, &s.start) || !at(GHOSTTY_POINT_TAG_SCREEN, m_cols - 1, total - 1, &s.end)) return QJsonDocument(h).toJson(QJsonDocument::Compact) + '\n';

    // Which line each prompt is on
    QMultiMap<uint32_t, const Mark *> marks;
    for (const Mark &m : m_marks)
        if (GhosttyPointCoordinate c{}; ghostty_tracked_grid_ref_point(m.ref, GHOSTTY_POINT_TAG_SCREEN, &c) == GHOSTTY_SUCCESS && c.y >= from) marks.insert(c.y, &m);
    QJsonArray list;
    int line = 0, cut = -1;
    if (!marks.isEmpty()) {
        auto it = marks.cbegin();
        for (uint32_t y = from; y < total && it != marks.cend(); ++y) {
            for (; it != marks.cend() && it.key() == y; ++it) {
                const Mark &m = *it.value();
                if (!m.manual) cut = line;
                list << QJsonObject{{"l", line}, {"exit", m.exit}, {"at", double(m.at)}, {"ms", m.ms}, {"command", m.command}, {"note", m.note}, {"manual", m.manual}};
            }
            GhosttyGridRef r{};
            GhosttyRow row = 0;
            bool wraps = false;
            if (at(GHOSTTY_POINT_TAG_SCREEN, 0, y, &r) && ghostty_grid_ref_row(&r, &row) == GHOSTTY_SUCCESS) ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &wraps);
            if (!wraps) ++line;
        }
    }
    h["marks"] = list;
    // Where the last prompt begins: if nothing was typed there, or what it runs is started again, it is not worth keeping.
    h["cut"] = cut;
    h["idle"] = !m_commandRunning && cut >= 0 && typedCommand().isEmpty();
    h["running"] = m_commandRunning;
    h["command"] = m_lastCommand;

    // For programs that go on: the cursor, seen from the last row with something in it, and the modes
    const int cy = get(GHOSTTY_TERMINAL_DATA_CURSOR_Y, uint16_t(0)), cx = get(GHOSTTY_TERMINAL_DATA_CURSOR_X, uint16_t(0));
    int last = m_rows - 1;
    for (; last > 0; --last) {
        bool blank = true;
        for (int x = 0; blank && x < m_cols; ++x) {
            GhosttyGridRef r{};
            GhosttyCell c = 0;
            uint32_t cp = 0;
            if (at(GHOSTTY_POINT_TAG_ACTIVE, x, uint32_t(last), &r) && ghostty_grid_ref_cell(&r, &c) == GHOSTTY_SUCCESS) ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
            blank = cp <= 0x20;
        }
        if (!blank) break;
    }
    h["up"] = last - cy;
    h["x"] = cx;
    GhosttySelection one{};
    if (at(GHOSTTY_POINT_TAG_ACTIVE, 0, 0, &one.start)) {
        one.end = one.start;
        const QByteArray cell = format(m_term, GHOSTTY_FORMATTER_EXTRAS_NONE, false, &one);
        QByteArray modes = format(m_term, GHOSTTY_FORMATTER_EXTRA_MODES | GHOSTTY_FORMATTER_EXTRA_KEYBOARD | GHOSTTY_FORMATTER_EXTRA_KITTY_KEYBOARD | GHOSTTY_FORMATTER_EXTRA_CHARSETS, false, &one);
        if (const qsizetype i = cell.isEmpty() ? -1 : modes.indexOf(cell); i >= 0) modes.remove(i, cell.size());
        h["modes"] = QString::fromLatin1(modes.toBase64());
    }
    if (!m_sshHost.isEmpty()) { h["ssh"] = m_sshHost; h["sshArgs"] = QJsonArray::fromStringList(m_sshArgs); h["remote"] = m_remoteDir; }
    return QJsonDocument(h).toJson(QJsonDocument::Compact) + '\n' + format(m_term, GHOSTTY_FORMATTER_EXTRAS_NONE, true, &s);
}

// lives: its program is still there, so that everything has to be exactly as it was.
void TerminalView::showPast(const QByteArray &text, const QByteArray &alternate, bool lives)
{
    const auto put = [&](const QByteArray &b) { ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())); };
    const auto resize = [&](int cols, int rows) { ghostty_terminal_resize(m_term, uint16_t(cols), uint16_t(rows), uint32_t(m_font->cellWidth()), uint32_t(m_font->cellHeight())); };
    const auto head = [](const QByteArray &b) { return QJsonDocument::fromJson(b.left(b.indexOf('\n'))).object(); };
    const auto body = [](const QByteArray &b) { return b.mid(b.indexOf('\n') + 1); };
    const QJsonObject h = head(text);
    if (h.isEmpty() && (!lives || alternate.isEmpty())) return;
    if (lives) resize(qBound(2, h.value("cols").toInt(m_cols), 2000), qBound(1, h.value("rows").toInt(m_rows), 1000));

    QByteArray all = body(text);
    all.replace("\r\n", "\n");
    QList<QByteArray> lines = all.isEmpty() ? QList<QByteArray>() : all.split('\n');
    if (!lives) {
        const int cut = h.value("cut").toInt(-1);
        const bool again = m_later.endsWith('\r'); // what ran is typed once more
        if (cut >= 0 && cut < lines.size() && (h.value("idle").toBool() || again)) lines.resize(cut);
        static const QRegularExpression codes("\x1b(?:\\[[0-9;:]*m|\\]8;[^\x1b]*\x1b\\\\)");
        while (!lines.isEmpty() && (QString::fromUtf8(lines.last()).remove(codes).trimmed().isEmpty() || lines.last().contains(kBanner))) lines.removeLast();
    }
    const QJsonArray marks = h.value("marks").toArray();
    int m = 0;
    QByteArray chunk;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        for (; m < marks.size() && marks[m].toObject().value("l").toInt() <= i; ++m) {
            put(std::exchange(chunk, {}));
            const QJsonObject o = marks[m].toObject();
            uint16_t y = 0;
            ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
            GhosttyPoint pt{};
            pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
            pt.value.coordinate = {0, y};
            Mark mark{};
            mark.exit = o.value("exit").toInt(-1);
            mark.at = qint64(o.value("at").toDouble());
            mark.ms = o.value("ms").toInt(-1);
            mark.command = o.value("command").toString();
            mark.note = o.value("note").toString();
            mark.manual = o.value("manual").toBool();
            if (ghostty_terminal_grid_ref_track(m_term, pt, &mark.ref) == GHOSTTY_SUCCESS) m_marks.push_back(mark);
        }
        chunk += lines[i];
        if (i + 1 < lines.size()) chunk += "\r\n";
    }
    put(chunk);

    if (!lives) {
        if (lines.isEmpty()) return;
        const QString when = QLocale().toString(QDateTime::fromMSecsSinceEpoch(qint64(h.value("at").toDouble())), QLocale::ShortFormat);
        put("\x1b]8;;\x1b\\\x1b[0m\r\n\x1b[2m" + kBanner + when.toUtf8() + "\x1b[0m\r\n");
        return;
    }
    if (const int up = h.value("up").toInt(); up > 0) put("\x1b[" + QByteArray::number(up) + 'A');
    else if (up < 0) put(QByteArray("\r\n").repeated(-up));
    put("\x1b]8;;\x1b\\\x1b[0m\x1b[" + QByteArray::number(h.value("x").toInt() + 1) + 'G' + QByteArray::fromBase64(h.value("modes").toString().toLatin1()));
    m_commandRunning = h.value("running").toBool();
    m_lastCommand = h.value("command").toString();
    m_commandTimer.start();
    if (const QString host = h.value("ssh").toString(); !host.isEmpty()) {
        QStringList args;
        for (const QJsonValue &a : h.value("sshArgs").toArray()) args << a.toString();
        setSsh(host, args);
        m_remoteDir = h.value("remote").toString();
    }
    for (const QVariant &v : std::as_const(m_before.reports)) {
        const QJsonObject o = QJsonObject::fromVariantMap(v.toMap());
        Report r;
        r.state = o.value("state").toString();
        r.kind = o.value("kind").toString();
        r.app = o.value("app").toString();
        r.title = o.value("title").toString();
        r.message = o.value("message").toString();
        r.progress = o.value("progress").toInt(-1);
        m_reports.append({o.value("id").toString(), r});
    }
    const QJsonObject a = head(alternate);
    if (!a.isEmpty()) {
        resize(qBound(2, a.value("cols").toInt(m_cols), 2000), qBound(1, a.value("rows").toInt(m_rows), 1000));
        put(body(alternate));
    }
    QString title = m_before.title;
    title.remove(QRegularExpression("[\\x00-\\x1f\\x7f]"));
    if (!title.isEmpty()) put("\x1b]2;" + title.toUtf8() + "\x1b\\");
    resize(m_cols, m_rows);
    showReports();
}

// A program that has kept running while nobody looked
void TerminalView::takeUp(int fd, pid_t pid)
{
    QPointer<TerminalView> guard(this);
    m_pty = Pty::adopt(fd, pid, [guard, run = m_run](int code) {
        QMetaObject::invokeMethod(qApp, [guard, code, run] { if (guard && guard->m_run == run) guard->childExited(code); }, Qt::QueuedConnection);
    });
    m_age.start();
    m_later.clear();
    m_direct = m_before.direct;
    listenToPty();
    const int w = m_cols * m_font->cellWidth(), h = m_rows * m_font->cellHeight();
    m_pty->resize(m_cols, m_rows, w, h);
    updateMeta();
    if (busyProcess().isEmpty() && !m_direct) return;
    // What it printed last may be missing. Programs draw again when their window changes.
    m_pty->resize(m_cols, qMax(1, m_rows - 1), w, h);
    QTimer::singleShot(60, this, [this] { if (m_pty) m_pty->resize(m_cols, m_rows, m_cols * m_font->cellWidth(), m_rows * m_font->cellHeight()); });
}

// What a saved window needs to know about this pane, beyond its folder
QVariantMap TerminalView::keepsake() const
{
    QVariantMap m;
    if (m_fontOverride > 0) m["font"] = m_fontOverride;
    if (!m_givenTitle.isEmpty()) m["givenTitle"] = m_givenTitle;
    if (!m_givenBadge.isEmpty()) m["givenBadge"] = m_givenBadge;
    if (!m_givenColor.isEmpty()) m["givenColor"] = m_givenColor;
    if (m_direct) m["direct"] = true;
    if (!m_title.isEmpty()) m["shown"] = m_title;
    QVariantList reports;
    for (const auto &e : m_reports) reports << QVariantMap{{"id", e.first}, {"state", e.second.state}, {"kind", e.second.kind}, {"app", e.second.app}, {"title", e.second.title}, {"message", e.second.message}, {"progress", e.second.progress}};
    if (!reports.isEmpty()) m["reports"] = reports;
    if (!m_pty || m_exited || !m_sshHost.isEmpty()) return m;
    if (const Session::Resume r = Session::resume(m_pty->foregroundPid(), m_agent.chat); !r.typed.isEmpty()) {
        if (m_direct) m["command"] = r.direct;
        else m["type"] = r.typed + '\r';
    } else if (m_direct) {
        if (m_command.startsWith("tmux -CC")) { m["command"] = m_command; return m; } // it only attaches again
        QStringList words = QProcess::splitCommand(m_command);
        static const QRegularExpression plain("^[\\w@%+=:,./-]+$");
        for (QString &w : words) if (!plain.match(w).hasMatch()) w = "'" + w.replace('\'', "'\\''") + "'";
        m["type"] = words.join(' '); // running it is up to you
    } else if (m_commandRunning && !m_lastCommand.contains('\n')) m["type"] = m_lastCommand;
    return m;
}

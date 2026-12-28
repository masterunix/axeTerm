// axeTerm - tmux's control mode: its windows are our tabs, its panes our panes. GPL-3.0-or-later.
#include "tmux.h"
#include "shellpty.h"
#include "terminalview.h"
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTimer>

Tmux::Tmux(TerminalView *gateway) : QObject(gateway), m_gateway(gateway)
{
    // Killed, it says nothing. Its windows would stay for ever.
    connect(gateway, &TerminalView::finished, this, &Tmux::abandon);
}

QByteArray Tmux::unescape(const QByteArray &t)
{
    QByteArray o;
    o.reserve(t.size());
    for (qsizetype i = 0; i < t.size(); ++i) {
        if (t[i] == '\\' && i + 3 < t.size() && t[i + 1] >= '0' && t[i + 1] <= '3') {
            o += char((t[i + 1] - '0') * 64 + (t[i + 2] - '0') * 8 + (t[i + 3] - '0'));
            i += 3;
        } else o += t[i];
    }
    return o;
}

// "b25f,80x24,0,0{40x24,0,0,1,39x24,41,0[39x12,41,0,2,39x11,41,13,3]}". Empty unless every pane has its number.
static QVariantMap cell(const QByteArray &s, qsizetype &at, int depth)
{
    auto number = [&] { int n = 0; while (at < s.size() && s[at] >= '0' && s[at] <= '9') n = n * 10 + (s[at++] - '0'); return n; };
    if (depth > 64) { at = s.size(); return {}; }
    QVariantMap m;
    const int w = number();
    if (at < s.size() && s[at] == 'x') ++at;
    const int h = number();
    for (int i = 0; i < 2 && at < s.size() && s[at] == ','; ++i) { ++at; number(); } // the position follows from the rest
    m["columns"] = w;
    m["rows"] = h;
    if (at < s.size() && s[at] == ',') { ++at; m["pane"] = '%' + QString::number(number()); return m; }
    if (at >= s.size() || (s[at] != '{' && s[at] != '[')) return {};
    const bool across = s[at] == '{';
    const char close = across ? '}' : ']';
    ++at;
    QVariantList parts;
    while (at < s.size() && s[at] != close) {
        const qsizetype before = at;
        parts << cell(s, at, depth + 1);
        if (at < s.size() && s[at] == ',') ++at;
        if (at == before) break; // that is no layout
    }
    if (at < s.size()) ++at;
    if (parts.isEmpty() || parts.contains(QVariantMap())) return {};
    // Several side by side become pairs within pairs.
    const char *side = across ? "columns" : "rows";
    QVariantMap rest = parts.takeLast().toMap();
    while (!parts.isEmpty()) {
        const QVariantMap a = parts.takeLast().toMap();
        const int x = a[side].toInt(), y = rest[side].toInt();
        rest = QVariantMap{{"across", across}, {"ratio", x + y > 0 ? (x + 0.5) / (x + y + 1) : 0.5}, {"a", a}, {"b", rest},
                           {"columns", across ? x + y + 1 : w}, {"rows", across ? h : x + y + 1}};
    }
    return rest;
}

QVariantMap Tmux::parseLayout(const QByteArray &layout)
{
    qsizetype at = layout.indexOf(',') + 1; // after the checksum
    return cell(layout, at, 0);
}

static QByteArray quoted(const QString &s) { return "'" + s.toUtf8().replace("'", "'\\''") + "'"; }

// ---- the line protocol --------------------------------------------------------------

QByteArray Tmux::read(const QByteArray &data)
{
    m_buffer += data;
    // The control string ends with ESC \, also when tmux was killed, and then even in the middle of an answer.
    // In one it may belong to what a pane shows, but no line of an answer starts with it.
    while (!m_ended) {
        if (m_buffer.startsWith("\x1b\\")) { m_ended = true; break; }
        const qsizetype nl = m_buffer.indexOf('\n');
        if (nl < 0) break;
        QByteArray l = m_buffer.first(nl);
        m_buffer.remove(0, nl + 1);
        if (l.endsWith('\r')) l.chop(1);
        line(l);
    }
    if (const qsizetype st = m_buffer.indexOf("\x1b\\"); !m_ended && st > 0 && !m_inBlock) {
        m_ended = true;
        m_buffer.remove(0, st);
    }
    if (!m_ended) return {};
    if (m_buffer.startsWith("\x1b\\")) m_buffer.remove(0, 2);
    const QByteArray rest = std::exchange(m_buffer, {});
    emit finished(m_reason);
    return rest;
}

QObject *Tmux::gateway() const { return m_gateway; }

void Tmux::resume()
{
    m_resumed = true;
    m_marker = "axeterm-" + QByteArray::number(QRandomGenerator::global()->generate64(), 36);
    // First what is waiting to be read: if tmux has said goodbye while nobody looked, this would be typed into whatever is there now.
    QTimer::singleShot(500, this, [this] { if (!m_ended) m_gateway->toGateway("display-message -p " + m_marker + '\n'); });
    QTimer::singleShot(8000, this, [this] { if (!m_marker.isEmpty()) abandon(); }); // that is not tmux, or not any more
}

void Tmux::line(const QByteArray &l)
{
    if (!m_marker.isEmpty()) {
        if (l.startsWith("%begin ")) m_blockId = l.split(' ').value(2);
        if (l != m_marker) return;
        // The answer to our question: from here on everything is as after attaching.
        m_marker.clear();
        m_inBlock = m_ours = true;
        m_waiting << Answer();
        return;
    }
    if (m_inBlock) {
        const bool end = l.startsWith("%end "), error = l.startsWith("%error ");
        if ((!end && !error) || l.mid(end ? 5 : 7).split(' ').value(1) != m_blockId) { m_block << l; return; }
        m_inBlock = false;
        const auto lines = std::exchange(m_block, {});
        if (m_ours && !m_waiting.isEmpty())
            if (const Answer then = m_waiting.takeFirst()) then(lines, end);
        if (!m_started) { // the answer to attaching itself
            m_started = true;
            send("refresh-client -f pause-after=3", {}); // rather a gap than an ever longer delay; older ones do not know it
            // What runs in each pane, and where; since tmux 3.2. The name of a folder may hold a new line, and what comes behind that
            // would be a notice to us: everything of that kind becomes a question mark. A tab is between them, none has one.
            send("refresh-client -B 'axeterm:%*:#{pane_pid}\t#{pane_tty}\t#{pane_current_command}\t#{s/[\x01-\x1f\x7f]/?/:pane_current_path}'", {});
            listWindows();
        }
        return;
    }
    if (l.startsWith("%begin ")) {
        const auto w = l.split(' ');
        m_inBlock = true;
        m_blockId = w.value(2);
        m_ours = w.value(3).toInt() & 1;
        return;
    }
    if (l.startsWith('%')) notice(l);
}

void Tmux::notice(const QByteArray &l)
{
    const qsizetype sp = l.indexOf(' ');
    const QByteArray what = l.left(sp), rest = sp < 0 ? QByteArray() : l.mid(sp + 1);
    const QString first = QString::fromUtf8(rest.left(rest.indexOf(' ') < 0 ? rest.size() : rest.indexOf(' ')));
    if (what == "%output" || what == "%extended-output") {
        const auto it = m_panes.constFind(first);
        if (it == m_panes.cend() || !it->view || !it->filled) return; // it will be in the picture we ask for
        const qsizetype from = what == "%output" ? rest.indexOf(' ') + 1 : rest.indexOf(" : ") + 3;
        it->view->printed(unescape(rest.mid(from)));
    } else if (what == "%layout-change") {
        const auto w = rest.split(' ');
        const QByteArray layout = w.value(2).isEmpty() ? w.value(1) : w.value(2); // what is visible, for zoomed panes
        if (!m_windows.contains(first)) { listWindows(first); return; }
        const QVariantMap now = parseLayout(layout);
        if (m_windows[first] == layout || now.isEmpty()) return;
        m_windows[first] = layout;
        emit windowChanged(first, now);
    } else if (what == "%subscription-changed") {
        const QString pane = QString::fromUtf8(rest.split(' ').value(4));
        const QList<QByteArray> v = rest.mid(rest.indexOf(" : ") + 3).split('\t');
        if (first != "axeterm" || v.size() != 4) return;
        m_said[pane] = {v[0].toInt(), QString::fromUtf8(v[1]), QString::fromUtf8(v[2]), QString::fromUtf8(v[3])};
        tell(pane);
    } else if (what == "%window-add") {
        listWindows(first);
    } else if (what == "%window-close" || what == "%unlinked-window-close") {
        if (m_windows.remove(first)) emit windowClosed(first);
    } else if (what == "%window-renamed") {
        emit windowRenamed(first, QString::fromUtf8(rest.mid(rest.indexOf(' ') + 1)));
    } else if (what == "%window-pane-changed") {
        emit paneChosen(first, QString::fromUtf8(rest.split(' ').value(1)));
    } else if (what == "%session-window-changed") {
        emit windowChosen(QString::fromUtf8(rest.split(' ').value(1)));
    } else if (what == "%session-changed") {
        const QString name = QString::fromUtf8(rest.mid(rest.indexOf(' ') + 1));
        const bool other = !m_session.isEmpty() && m_session != name;
        m_session = name;
        emit sessionChanged();
        if (other) { // other windows, then
            for (const QString &w : m_windows.keys()) emit windowClosed(w);
            m_windows.clear();
            listWindows();
        }
    } else if (what == "%session-renamed") {
        m_session = QString::fromUtf8(rest.mid(rest.startsWith('$') ? rest.indexOf(' ') + 1 : 0));
        emit sessionChanged();
    } else if (what == "%pause") {
        // It printed faster than we could follow. Show what is there now and go on from it.
        run("refresh-client -A '" + first + ":continue'");
        if (const auto it = m_panes.find(first); it != m_panes.end()) { it->filled = false; fill(first); }
    } else if (what == "%paste-buffer-changed") {
        send("show-buffer -b " + quoted(first), [this](const QList<QByteArray> &lines, bool ok) { if (ok && !lines.isEmpty()) emit copied(QString::fromUtf8(lines.join('\n'))); });
    } else if (what == "%exit") {
        m_reason = QString::fromUtf8(rest);
        m_ended = true;
    }
}

void Tmux::send(const QByteArray &command, Answer then)
{
    if (m_ended) return;
    QByteArray one = command;
    one.replace('\n', ' ').replace('\r', ' '); // one line is one command
    m_waiting << std::move(then);
    m_gateway->toGateway(one + '\n');
}

void Tmux::listWindows(const QString &only)
{
    send("list-windows -F '#{window_id} #{window_visible_layout} #{window_active} #{pane_id} #{window_name}'", [this, only](const QList<QByteArray> &lines, bool ok) {
        if (!ok) return;
        for (const QByteArray &l : lines) {
            const auto w = l.split(' ');
            const QString id = QString::fromUtf8(w.value(0));
            if (w.size() < 5 || m_windows.contains(id) || (!only.isEmpty() && id != only)) continue;
            const QVariantMap layout = parseLayout(w[1]);
            if (layout.isEmpty()) continue; // it comes or goes just now: we hear of it when it has one
            m_windows.insert(id, w[1]);
            emit windowAdded(id, QString::fromUtf8(l.mid(w[0].size() + w[1].size() + w[2].size() + w[3].size() + 4)), layout, w[2] == "1", QString::fromUtf8(w[3]));
        }
    });
}

void Tmux::resize(int columns, int rows)
{
    const QSize s(qBound(2, columns, 2000), qBound(1, rows, 1000));
    if (s == m_size) return;
    m_size = s;
    run(QString("refresh-client -C %1x%2").arg(s.width()).arg(s.height()));
}

void Tmux::rename(const QString &window, const QString &name) { send("rename-window -t " + window.toUtf8() + ' ' + quoted(name), {}); }

void Tmux::askStatus()
{
    send("display-message -p '#{T:status-left} #{T:status-right}'", [this](const QList<QByteArray> &lines, bool ok) {
        static const QRegularExpression style("#\\[[^\\]]*\\]");
        const QString now = ok && !lines.isEmpty() ? QString::fromUtf8(lines.join(' ')).remove(style).simplified() : QString();
        if (now != m_status) { m_status = now; emit statusChanged(); }
    });
}

// Everything the server has, other sessions included
void Tmux::listAll()
{
    // Names of sessions have no colon in them; those of windows may, and come last.
    send("list-windows -a -F '#{window_id}:#{window_index}:#{window_panes}:#{window_active}:#{session_name}:#{window_name}'", [this](const QList<QByteArray> &lines, bool ok) {
        QVariantList l;
        for (const QByteArray &line : lines) {
            const QStringList w = QString::fromUtf8(line).split(':');
            if (!ok || w.size() < 6) continue;
            l << QVariantMap{{"id", w[0]}, {"index", w[1].toInt()}, {"panes", w[2].toInt()}, {"active", w[3] == "1"}, {"session", w[4]}, {"name", w.mid(5).join(':')}, {"here", w[4] == m_session}};
        }
        emit listed(l);
    });
}

void Tmux::go(const QString &session, const QString &window)
{
    if (session != m_session) send("switch-client -t " + quoted('=' + session), {});
    if (!window.isEmpty()) send("select-window -t " + window.toUtf8(), {});
}

void Tmux::newSession(const QString &name)
{
    send("new-session -d -s " + quoted(name), [this, name](const QList<QByteArray> &, bool ok) { if (ok) go(name, {}); });
}

void Tmux::endSession(const QString &name) { send("kill-session -t " + quoted('=' + name), {}); }

// ---- panes ---------------------------------------------------------------------------

void Tmux::adopt(const QString &pane, TerminalView *view)
{
    m_panes[pane] = {view, false};
    fill(pane);
    tell(pane);
}

void Tmux::tell(const QString &pane)
{
    const auto it = m_panes.constFind(pane);
    const auto said = m_said.constFind(pane);
    if (it == m_panes.cend() || !it->view || said == m_said.cend()) return;
    // Its processes are ours to look at only if tmux itself runs in the gateway, and not something that leads to another computer.
    Said now = *said;
    if (!QByteArray::fromStdString(Pty::jobName(m_gateway->foreground())).startsWith("tmux")) { now.first = 0; now.tty.clear(); }
    it->view->tmuxSays(now);
}

void Tmux::restart(const QString &pane)
{
    send("respawn-pane -k -c '#{pane_current_path}' -t " + pane.toUtf8(), [this, pane](const QList<QByteArray> &, bool ok) {
        const auto it = m_panes.find(pane);
        if (!ok || it == m_panes.end()) return;
        it->filled = false;
        fill(pane);
    });
}

// A new pane first gets what tmux has of it, history included.
void Tmux::fill(const QString &pane)
{
    const QByteArray id = pane.toUtf8();
    auto state = std::make_shared<QList<QByteArray>>();
    send("display-message -p -t " + id + " '#{cursor_x},#{cursor_y},#{alternate_on},#{cursor_flag},#{keypad_cursor_flag},#{mouse_standard_flag},#{mouse_button_flag},#{mouse_all_flag},#{mouse_sgr_flag},#{bracket_paste_flag},#{keypad_flag},#{insert_flag},#{wrap_flag},#{scroll_region_upper},#{scroll_region_lower},#{pane_current_path}'",
         [state](const QList<QByteArray> &l, bool ok) { if (ok && !l.isEmpty()) *state = l[0].split(','); });
    send("capture-pane -peq -S -5000 -t " + id, [this, pane, state](const QList<QByteArray> &lines, bool) {
        auto it = m_panes.find(pane);
        if (it == m_panes.end() || !it->view) return;
        it->filled = true;
        const auto &s = *state;
        const auto on = [&](int i) { return s.value(i) == "1"; };
        // From the beginning: what ended while we did not listen must not stay on.
        QByteArray out = "\x1b[?1049l\x1b[!p\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1006l\x1b[?2004l\x1b[H\x1b[2J\x1b[3J";
        if (on(2)) out += "\x1b[?1049h";
        out += lines.join("\r\n") + "\x1b[0m";
        if (s.size() > 14 && !s[14].isEmpty()) out += "\x1b[" + QByteArray::number(s[13].toInt() + 1) + ';' + QByteArray::number(s[14].toInt() + 1) + 'r'; // where it scrolls
        out += "\x1b[" + QByteArray::number(s.value(1).toInt() + 1) + ';' + QByteArray::number(s.value(0).toInt() + 1) + 'H';
        if (!on(3)) out += "\x1b[?25l";
        if (on(4)) out += "\x1b[?1h";
        if (on(5)) out += "\x1b[?1000h";
        if (on(6)) out += "\x1b[?1002h";
        if (on(7)) out += "\x1b[?1003h";
        if (on(8)) out += "\x1b[?1006h";
        if (on(9)) out += "\x1b[?2004h"; // tmux tells since 3.7; without it several lines ask before they are pasted
        if (on(10)) out += "\x1b=";
        if (on(11)) out += "\x1b[4h";
        if (s.value(12) == "0") out += "\x1b[?7l";
        if (s.size() > 15) out += "\x1b]7;file://localhost" + s.mid(15).join(',').toPercentEncoding("/") + "\x1b\\";
        it->view->printed(out);
    });
}

void Tmux::type(const QString &pane, const QByteArray &bytes)
{
    // As hex, so that nothing in it means anything to tmux.
    for (qsizetype i = 0; i < bytes.size(); i += 200)
        send("send-keys -t " + pane.toUtf8() + " -H " + bytes.mid(i, 200).toHex(' '), {});
}

// axeTerm - what a pane leaves for the next axeTerm, and how it takes that up again. GPL-3.0-or-later.
#include "session.h"
#include "platform.h"
#include "terminalview.h"
#include <QDateTime>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMultiMap>
#include <QProcess>
#include <QRegularExpression>

static const QByteArray kBanner = "\xe2\x94\x80\xe2\x94\x80 restored, last seen "; // "── restored, …"

static QString withoutCodes(const QByteArray &line)
{
    static const QRegularExpression codes("\x1b(?:\\[[0-9;:]*m|\\]8;[^\x1b]*\x1b\\\\)");
    return QString::fromUtf8(line).remove(codes);
}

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

// Whatever a program prints can claim to be a command. It may be shown and typed, but not run.
bool TerminalView::harmless(const QString &command)
{
    return std::none_of(command.cbegin(), command.cend(), [](QChar c) { return c.category() == QChar::Other_Control; });
}

void TerminalView::setBefore(const QVariantMap &pane)
{
    const auto bytes = [&](const char *key) { return QByteArray::fromBase64(pane[key].toString().toLatin1()); };
    m_hold = pane["hold"].toBool();
    m_before = {pane["direct"].toBool(), pane["shown"].toString(), pane["started"].toString(), pane["reports"].toList(), pane["log"].toString(), pane["readOnly"].toBool(), pane["jobs"].toString(), pane["gate"].toBool(), pane["alert"].toBool(), pane["noMouse"].toBool(), pane["address"].toString(), bytes("rest"), bytes("tail"), bytes("unsent"), bytes("slow"), pane["agent"].toMap(), bytes("bare")};
}

void TerminalView::typeWhenReady(const QString &text)
{
    m_later = text.toUtf8();
    if (m_pty) QTimer::singleShot(2000, this, &TerminalView::typeLater); // it runs already, and may not tell us about prompts, see start()
}

// At the first prompt. Typed any earlier it would show twice, once from the terminal and once from the shell.
void TerminalView::typeLater()
{
    if (m_later.isEmpty()) return;
    writePty(std::exchange(m_later, {}));
}

// What is as it is by default is left out, or a look chosen later would not count.
QByteArray TerminalView::manner() const
{
    QByteArray out;
    const auto same = [](const GhosttyColorRgb &a, const GhosttyColorRgb &b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
    const auto say = [&](const QByteArray &which, const GhosttyColorRgb &c) {
        out += "\x1b]" + which + ";rgb:" + QByteArray::number(c.r, 16).rightJustified(2, '0') + '/' + QByteArray::number(c.g, 16).rightJustified(2, '0') + '/' + QByteArray::number(c.b, 16).rightJustified(2, '0') + "\x1b\\";
    };
    static constexpr struct { const char *code; GhosttyTerminalData now, own; } single[] = {
        {"10", GHOSTTY_TERMINAL_DATA_COLOR_FOREGROUND, GHOSTTY_TERMINAL_DATA_COLOR_FOREGROUND_DEFAULT},
        {"11", GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND, GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND_DEFAULT},
        {"12", GHOSTTY_TERMINAL_DATA_COLOR_CURSOR, GHOSTTY_TERMINAL_DATA_COLOR_CURSOR_DEFAULT}};
    for (const auto &c : single) {
        GhosttyColorRgb now{}, own{};
        if (ghostty_terminal_get(m_term, c.now, &now) != GHOSTTY_SUCCESS) continue;
        if (ghostty_terminal_get(m_term, c.own, &own) != GHOSTTY_SUCCESS || !same(now, own)) say(c.code, now);
    }
    GhosttyColorRgb now[256], own[256];
    if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE, now) == GHOSTTY_SUCCESS && ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, own) == GHOSTTY_SUCCESS)
        for (int i = 0; i < 256; ++i) if (!same(now[i], own[i])) say("4;" + QByteArray::number(i), now[i]);
    const int shape = m_shape.style == GHOSTTY_CURSOR_STYLE_BLOCK ? 1 : m_shape.style == GHOSTTY_CURSOR_STYLE_UNDERLINE ? 3 : m_shape.style == GHOSTTY_CURSOR_STYLE_BAR ? 5 : 0;
    if (shape && (m_shape.style != m_look.cursorStyle || m_shape.blinks != m_look.cursorBlink)) out += "\x1b[" + QByteArray::number(shape + !m_shape.blinks) + " q";
    return out;
}

QList<std::pair<uint32_t, QJsonObject>> TerminalView::places() const
{
    QList<std::pair<uint32_t, QJsonObject>> l;
    GhosttyKittyGraphics kitty = nullptr;
    GhosttyKittyGraphicsPlacementIterator it = nullptr;
    if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &kitty) != GHOSTTY_SUCCESS || !kitty || ghostty_kitty_graphics_placement_iterator_new(nullptr, &it) != GHOSTTY_SUCCESS) return l;
    const auto number = [&](GhosttyKittyGraphicsPlacementData d) { uint32_t v = 0; ghostty_kitty_graphics_placement_get(it, d, &v); return double(v); };
    if (ghostty_kitty_graphics_get(kitty, GHOSTTY_KITTY_GRAPHICS_DATA_PLACEMENT_ITERATOR, &it) == GHOSTTY_SUCCESS)
        while (l.size() < 1000 && ghostty_kitty_graphics_placement_next(it)) {
            const double id = number(GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_IMAGE_ID);
            bool inText = false; // characters stand for it
            ghostty_kitty_graphics_placement_get(it, GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_IS_VIRTUAL, &inText);
            int32_t z = 0;
            ghostty_kitty_graphics_placement_get(it, GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_Z, &z);
            GhosttySelection s{};
            GhosttyPointCoordinate at{};
            const GhosttyKittyGraphicsImage image = ghostty_kitty_graphics_image(kitty, uint32_t(id));
            if (!image || (!inText && (ghostty_kitty_graphics_placement_rect(it, image, m_term, &s) != GHOSTTY_SUCCESS || ghostty_terminal_point_from_grid_ref(m_term, &s.start, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS))) continue;
            QJsonObject o{{"i", id}, {"x", at.x}, {"z", z}};
            if (inText) o["U"] = 1;
            else if (GhosttyPointCoordinate end{}; ghostty_terminal_point_from_grid_ref(m_term, &s.end, GHOSTTY_POINT_TAG_SCREEN, &end) == GHOSTTY_SUCCESS) o["tall"] = int(end.y) - int(at.y) + 1; // in rows, whoever decided that
            static constexpr std::pair<const char *, GhosttyKittyGraphicsPlacementData> rest[] = {{"p", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_PLACEMENT_ID}, {"c", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_COLUMNS},
                {"r", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_ROWS}, {"X", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_X_OFFSET}, {"Y", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_Y_OFFSET}, {"sx", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_SOURCE_X},
                {"sy", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_SOURCE_Y}, {"w", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_SOURCE_WIDTH}, {"h", GHOSTTY_KITTY_GRAPHICS_PLACEMENT_DATA_SOURCE_HEIGHT}};
            for (const auto &[key, what] : rest) if (const double v = number(what); v > 0) o[key] = v;
            l << std::pair(at.y, o);
        }
    ghostty_kitty_graphics_placement_iterator_free(it);
    std::stable_sort(l.begin(), l.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    return l;
}

bool TerminalView::pictures(QList<Pixels> *all, bool last)
{
    const auto there = places();
    GhosttyKittyGraphics kitty = nullptr;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &kitty);
    QList<std::pair<uint32_t, GhosttyKittyGraphicsImage>> images;
    QByteArray key;
    for (auto it = there.crbegin(); it != there.crend(); ++it) {
        const uint32_t id = uint32_t(it->second.value("i").toDouble());
        if (std::any_of(images.cbegin(), images.cend(), [&](const auto &i) { return i.first == id; })) continue;
        images << std::pair(id, ghostty_kitty_graphics_image(kitty, id));
        uint64_t generation = 0;
        ghostty_kitty_graphics_image_get(images.last().second, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_GENERATION, &generation);
        key += QByteArray::number(id) + ':' + QByteArray::number(qulonglong(generation)) + ' ';
    }
    if (key == m_picturesKept) return false;
    if (!last && m_picturesAt.isValid() && m_picturesAt.elapsed() < m_picturesRest) { m_unsaved = true; return false; }
    m_picturesKept = key;
    constexpr qsizetype most = 64 << 20;
    qsizetype room = most; // for those that are the furthest down
    for (const auto &[id, image] : std::as_const(images)) {
        uint32_t w = 0, h = 0;
        GhosttyKittyImageFormat how = GHOSTTY_KITTY_IMAGE_FORMAT_RGBA;
        GhosttyString px{};
        ghostty_kitty_graphics_image_get(image, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_WIDTH, &w);
        ghostty_kitty_graphics_image_get(image, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_HEIGHT, &h);
        ghostty_kitty_graphics_image_get(image, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_FORMAT, &how);
        if (ghostty_kitty_graphics_image_get(image, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_PIXELS, &px) != GHOSTTY_SUCCESS) continue;
        const int depth = how == GHOSTTY_KITTY_IMAGE_FORMAT_RGB ? 3 : how == GHOSTTY_KITTY_IMAGE_FORMAT_RGBA ? 4 : how == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY_ALPHA ? 2 : 1;
        const qsizetype pixels = qsizetype(w) * h, size = pixels * qMax(3, depth == 2 ? 4 : depth);
        if (!pixels || qsizetype(px.len) < pixels * depth || size > room) continue;
        room -= size;
        QByteArray raw(reinterpret_cast<const char *>(px.ptr), pixels * depth);
        if (depth < 3) { // the protocol knows no gray
            QByteArray wide;
            wide.reserve(size);
            for (qsizetype i = 0; i < raw.size(); i += depth) { wide.append(3, raw[i]); if (depth == 2) wide.append(raw[i + 1]); }
            raw = wide;
        }
        *all << Pixels{id, int(w), int(h), int(size / pixels), raw};
    }
    m_picturesAt.start();
    m_picturesRest = (most - room) / 512; // a program that shows one after the other may cost the disk half a megabyte a second
    return true;
}

QMap<int, QByteArray> TerminalView::placed(const QJsonArray &places, const QByteArray &pictures)
{
    QMap<int, QByteArray> at;
    const qsizetype nl = pictures.indexOf('\n');
    if (places.isEmpty() || nl < 0) return at;
    QHash<quint32, QByteArray> send;
    QHash<quint32, quint32> renamed;
    qsizetype from = nl + 1;
    const QJsonArray images = QJsonDocument::fromJson(pictures.left(nl)).object().value("images").toArray();
    QSet<quint32> taken;
    for (const QJsonValue &v : images) taken << quint32(qBound(0., v["id"].toDouble(), 4294967295.));
    for (const QJsonValue &v : images) {
        const quint32 id = quint32(qBound(0., v["id"].toDouble(), 4294967295.));
        const int size = v["size"].toInt(), w = v["w"].toInt(), h = v["h"].toInt();
        if (size <= 0 || size > pictures.size() - from || w <= 0 || h <= 0 || w > 10000 || h > 10000 || !id) break;
        // The core counts those without a number from here on, and does so again. The next one would replace this.
        quint32 name = id;
        if (id >= 2147483647u) for (name = 1610612736u; taken.contains(name); ++name) {}
        taken << name;
        renamed[id] = name;
        const QByteArray data = pictures.mid(from, size).toBase64();
        from += size;
        QByteArray &out = send[name];
        for (qsizetype i = 0; i < data.size(); i += 1 << 20)
            out += "\x1b_G" + (i ? QByteArray() : "a=t,q=2,o=z,f=" + QByteArray(v["f"].toInt() == 24 ? "24" : "32") + ",i=" + QByteArray::number(name) + ",s=" + QByteArray::number(w) + ",v=" + QByteArray::number(h) + ',')
                + (i + (1 << 20) < data.size() ? "m=1;" : "m=0;") + data.mid(i, 1 << 20) + "\x1b\\";
    }
    for (const QJsonValue &v : places) {
        const quint32 id = renamed.value(quint32(qBound(0., v["i"].toDouble(), 4294967295.)));
        const int line = v["l"].toInt();
        if (!id || line < 0) continue;
        QByteArray &out = at[line];
        out += send.take(id) + "\x1b[" + QByteArray::number(qBound(0, v["x"].toInt(), 2000) + 1) + "G\x1b_Ga=p,q=2,C=1,i=" + QByteArray::number(id) + ",z=" + QByteArray::number(v["z"].toInt());
        static constexpr std::pair<const char *, const char *> rest[] = {{"U", "U"}, {"p", "p"}, {"c", "c"}, {"r", "r"}, {"X", "X"}, {"Y", "Y"}, {"sx", "x"}, {"sy", "y"}, {"w", "w"}, {"h", "h"}};
        for (const auto &[key, code] : rest) if (const qint64 n = qint64(qBound(0., v[key].toDouble(), 4294967295.)); n > 0) out += ',' + QByteArray(code) + '=' + QByteArray::number(n);
        out += "\x1b\\\r";
    }
    return at;
}

// A line of JSON, then the text with its colors. Rows that belong to one line are one line, so that
// it fits a window of any width.
QByteArray TerminalView::contents(bool *alternate, int limit, QList<int> *lineOf) const
{
    auto get = [&](GhosttyTerminalData d, auto v) { ghostty_terminal_get(m_term, d, &v); return v; };
    QJsonObject h{{"cols", m_cols}, {"rows", m_rows}, {"at", double(QDateTime::currentMSecsSinceEpoch())}, {"manner", QString::fromLatin1(manner().toBase64())}};
    *alternate = get(GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, GHOSTTY_TERMINAL_SCREEN_PRIMARY) == GHOSTTY_TERMINAL_SCREEN_ALTERNATE;
    if (*alternate) return QJsonDocument(h).toJson(QJsonDocument::Compact) + '\n' + format(m_term, GHOSTTY_FORMATTER_EXTRAS_ALL & ~GHOSTTY_FORMATTER_EXTRA_PALETTE, false, nullptr);

    const uint32_t total = uint32_t(get(GHOSTTY_TERMINAL_DATA_SCROLLBAR, GhosttyTerminalScrollbar{}).total);
    const uint32_t most = uint32_t(limit > 0 ? limit : qBound(1, config()->value("restore-lines").toInt(), 1000000)), used = total - qMin(total, uint32_t(m_rows - 1 - lastRowWithText())), from = used > most ? used - most : 0; // rows below the last text do not count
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
    for (auto m = m_marks.crbegin(); m != m_marks.crend(); ++m) // several in one row: the map has the last one put into it first
        if (GhosttyPointCoordinate c{}; ghostty_tracked_grid_ref_point(m->ref, GHOSTTY_POINT_TAG_SCREEN, &c) == GHOSTTY_SUCCESS && c.y >= from) marks.insert(c.y, &*m);
    // And when each was printed, the last time if several
    QMap<uint32_t, qint64> stamps;
    for (const Stamp &t : m_times)
        if (GhosttyPointCoordinate c{}; ghostty_tracked_grid_ref_point(t.ref, GHOSTTY_POINT_TAG_SCREEN, &c) == GHOSTTY_SUCCESS && c.y >= from) stamps[c.y] = t.at;
    qint64 above = 0; // programs may go back up: what is below is not older than that
    for (auto t = stamps.begin(); t != stamps.end();) if (t.value() < above) t = stamps.erase(t); else above = (t++).value();
    const auto pictures = lineOf ? QList<std::pair<uint32_t, QJsonObject>>() : places();
    auto picture = pictures.cbegin();
    QJsonArray list, times, shown;
    int line = 0, cut = -1;
    uint32_t asked = total; // the row of the last prompt
    if (!marks.isEmpty() || !stamps.isEmpty() || !pictures.isEmpty() || lineOf) {
        // Where the output of each begins, or it could not be told from the prompt afterwards
        QHash<uint32_t, QList<qsizetype>> outputs;
        auto it = marks.cbegin();
        auto when = stamps.cbegin();
        for (uint32_t y = from; y < total && (it != marks.cend() || when != stamps.cend() || picture != pictures.cend() || !outputs.isEmpty() || lineOf); ++y) {
            for (; picture != pictures.cend() && picture->first <= y; ++picture) {
                if (picture->first < y && !picture->second.contains("U")) continue; // it begins above what is kept
                QJsonObject o = picture->second;
                o["l"] = line;
                shown << o;
            }
            for (; when != stamps.cend() && when.key() == y; ++when) times << QJsonArray{line, double(when.value())};
            for (; it != marks.cend() && it.key() == y; ++it) {
                const Mark &m = *it.value();
                if (!m.manual) { cut = line; asked = y; }
                QJsonObject o{{"l", line}, {"exit", m.exit}, {"at", double(m.at)}, {"ms", m.ms}, {"command", m.command}, {"note", m.note}, {"manual", m.manual}};
                if (!m.fold.isEmpty()) o["fold"] = QString::fromLatin1(m.fold.toBase64());
                GhosttySelection out{};
                GhosttyPointCoordinate c{};
                auto after = std::next(it); // the next prompt; a fold or a note may well be in the output
                while (after != marks.cend() && after.value()->manual) ++after;
                if (!m.manual && outputOf(m, out, after == marks.cend() ? UINT32_MAX : after.key())
                    && ghostty_terminal_point_from_grid_ref(m_term, &out.start, GHOSTTY_POINT_TAG_SCREEN, &c) == GHOSTTY_SUCCESS && c.y > y) outputs[c.y] << list.size();
                if (GhosttyPointCoordinate e{}; m.end && ghostty_tracked_grid_ref_point(m.end, GHOSTTY_POINT_TAG_SCREEN, &e) == GHOSTTY_SUCCESS && e.y >= y && e.y < total) {
                    uint32_t bottom = e.y, down = 0;
                    while (bottom + 1 < total && wraps(GHOSTTY_POINT_TAG_SCREEN, bottom)) ++bottom;
                    for (uint32_t i = y; i < e.y; ++i) down += !wraps(GHOSTTY_POINT_TAG_SCREEN, i);
                    int width = m_cols; // of the last row, as far as there is something in it
                    for (; width > 0; --width) if (GhosttyGridRef r{}; at(GHOSTTY_POINT_TAG_SCREEN, width - 1, bottom, &r)) if (GhosttyCell cell = 0; ghostty_grid_ref_cell(&r, &cell) == GHOSTTY_SUCCESS) { uint32_t cp = 0; ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &cp); if (cp > 0x20) break; }
                    o["end"] = QJsonArray{line + int(down), int(bottom - e.y) * m_cols + width - int(e.x) - (m.whole ? 1 : 0)}; // the line, and how much of it comes after that
                }
                list << o;
            }
            if (const auto o = outputs.find(y); o != outputs.end()) {
                for (const qsizetype n : std::as_const(*o)) { QJsonObject m = list[n].toObject(); m["out"] = line; list[n] = m; }
                outputs.erase(o);
            }
            if (lineOf) *lineOf << line;
            if (!wraps(GHOSTTY_POINT_TAG_SCREEN, y)) ++line;
        }
    }
    h["marks"] = list;
    if (!times.isEmpty()) h["times"] = times;
    if (!shown.isEmpty()) h["pictures"] = shown;
    // Where the last prompt begins: if nothing was typed there, or what it runs is started again, it is not worth keeping.
    h["cut"] = cut;
    h["idle"] = !m_commandRunning && cut >= 0 && typedCommand().isEmpty();
    h["running"] = m_commandRunning;
    h["exit"] = m_lastExit;
    h["command"] = m_lastCommand;
    if (cut >= 0 && !m_commandRunning && total - asked <= uint32_t(m_rows)) { // what is typed there, see sayWhatWasTyped()
        QJsonArray typed;
        int down = 0, before = 0;
        for (uint32_t y = asked; y < total; ++y) {
            const auto [begin, end] = typedIn(GHOSTTY_POINT_TAG_SCREEN, y);
            if (end > begin) typed << QJsonArray{down, before + begin, end - begin};
            if (wraps(GHOSTTY_POINT_TAG_SCREEN, y)) before += m_cols; else { ++down; before = 0; }
        }
        h["typed"] = typed;
    }

    // For programs that go on: the cursor, seen from the last row with something in it, and the modes
    const int cy = get(GHOSTTY_TERMINAL_DATA_CURSOR_Y, uint16_t(0)), cx = get(GHOSTTY_TERMINAL_DATA_CURSOR_X, uint16_t(0));
    const int last = lastRowWithText();
    h["up"] = last - cy;
    h["x"] = cx;
    GhosttySelection one{};
    if (at(GHOSTTY_POINT_TAG_ACTIVE, 0, 0, &one.start)) {
        one.end = one.start;
        // Some of it comes before the text and some after, and the core writes no state without any text. Only this cell, then, to be cut out again.
        constexpr uint32_t before = GHOSTTY_FORMATTER_EXTRA_MODES | GHOSTTY_FORMATTER_EXTRA_TABSTOPS;
        constexpr uint32_t after = GHOSTTY_FORMATTER_EXTRAS_ALL & ~(before | GHOSTTY_FORMATTER_EXTRA_PALETTE | GHOSTTY_FORMATTER_EXTRA_PWD);
        const auto with = [&](uint32_t extras) { return format(m_term, extras, false, &one); };
        const QByteArray cell = with(GHOSTTY_FORMATTER_EXTRAS_NONE), first = with(before), all = with(before | after);
        h["last"] = lastRowWithText(-1); // -1: it was cleared
        h["above"] = total > uint32_t(m_rows);
        h["first"] = QString::fromLatin1(first.chopped(cell.size()).toBase64());
        h["then"] = QString::fromLatin1(all.mid(first.size()).toBase64());
    }
    if (!m_sshHost.isEmpty()) { h["ssh"] = m_sshHost; h["sshArgs"] = QJsonArray::fromStringList(m_sshArgs); h["remote"] = m_remoteDir; }
    return QJsonDocument(h).toJson(QJsonDocument::Compact) + '\n' + format(m_term, GHOSTTY_FORMATTER_EXTRAS_NONE, true, &s);
}

bool TerminalView::wraps(GhosttyPointTag where, uint32_t y) const
{
    GhosttyPoint p{};
    p.tag = where;
    p.value.coordinate = {0, y};
    GhosttyGridRef r{};
    GhosttyRow row = 0;
    bool wraps = false;
    if (ghostty_terminal_grid_ref(m_term, p, &r) == GHOSTTY_SUCCESS && ghostty_grid_ref_row(&r, &row) == GHOSTTY_SUCCESS) ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &wraps);
    return wraps;
}

// The cells of that row from the first to the last one that somebody typed at the prompt
std::pair<int, int> TerminalView::typedIn(GhosttyPointTag where, uint32_t y) const
{
    int begin = 0, end = 0;
    for (int x = 0; x < m_cols; ++x) {
        GhosttyPoint p{};
        p.tag = where;
        p.value.coordinate = {uint16_t(x), y};
        GhosttyGridRef r{};
        GhosttyCell c = 0;
        GhosttyCellSemanticContent kind = GHOSTTY_CELL_SEMANTIC_OUTPUT;
        if (ghostty_terminal_grid_ref(m_term, p, &r) == GHOSTTY_SUCCESS && ghostty_grid_ref_cell(&r, &c) == GHOSTTY_SUCCESS) ghostty_cell_get(c, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &kind);
        if (kind != GHOSTTY_CELL_SEMANTIC_INPUT) continue;
        if (!end) begin = x;
        end = x + 1;
    }
    return {begin, end};
}

// The core tells what somebody typed from what a program printed by the marks around it. replay() writes whole lines, so what stands at the prompt is
// written into its place once more, as typed. Suggestions go by that, and the question before a command that "ask-before" names.
void TerminalView::sayWhatWasTyped(const QJsonArray &typed)
{
    const auto put = [&](const QByteArray &b) { ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())); };
    GhosttyPointCoordinate prompt{};
    const Mark *asked = lastPrompt();
    if (!asked || ghostty_tracked_grid_ref_point(asked->ref, GHOSTTY_POINT_TAG_ACTIVE, &prompt) != GHOSTTY_SUCCESS) return;
    m_replaying = true;
    int down = 0, row = int(prompt.y);
    for (const QJsonValue &v : typed) {
        while (down < v[0].toInt() && row < m_rows) if (!wraps(GHOSTTY_POINT_TAG_ACTIVE, uint32_t(row++))) ++down;
        const int from = qMax(0, v[1].toInt()), y = row + from / m_cols, x = from % m_cols;
        if (y >= m_rows) break;
        QByteArray again = "\x1b[" + QByteArray::number(y + 1) + ';' + QByteArray::number(x + 1) + "H\x1b]133;B\x07";
        for (int i = x; i < qMin<qint64>(m_cols, qint64(x) + v[2].toInt()); ++i) {
            GhosttyPoint p{};
            p.tag = GHOSTTY_POINT_TAG_ACTIVE;
            p.value.coordinate = {uint16_t(i), uint32_t(y)};
            GhosttySelection one{};
            GhosttyCell c = 0;
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            if (ghostty_terminal_grid_ref(m_term, p, &one.start) != GHOSTTY_SUCCESS) continue;
            if (ghostty_grid_ref_cell(&one.start, &c) == GHOSTTY_SUCCESS) ghostty_cell_get(c, GHOSTTY_CELL_DATA_WIDE, &wide);
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) continue;
            one.end = one.start;
            const QByteArray cell = format(m_term, GHOSTTY_FORMATTER_EXTRAS_NONE, false, &one);
            again += "\x1b[0m\x1b]8;;\x1b\\" + cell + (withoutCodes(cell).isEmpty() ? " " : "");
        }
        put(again);
    }
    put("\x1b]133;B\x07"); // and so is what comes next
    m_replaying = false;
}

static QByteArray codes(const QJsonObject &head, const char *key) { return QByteArray::fromBase64(head.value(key).toString().toLatin1()); }

// After replay(): what a program and its terminal have agreed on, and the text in the same rows, because programs count them from the top of the screen
void TerminalView::resume(const Text &t)
{
    const QJsonObject &head = t.head;
    const auto put = [&](const QByteArray &b) { ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())); };
    uint16_t at = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &at);
    // From a file, and that may be damaged: no number may cost more than a screen.
    const int rows = qBound(1, head.value("rows").toInt(m_rows), 1000), last = qBound(-1, head.value("last").toInt(), rows - 1), up = qBound(-rows, head.value("up").toInt(), rows);
    // With more above the screen the last row stays where it was. Without, there was room below, and longer text takes it. The cursor may be below the text.
    int y = at;
    const int over = y > last && head.value("above").toBool() ? y - last : qMax(0, y - up - (rows - 1));
    if (over > 0) { put("\x1b[9999B" + QByteArray(over, '\n')); y -= over; }
    // Pictures below the last text
    for (auto p = t.pictures.lowerBound(int(t.lines.size())); p != t.pictures.cend(); ++p)
        if (const qint64 row = qint64(y) + p.key() - t.lines.size() + 1; row >= 0 && row < rows) put("\x1b[" + QByteArray::number(row + 1) + 'H' + *p);
    if (head.contains("typed")) sayWhatWasTyped(head.value("typed").toArray());
    put("\x1b]8;;\x1b\\\x1b[0m" + codes(head, "first") + codes(head, "then"));
    if (y != last && !mode(GHOSTTY_MODE_ORIGIN)) put("\x1b[" + QByteArray::number(qBound(0, y - up, rows - 1) + 1) + ';' + QByteArray::number(qBound(0, head.value("x").toInt(), 2000) + 1) + 'H');
}

// lives: its program is still there, so that everything has to be exactly as it was.
void TerminalView::showPast(const QByteArray &text, const QByteArray &alternate, const QByteArray &pictures, bool lives)
{
    const auto put = [&](const QByteArray &b) { ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())); };
    const auto resize = [&](int cols, int rows) { ghostty_terminal_resize(m_term, uint16_t(cols), uint16_t(rows), uint32_t(m_font->cellWidth()), uint32_t(m_font->cellHeight())); };
    const auto head = [](const QByteArray &b) { return QJsonDocument::fromJson(b.left(b.indexOf('\n'))).object(); };
    const auto body = [](const QByteArray &b) { return b.mid(b.indexOf('\n') + 1); };
    const QJsonObject h = head(text);
    if (h.isEmpty() && (!lives || alternate.isEmpty())) return;
    if (lives) resize(qBound(2, h.value("cols").toInt(m_cols), 2000), qBound(1, h.value("rows").toInt(m_rows), 1000));

    Text t = parse(text);
    QList<QByteArray> &lines = t.lines;
    t.pictures = placed(h.value("pictures").toArray(), pictures);
    if (!lives) {
        const int cut = h.value("cut").toInt(-1);
        const bool again = m_later.endsWith('\r'); // what ran is typed once more
        if (cut >= 0 && cut < lines.size() && (h.value("idle").toBool() || again)) lines.resize(cut);
        qsizetype needed = 0; // a picture is on lines without text
        for (const QJsonValue &v : h.value("pictures").toArray()) if (const int l = v["l"].toInt(); l < lines.size() && !v["U"].toInt()) needed = qMax<qsizetype>(needed, l + qBound(1, v["tall"].toInt(), 1000));
        while (lines.size() > needed && (withoutCodes(lines.last()).trimmed().isEmpty() || lines.last().contains(kBanner))) lines.removeLast();
        t.marks.removeIf([&](const QJsonObject &m) { return m.value("l").toInt() >= lines.size(); });
    }
    replay(t);

    if (!lives) {
        if (lines.isEmpty()) return;
        const QString when = QLocale().toString(QDateTime::fromMSecsSinceEpoch(qint64(h.value("at").toDouble())), QLocale::ShortFormat);
        put("\x1b]8;;\x1b\\\x1b[0m\r\n\x1b[2m" + kBanner + when.toUtf8() + "\x1b[0m\r\n");
        return;
    }
    if (h.contains("last")) resume(t);
    else { // of a version before 28 December 2026
        if (const int up = qBound(-1000, h.value("up").toInt(), 1000); up > 0) put("\x1b[" + QByteArray::number(up) + 'A');
        else if (up < 0) put(QByteArray("\r\n").repeated(-up));
        put("\x1b]8;;\x1b\\\x1b[0m\x1b[" + QByteArray::number(qBound(0, h.value("x").toInt(), 2000) + 1) + 'G' + codes(h, "modes"));
    }
    m_commandRunning = h.value("running").toBool();
    QMetaObject::invokeMethod(this, &TerminalView::runningChanged, Qt::QueuedConnection); // the tab shows it
    m_lastCommand = h.value("command").toString();
    m_lastExit = h.value("exit").toInt(-1);
    m_commandTimer.start();
    const Mark *began = m_commandRunning ? lastPrompt() : nullptr;
    m_ranBefore = began && began->at > 0 ? qMax<qint64>(0, QDateTime::currentMSecsSinceEpoch() - began->at) : 0;
    if (const QString host = h.value("ssh").toString(); !host.isEmpty()) {
        QStringList args;
        for (const QJsonValue &a : h.value("sshArgs").toArray()) args << a.toString();
        setSsh(host, args);
        m_remoteDir = h.value("remote").toString();
    }
    const QJsonObject a = head(alternate);
    if (!a.isEmpty()) {
        resize(qBound(2, a.value("cols").toInt(m_cols), 2000), qBound(1, a.value("rows").toInt(m_rows), 1000));
        // It tells only what is not as usual, and what was so when its program began may be over. Go there first: leaving brings the cursor of this screen back.
        const QByteArray there = body(alternate), here = codes(h, "first") + codes(h, "modes");
        for (const char *way : {"\x1b[?1049h", "\x1b[?1047h", "\x1b[?47h"}) if (there.contains(way)) { put(way); break; }
        static const QRegularExpression mode("\x1b\\[(\\??\\d+)([hl])");
        for (auto it = mode.globalMatch(QString::fromLatin1(here)); it.hasNext();) {
            const auto m = it.next();
            put("\x1b[" + m.captured(1).toLatin1() + (m.captured(2) == "h" ? 'l' : 'h'));
        }
        put("\x1b[r\x1b[>4;0m\x1b(B\x1b)B\x1b*B\x1b+B\x0f\x1b}\x1b[0\"q\x1b[0m\x1b]8;;\x1b\\");
        put(there);
    }
    put(codes(a.isEmpty() ? h : a, "manner"));
    QString title = m_before.title;
    title.remove(QRegularExpression("[\\x00-\\x1f\\x7f]"));
    if (!title.isEmpty()) put("\x1b]2;" + title.toUtf8() + "\x1b\\");
    resize(m_cols, m_rows);
}

void TerminalView::park(bool on)
{
    if (on == bool(m_parked) || (on && !m_pty)) return;
    if (on) {
        m_parked = std::move(m_pty);
        m_readable->setEnabled(false);
        m_writable->setEnabled(false);
        m_metaTimer.stop(); // it would find nothing running
        return;
    }
    m_pty = std::move(m_parked);
    m_readable->setEnabled(true);
    m_writable->setEnabled(!m_out.isEmpty());
    m_metaTimer.start();
    m_pty->resize(m_cols, m_rows, m_cols * m_font->cellWidth(), m_rows * m_font->cellHeight());
    if (const auto code = std::exchange(m_endedMeanwhile, std::nullopt)) childExited(*code);
}

void TerminalView::holdAgain()
{
    if (auto *s = Session::instance(); s && m_pty && !m_exited) s->hold(m_id, m_pty->fd(), m_pty->pid());
}

// A program that has kept running while nobody looked
// For whoever takes over at once when nothing of the screen may be written down: what runs, and what it has agreed on with its terminal.
QByteArray TerminalView::agreed() const
{
    uint16_t x = 0, y = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &x);
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    const Mark *prompt = const_cast<TerminalView *>(this)->lastPrompt();
    QJsonObject h{{"cols", m_cols}, {"rows", m_rows}, {"x", x}, {"y", y}, {"alternate", screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE}, {"manner", QString::fromLatin1(manner().toBase64())},
                  {"running", m_commandRunning}, {"command", m_lastCommand}, {"exit", m_lastExit}, {"prompt", prompt != nullptr}, {"at", prompt ? double(prompt->at) : 0.}};
    GhosttyPoint pt{};
    pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
    GhosttySelection one{};
    if (ghostty_terminal_grid_ref(m_term, pt, &one.start) == GHOSTTY_SUCCESS) { // the core writes no state without any text: one cell, to be cut out again
        one.end = one.start;
        constexpr uint32_t before = GHOSTTY_FORMATTER_EXTRA_MODES | GHOSTTY_FORMATTER_EXTRA_TABSTOPS;
        const QByteArray cell = format(m_term, GHOSTTY_FORMATTER_EXTRAS_NONE, false, &one), first = format(m_term, before, false, &one),
                         all = format(m_term, GHOSTTY_FORMATTER_EXTRAS_ALL & ~(GHOSTTY_FORMATTER_EXTRA_PALETTE | GHOSTTY_FORMATTER_EXTRA_PWD), false, &one);
        h["first"] = QString::fromLatin1(first.chopped(cell.size()).toBase64());
        h["then"] = QString::fromLatin1(all.mid(first.size()).toBase64());
    }
    return QJsonDocument(h).toJson(QJsonDocument::Compact);
}

void TerminalView::resumeBare(const QJsonObject &h)
{
    const auto put = [&](const QByteArray &b) { ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())); };
    const auto resize = [&](int cols, int rows) { ghostty_terminal_resize(m_term, uint16_t(cols), uint16_t(rows), uint32_t(m_font->cellWidth()), uint32_t(m_font->cellHeight())); };
    const int cols = qBound(2, h.value("cols").toInt(m_cols), 2000), rows = qBound(1, h.value("rows").toInt(m_rows), 1000), x = qBound(0, h.value("x").toInt(), cols - 1), y = qBound(0, h.value("y").toInt(), rows - 1);
    const bool runs = h.value("running").toBool();
    const auto to = [](int column, int row) { return "\x1b[" + QByteArray::number(row + 1) + ';' + QByteArray::number(column + 1) + 'H'; };
    resize(cols, rows);
    if (h.value("prompt").toBool()) { // as if it had been printed here: whatever comes now belongs to it
        const int row = runs ? qMax(0, y - 1) : y;
        const QByteArray marks = to(0, row) + "\x1b]133;A\x07" + to(runs ? 0 : x, row) + "\x1b]133;B\x07" + (runs ? "\x1b]133;C\x07" : "");
        vt(marks.constData(), size_t(marks.size()));
    }
    if (h.value("alternate").toBool()) put("\x1b[?1049h");
    put(codes(h, "first") + codes(h, "then") + codes(h, "manner"));
    if (!mode(GHOSTTY_MODE_ORIGIN)) put(to(x, y));
    m_commandRunning = runs;
    m_lastCommand = h.value("command").toString();
    m_lastExit = h.value("exit").toInt(-1);
    m_commandTimer.start();
    if (Mark *now = runs ? lastPrompt() : nullptr) {
        now->command = m_lastCommand;
        now->at = qint64(h.value("at").toDouble());
        m_ranBefore = now->at > 0 ? qMax<qint64>(0, QDateTime::currentMSecsSinceEpoch() - now->at) : 0;
    }
    QMetaObject::invokeMethod(this, &TerminalView::runningChanged, Qt::QueuedConnection);
    resize(m_cols, m_rows);
}

void TerminalView::takeUp(int fd, pid_t pid)
{
    QPointer<TerminalView> guard(this);
    m_pty = Pty::adopt(fd, pid, [guard, run = m_run](int code) {
        QMetaObject::invokeMethod(qApp, [guard, code, run] { if (guard && guard->m_run == run) guard->childExited(code); }, Qt::QueuedConnection);
    });
    m_age.start();
    m_direct = m_before.direct;
    m_address = m_before.address;
    // What an agent was up to is no news now
    m_agent = Agent::kept(m_before.agent);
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
    showReports();
    emit agentChanged();
    QMetaObject::invokeMethod(this, &TerminalView::takenUp, Qt::QueuedConnection);
    m_disturbed.start();
    if (m_direct && m_command.isEmpty()) m_command = m_before.command; // to offer it, or to start it again
    m_later.clear();
    // The one before us stopped reading and writing in the middle of whatever it was
    ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(m_before.rest.constData()), size_t(m_before.rest.size()));
    m_tail = m_before.tail;
    m_out.prepend(m_before.unsent);
    m_slow = m_before.slow;
    if (!m_slow.isEmpty()) m_slowTimer.start();
    listenToPty();
    m_writable->setEnabled(!m_out.isEmpty());
    const int w = m_cols * m_font->cellWidth(), h = m_rows * m_font->cellHeight();
    m_pty->resize(m_cols, m_rows, w, h);
    updateMeta();
    m_readOnly = m_readOnly || m_before.readOnly;
    m_alertWhenDone = m_alertWhenDone || m_before.alert;
    m_mouseReporting = m_mouseReporting && !m_before.noMouse;
    emit flagsChanged();
    setShellJobs(m_before.jobs); // it only tells what has changed
    if (!m_before.log.isEmpty()) openLog(m_before.log); // it was being recorded, and nobody stopped that
    if (leadsToTmux()) { openGate(); m_gate->resume(); return; } // or what is typed would be a command to it
    if (shellJob().isEmpty() && !m_direct) return;
    // What it printed last may be missing. Programs draw again when their window changes.
    m_pty->resize(m_cols, qMax(1, m_rows - 1), w, h);
    QTimer::singleShot(60, this, [this] { if (m_pty) m_pty->resize(m_cols, m_rows, m_cols * m_font->cellWidth(), m_rows * m_font->cellHeight()); });
}

// What a saved window needs to know about this pane, beyond its folder
QVariantMap TerminalView::keepsake() const
{
    const auto *s = Session::instance();
    QVariantMap m;
    if (m_fontOverride > 0) m["font"] = m_fontOverride;
    if (!m_givenTitle.isEmpty()) m["givenTitle"] = m_givenTitle;
    if (!m_givenBadge.isEmpty()) m["givenBadge"] = m_givenBadge;
    if (!m_givenColor.isEmpty()) m["givenColor"] = m_givenColor;
    if (m_direct) m["direct"] = true;
    if (m_hold) m["hold"] = true;
    if (m_readOnly) m["readOnly"] = true;
    if (m_alertWhenDone) m["alert"] = true;
    if (!m_mouseReporting) m["noMouse"] = true;
    if (m_gate) m["gate"] = true;
    if (m_pty && !m_exited && !m_address.isEmpty()) m["address"] = m_address;
    if (s && s->handsOver() && m_pty && !m_exited) {
        const auto say = [&](const char *key, const QByteArray &b) { if (!b.isEmpty()) m[key] = QString::fromLatin1(b.toBase64()); };
        if (!m_gate) { say("rest", halfway()); say("tail", m_tail); }
        say("unsent", m_out);
        say("slow", m_slow);
        if (config()->value("restore-lines").toInt() <= 0) say("bare", agreed());
    }
    if (!m_shellJobs.isEmpty()) { QStringList l; for (int n : m_shellJobs) l << QString::number(n); m["jobs"] = l.join(','); }
    if (m_log.isOpen()) m["log"] = QFileInfo(m_log.fileName()).absolutePath();
    if (!m_title.isEmpty()) m["shown"] = m_title;
    QVariantList reports;
    for (const auto &e : m_reports) reports << QVariantMap{{"id", e.first}, {"state", e.second.state}, {"kind", e.second.kind}, {"app", e.second.app}, {"title", e.second.title}, {"message", e.second.message}, {"progress", e.second.progress}};
    if (!reports.isEmpty()) m["reports"] = reports;
    if (QVariantMap a = m_agent.keep(config()->value("restore-lines").toInt() > 0); !a.isEmpty()) {
        // After a crash it may have come to an end that nobody heard of. Then its title has to tell.
        if (m_agent.state == "working" && !(s && s->handsOver())) a["hooked"] = false;
        m["agent"] = a;
    }
    if (!m_pty || m_exited || !m_sshHost.isEmpty()) return m;
    if (const Session::Resume r = Session::resume(m_pty->foregroundPid(), m_agent.chat); !r.typed.isEmpty()) {
        if (m_direct) m["command"] = r.direct;
        else m["type"] = r.typed + '\r';
    } else if (m_direct) {
        if (m_command.startsWith("tmux -CC")) { m["command"] = m_command; return m; } // it only attaches again
        QStringList words = Platform::splitWords(m_command);
        static const QRegularExpression plain("^[\\w@%+=:,./-]+$");
        if (!harmless(m_command)) return m;
        if (!m_command.isEmpty()) m["started"] = m_command;
        for (QString &w : words) if (!plain.match(w).hasMatch()) w = "'" + w.replace('\'', "'\\''") + "'";
        m["type"] = words.join(' '); // running it is up to you
    } else if (m_commandRunning && harmless(m_lastCommand)) m["type"] = m_lastCommand;
    return m;
}

// ---- lines that are hidden ------------------------------------------------------------

TerminalView::Text TerminalView::parse(const QByteArray &contents)
{
    Text t;
    const qsizetype nl = contents.indexOf('\n');
    t.head = QJsonDocument::fromJson(contents.left(nl)).object();
    QByteArray all = contents.mid(nl + 1);
    all.replace("\r\n", "\n");
    if (!all.isEmpty()) t.lines = all.split('\n');
    for (const QJsonValue &m : t.head.value("marks").toArray()) t.marks << m.toObject();
    return t;
}

// The end of what contents() made
QByteArray TerminalView::lastLines(const QByteArray &contents, int most)
{
    if (most <= 0 || contents.count('\n') <= most) return contents;
    Text t = parse(contents);
    static const QRegularExpression codes("\x1b(?:\\[[0-9;:]*m|\\]8;[^\x1b]*\x1b\\\\)");
    qsizetype used = t.lines.size(); // rows below the last text do not count
    while (used > 0 && QString::fromUtf8(t.lines[used - 1]).remove(codes).trimmed().isEmpty()) --used;
    const int drop = int(used) - most;
    if (drop <= 0) return contents;
    t.lines[drop].prepend(styles(t.lines, drop + 1).last());
    t.lines.remove(0, drop);
    QJsonArray marks;
    for (QJsonObject &m : t.marks) {
        const int l = m.value("l").toInt() - drop, out = m.value("out").toInt(-1);
        if (l < 0) continue;
        m["l"] = l;
        if (const QJsonArray e = m.value("end").toArray(); !e.isEmpty()) m["end"] = QJsonArray{e[0].toInt() - drop, e[1]};
        if (out >= 0) m["out"] = out - drop;
        marks << m;
    }
    t.head["marks"] = marks;
    QJsonArray times;
    for (const QJsonValue &v : t.head.value("times").toArray()) {
        const int l = v[0].toInt() - drop;
        if (l <= 0) times = {}; // only the last of these counts for the first line
        times << QJsonArray{qMax(0, l), v[1]};
    }
    if (!times.isEmpty()) t.head["times"] = times;
    QJsonArray pictures;
    for (const QJsonValue &v : t.head.value("pictures").toArray())
        if (const int l = v["l"].toInt() - drop; l >= 0 || v["U"].toInt()) { QJsonObject o = v.toObject(); o["l"] = qMax(0, l); pictures << o; }
    if (!pictures.isEmpty()) t.head["pictures"] = pictures;
    else t.head.remove("pictures");
    if (const int cut = t.head.value("cut").toInt(-1); cut >= 0) t.head["cut"] = qMax(-1, cut - drop);
    return QJsonDocument(t.head).toJson(QJsonDocument::Compact) + '\n' + t.lines.join('\n');
}

// Colors and links reach over the end of a line. This is what is on where each of the first ones begins.
QList<QByteArray> TerminalView::styles(const QList<QByteArray> &lines, qsizetype count)
{
    QList<QByteArray> all;
    QByteArray style, link;
    all.reserve(count);
    for (qsizetype i = 0; i < count; ++i) {
        all << style + link;
        if (i >= lines.size()) continue;
        const QByteArray &l = lines[i];
        for (qsizetype at = l.indexOf('\x1b'); at >= 0; at = l.indexOf('\x1b', at + 1)) {
            if (QByteArrayView(l).sliced(at + 1).startsWith("]8;")) {
                const qsizetype end = l.indexOf("\x1b\\", at + 1);
                if (end < 0) break;
                link = l.mid(at, end + 2 - at);
                if (link == "\x1b]8;;\x1b\\") link.clear();
                at = end + 1;
            } else if (at + 1 < l.size() && l[at + 1] == '[') {
                qsizetype end = at + 2;
                while (end < l.size() && (l[end] < '@' || l[end] > '~')) ++end;
                if (end >= l.size() || l[end] != 'm') continue;
                const QByteArrayView code = QByteArrayView(l).sliced(at, end + 1 - at);
                if (code == "\x1b[0m" || code == "\x1b[m") style.clear(); else style += code;
                at = end;
            }
        }
    }
    return all;
}

static const QByteArray kPlain = "\x1b[0m\x1b]8;;\x1b\\";

// When lines were printed ([line, time], in order), after the lines have moved: to where, or -1. Of several on one line the last counts.
static QJsonArray moved(const QJsonArray &times, const std::function<int(int)> &to)
{
    QJsonArray l;
    for (const QJsonValue &t : times) {
        const int line = to(t[0].toInt());
        if (line < 0) continue;
        if (!l.isEmpty() && l.last()[0].toInt() == line) l.removeLast();
        l << QJsonArray{line, t[1]};
    }
    return l;
}

// Puts one line in the place of each of these ranges, which are in order. How many went
int TerminalView::hide(Text &t, const QList<std::pair<int, int>> &ranges)
{
    const QList<QByteArray> style = styles(t.lines, t.lines.size() + 1);
    Text n;
    n.head = t.head;
    int sum = 0, line = 0;
    qsizetype mark = 0;
    // Outputs that begin in what is hidden begin at the line that stands for it.
    QList<int> to(t.lines.size() + 1, 0);
    auto keepMarks = [&](int until) { for (; mark < t.marks.size() && t.marks[mark].value("l").toInt() < until; ++mark) n.marks << t.marks[mark]; };
    for (const auto &[from, last] : ranges) {
        const int first = qMax(line, from), end = qMin(last, int(t.lines.size()) - 1), count = end - first + 1;
        if (count < 2) continue;
        for (; line < first; ++line) { to[line] = int(n.lines.size()); n.lines << t.lines[line]; }
        keepMarks(first);
        QJsonArray inside;
        for (; mark < t.marks.size() && t.marks[mark].value("l").toInt() <= end; ++mark) {
            QJsonObject m = t.marks[mark];
            m["l"] = m.value("l").toInt() - first;
            if (const int out = m.value("out").toInt(-1); out >= 0) m["out"] = out - first;
            inside << m;
        }
        const QJsonArray when = moved(t.head.value("times").toArray(), [&](int l) { return l >= first && l <= end ? l - first : -1; });
        const QJsonObject o{{"text", QString::fromLatin1((style[first] + t.lines.mid(first, count).join('\n')).toBase64())}, {"marks", inside}, {"times", when}};
        n.watch = int(n.lines.size());
        n.marks << QJsonObject{{"l", first}, {"exit", -1}, {"manual", true}, {"fold", QString::fromLatin1(qCompress(QJsonDocument(o).toJson(QJsonDocument::Compact)).toBase64())}};
        for (; line <= end; ++line) to[line] = int(n.lines.size());
        n.lines << kPlain + "\x1b[2m\xe2\x96\xb8 " + QByteArray::number(count) + " lines" + kPlain;
        if (line < t.lines.size()) t.lines[line].prepend(style[line]);
        sum += count;
    }
    if (!sum) return 0;
    for (; line < t.lines.size(); ++line) { to[line] = int(n.lines.size()); n.lines << t.lines[line]; }
    to[line] = int(n.lines.size());
    keepMarks(INT_MAX);
    for (QJsonObject &m : n.marks)
        for (const char *k : {"l", "out"}) if (const int l = m.value(k).toInt(-1); l >= 0) m[k] = to.value(l);
    n.head["times"] = moved(t.head.value("times").toArray(), [&](int l) { return to.value(l, -1); });
    t = n;
    return sum;
}

void TerminalView::replay(const Text &t)
{
    const auto put = [&](const QByteArray &b) { ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())); };
    auto here = [&](GhosttyTrackedGridRef *ref) {
        uint16_t y = 0;
        ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
        pt.value.coordinate = {0, y};
        return ghostty_terminal_grid_ref_track(m_term, pt, ref) == GHOSTTY_SUCCESS;
    };
    m_replaying = true;
    qsizetype m = 0;
    int output = -1, ends = -1, after = 0; // the line where that of the last prompt begins, and the one where it ends, but for so many cells
    bool inOutput = false;
    QByteArray chunk;
    const QJsonArray times = t.head.value("times").toArray();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    qsizetype s = 0;
    for (qsizetype i = 0; i < t.lines.size(); ++i) {
        if (const auto p = t.pictures.constFind(int(i)); p != t.pictures.cend()) put(std::exchange(chunk, {}) + *p);
        for (; s < times.size() && times[s][0].toInt() <= i; ++s) {
            put(std::exchange(chunk, {}));
            Stamp stamp{nullptr, qMin(now, qint64(times[s][1].toDouble()))};
            if (stamp.at > 0 && m_times.size() < 3000 && here(&stamp.ref)) m_times.push_back(stamp);
        }
        if (i == t.watch) {
            put(std::exchange(chunk, {}));
            if (m_watched) ghostty_tracked_grid_ref_free(m_watched);
            if (!here(&m_watched)) m_watched = nullptr;
        }
        for (; m < t.marks.size() && t.marks[m].value("l").toInt() <= i; ++m) {
            put(std::exchange(chunk, {}));
            const QJsonObject &o = t.marks[m];
            Mark mark{};
            mark.exit = o.value("exit").toInt(-1);
            mark.at = qint64(o.value("at").toDouble());
            mark.ms = o.value("ms").toInt(-1);
            mark.command = o.value("command").toString();
            mark.note = o.value("note").toString();
            mark.manual = o.value("manual").toBool();
            mark.fold = QByteArray::fromBase64(o.value("fold").toString().toLatin1());
            if (here(&mark.ref)) m_marks.push_back(mark);
            if (mark.manual) continue;
            if (inOutput) put("\x1b]133;D\x07");
            put("\x1b]133;A\x07");
            inOutput = false;
            output = o.value("out").toInt(-1);
            const QJsonArray e = o.value("end").toArray();
            ends = e.isEmpty() ? -1 : e[0].toInt(-1);
            after = e[1].toInt();
        }
        if (i == output) {
            put(std::exchange(chunk, {}));
            put("\x1b]133;C\x07");
            inOutput = true;
            output = -1;
        }
        chunk += t.lines[i];
        if (i == ends) {
            put(std::exchange(chunk, {}));
            uint16_t x = 0, y = 0;
            bool full = false;
            ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &x);
            ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
            ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_PENDING_WRAP, &full);
            const int cell = y * m_cols + x + full - qBound(0, after, m_cols * m_rows) - 1; // the last one of the output
            if (Mark *of = lastPrompt(); of && !of->end && cell >= -1) {
                GhosttyPoint pt{};
                pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
                of->whole = cell >= 0;
                pt.value.coordinate = {uint16_t(qMax(0, cell) % m_cols), uint32_t(qMax(0, cell) / m_cols)};
                if (ghostty_terminal_grid_ref_track(m_term, pt, &of->end) != GHOSTTY_SUCCESS) of->end = nullptr;
            }
            ends = -1;
        }
        if (i + 1 < t.lines.size()) chunk += "\r\n";
    }
    put(chunk);
    if (!inOutput && t.head.value("running").toBool()) put("\x1b]133;C\x07"); // it has printed nothing so far
    m_replaying = false;
}

// Takes the text out, lets it be changed, and puts it back with everything around it as it was.
bool TerminalView::rework(const std::function<int(Text &, const QList<int> &)> &edit, int *result)
{
    if (m_gate || !m_tmuxPane.isEmpty()) return false; // tmux has its own idea of what is there
    const QByteArray half = setAside();
    bool alternate = false;
    QList<int> lineOf;
    Text t = parse(contents(&alternate, INT_MAX, &lineOf));
    if (alternate || t.lines.isEmpty()) return false;
    const int done = edit(t, lineOf);
    if (result) *result = done;
    if (!done) return false;
    const auto put = [&](const QByteArray &b) { ghostty_terminal_vt_write(m_term, reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())); };
    endSearch();
    setSelection(nullptr);
    for (const Mark &m : m_marks) drop(m);
    m_marks.clear();
    for (const Stamp &s : m_times) ghostty_tracked_grid_ref_free(s.ref);
    m_times.clear();
    put("\x1b[?6l\x1b[?69l\x1b[r\x1b[?7h\x1b[4l" + kPlain + "\x1b[2J\x1b[3J\x1b[H");
    replay(t);
    resume(t); // the pen of a program that is in the middle of something, too
    put(half);
    if (m_watched) {
        GhosttyPointCoordinate at{};
        if (ghostty_tracked_grid_ref_point(m_watched, GHOSTTY_POINT_TAG_SCREEN, &at) == GHOSTTY_SUCCESS)
            scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW, qMax<qint64>(0, qint64(at.y) - m_rows / 3));
        ghostty_tracked_grid_ref_free(std::exchange(m_watched, nullptr));
    }
    m_unsaved = true;
    if (auto *s = Session::instance()) s->stir();
    damage(true);
    return true;
}

int TerminalView::lastRowWithText(int none) const
{
    for (int y = m_rows - 1; y >= 0; --y)
        for (int x = 0; x < m_cols; ++x) {
            GhosttyPoint p{};
            p.tag = GHOSTTY_POINT_TAG_ACTIVE;
            p.value.coordinate = {uint16_t(x), uint32_t(y)};
            GhosttyGridRef r{};
            GhosttyCell c = 0;
            uint32_t cp = 0;
            if (ghostty_terminal_grid_ref(m_term, p, &r) == GHOSTTY_SUCCESS && ghostty_grid_ref_cell(&r, &c) == GHOSTTY_SUCCESS) ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
            if (cp > 0x20) return y;
        }
    return none;
}

// The rows of the selection on the whole screen
static bool selectedRows(GhosttyTerminal term, uint32_t *first, uint32_t *last)
{
    GhosttySelection s{};
    GhosttyPointCoordinate a{}, b{};
    if (ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_SELECTION, &s) != GHOSTTY_SUCCESS
        || ghostty_terminal_point_from_grid_ref(term, &s.start, GHOSTTY_POINT_TAG_SCREEN, &a) != GHOSTTY_SUCCESS
        || ghostty_terminal_point_from_grid_ref(term, &s.end, GHOSTTY_POINT_TAG_SCREEN, &b) != GHOSTTY_SUCCESS) return false;
    *first = qMin(a.y, b.y);
    *last = qMax(a.y, b.y);
    return true;
}

int TerminalView::fold(const QString &what)
{
    uint32_t from = 0, to = 0;
    if (what == "selection" && (!m_hasSelection || !selectedRows(m_term, &from, &to))) return 0;
    GhosttyTerminalScrollbar bar{};
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar);
    int gone = 0;
    rework([&](Text &t, const QList<int> &lineOf) {
        if (what == "selection") return hide(t, {{lineOf.value(from), lineOf.value(to)}});
        // Prompts with finished commands and output, and where that ends
        QList<std::pair<int, int>> runs;
        int next = int(t.lines.size());
        for (qsizetype i = t.marks.size() - 1; i >= 0; --i) {
            const QJsonObject &m = t.marks[i];
            if (m.value("manual").toBool()) continue;
            int out = m.value("out").toInt(-1);
            const int asked = m.value("l").toInt(), end = std::exchange(next, asked) - 1;
            while (out - 1 > asked && out <= t.lines.size() && withoutCodes(t.lines[out - 1]).trimmed().isEmpty()) --out; // the core leaves out empty lines before the text
            if (out >= 0 && m.value("exit").toInt(-1) >= 0 && end > out) runs.prepend({out, end});
        }
        if (runs.isEmpty()) return 0;
        if (what == "all") {
            const int sum = hide(t, runs);
            t.watch = -1;
            return sum;
        }
        if (what.startsWith("at:")) { // the command in that row of the view
            const int line = lineOf.value(qsizetype(bar.offset) + what.mid(3).toInt());
            for (const auto &r : std::as_const(runs)) if (r.first > line) return r.first - line <= 4 ? hide(t, {r}) : 0;
            return 0;
        }
        // The one at the top of the view when scrolled back, otherwise the last
        qsizetype pick = runs.size() - 1;
        if (bar.offset + bar.len < bar.total) {
            const int top = lineOf.value(qsizetype(bar.offset));
            for (qsizetype i = 0; i < runs.size(); ++i) if (runs[i].second >= top) { pick = i; break; }
        }
        return hide(t, {runs[pick]});
    }, &gone);
    return gone;
}

bool TerminalView::unfold(int row)
{
    int wanted = -1; // which of the folds, counted from the first
    if (row >= 0) {
        int n = 0;
        for (const Mark &m : m_marks) {
            if (m.fold.isEmpty()) continue;
            GhosttyPointCoordinate at{};
            if (ghostty_tracked_grid_ref_point(m.ref, GHOSTTY_POINT_TAG_VIEWPORT, &at) == GHOSTTY_SUCCESS && int(at.y) == row) wanted = n;
            ++n;
        }
        if (wanted < 0) return false;
    } else if (std::none_of(m_marks.cbegin(), m_marks.cend(), [](const Mark &m) { return !m.fold.isEmpty(); })) return false;
    return rework([&](Text &t, const QList<int> &) {
        int done = 0;
        bool again = true; // what was hidden inside is looked at as well
        while (std::exchange(again, false)) {
            Text n;
            n.head = t.head;
            int nth = 0, opened = 0;
            QList<int> to(t.lines.size() + 1, 0);
            qsizetype mark = 0;
            QList<qsizetype> own; // marks of the outer text, still by their old lines
            QMap<int, QJsonValue> times;
            QSet<int> shut; // lines that stood for others: those know their times
            for (int line = 0; line <= t.lines.size(); ++line) {
                to[line] = int(n.lines.size());
                QList<QByteArray> instead;
                for (; mark < t.marks.size() && (t.marks[mark].value("l").toInt() <= line || line == t.lines.size()); ++mark) {
                    const QByteArray packed = QByteArray::fromBase64(t.marks[mark].value("fold").toString().toLatin1());
                    if (packed.isEmpty() || (wanted >= 0 && nth++ != wanted)) { own << n.marks.size(); n.marks << t.marks[mark]; continue; }
                    const QJsonObject o = QJsonDocument::fromJson(qUncompress(packed)).object();
                    instead = QByteArray::fromBase64(o.value("text").toString().toLatin1()).split('\n');
                    for (const QJsonValue &v : o.value("marks").toArray()) {
                        QJsonObject k = v.toObject();
                        k["l"] = k.value("l").toInt() + to[line];
                        if (const int out = k.value("out").toInt(-1); out >= 0) k["out"] = out + to[line];
                        again |= wanted < 0 && k.contains("fold");
                        n.marks << k;
                    }
                    if (o.contains("times")) shut << line;
                    for (const QJsonValue &v : o.value("times").toArray()) times[v[0].toInt() + to[line]] = v[1];
                    ++opened;
                    n.watch = to[line];
                }
                if (!instead.isEmpty()) n.lines += instead;
                else if (line < t.lines.size()) n.lines << t.lines[line];
            }
            for (const qsizetype i : std::as_const(own))
                for (const char *k : {"l", "out"}) if (const int l = n.marks[i].value(k).toInt(-1); l >= 0) n.marks[i][k] = to.value(l);
            if (!opened) break;
            done += opened;
            for (const QJsonValue &v : moved(t.head.value("times").toArray(), [&](int l) { return shut.contains(l) ? -1 : to.value(l, -1); })) times[v[0].toInt()] = v[1];
            QJsonArray all;
            for (auto it = times.cbegin(); it != times.cend(); ++it) all << QJsonArray{it.key(), it.value()};
            n.head["times"] = all;
            t = n;
        }
        if (wanted < 0) t.watch = -1;
        return done;
    });
}

int TerminalView::clearAbove(const QString &what)
{
    uint32_t from = 0, to = 0;
    if (what == "selection" && (!m_hasSelection || !selectedRows(m_term, &from, &to))) return 0;
    int gone = 0;
    rework([&](Text &t, const QList<int> &lineOf) {
        int first = what == "selection" ? lineOf.value(from) : t.head.value("cut").toInt(-1);
        first = qMin(first, int(t.lines.size()) - 1);
        if (first <= 0) return 0;
        const QByteArray style = styles(t.lines, first + 1).last();
        t.lines.remove(0, first);
        t.lines.first().prepend(style);
        t.head["times"] = moved(t.head.value("times").toArray(), [&](int l) { return qMax(0, l - first); });
        t.marks.removeIf([&](const QJsonObject &m) { return m.value("l").toInt() < first; });
        for (QJsonObject &m : t.marks) { m["l"] = m.value("l").toInt() - first; if (const int out = m.value("out").toInt(-1); out >= 0) m["out"] = out - first; }
        return first;
    }, &gone);
    return gone;
}

// axeTerm - text that is written from right to left. GPL-3.0-or-later.
#include "bidi.h"
#include <QChar>
#include <algorithm>

bool Bidi::matters(char32_t c)
{
    if (c < 0x590) return false;
    const auto d = QChar::direction(c);
    return d == QChar::DirR || d == QChar::DirAL || d == QChar::DirAN;
}

// The same bracket may have two names
static char32_t bracket(char32_t c) { return c == 0x2329 ? 0x3008 : c == 0x232a ? 0x3009 : c; }

// The levels of one text: 0 from left to right, 1 from right to left, 2 numbers in there. The rules have the names they have in UAX #9.
static void resolve(const char32_t *c, int n, quint8 *levels)
{
    using D = QChar::Direction;
    QList<D> t(n);
    for (int i = 0; i < n; ++i) {
        t[i] = QChar::direction(c[i]);
        if (t[i] == QChar::DirNSM) t[i] = i ? t[i - 1] : QChar::DirON; // W1
        else if (t[i] > QChar::DirON && t[i] != QChar::DirAL) t[i] = QChar::DirON;
    }
    // W2 to W7: numbers
    D strong = QChar::DirL;
    for (D &d : t) {
        if (d == QChar::DirL || d == QChar::DirR || d == QChar::DirAL) strong = d;
        else if (d == QChar::DirEN && strong == QChar::DirAL) d = QChar::DirAN;
    }
    for (D &d : t) if (d == QChar::DirAL) d = QChar::DirR;
    for (int i = 1; i + 1 < n; ++i) {
        const bool same = t[i - 1] == t[i + 1];
        if (same && t[i - 1] == QChar::DirEN && (t[i] == QChar::DirES || t[i] == QChar::DirCS)) t[i] = QChar::DirEN;
        if (same && t[i - 1] == QChar::DirAN && t[i] == QChar::DirCS) t[i] = QChar::DirAN;
    }
    for (int i = 0, end = 0; i < n; i = qMax(i + 1, end)) {
        for (end = i; end < n && t[end] == QChar::DirET; ++end) {}
        if (end > i && ((i && t[i - 1] == QChar::DirEN) || (end < n && t[end] == QChar::DirEN))) std::fill(t.begin() + i, t.begin() + end, QChar::DirEN);
    }
    strong = QChar::DirL;
    for (D &d : t) {
        if (d == QChar::DirES || d == QChar::DirET || d == QChar::DirCS) d = QChar::DirON;
        if (d == QChar::DirL || d == QChar::DirR) strong = d;
        else if (d == QChar::DirEN && strong == QChar::DirL) d = QChar::DirL;
    }
    // N0: brackets belong together
    const auto side = [&](int i) { return i < 0 || i >= n || t[i] == QChar::DirL ? QChar::DirL : t[i] == QChar::DirR || t[i] == QChar::DirEN || t[i] == QChar::DirAN ? QChar::DirR : QChar::DirON; };
    QList<std::pair<char32_t, int>> open;
    QList<std::pair<int, int>> pairs;
    for (int i = 0; i < n; ++i) {
        if (t[i] != QChar::DirON || !QChar::hasMirrored(c[i])) continue;
        if (const auto kind = QChar::category(c[i]); kind == QChar::Punctuation_Open) {
            if (open.size() == 63) break;
            open.append({bracket(QChar::mirroredChar(c[i])), i});
        } else if (kind == QChar::Punctuation_Close) {
            for (qsizetype o = open.size() - 1; o >= 0; --o)
                if (open[o].first == bracket(c[i])) { pairs.append({open[o].second, i}); open.resize(o); break; }
        }
    }
    std::sort(pairs.begin(), pairs.end());
    for (const auto &[a, b] : std::as_const(pairs)) {
        bool left = false, right = false;
        for (int i = a + 1; i < b; ++i) { left |= side(i) == QChar::DirL; right |= side(i) == QChar::DirR; }
        int before = a - 1;
        while (side(before) == QChar::DirON) --before;
        if (left || right) t[a] = t[b] = left ? QChar::DirL : side(before);
    }
    // N1 and N2: what is left follows its neighbors if they agree
    for (int i = 0, end = 0; i < n; i = qMax(i + 1, end)) {
        for (end = i; end < n && side(end) == QChar::DirON; ++end) {}
        if (end > i) std::fill(t.begin() + i, t.begin() + end, side(i - 1) == QChar::DirR && side(end) == QChar::DirR ? QChar::DirR : QChar::DirL);
    }
    for (int i = 0; i < n; ++i) levels[i] = t[i] == QChar::DirR ? 1 : t[i] == QChar::DirEN || t[i] == QChar::DirAN ? 2 : 0;
}

Bidi::Bidi(const QList<Cell> &row)
{
    const int n = int(row.size());
    if (std::none_of(row.cbegin(), row.cend(), [](const Cell &c) { return matters(c.c); })) return;
    m_levels.fill(0, n);
    m_wide.resize(n);
    for (int i = 1; i < n; ++i) m_wide[i] = !row[i].width && row[i - 1].width == 2;
    // The columns of a table are a text each, and stay where they are. So are those of ls, which has two spaces between them.
    const auto space = [&](int i) { return i >= 0 && i < n && row[i].c == ' ' && row[i].width; };
    const auto parts = [&](int i) { const char32_t c = row[i].c; return c == '|' || (c >= 0x2500 && c < 0x25a0) || (space(i) && (space(i - 1) || space(i + 1))); };
    QList<char32_t> text;
    QList<int> cells;
    for (int i = 0; i <= n; ++i) {
        if (i < n && !parts(i)) {
            if (row[i].width) { text << row[i].c; cells << i; }
            continue;
        }
        QList<quint8> levels(text.size());
        resolve(text.constData(), int(text.size()), levels.data());
        for (qsizetype k = 0; k < cells.size(); ++k)
            for (int w = 0; w < qMax(1, row[cells[k]].width) && cells[k] + w < n; ++w) m_levels[cells[k] + w] = levels[k];
        text.clear();
        cells.clear();
    }
    // L2, for cells: one that takes two is moved as a whole
    QList<int> order;
    for (int i = 0; i < n; ++i) if (row[i].width || !i) order << i;
    for (int level = 2; level > 0; --level)
        for (qsizetype i = 0, end = 0; i < order.size(); i = qMax(i + 1, end)) {
            for (end = i; end < order.size() && m_levels[order[end]] >= level; ++end) {}
            std::reverse(order.begin() + i, order.begin() + end);
        }
    m_place.resize(n);
    m_from.resize(n);
    for (int i = 0; i < n; ++i) m_place[i] = m_from[i] = quint16(i);
    int at = 0;
    for (const int i : std::as_const(order))
        for (int k = 0; k < qMax(1, row[i].width) && i + k < n && at < n; ++k, ++at) { m_place[i + k] = quint16(at); m_from[at] = quint16(i + k); }
}

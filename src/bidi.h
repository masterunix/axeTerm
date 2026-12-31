// axeTerm - text that is written from right to left. GPL-3.0-or-later.
#pragma once
#include <QList>

// The order in which the cells of a row are shown when some of it is Hebrew, Arabic or the like: the bidirectional
// algorithm of Unicode (UAX #9) for one line that begins at the left. What steers it has no cell of its own and is left out.
class Bidi {
public:
    struct Cell { char32_t c = ' '; int width = 1; }; // its first character; 0 behind one that takes two
    explicit Bidi(const QList<Cell> &row);
    Bidi() = default;

    static bool matters(char32_t c); // is there anything to do because of this one?
    bool plain() const { return m_place.isEmpty(); }
    int shown(int column) const { return column >= 0 && column < m_place.size() ? m_place[column] : column; }
    int meant(int place) const { return place >= 0 && place < m_from.size() ? m_from[place] : place; } // the way back
    bool back(int column) const { return column >= 0 && column < m_levels.size() && m_levels[column] & 1; } // from right to left
    int first(int column) const { return column > 0 && column < m_wide.size() && m_wide[column] ? column - 1 : column; } // of the two cells of one character
    bool wide(int column) const { return column + 1 < m_wide.size() && m_wide[first(column) + 1]; }
    int level(int column) const { return column >= 0 && column < m_levels.size() ? m_levels[column] : 0; }
    bool operator==(const Bidi &) const = default;

private:
    QList<quint16> m_place, m_from;
    QList<quint8> m_levels;
    QList<bool> m_wide; // the second cell of one that takes two
};

// axeTerm - the text of a pane for screen readers, and for apps that read other
// apps the same way. GPL-3.0-or-later.
#include "terminalview.h"
#include <QAccessible>
#include <QAccessibleObject>
#include <QQuickWindow>

namespace {
class PaneAccess : public QAccessibleObject, public QAccessibleTextInterface {
public:
    explicit PaneAccess(TerminalView *t) : QAccessibleObject(t) {}
    TerminalView *pane() const { return static_cast<TerminalView *>(object()); }
    void *interface_cast(QAccessible::InterfaceType t) override
    {
        return t == QAccessible::TextInterface ? static_cast<QAccessibleTextInterface *>(this) : nullptr;
    }
    QWindow *window() const override { return pane() ? pane()->window() : nullptr; }
    QAccessibleInterface *parent() const override
    {
        for (QQuickItem *i = pane() ? pane()->parentItem() : nullptr; i; i = i->parentItem())
            if (auto *a = QAccessible::queryAccessibleInterface(i)) return a;
        return QAccessible::queryAccessibleInterface(window());
    }
    int childCount() const override { return 0; }
    QAccessibleInterface *child(int) const override { return nullptr; }
    int indexOfChild(const QAccessibleInterface *) const override { return -1; }
    QRect rect() const override
    {
        if (!pane() || !pane()->window()) return {};
        const QRectF r = pane()->mapRectToScene(QRectF(0, 0, pane()->width(), pane()->height()));
        return QRect(pane()->window()->mapToGlobal(r.topLeft().toPoint()), r.size().toSize());
    }
    QAccessible::Role role() const override
    {
#ifdef Q_OS_MACOS
        return QAccessible::EditableText; // a text area there, which is what other terminals are
#else
        return QAccessible::Terminal;
#endif
    }
    QAccessible::State state() const override
    {
        QAccessible::State s;
        s.focusable = s.multiLine = s.readOnly = s.selectableText = true;
        s.focused = pane() && pane()->hasActiveFocus();
        s.active = s.focused;
        s.invisible = !pane() || !pane()->isVisible();
        return s;
    }
    QString text(QAccessible::Text t) const override
    {
        if (!pane()) return {};
        if (t == QAccessible::Name) return pane()->title();
        if (t == QAccessible::Description) return pane()->currentDirectory();
        if (t == QAccessible::Value) return all();
        return {};
    }

    // The end of the scrollback; nobody reads a hundred thousand lines this way.
    QString all() const
    {
        if (!pane()) return {};
        if (m_at != pane()->contentStamp()) {
            m_at = pane()->contentStamp();
            const QString t = pane()->screenText();
            qsizetype from = t.size();
            for (int n = 0; n < 2000 && from > 0; ++n) from = t.lastIndexOf('\n', from - 1);
            m_text = from > 0 ? t.mid(from + 1) : t;
        }
        return m_text;
    }
    void selection(int, int *from, int *to) const override
    {
        *from = *to = 0;
        const QString s = pane() ? pane()->selectedText() : QString();
        if (s.isEmpty()) return;
        // Where it is, not where the same words are. The part before the text we show does not count.
        const qsizetype size = all().size(), at = size - pane()->textAfter(false);
        *from = int(qBound<qsizetype>(0, at, size));
        *to = int(qBound<qsizetype>(0, at + s.size(), size));
    }
    int selectionCount() const override
    {
        int from = 0, to = 0;
        selection(0, &from, &to);
        return to > from ? 1 : 0;
    }
    void addSelection(int, int) override {}
    void removeSelection(int) override { if (pane()) pane()->clearSelection(); }
    void setSelection(int, int, int) override {}
    int cursorPosition() const override { return pane() ? int(qMax<qsizetype>(0, all().size() - pane()->textAfter(true))) : 0; }
    void setCursorPosition(int) override {}
    QString text(int from, int to) const override { return all().mid(from, to - from); }
    int characterCount() const override { return int(all().size()); }
    QRect characterRect(int) const override { return rect(); }
    int offsetAtPoint(const QPoint &) const override { return -1; }
    void scrollToSubstring(int, int) override {}
    QString attributes(int, int *from, int *to) const override { *from = 0; *to = characterCount(); return {}; }

private:
    mutable QString m_text;
    mutable quint64 m_at = 0;
};

QAccessibleInterface *make(const QString &, QObject *o)
{
    if (auto *t = qobject_cast<TerminalView *>(o)) return new PaneAccess(t);
    return nullptr;
}
}

void TerminalView::installAccess() { QAccessible::installFactory(make); }

void TerminalView::tellAccess()
{
    ++m_stamp;
    if (!QAccessible::isActive() || !hasActiveFocus()) return;
    QAccessibleEvent e(this, QAccessible::VisibleDataChanged);
    QAccessible::updateAccessibility(&e);
    const QPoint at(m_cursor.viewport_x, m_cursor.viewport_y);
    if (std::exchange(m_toldCursor, at) == at) return;
    auto *a = QAccessible::queryAccessibleInterface(this);
    if (!a || !a->textInterface()) return;
    QAccessibleTextCursorEvent moved(this, a->textInterface()->cursorPosition());
    QAccessible::updateAccessibility(&moved);
}

// How much text there is from the cursor, or from where the selection begins, to the end. Counted from
// there, because the end is near and the scrollback is long.
qsizetype TerminalView::textAfter(bool cursor) const
{
    GhosttySelection all{}, part{};
    if (ghostty_terminal_select_all(m_term, &all) != GHOSTTY_SUCCESS) return 0;
    GhosttyPointCoordinate from{}, end{};
    if (cursor) {
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
        uint16_t x = 0, y = 0;
        ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &x);
        ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
        pt.value.coordinate = {x, y};
        part = all;
        if (ghostty_terminal_grid_ref(m_term, pt, &part.start) != GHOSTTY_SUCCESS) return 0;
    } else {
        GhosttySelection chosen{};
        if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &chosen) != GHOSTTY_SUCCESS) return 0;
        part = all;
        part.start = chosen.start;
        GhosttyPointCoordinate a{}, b{}; // it may have been drawn backwards
        ghostty_terminal_point_from_grid_ref(m_term, &chosen.start, GHOSTTY_POINT_TAG_SCREEN, &a);
        ghostty_terminal_point_from_grid_ref(m_term, &chosen.end, GHOSTTY_POINT_TAG_SCREEN, &b);
        if (b.y < a.y || (b.y == a.y && b.x < a.x)) part.start = chosen.end;
        if (chosen.rectangle) { // its first line begins at the left edge of it
            GhosttyPoint pt{};
            pt.tag = GHOSTTY_POINT_TAG_SCREEN;
            pt.value.coordinate = {qMin(a.x, b.x), qMin(a.y, b.y)};
            ghostty_terminal_grid_ref(m_term, pt, &part.start);
        }
    }
    ghostty_terminal_point_from_grid_ref(m_term, &part.start, GHOSTTY_POINT_TAG_SCREEN, &from);
    ghostty_terminal_point_from_grid_ref(m_term, &part.end, GHOSTTY_POINT_TAG_SCREEN, &end);
    if (from.y > end.y || (from.y == end.y && from.x > end.x)) return 0; // behind all text
    return selectionText(&part).size();
}

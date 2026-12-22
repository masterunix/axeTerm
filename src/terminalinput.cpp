// itCRT - keyboard, mouse, selection, links and search. GPL-3.0-or-later.
#include "terminalview.h"
#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStyleHints>
#include <QUrl>
#include <cmath>

#ifdef Q_OS_MACOS
static constexpr bool kMac = true;
static constexpr auto kCtrl = Qt::MetaModifier, kSuper = Qt::ControlModifier;
#else
static constexpr bool kMac = false;
static constexpr auto kCtrl = Qt::ControlModifier, kSuper = Qt::MetaModifier;
#endif

static GhosttyMods toMods(Qt::KeyboardModifiers m)
{
    return GhosttyMods((m & Qt::ShiftModifier ? GHOSTTY_MODS_SHIFT : 0) | (m & kCtrl ? GHOSTTY_MODS_CTRL : 0)
                       | (m & Qt::AltModifier ? GHOSTTY_MODS_ALT : 0) | (m & kSuper ? GHOSTTY_MODS_SUPER : 0));
}

// The unshifted US character for a key, so that ctrl+letter works on any layout.
static char32_t baseChar(const QKeyEvent *e)
{
    const int k = e->key();
    if (k >= Qt::Key_A && k <= Qt::Key_Z) return char32_t(k - Qt::Key_A + 'a');
    static const QByteArray shifted = "!@#$%^&*()_+{}|:\"<>?~", plain = "1234567890-=[]\\;',./`";
    if (k < 0x80) {
        const qsizetype i = shifted.indexOf(char(k));
        return char32_t(i >= 0 ? plain[i] : char(k));
    }
#ifndef Q_OS_MACOS
    // evdev codes offset by eight, the same under Wayland and X11.
    static const char row1[] = "1234567890-=", row2[] = "qwertyuiop[]", row3[] = "asdfghjkl;'`", row4[] = "\\zxcvbnm,./";
    const quint32 s = e->nativeScanCode();
    if (s >= 10 && s <= 21) return char32_t(row1[s - 10]);
    if (s >= 24 && s <= 35) return char32_t(row2[s - 24]);
    if (s >= 38 && s <= 49) return char32_t(row3[s - 38]);
    if (s >= 51 && s <= 61) return char32_t(row4[s - 51]);
#endif
    return 0;
}

static GhosttyKey toKey(const QKeyEvent *e, char32_t base)
{
    const int k = e->key();
    const bool pad = e->modifiers() & Qt::KeypadModifier;
    if (pad && !kMac) {
        if (k >= Qt::Key_0 && k <= Qt::Key_9) return GhosttyKey(GHOSTTY_KEY_NUMPAD_0 + (k - Qt::Key_0));
        switch (k) {
        case Qt::Key_Plus: return GHOSTTY_KEY_NUMPAD_ADD;
        case Qt::Key_Minus: return GHOSTTY_KEY_NUMPAD_SUBTRACT;
        case Qt::Key_Asterisk: return GHOSTTY_KEY_NUMPAD_MULTIPLY;
        case Qt::Key_Slash: return GHOSTTY_KEY_NUMPAD_DIVIDE;
        case Qt::Key_Period: return GHOSTTY_KEY_NUMPAD_DECIMAL;
        case Qt::Key_Enter: return GHOSTTY_KEY_NUMPAD_ENTER;
        default: break;
        }
    }
    if (k >= Qt::Key_F1 && k <= Qt::Key_F25) return GhosttyKey(GHOSTTY_KEY_F1 + (k - Qt::Key_F1));
    switch (k) {
    case Qt::Key_Return: return GHOSTTY_KEY_ENTER;
    case Qt::Key_Enter: return GHOSTTY_KEY_NUMPAD_ENTER;
    case Qt::Key_Tab: case Qt::Key_Backtab: return GHOSTTY_KEY_TAB;
    case Qt::Key_Backspace: return GHOSTTY_KEY_BACKSPACE;
    case Qt::Key_Escape: return GHOSTTY_KEY_ESCAPE;
    case Qt::Key_Space: return GHOSTTY_KEY_SPACE;
    case Qt::Key_Delete: return GHOSTTY_KEY_DELETE;
    case Qt::Key_Insert: return GHOSTTY_KEY_INSERT;
    case Qt::Key_Home: return GHOSTTY_KEY_HOME;
    case Qt::Key_End: return GHOSTTY_KEY_END;
    case Qt::Key_PageUp: return GHOSTTY_KEY_PAGE_UP;
    case Qt::Key_PageDown: return GHOSTTY_KEY_PAGE_DOWN;
    case Qt::Key_Up: return GHOSTTY_KEY_ARROW_UP;
    case Qt::Key_Down: return GHOSTTY_KEY_ARROW_DOWN;
    case Qt::Key_Left: return GHOSTTY_KEY_ARROW_LEFT;
    case Qt::Key_Right: return GHOSTTY_KEY_ARROW_RIGHT;
    case Qt::Key_Shift: return GHOSTTY_KEY_SHIFT_LEFT;
    case Qt::Key_Control: return kMac ? GHOSTTY_KEY_META_LEFT : GHOSTTY_KEY_CONTROL_LEFT;
    case Qt::Key_Meta: return kMac ? GHOSTTY_KEY_CONTROL_LEFT : GHOSTTY_KEY_META_LEFT;
    case Qt::Key_Alt: return GHOSTTY_KEY_ALT_LEFT;
    case Qt::Key_AltGr: return GHOSTTY_KEY_ALT_RIGHT;
    case Qt::Key_CapsLock: return GHOSTTY_KEY_CAPS_LOCK;
    case Qt::Key_NumLock: return GHOSTTY_KEY_NUM_LOCK;
    case Qt::Key_Menu: return GHOSTTY_KEY_CONTEXT_MENU;
    case Qt::Key_Pause: return GHOSTTY_KEY_PAUSE;
    case Qt::Key_Print: return GHOSTTY_KEY_PRINT_SCREEN;
    case Qt::Key_ScrollLock: return GHOSTTY_KEY_SCROLL_LOCK;
    default: break;
    }
    if (base >= 'a' && base <= 'z') return GhosttyKey(GHOSTTY_KEY_A + (base - 'a'));
    if (base >= '0' && base <= '9') return GhosttyKey(GHOSTTY_KEY_DIGIT_0 + (base - '0'));
    switch (base) {
    case '`': return GHOSTTY_KEY_BACKQUOTE;
    case '\\': return GHOSTTY_KEY_BACKSLASH;
    case '[': return GHOSTTY_KEY_BRACKET_LEFT;
    case ']': return GHOSTTY_KEY_BRACKET_RIGHT;
    case ',': return GHOSTTY_KEY_COMMA;
    case '=': return GHOSTTY_KEY_EQUAL;
    case '-': return GHOSTTY_KEY_MINUS;
    case '.': return GHOSTTY_KEY_PERIOD;
    case '\'': return GHOSTTY_KEY_QUOTE;
    case ';': return GHOSTTY_KEY_SEMICOLON;
    case '/': return GHOSTTY_KEY_SLASH;
    default: return GHOSTTY_KEY_UNIDENTIFIED;
    }
}

void TerminalView::key(QKeyEvent *e, GhosttyKeyAction action)
{
    e->accept();
    const bool modifier = e->key() == Qt::Key_Shift || e->key() == Qt::Key_Control || e->key() == Qt::Key_Alt
        || e->key() == Qt::Key_Meta || e->key() == Qt::Key_AltGr || e->key() == Qt::Key_CapsLock;
    if (m_waitKey) {
        if (action == GHOSTTY_KEY_ACTION_PRESS && !modifier) emit finished(0);
        return;
    }
    if (e->key() == Qt::Key_unknown) return;
    if (e->key() == Qt::Key_Control && !m_lastMouse.isNull()) // ctrl reveals links
        updateLink(m_lastMouse, action == GHOSTTY_KEY_ACTION_RELEASE ? Qt::KeyboardModifiers() : Qt::ControlModifier);

    const char32_t base = baseChar(e);
    GhosttyMods mods = toMods(e->modifiers());
    QString text = e->text();
    const bool alt = mods & GHOSTTY_MODS_ALT;
    const bool control = !text.isEmpty() && (text.at(0) < QChar(0x20) || text.at(0) == QChar(0x7f));
    if (control || (kMac && alt && Config::instance()->value("option-as-alt").toBool())) {
        text = base ? QString(QChar(ushort(base))) : QString();
        if (mods & GHOSTTY_MODS_SHIFT) text = text.toUpper();
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Tab || e->key() == Qt::Key_Backtab
            || e->key() == Qt::Key_Backspace || e->key() == Qt::Key_Escape || e->key() == Qt::Key_Delete)
            text.clear();
    }

    uint8_t kitty = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_KITTY_KEYBOARD_FLAGS, &kitty);
    bool other = false;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_MODIFY_OTHER_KEYS_STATE_2, &other);

    QByteArray out;
    if (e->key() == Qt::Key_Return && mods == GHOSTTY_MODS_SHIFT && !kitty && !other) {
        // Without a modern keyboard protocol there is no code for shift+enter.
        // ESC CR is the one zsh, fish, Claude Code and friends read as "new
        // line, do not submit".
        if (action != GHOSTTY_KEY_ACTION_RELEASE) out = "\x1b\r";
    } else {
        ghostty_key_encoder_set_from_terminal(m_keyEnc, m_term);
        ghostty_key_event_set_action(m_keyEv, action);
        ghostty_key_event_set_key(m_keyEv, toKey(e, base));
        ghostty_key_event_set_mods(m_keyEv, mods);
        const QByteArray utf8 = text.toUtf8();
        const bool usedShift = (mods & GHOSTTY_MODS_SHIFT) && !text.isEmpty() && base && text != QString(QChar(ushort(base)));
        ghostty_key_event_set_consumed_mods(m_keyEv, usedShift ? GHOSTTY_MODS_SHIFT : 0);
        ghostty_key_event_set_utf8(m_keyEv, {reinterpret_cast<const uint8_t *>(utf8.constData()), size_t(utf8.size())});
        ghostty_key_event_set_unshifted_codepoint(m_keyEv, base);
        ghostty_key_event_set_composing(m_keyEv, !m_preedit.isEmpty());
        uint8_t buf[256];
        size_t n = 0;
        if (ghostty_key_encoder_encode(m_keyEnc, m_keyEv, buf, sizeof buf, &n) == GHOSTTY_SUCCESS)
            out = QByteArray(reinterpret_cast<char *>(buf), qsizetype(n));
    }
    if (out.isEmpty()) return;
    if (action != GHOSTTY_KEY_ACTION_RELEASE && !modifier) {
        if (m_hasSelection) setSelection(nullptr);
        scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM, 0);
        m_blinkOn = true;
        m_blink.start();
        m_lastInput.start();
        setCursor(Qt::BlankCursor); // back as soon as the mouse moves
    }
    writePty(out);
    emit typed(out);
}

void TerminalView::inputMethodEvent(QInputMethodEvent *e)
{
    m_preedit = e->preeditString();
    emit preeditChanged();
    if (!e->commitString().isEmpty()) {
        const QByteArray b = e->commitString().toUtf8();
        scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM, 0);
        writePty(b);
        emit typed(b);
    }
    e->accept();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery q) const
{
    switch (q) {
    case Qt::ImEnabled: return true;
    case Qt::ImCursorRectangle: return cursorRect();
    case Qt::ImHints: return int(Qt::ImhNoAutoUppercase | Qt::ImhNoPredictiveText | Qt::ImhSensitiveData);
    default: return QQuickItem::inputMethodQuery(q);
    }
}

void TerminalView::focusInEvent(QFocusEvent *e)
{
    QQuickItem::focusInEvent(e);
    if (mode(GHOSTTY_MODE_FOCUS_EVENT)) writePty("\x1b[I");
    m_blinkOn = true;
    m_lastInput.start();
    m_blink.start();
    damage(true);
}

void TerminalView::focusOutEvent(QFocusEvent *e)
{
    QQuickItem::focusOutEvent(e);
    if (mode(GHOSTTY_MODE_FOCUS_EVENT)) writePty("\x1b[O");
    m_blink.stop();
    m_blinkOn = true;
    damage(true);
}

// ---- mouse -----------------------------------------------------------------

QPoint TerminalView::cellAt(QPointF pos, bool clamp) const
{
    int x = int(std::floor((pos.x() * m_dpr - m_pad) / m_font->cellWidth()));
    int y = int(std::floor((pos.y() * m_dpr - m_pad) / m_font->cellHeight()));
    if (clamp) return {qBound(0, x, m_cols - 1), qBound(0, y, m_rows - 1)};
    return {x, y};
}

bool TerminalView::mouseTracked(Qt::KeyboardModifiers mods) const
{
    if (mods & Qt::ShiftModifier) return false; // shift always means "select"
    bool on = false;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, &on);
    return on;
}

bool TerminalView::sendMouse(GhosttyMouseAction action, int button, QPointF pos, Qt::KeyboardModifiers mods, bool anyPressed)
{
    ghostty_mouse_encoder_set_from_terminal(m_mouseEnc, m_term);
    auto size = GHOSTTY_INIT_SIZED(GhosttyMouseEncoderSize);
    size.screen_width = uint32_t(width() * m_dpr);
    size.screen_height = uint32_t(height() * m_dpr);
    size.cell_width = uint32_t(m_font->cellWidth());
    size.cell_height = uint32_t(m_font->cellHeight());
    size.padding_left = size.padding_top = size.padding_right = size.padding_bottom = uint32_t(m_pad);
    ghostty_mouse_encoder_set(m_mouseEnc, GHOSTTY_MOUSE_ENCODER_OPT_SIZE, &size);
    ghostty_mouse_encoder_set(m_mouseEnc, GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &anyPressed);
    const bool track = true;
    ghostty_mouse_encoder_set(m_mouseEnc, GHOSTTY_MOUSE_ENCODER_OPT_TRACK_LAST_CELL, &track);
    ghostty_mouse_event_set_action(m_mouseEv, action);
    if (button) ghostty_mouse_event_set_button(m_mouseEv, GhosttyMouseButton(button));
    else ghostty_mouse_event_clear_button(m_mouseEv);
    ghostty_mouse_event_set_mods(m_mouseEv, toMods(mods));
    ghostty_mouse_event_set_position(m_mouseEv, {float(pos.x() * m_dpr), float(pos.y() * m_dpr)});
    uint8_t buf[128];
    size_t n = 0;
    if (ghostty_mouse_encoder_encode(m_mouseEnc, m_mouseEv, buf, sizeof buf, &n) != GHOSTTY_SUCCESS || !n) return false;
    writePty(QByteArray(reinterpret_cast<char *>(buf), qsizetype(n)));
    return true;
}

static int toButton(Qt::MouseButton b)
{
    return b == Qt::LeftButton ? GHOSTTY_MOUSE_BUTTON_LEFT : b == Qt::RightButton ? GHOSTTY_MOUSE_BUTTON_RIGHT
        : b == Qt::MiddleButton ? GHOSTTY_MOUSE_BUTTON_MIDDLE : 0;
}

bool TerminalView::gestureEvent(GhosttySelectionGestureEventType type, QPointF pos, Qt::KeyboardModifiers mods)
{
    GhosttySelectionGestureEvent ev = m_gestureEv[type];
    const QPoint c = cellAt(pos);
    GhosttyPoint pt{};
    pt.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    pt.value.coordinate = {uint16_t(c.x()), uint32_t(c.y())};
    GhosttyGridRef ref{};
    if (ghostty_terminal_grid_ref(m_term, pt, &ref) != GHOSTTY_SUCCESS) return false;
    const GhosttySurfacePosition p{pos.x() * m_dpr, pos.y() * m_dpr};
    if (type != GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_AUTOSCROLL_TICK)
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &p);
    if (type == GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS) {
        const uint64_t now = uint64_t(m_age.nsecsElapsed());
        const uint64_t gap = uint64_t(QGuiApplication::styleHints()->mouseDoubleClickInterval()) * 1'000'000;
        const double dist = m_font->cellWidth();
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &now);
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_INTERVAL_NS, &gap);
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_DISTANCE, &dist);
    } else if (type != GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE) {
        const bool block = mods & Qt::AltModifier;
        GhosttySelectionGestureGeometry g{};
        g.columns = uint32_t(m_cols);
        g.cell_width = uint32_t(m_font->cellWidth());
        g.padding_left = uint32_t(m_pad);
        g.screen_height = uint32_t(height() * m_dpr);
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_RECTANGLE, &block);
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &g);
        if (type == GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_AUTOSCROLL_TICK)
            ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_VIEWPORT, &pt.value.coordinate);
    }
    GhosttySelection sel{};
    const GhosttyResult r = ghostty_selection_gesture_event(m_gesture, m_term, ev, &sel);
    if (r == GHOSTTY_SUCCESS) { setSelection(&sel); return true; }
    if (r == GHOSTTY_NO_VALUE && type != GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE && m_hasSelection) setSelection(nullptr);
    return false;
}

void TerminalView::mousePressEvent(QMouseEvent *e)
{
    forceActiveFocus(Qt::MouseFocusReason);
    unsetCursor();
    m_lastMouse = e->position();
    m_pressed = e->buttons();
    e->accept();
    updateLink(e->position(), e->modifiers());
    if (e->button() == Qt::LeftButton && !m_link.isEmpty()) {
        // Files are shown, not run; everything else goes to its own handler.
        const QUrl url = QUrl::fromUserInput(m_link, currentDirectory(), QUrl::AssumeLocalFile);
        static const QStringList safe = {"http", "https", "mailto", "file"};
        if (safe.contains(url.scheme()))
            QDesktopServices::openUrl(url.isLocalFile() && !QFileInfo(url.toLocalFile()).isDir()
                                          ? QUrl::fromLocalFile(QFileInfo(url.toLocalFile()).absolutePath()) : url);
        m_pressed = {};
        return;
    }
    if (mouseTracked(e->modifiers())) {
        sendMouse(GHOSTTY_MOUSE_ACTION_PRESS, toButton(e->button()), e->position(), e->modifiers(), true);
        return;
    }
    if (e->button() == Qt::LeftButton) {
        m_selecting = true;
        gestureEvent(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS, e->position(), e->modifiers());
    } else if (e->button() == Qt::MiddleButton) {
        pasteSelection();
    } else if (e->button() == Qt::RightButton) {
        emit contextMenuRequested(e->position().x(), e->position().y());
    }
}

void TerminalView::mouseMoveEvent(QMouseEvent *e)
{
    m_lastMouse = e->position();
    if (m_selecting) {
        gestureEvent(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG, e->position(), e->modifiers());
        const bool outside = e->position().y() < 0 || e->position().y() > height();
        if (outside != m_scrollTimer.isActive()) outside ? m_scrollTimer.start() : m_scrollTimer.stop();
    } else if (m_pressed && mouseTracked(e->modifiers())) {
        const int b = m_pressed & Qt::LeftButton ? GHOSTTY_MOUSE_BUTTON_LEFT
            : m_pressed & Qt::MiddleButton       ? GHOSTTY_MOUSE_BUTTON_MIDDLE : GHOSTTY_MOUSE_BUTTON_RIGHT;
        sendMouse(GHOSTTY_MOUSE_ACTION_MOTION, b, e->position(), e->modifiers(), true);
    }
}

void TerminalView::mouseReleaseEvent(QMouseEvent *e)
{
    m_scrollTimer.stop();
    if (m_selecting) {
        m_selecting = false;
        gestureEvent(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE, e->position(), e->modifiers());
        if (m_hasSelection) {
            const QString t = selectionText(nullptr);
            auto *cb = QGuiApplication::clipboard();
            if (cb->supportsSelection()) cb->setText(t, QClipboard::Selection);
            if (Config::instance()->value("copy-on-select").toBool()) cb->setText(t);
        }
    } else if (m_pressed && mouseTracked(e->modifiers())) {
        sendMouse(GHOSTTY_MOUSE_ACTION_RELEASE, toButton(e->button()), e->position(), e->modifiers(), e->buttons());
    }
    m_pressed = e->buttons();
}

void TerminalView::hoverMoveEvent(QHoverEvent *e)
{
    if (e->position() == m_lastMouse) return;
    m_lastMouse = e->position();
    updateLink(e->position(), e->modifiers());
    if (m_link.isEmpty()) {
        const bool tracked = mouseTracked(e->modifiers());
        setCursor(tracked ? Qt::ArrowCursor : Qt::IBeamCursor);
        if (tracked) sendMouse(GHOSTTY_MOUSE_ACTION_MOTION, 0, e->position(), e->modifiers(), false);
    }
}

void TerminalView::hoverLeaveEvent(QHoverEvent *)
{
    m_lastMouse = {};
    updateLink({-1, -1}, {});
}

void TerminalView::wheelEvent(QWheelEvent *e)
{
    e->accept();
    if (e->modifiers() & Qt::ControlModifier) {
        m_wheel += e->angleDelta().y() / 120.0;
        if (std::abs(m_wheel) >= 1) { zoomFont(m_wheel > 0 ? 1 : -1); m_wheel = 0; }
        return;
    }
    const double lines = e->pixelDelta().isNull()
        ? e->angleDelta().y() / 120.0 * Config::instance()->value("scroll-multiplier").toDouble()
        : e->pixelDelta().y() * m_dpr / m_font->cellHeight();
    if ((lines > 0) != (m_wheel > 0)) m_wheel = 0;
    m_wheel += lines;
    const int n = int(m_wheel);
    if (!n) return;
    m_wheel -= n;
    if (mouseTracked(e->modifiers())) {
        for (int i = 0; i < std::abs(n); ++i)
            sendMouse(GHOSTTY_MOUSE_ACTION_PRESS, n > 0 ? GHOSTTY_MOUSE_BUTTON_FOUR : GHOSTTY_MOUSE_BUTTON_FIVE, e->position(), e->modifiers(), false);
        return;
    }
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    if (screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE) {
        // Pagers without mouse support still expect the wheel to move.
        if (!mode(GHOSTTY_MODE_MOUSE_ALTERNATE_SCROLL)) return;
        const bool app = mode(GHOSTTY_MODE_CURSOR_KEYS);
        writePty(QByteArray(n > 0 ? (app ? "\x1bOA" : "\x1b[A") : (app ? "\x1bOB" : "\x1b[B")).repeated(std::abs(n)));
        return;
    }
    scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA, -n);
}

void TerminalView::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls() || e->mimeData()->hasText()) e->acceptProposedAction();
}

void TerminalView::dropEvent(QDropEvent *e)
{
    QStringList parts;
    for (const QUrl &u : e->mimeData()->urls()) {
        if (!u.isLocalFile()) { parts << u.toString(); continue; }
        QString p = u.toLocalFile();
        static const QRegularExpression plain("^[A-Za-z0-9_./~+@%:,=-]+$");
        if (!plain.match(p).hasMatch()) p = '\'' + p.replace('\'', "'\\''") + '\'';
        parts << p;
    }
    pasteText(parts.isEmpty() ? e->mimeData()->text() : parts.join(' ') + ' ');
    forceActiveFocus();
    e->acceptProposedAction();
}

// ---- selection and clipboard -------------------------------------------------

void TerminalView::setSelection(const GhosttySelection *s)
{
    ghostty_terminal_set(m_term, GHOSTTY_TERMINAL_OPT_SELECTION, s);
    const bool had = std::exchange(m_hasSelection, s != nullptr);
    if (had != m_hasSelection) emit selectionChanged();
    damage(true);
}

QString TerminalView::selectionText(const GhosttySelection *s) const
{
    GhosttySelection current{};
    if (!s) {
        if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &current) != GHOSTTY_SUCCESS) return {};
        s = &current;
    }
    GhosttyFormatter f = nullptr;
    if (ghostty_formatter_terminal_new(nullptr, &f, m_term) != GHOSTTY_SUCCESS) return {};
    const GhosttyFormatterFormat plain = GHOSTTY_FORMATTER_FORMAT_PLAIN;
    const bool yes = true;
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_EMIT, &plain);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_UNWRAP, &yes);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_TRIM, &yes);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_SELECTION, s);
    uint8_t *p = nullptr;
    size_t n = 0;
    QString out;
    if (ghostty_formatter_format_alloc(f, nullptr, &p, &n) == GHOSTTY_SUCCESS) {
        out = QString::fromUtf8(reinterpret_cast<const char *>(p), qsizetype(n));
        ghostty_free(nullptr, p, n);
    }
    ghostty_formatter_free(f);
    return out;
}

void TerminalView::copy()
{
    if (m_hasSelection) QGuiApplication::clipboard()->setText(selectionText(nullptr));
}

void TerminalView::paste() { pasteText(QGuiApplication::clipboard()->text()); }

void TerminalView::pasteSelection()
{
    auto *cb = QGuiApplication::clipboard();
    pasteText(cb->text(cb->supportsSelection() ? QClipboard::Selection : QClipboard::Clipboard));
}

void TerminalView::pasteText(const QString &text, bool confirmed)
{
    if (text.isEmpty()) return;
    QByteArray in = text.toUtf8();
    const bool bracketed = mode(GHOSTTY_MODE_BRACKETED_PASTE);
    if (!confirmed && !bracketed && Config::instance()->value("paste-protection").toBool()
        && !ghostty_paste_is_safe(in.constData(), size_t(in.size()))) {
        emit pasteNeedsConfirmation(text);
        return;
    }
    QByteArray out(in.size() + 64, Qt::Uninitialized);
    size_t n = 0;
    if (ghostty_paste_encode(in.data(), size_t(in.size()), bracketed, reinterpret_cast<uint8_t *>(out.data()), size_t(out.size()), &n) != GHOSTTY_SUCCESS)
        return;
    out.truncate(qsizetype(n));
    scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM, 0);
    writePty(out);
    emit typed(out);
}

void TerminalView::selectAll()
{
    GhosttySelection s{};
    if (ghostty_terminal_select_all(m_term, &s) == GHOSTTY_SUCCESS) setSelection(&s);
}

bool TerminalView::copyLastOutput()
{
    // The newest mark is the prompt we are sitting at, so look one further back.
    int skip = m_commandRunning ? 0 : 1;
    for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
        if (skip-- > 0) continue;
        GhosttyPointCoordinate at{};
        if (ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) return false;
        // The output starts somewhere below the prompt line(s).
        for (uint32_t dy = 1; dy < 40; ++dy) {
            GhosttyPoint pt{};
            pt.tag = GHOSTTY_POINT_TAG_SCREEN;
            pt.value.coordinate = {0, at.y + dy};
            GhosttyGridRef ref{};
            GhosttySelection s{};
            if (ghostty_terminal_grid_ref(m_term, pt, &ref) != GHOSTTY_SUCCESS) return false;
            if (ghostty_terminal_select_output(m_term, &ref, &s) != GHOSTTY_SUCCESS) continue;
            setSelection(&s);
            copy();
            return true;
        }
        return false;
    }
    return false;
}

QString TerminalView::screenText() const
{
    GhosttySelection s{};
    if (ghostty_terminal_select_all(m_term, &s) != GHOSTTY_SUCCESS) return {};
    return selectionText(&s);
}

// ---- scrolling ----------------------------------------------------------------

void TerminalView::scrollBy(GhosttyTerminalScrollViewportTag tag, qint64 delta)
{
    GhosttyTerminalScrollViewport v{};
    v.tag = tag;
    if (tag == GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA_PROMPT) v.value.delta_prompt = delta;
    else if (tag == GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW) v.value.row = size_t(qMax<qint64>(0, delta));
    else v.value.delta = delta;
    ghostty_terminal_scroll_viewport(m_term, v);
    damage();
}

void TerminalView::scrollPages(double pages) { scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA, qint64(pages * (m_rows - 1))); }
void TerminalView::scrollToEdge(bool top) { scrollBy(top ? GHOSTTY_TERMINAL_SCROLL_VIEWPORT_TOP : GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM, 0); }
void TerminalView::jumpPrompt(int delta) { scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA_PROMPT, delta); }

void TerminalView::scrollTo(double fraction)
{
    GhosttyTerminalScrollbar b{};
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &b);
    scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW, qint64(qBound(0.0, fraction, 1.0) * double(b.total)));
}

void TerminalView::clearScreen()
{
    // Drop history and let the shell repaint its prompt at the top.
    static const char seq[] = "\x1b[3J";
    vt(seq, sizeof seq - 1);
    if (busyProcess().isEmpty()) writePty("\x0c");
    damage(true);
}

void TerminalView::resetTerminal()
{
    ghostty_terminal_reset(m_term);
    damage(true);
    writePty("\x0c");
}

// ---- links ----------------------------------------------------------------------

QString TerminalView::linkAt(QPoint cell, QList<Span> *spans) const
{
    auto refAt = [&](int x, int y, GhosttyGridRef &r) {
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_VIEWPORT;
        pt.value.coordinate = {uint16_t(x), uint32_t(y)};
        return ghostty_terminal_grid_ref(m_term, pt, &r) == GHOSTTY_SUCCESS;
    };
    auto uriAt = [&](int x, int y) -> QByteArray {
        GhosttyGridRef r{};
        uint8_t buf[2048];
        size_t n = 0;
        if (!refAt(x, y, r) || ghostty_grid_ref_hyperlink_uri(&r, buf, sizeof buf, &n) != GHOSTTY_SUCCESS || !n) return {};
        return QByteArray(reinterpret_cast<char *>(buf), qsizetype(n));
    };
    if (const QByteArray uri = uriAt(cell.x(), cell.y()); !uri.isEmpty()) {
        for (int y = qMax(0, cell.y() - 4); y < qMin(m_rows, cell.y() + 5); ++y) {
            int from = -1;
            for (int x = 0; x <= m_cols; ++x) {
                const bool in = x < m_cols && uriAt(x, y) == uri;
                if (in && from < 0) from = x;
                if (!in && from >= 0) { spans->append({y, from, x - 1, false}); from = -1; }
            }
        }
        return QString::fromUtf8(uri);
    }

    // Plain text: join soft-wrapped rows, then look for something URL-shaped.
    auto wraps = [&](int y) {
        GhosttyGridRef r{};
        GhosttyRow row = 0;
        bool w = false;
        return y >= 0 && y < m_rows && refAt(0, y, r) && ghostty_grid_ref_row(&r, &row) == GHOSTTY_SUCCESS
            && ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &w) == GHOSTTY_SUCCESS && w;
    };
    int first = cell.y(), last = cell.y();
    while (first > 0 && wraps(first - 1)) --first;
    while (last < m_rows - 1 && wraps(last)) ++last;
    QString text;
    for (int y = first; y <= last; ++y) {
        for (int x = 0; x < m_cols; ++x) {
            GhosttyGridRef r{};
            GhosttyCell c = 0;
            uint32_t cp = 0;
            if (refAt(x, y, r) && ghostty_grid_ref_cell(&r, &c) == GHOSTTY_SUCCESS) ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
            text += cp >= 0x20 && cp < 0xFFFF ? QChar(ushort(cp)) : QChar(' '); // one unit per cell
        }
    }
    static const QRegularExpression re(QStringLiteral(
        R"((?:https?://|file://|mailto:)[^\s<>"'`│┃║]+|(?<![\w./~-])(?:~|\.{1,2})?/[\w.+@%-]+(?:/[\w.+@%-]+)*(?::\d+)?)"));
    const int at = (cell.y() - first) * m_cols + cell.x();
    for (auto it = re.globalMatch(text); it.hasNext();) {
        QString m;
        auto match = it.next();
        m = match.captured();
        // Trailing punctuation belongs to the sentence, unless it closes a bracket.
        while (!m.isEmpty() && (QStringLiteral(".,;:!?").contains(m.back()) || (m.back() == ')' && m.count('(') < m.count(')')) || m.back() == ']'))
            m.chop(1);
        const int from = int(match.capturedStart()), to = from + int(m.size()) - 1;
        if (at < from || at > to) continue;
        if (!m.contains("://") && !m.startsWith("mailto:")) {
            QString path = m;
            static const QRegularExpression line(":\\d+$");
            path.remove(line);
            if (path.startsWith('~')) path.replace(0, 1, QDir::homePath());
            const QFileInfo info(QDir(currentDirectory()), path);
            if (!info.exists()) return {};
            m = QUrl::fromLocalFile(info.absoluteFilePath()).toString();
        }
        for (int i = from; i <= to;) {
            const int row = i / m_cols, end = qMin(to, (row + 1) * m_cols - 1);
            spans->append({first + row, i % m_cols, end % m_cols, false});
            i = end + 1;
        }
        return m;
    }
    return {};
}

void TerminalView::updateLink(QPointF pos, Qt::KeyboardModifiers mods)
{
    QList<Span> spans;
    QString link;
    const QPoint c = cellAt(pos, false);
    if ((mods & Qt::ControlModifier) && c.x() >= 0 && c.y() >= 0 && c.x() < m_cols && c.y() < m_rows) link = linkAt(c, &spans);
    if (link == m_link && spans.size() == m_linkSpans.size()) return;
    m_link = link;
    m_linkSpans = spans;
    setCursor(link.isEmpty() ? Qt::IBeamCursor : Qt::PointingHandCursor);
    emit hoveredLinkChanged();
    damage(true);
}

// ---- search -----------------------------------------------------------------------

void TerminalView::search(const QString &needle)
{
    if (needle.isEmpty()) { endSearch(); return; }
    if (!m_search && ghostty_search_new(nullptr, &m_search, m_term) != GHOSTTY_SUCCESS) return;
    const QByteArray b = needle.toUtf8();
    const GhosttyString s{reinterpret_cast<const uint8_t *>(b.constData()), size_t(b.size())};
    ghostty_search_set(m_search, GHOSTTY_SEARCH_OPT_NEEDLE, &s);
    m_searchTimer.start();
    searchTick();
    if (m_searchTotal && !m_searchIndex) searchNext(true);
}

void TerminalView::searchTick()
{
    if (!m_search) return;
    QElapsedTimer t;
    t.start();
    GhosttySearchStatus st = GHOSTTY_SEARCH_STATUS_RUNNING;
    while (t.elapsed() < 6 && st != GHOSTTY_SEARCH_STATUS_COMPLETE) {
        if (ghostty_search_tick(m_search, &st) != GHOSTTY_SUCCESS) break;
        if (st == GHOSTTY_SEARCH_STATUS_FEED_REQUIRED && ghostty_search_feed(m_search) != GHOSTTY_SUCCESS) break;
    }
    if (st == GHOSTTY_SEARCH_STATUS_COMPLETE) m_searchTimer.stop();
    size_t total = 0, index = 0;
    ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_TOTAL_MATCHES, &total);
    const bool has = ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_SELECTED_INDEX, &index) == GHOSTTY_SUCCESS;
    m_searchTotal = int(total);
    m_searchIndex = has && total ? int(index) + 1 : 0;
    emit searchChanged();
    damage(true);
}

void TerminalView::searchNext(bool older)
{
    if (!m_search) return;
    older ? ghostty_search_select_next(m_search) : ghostty_search_select_prev(m_search);
    searchTick();
}

void TerminalView::endSearch()
{
    m_searchTimer.stop();
    if (m_search) ghostty_search_free(m_search);
    m_search = nullptr;
    m_matchSpans.clear();
    m_searchTotal = m_searchIndex = 0;
    emit searchChanged();
    damage(true);
}

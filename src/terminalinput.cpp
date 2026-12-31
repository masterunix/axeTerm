// axeTerm - keyboard, mouse, selection, links and search. GPL-3.0-or-later.
#include "terminalview.h"
#include "platform.h"
#include <QClipboard>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QProcess>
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

static QString quoted(QString p)
{
    static const QRegularExpression plain("^[A-Za-z0-9_./~+@%:,=-]+$");
    return plain.match(p).hasMatch() ? p : '\'' + p.replace('\'', "'\\''") + '\'';
}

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

static bool isRightAlt(const QKeyEvent *e)
{
#ifdef Q_OS_MACOS
    return e->nativeVirtualKey() == 0x3D;
#else
    return e->nativeScanCode() == 108 || e->key() == Qt::Key_AltGr; // the same on X11 and Wayland
#endif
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
    if (m_gate) { // what is typed here would be a command to tmux
        if (action == GHOSTTY_KEY_ACTION_PRESS && ((e->key() == Qt::Key_C && (e->modifiers() & kCtrl)) || e->key() == Qt::Key_Escape)) m_gate->detach();
        return;
    }
    if (m_copyMode) {
        if (action != GHOSTTY_KEY_ACTION_RELEASE && !modifier) copyModeKey(e);
        return;
    }
    if (e->key() == Qt::Key_Control && !m_lastMouse.isNull()) // ctrl reveals links
        updateLink(m_lastMouse, action == GHOSTTY_KEY_ACTION_RELEASE ? Qt::KeyboardModifiers() : Qt::ControlModifier);

    if (action != GHOSTTY_KEY_ACTION_RELEASE && !modifier && !m_suggestion.isEmpty()) {
        const QString rest = std::exchange(m_suggestion, {});
        emit suggestionChanged();
        if (harmless(rest) && (e->key() == Qt::Key_Right || e->key() == Qt::Key_End) && !(e->modifiers() & ~Qt::KeypadModifier)) { if (writeUser(rest.toUtf8())) emit typed(rest.toUtf8()); return; }
    }
    const char32_t base = baseChar(e);
    GhosttyMods mods = toMods(e->modifiers());
    if (e->key() == Qt::Key_Alt || e->key() == Qt::Key_AltGr) m_rightAlt = action != GHOSTTY_KEY_ACTION_RELEASE && isRightAlt(e);
    if (const QString side = config()->value("alt-side").toString(); side != "both" && (mods & GHOSTTY_MODS_ALT) && m_rightAlt != (side == "right")) mods &= GhosttyMods(~GHOSTTY_MODS_ALT);
    QString text = e->text();
    const bool alt = mods & GHOSTTY_MODS_ALT;
    const bool control = !text.isEmpty() && (text.at(0) < QChar(0x20) || text.at(0) == QChar(0x7f));
    if (control || (kMac && alt && config()->value("option-as-alt").toBool())) {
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
    if (action != GHOSTTY_KEY_ACTION_RELEASE) m_lastKey = QKeySequence(e->keyCombination()).toString() + "  " + QString::fromLatin1(out.toPercentEncoding("[]~;<> ")).replace("%1B", "ESC ");
    if (m_idle.isActive()) m_idle.start();
    if (m_readOnly) {
        if (action == GHOSTTY_KEY_ACTION_PRESS && !modifier) emit inputBlocked();
        return;
    }
    if (action != GHOSTTY_KEY_ACTION_RELEASE && !modifier) {
        startsTyping();
    }
    if (action == GHOSTTY_KEY_ACTION_PRESS && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !m_commandRunning) {
        const QStringList doubtful = config()->list("ask-before");
        const QString command = doubtful.isEmpty() || !shellJob().isEmpty() ? QString() : typedCommand();
        for (const QString &p : doubtful)
            if (!command.isEmpty() && QRegularExpression(p).match(command).hasMatch()) { emit commandDoubtful(command); return; }
    }
    if (!m_line.isEmpty() && action != GHOSTTY_KEY_ACTION_RELEASE && !modifier) { m_answered = true; m_asking.stop(); }
    if (action != GHOSTTY_KEY_ACTION_RELEASE && !modifier) m_unechoed = true;
    writePty(out);
    emit typed(out);
}

void TerminalView::startsTyping()
{
    const auto *cfg = config();
    if (m_hasSelection && cfg->value("selection-clear-on-typing").toBool()) setSelection(nullptr);
    if (cfg->value("scroll-on-keystroke").toBool()) scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM, 0);
    m_blinkOn = true;
    m_blink.start();
    m_lastInput.start();
    if (cfg->value("mouse-hide-while-typing").toBool()) setCursor(Qt::BlankCursor); // back as soon as the mouse moves
}

void TerminalView::inputMethodEvent(QInputMethodEvent *e)
{
    m_preedit = e->preeditString();
    emit preeditChanged();
    e->accept();
    if (!e->commitString().isEmpty()) {
        // The same rules as for keys
        if (m_waitKey) { emit finished(0); return; }
        if (m_copyMode) return;
        if (!std::exchange(m_suggestion, {}).isEmpty()) emit suggestionChanged(); // it went on from something else
        if (!m_readOnly && !m_gate) startsTyping();
        const QByteArray b = e->commitString().toUtf8();
        if (writeUser(b)) emit typed(b);
    }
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
    m_lastFocus = QDateTime::currentMSecsSinceEpoch();
    if (mode(GHOSTTY_MODE_FOCUS_EVENT) && !barred("focus") && m_tmuxPane.isEmpty()) writePty("\x1b[I");
    m_blinkOn = true;
    m_lastInput.start();
    m_blink.start();
    damage(true);
}

void TerminalView::focusOutEvent(QFocusEvent *e)
{
    QQuickItem::focusOutEvent(e);
    if (mode(GHOSTTY_MODE_FOCUS_EVENT) && !barred("focus") && m_tmuxPane.isEmpty()) {
        m_disturbed.start();
        writePty("\x1b[O");
    }
    m_blink.stop();
    m_blinkOn = true;
    damage(true);
}

// ---- mouse -----------------------------------------------------------------

QPointF TerminalView::meant(QPointF pos) const
{
    const double cw = m_font->cellWidth(), at = pos.x() * m_dpr - m_padX;
    const int x = int(std::floor(at / cw)), y = int(std::floor((pos.y() * m_dpr - m_padY) / m_font->cellHeight()));
    if (x < 0 || x >= m_cols || y < 0 || y >= m_lines.size() || m_lines[y].order.plain()) return pos;
    const Bidi &order = m_lines[y].order;
    const int column = order.first(order.meant(x)), left = order.shown(column); // both cells of one character stay side by side
    const double in = at - left * cw, all = order.wide(column) ? 2 * cw : cw;
    return {(m_padX + column * cw + (order.back(column) ? qMax(0., all - in - 0.01) : in)) / m_dpr, pos.y()};
}

QPoint TerminalView::cellAt(QPointF pos, bool clamp) const
{
    pos = meant(pos);
    int x = int(std::floor((pos.x() * m_dpr - m_padX) / m_font->cellWidth()));
    int y = int(std::floor((pos.y() * m_dpr - m_padY) / m_font->cellHeight()));
    if (clamp) return {qBound(0, x, m_cols - 1), qBound(0, y, m_rows - 1)};
    return {x, y};
}

bool TerminalView::mouseTracked(Qt::KeyboardModifiers mods, bool wheel) const
{
    if (barred(wheel ? "wheel" : "clicks")) return false;
    if (mods & Qt::ShiftModifier) { // shift means "select", unless a program may ask for it
        bool wants = false;
        if (!config()->value("mouse-shift-capture").toBool()
            || ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_MOUSE_SHIFT_CAPTURE, &wants) != GHOSTTY_SUCCESS || !wants) return false;
    }
    if (!m_mouseReporting || m_readOnly || !config()->value("mouse-reporting").toBool()) return false;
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
    size.padding_left = size.padding_right = uint32_t(m_padX);
    size.padding_top = size.padding_bottom = uint32_t(m_padY);
    ghostty_mouse_encoder_set(m_mouseEnc, GHOSTTY_MOUSE_ENCODER_OPT_SIZE, &size);
    ghostty_mouse_encoder_set(m_mouseEnc, GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &anyPressed);
    const bool track = true;
    ghostty_mouse_encoder_set(m_mouseEnc, GHOSTTY_MOUSE_ENCODER_OPT_TRACK_LAST_CELL, &track);
    ghostty_mouse_event_set_action(m_mouseEv, action);
    if (button) ghostty_mouse_event_set_button(m_mouseEv, GhosttyMouseButton(button));
    else ghostty_mouse_event_clear_button(m_mouseEv);
    ghostty_mouse_event_set_mods(m_mouseEv, toMods(mods));
    pos = meant(pos);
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
    if (type == GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS) m_blockDrag = mods & Qt::AltModifier;
    const QPoint c = m_blockDrag ? QPoint(qBound(0, int(std::floor((pos.x() * m_dpr - m_padX) / m_font->cellWidth())), m_cols - 1), cellAt(pos).y()) : cellAt(pos);
    GhosttyPoint pt{};
    pt.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    pt.value.coordinate = {uint16_t(c.x()), uint32_t(c.y())};
    GhosttyGridRef ref{};
    if (ghostty_terminal_grid_ref(m_term, pt, &ref) != GHOSTTY_SUCCESS) return false;
    if (!m_blockDrag) pos = meant(pos);
    const GhosttySurfacePosition p{pos.x() * m_dpr, pos.y() * m_dpr};
    if (type != GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_AUTOSCROLL_TICK)
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &p);
    if (type == GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS) {
        // GHOSTTY copies these; an empty list would mean "nothing ends a word".
        if (const QString stops = config()->value("selection-word-chars").toString(); !stops.isEmpty()) {
            QList<uint> cps = QString(stops).replace("\\t", "\t").toUcs4();
            cps << 0;
            const GhosttyCodepoints c{reinterpret_cast<const uint32_t *>(cps.constData()), size_t(cps.size())};
            for (auto kind : {GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG})
                ghostty_selection_gesture_event_set(m_gestureEv[kind], GHOSTTY_SELECTION_GESTURE_EVENT_OPT_WORD_BOUNDARY_CODEPOINTS, &c);
        } else for (auto kind : {GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG})
            ghostty_selection_gesture_event_set(m_gestureEv[kind], GHOSTTY_SELECTION_GESTURE_EVENT_OPT_WORD_BOUNDARY_CODEPOINTS, nullptr); // the usual ones again
        const uint64_t now = uint64_t(m_age.nsecsElapsed());
        const uint64_t gap = uint64_t(config()->value("click-repeat-interval").toInt() > 0 ? config()->value("click-repeat-interval").toInt() : QGuiApplication::styleHints()->mouseDoubleClickInterval()) * 1'000'000;
        const double dist = m_font->cellWidth();
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &now);
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_INTERVAL_NS, &gap);
        ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_DISTANCE, &dist);
    } else if (type != GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE) {
        const bool block = mods & Qt::AltModifier;
        GhosttySelectionGestureGeometry g{};
        g.columns = uint32_t(m_cols);
        g.cell_width = uint32_t(m_font->cellWidth());
        g.padding_left = uint32_t(m_padX);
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
        openLink(m_link);
        m_pressed = {};
        return;
    }
    if (mouseTracked(e->modifiers())) {
        m_reported = true;
        sendMouse(GHOSTTY_MOUSE_ACTION_PRESS, toButton(e->button()), e->position(), e->modifiers(), true);
        return;
    }
    if (e->button() == Qt::LeftButton && !e->modifiers() && unfold(cellAt(e->position()).y())) return;
    if (e->button() == Qt::LeftButton) {
        m_selecting = true;
        m_pressCell = e->modifiers() || e->type() == QEvent::MouseButtonDblClick || m_hasSelection ? QPoint(-1, -1) : cellAt(e->position());
        gestureEvent(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS, e->position(), e->modifiers());
        if (e->type() == QEvent::MouseButtonDblClick && config()->value("double-click").toString() == "smart") { const QPoint c = cellAt(e->position()); if (smartSelect(c.x(), c.y())) { m_selecting = false; m_smart = true; } }
    } else if (e->button() == Qt::MiddleButton) {
        const QString what = config()->value("middle-click").toString();
        if (what == "selection") pasteSelection();
        else if (what == "clipboard") paste();
    } else if (e->button() == Qt::RightButton) {
        const QString what = config()->value("right-click").toString();
        const bool take = what == "copy" || (what == "copy-or-paste" && m_hasSelection);
        if (what == "menu") emit contextMenuRequested(e->position().x(), e->position().y());
        else if (take) { copy(); if (what == "copy-or-paste") setSelection(nullptr); }
        else if (what != "ignore") paste();
    }
}

void TerminalView::mouseMoveEvent(QMouseEvent *e)
{
    m_lastMouse = e->position();
    if (m_selecting) {
        gestureEvent(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG, e->position(), e->modifiers());
        const bool outside = e->position().y() < 0 || e->position().y() > height();
        if (outside != m_scrollTimer.isActive()) outside ? m_scrollTimer.start() : m_scrollTimer.stop();
    } else if (m_pressed && m_reported) { // also with Shift by now: who heard of the press hears of the rest
        const int b = m_pressed & Qt::LeftButton ? GHOSTTY_MOUSE_BUTTON_LEFT
            : m_pressed & Qt::MiddleButton       ? GHOSTTY_MOUSE_BUTTON_MIDDLE : GHOSTTY_MOUSE_BUTTON_RIGHT;
        sendMouse(GHOSTTY_MOUSE_ACTION_MOTION, b, e->position(), e->modifiers(), true);
    }
}

void TerminalView::selected()
{
    const QString t = selectionText(nullptr);
    auto *cb = QGuiApplication::clipboard();
    if (cb->supportsSelection()) cb->setText(t, QClipboard::Selection);
    if (config()->value("copy-on-select").toBool()) put(t);
}

void TerminalView::mouseReleaseEvent(QMouseEvent *e)
{
    m_scrollTimer.stop();
    if (std::exchange(m_smart, false)) selected(); // chosen as a whole, there was no gesture
    else if (m_selecting) {
        m_selecting = false;
        gestureEvent(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE, e->position(), e->modifiers());
        if (m_hasSelection) selected();
        else if (m_pressCell.x() >= 0 && m_pressCell == cellAt(e->position())) {
            moveCursorTo(m_pressCell);
        }
    } else if (m_pressed && m_reported) {
        sendMouse(GHOSTTY_MOUSE_ACTION_RELEASE, toButton(e->button()), e->position(), e->modifiers(), e->buttons());
    }
    m_pressed = e->buttons();
    if (!m_pressed) m_reported = false;
}

// Clicking into the command line moves the cursor there, by arrow keys.
void TerminalView::moveCursorTo(QPoint to)
{
    if (!config()->value("cursor-click-to-move").toBool() || !m_cursor.viewport_has_value || m_commandRunning) return;
    bool prompt = false;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_AT_PROMPT, &prompt);
    if (!prompt) return;
    const QPoint from(m_cursor.viewport_x, m_cursor.viewport_y);
    auto cellInfo = [&](int x, int y, uint32_t *cp, GhosttyCellWide *wide, bool *wrap) {
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_VIEWPORT;
        pt.value.coordinate = {uint16_t(x), uint32_t(y)};
        GhosttyGridRef r{};
        GhosttyCell c = 0;
        GhosttyRow row = 0;
        if (ghostty_terminal_grid_ref(m_term, pt, &r) != GHOSTTY_SUCCESS || ghostty_grid_ref_cell(&r, &c) != GHOSTTY_SUCCESS) return;
        ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, cp);
        ghostty_cell_get(c, GHOSTTY_CELL_DATA_WIDE, wide);
        if (ghostty_grid_ref_row(&r, &row) == GHOSTTY_SUCCESS) ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, wrap);
    };
    // Only within the line the cursor is on, which may wrap over several rows.
    const bool back = to.y() < from.y() || (to.y() == from.y() && to.x() < from.x());
    const QPoint a = back ? to : from, b = back ? from : to;
    int steps = 0, inked = 0;
    for (int y = a.y(); y <= b.y(); ++y) {
        bool wrap = false;
        for (int x = y == a.y() ? a.x() : 0; x < (y == b.y() ? b.x() : m_cols); ++x) {
            uint32_t cp = 0;
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            cellInfo(x, y, &cp, &wide, &wrap);
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) continue;
            ++steps;
            if (cp) inked = steps; // beyond the text there is nowhere to go
        }
        if (y < b.y() && !wrap) return;
    }
    if (!back) steps = inked;
    if (!steps) return;
    const bool app = mode(GHOSTTY_MODE_CURSOR_KEYS);
    writeUser(QByteArray(back ? (app ? "\x1bOD" : "\x1b[D") : (app ? "\x1bOC" : "\x1b[C")).repeated(steps));
}

void TerminalView::openLink(const QString &link)
{
    const QUrl url = QUrl::fromUserInput(link, currentDirectory(), QUrl::AssumeLocalFile);
    static const QStringList safe = {"http", "https", "mailto", "file"};
    if (!safe.contains(url.scheme())) return;
    if (url.scheme().startsWith("http") && config()->value("open-links-in").toString() == "pane") { emit pageWanted(url.toString()); return; }
    const QString file = url.isLocalFile() ? url.toLocalFile() : QString();
    if (file.isEmpty() || QFileInfo(file).isDir()) { QDesktopServices::openUrl(url); return; }
    // Files go to the chosen editor, or are shown in their folder; never run.
    QStringList args = Platform::splitWords(config()->value("open-with").toString());
    if (args.isEmpty()) { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath())); return; }
    if (args.filter("{file}").isEmpty()) args << "{file}";
    // The link may come from whatever printed something, and vim runs what stands behind a plus: only a number is a line.
    static const QRegularExpression number("^L(\\d{1,9})(?!\\d)");
    const auto at = number.match(url.fragment());
    const QString line = at.hasMatch() ? at.captured(1) : QStringLiteral("1");
    for (QString &a : args) a.replace("{line}", line).replace("{file}", file);
    const QString program = args.takeFirst();
    if (!QProcess::startDetached(program, args, QFileInfo(file).absolutePath()))
        emit notification("axeTerm", tr("open-with: could not start %1").arg(program));
}

void TerminalView::hoverMoveEvent(QHoverEvent *e)
{
    if (const int row = cellAt(e->position(), false).y(); row != m_hoverRow) { m_hoverRow = row; lookForCommand(e->position()); }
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
    m_hoverRow = -1;
    lookForCommand({-1, -1});
    m_lastMouse = {};
    updateLink({-1, -1}, {});
}

void TerminalView::wheelEvent(QWheelEvent *e)
{
    e->accept();
    if ((e->modifiers() & Qt::ControlModifier) && config()->value("wheel-zoom").toBool()) {
        m_wheel += e->angleDelta().y() / 120.0;
        if (std::abs(m_wheel) >= 1) { zoomFont(m_wheel > 0 ? 1 : -1); m_wheel = 0; }
        return;
    }
    const double lines = e->pixelDelta().isNull()
        ? e->angleDelta().y() / 120.0 * config()->value("scroll-multiplier").toDouble()
        : e->pixelDelta().y() * m_dpr / m_font->cellHeight();
    if ((lines > 0) != (m_wheel > 0)) m_wheel = 0;
    m_wheel += lines;
    const int n = int(m_wheel);
    if (!n) return;
    m_wheel -= n;
    if (mouseTracked(e->modifiers(), true)) {
        for (int i = 0; i < std::abs(n); ++i)
            sendMouse(GHOSTTY_MOUSE_ACTION_PRESS, n > 0 ? GHOSTTY_MOUSE_BUTTON_FOUR : GHOSTTY_MOUSE_BUTTON_FIVE, e->position(), e->modifiers(), false);
        return;
    }
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    if (screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE) {
        if (const QString own = config()->value(n > 0 ? "wheel-up-text" : "wheel-down-text").toString(); !own.isEmpty()) {
            for (int i = 0; i < std::abs(n); ++i) sendEscaped(own);
            return;
        }
        // Pagers without mouse support still expect the wheel to move.
        if (!mode(GHOSTTY_MODE_MOUSE_ALTERNATE_SCROLL) || barred("scroll")) return;
        const bool app = mode(GHOSTTY_MODE_CURSOR_KEYS);
        writeUser(QByteArray(n > 0 ? (app ? "\x1bOA" : "\x1b[A") : (app ? "\x1bOB" : "\x1b[B")).repeated(std::abs(n)));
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
    QStringList local;
    for (const QUrl &u : e->mimeData()->urls()) if (u.isLocalFile()) local << u.toLocalFile();
    if (!m_sshHost.isEmpty() && !local.isEmpty()) { // the path means nothing over there
        emit uploadAsked(local);
        e->acceptProposedAction();
        return;
    }
    QStringList parts;
    for (const QUrl &u : e->mimeData()->urls()) {
        if (!u.isLocalFile()) { parts << u.toString(); continue; }
        parts << quoted(u.toLocalFile());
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

// The pieces of a block, row by row, in the order in which they are read. turned: in one of them text runs from right to left. There it may be several,
// and not in the columns that the core takes for it.
QList<QList<GhosttySelection>> TerminalView::blockRows(const GhosttySelection &s, bool *turned) const
{
    QList<QList<GhosttySelection>> all;
    GhosttyPointCoordinate a{}, b{};
    if (ghostty_terminal_point_from_grid_ref(m_term, &s.start, GHOSTTY_POINT_TAG_SCREEN, &a) != GHOSTTY_SUCCESS || ghostty_terminal_point_from_grid_ref(m_term, &s.end, GHOSTTY_POINT_TAG_SCREEN, &b) != GHOSTTY_SUCCESS) return all;
    const int left = qMin(a.x, b.x), right = qMax(a.x, b.x);
    const auto at = [this](int x, uint32_t y, GhosttyGridRef *r) { GhosttyPoint pt{}; pt.tag = GHOSTTY_POINT_TAG_SCREEN; pt.value.coordinate = {uint16_t(x), y}; return ghostty_terminal_grid_ref(m_term, pt, r) == GHOSTTY_SUCCESS; };
    for (uint32_t y = qMin(a.y, b.y); y <= qMax(a.y, b.y); ++y) {
        const Bidi order = orderAt(y);
        QList<GhosttySelection> parts;
        *turned |= !order.plain();
        if (!order.plain()) for (int x = 0; x < m_cols; ++x) {
            const auto in = [&](int c) { const int f = order.first(c), p = order.shown(f); return (p >= left && p <= right) || (order.wide(f) && p + 1 >= left && p + 1 <= right); };
            if (!in(x)) continue;
            int to = x;
            while (to + 1 < m_cols && in(to + 1)) ++to;
            GhosttySelection p = s;
            p.rectangle = false;
            if (at(x, y, &p.start) && at(to, y, &p.end)) parts << p;
            x = to;
        } else {
            GhosttySelection p = s;
            p.rectangle = false;
            if (at(left, y, &p.start) && at(right, y, &p.end)) parts << p;
        }
        all << parts;
    }
    return all;
}

QString TerminalView::selectionText(const GhosttySelection *s) const
{
    GhosttySelection current{};
    if (!s) {
        if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &current) != GHOSTTY_SUCCESS) return {};
        s = &current;
    }
    bool turned = false;
    if (const auto rows = s->rectangle ? blockRows(*s, &turned) : QList<QList<GhosttySelection>>(); turned) {
        QStringList l;
        for (const auto &parts : rows) { QString row; for (const GhosttySelection &p : parts) row += selectionText(&p); l << row; }
        return l.join('\n');
    }
    GhosttyFormatter f = nullptr;
    if (ghostty_formatter_terminal_new(nullptr, &f, m_term) != GHOSTTY_SUCCESS) return {};
    const GhosttyFormatterFormat plain = GHOSTTY_FORMATTER_FORMAT_PLAIN;
    const bool yes = true, trim = config()->value("copy-trim").toBool();
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_EMIT, &plain);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_UNWRAP, &yes);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_TRIM, &trim);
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
    checkSelection();
    if (!m_hasSelection) return;
    put(selectionText(nullptr));
    if (!config()->value("selection-clear-on-copy").toBool()) return;
    GhosttySelection s{};
    const bool stays = m_copyMode && ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &s) == GHOSTTY_SUCCESS;
    setSelection(nullptr);
    if (!stays) return;
    s.start = s.end; // the keyboard goes on from where it is
    m_copyAnchored = false;
    selectAt(s);
}

// Another screen takes the selection with it, and so does what is printed over it. Nobody tells.
void TerminalView::checkSelection()
{
    GhosttySelection s{};
    if (!m_hasSelection || ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &s) == GHOSTTY_SUCCESS) return;
    m_hasSelection = false;
    QMetaObject::invokeMethod(this, &TerminalView::selectionChanged, Qt::QueuedConnection);
    damage(true);
}

void TerminalView::put(const QString &text)
{
    QString t = text;
    // "U+2500-U+257F=U+002D": characters that others should not get as they are
    for (const QString &part : config()->value("clipboard-codepoint-map").toString().split(',', Qt::SkipEmptyParts)) {
        const QString span = part.section('=', 0, 0).trimmed().toUpper().remove("U+"), to = part.section('=', 1).trimmed();
        bool a = false, b = false, one = false;
        const uint from = span.section('-', 0, 0).toUInt(&a, 16), last = span.section('-', -1).toUInt(&b, 16), code = to.startsWith("U+", Qt::CaseInsensitive) ? to.mid(2).toUInt(&one, 16) : 0;
        if (!a || !b) continue;
        QString out;
        for (const uint c : t.toUcs4()) { const char32_t u = c, v = code; out += c < from || c > last ? QString::fromUcs4(&u, 1) : one ? QString::fromUcs4(&v, 1) : to; }
        t = out;
    }
    QGuiApplication::clipboard()->setText(t);
    emit copied(t);
}

// ---- copy mode: the keyboard moves the end of the selection ---------------------

void TerminalView::selectAt(GhosttySelection &s)
{
    GhosttyPointCoordinate at{};
    const bool known = ghostty_terminal_point_from_grid_ref(m_term, &s.end, GHOSTTY_POINT_TAG_SCREEN, &at) == GHOSTTY_SUCCESS;
    setSelection(&s);
    if (!known) return;
    GhosttyTerminalScrollbar bar{};
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar);
    if (at.y < bar.offset) scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW, at.y);
    else if (at.y >= bar.offset + bar.len) scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW, qint64(at.y) - qint64(bar.len) + 1);
}

void TerminalView::adjustSelection(const QString &how)
{
    static const QHash<QString, GhosttySelectionAdjust> ways = {
        {"left", GHOSTTY_SELECTION_ADJUST_LEFT}, {"right", GHOSTTY_SELECTION_ADJUST_RIGHT}, {"up", GHOSTTY_SELECTION_ADJUST_UP},
        {"down", GHOSTTY_SELECTION_ADJUST_DOWN}, {"home", GHOSTTY_SELECTION_ADJUST_HOME}, {"end", GHOSTTY_SELECTION_ADJUST_END},
        {"page_up", GHOSTTY_SELECTION_ADJUST_PAGE_UP}, {"page_down", GHOSTTY_SELECTION_ADJUST_PAGE_DOWN},
        {"beginning_of_line", GHOSTTY_SELECTION_ADJUST_BEGINNING_OF_LINE}, {"end_of_line", GHOSTTY_SELECTION_ADJUST_END_OF_LINE}};
    GhosttySelection s{};
    if (!ways.contains(how) || !m_hasSelection || ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &s) != GHOSTTY_SUCCESS) return;
    if (ghostty_terminal_selection_adjust(m_term, &s, ways[how]) != GHOSTTY_SUCCESS) return;
    if (m_copyMode && !m_copyAnchored) s.start = s.end;
    selectAt(s);
}

void TerminalView::startCopyMode()
{
    if (m_copyMode) return;
    m_copyMode = true;
    checkSelection();
    m_copyAnchored = m_hasSelection;
    if (!m_hasSelection) beginAtCursor();
    emit flagsChanged();
}

void TerminalView::beginAtCursor()
{
    m_copyAnchored = false;
    uint16_t x = 0, y = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &x);
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
    GhosttyPoint pt{};
    pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
    pt.value.coordinate = {x, y};
    GhosttySelection s{};
    if (ghostty_terminal_grid_ref(m_term, pt, &s.start) == GHOSTTY_SUCCESS) { s.end = s.start; selectAt(s); }
}

void TerminalView::copyModeKey(QKeyEvent *e)
{
    const QString t = e->text();
    const bool ctrl = e->modifiers() & kCtrl;
    const int k = e->key();
    checkSelection();
    if (!m_hasSelection) beginAtCursor(); // it went with what was on the screen
    auto leave = [&] { m_copyMode = false; setSelection(nullptr); emit flagsChanged(); };
    if (k == Qt::Key_Escape || t == "q" || (ctrl && k == Qt::Key_C)) leave();
    else if (t == "y" || k == Qt::Key_Return || k == Qt::Key_Enter) { put(selectionText(nullptr)); leave(); }
    else if (t == "v" || k == Qt::Key_Space) {
        m_copyAnchored = !m_copyAnchored;
        if (!m_copyAnchored) {
            GhosttySelection s{};
            if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &s) == GHOSTTY_SUCCESS) { s.start = s.end; selectAt(s); }
        }
    }
    else if (k == Qt::Key_PageUp || (ctrl && (k == Qt::Key_B || k == Qt::Key_U))) adjustSelection("page_up");
    else if (k == Qt::Key_PageDown || (ctrl && (k == Qt::Key_F || k == Qt::Key_D))) adjustSelection("page_down");
    else if (k == Qt::Key_Left || t == "h") adjustSelection("left");
    else if (k == Qt::Key_Right || t == "l") adjustSelection("right");
    else if (k == Qt::Key_Up || t == "k") adjustSelection("up");
    else if (k == Qt::Key_Down || t == "j") adjustSelection("down");
    else if (k == Qt::Key_Home || t == "0" || t == "^") adjustSelection("beginning_of_line");
    else if (k == Qt::Key_End || t == "$") adjustSelection("end_of_line");
    else if (t == "g") adjustSelection("home");
    else if (t == "G") adjustSelection("end");
}

// ---- marks, history, completion ----------------------------------------------------

void TerminalView::setMark()
{
    uint16_t y = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
    GhosttyPoint pt{};
    pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
    pt.value.coordinate = {0, y};
    Mark m{};
    m.manual = true;
    if (ghostty_terminal_grid_ref_track(m_term, pt, &m.ref) != GHOSTTY_SUCCESS) return;
    m_marks.push_back(m);
    damage(true);
}

bool TerminalView::jumpMark(int step, bool notes, bool any)
{
    GhosttyTerminalScrollbar bar{};
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar);
    qint64 best = -1;
    for (const Mark &m : m_marks) {
        GhosttyPointCoordinate at{};
        if ((!m.manual && !any) || !m.fold.isEmpty() || (notes && m.note.isEmpty()) || ghostty_tracked_grid_ref_point(m.ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) continue;
        const qint64 y = at.y;
        if (step < 0 ? y < qint64(bar.offset) && y > best : y > qint64(bar.offset) && (best < 0 || y < best)) best = y;
    }
    if (best < 0) return false;
    scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW, best);
    return true;
}

void TerminalView::pasteSlowly()
{
    if (m_readOnly) { emit inputBlocked(); return; }
    m_slow += QGuiApplication::clipboard()->text().replace("\r\n", "\r").replace('\n', '\r').toUtf8();
    if (!m_slow.isEmpty()) m_slowTimer.start();
}

QString TerminalView::wordAtCursor() const
{
    if (!m_cursor.viewport_has_value) return {};
    static const QRegularExpression word("[\\w./~@%+-]+$", QRegularExpression::UseUnicodePropertiesOption);
    const Line l = lineAt(m_cursor.viewport_y); // it may have begun in the row above
    // In the last column the cursor stays over the letter that was typed there, until the next one comes.
    bool full = false;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_PENDING_WRAP, &full);
    const int cell = m_cursor.viewport_y * m_cols + m_cursor.viewport_x;
    qsizetype at = 0;
    while (at < l.cells.size() && (full ? l.cells[at].first <= cell : l.cells[at].second < cell)) ++at;
    return word.match(l.text.left(at)).captured();
}

QStringList TerminalView::completions() const
{
    const QString start = wordAtCursor();
    static const QRegularExpression word("[\\w./~@%+-]{3,}", QRegularExpression::UseUnicodePropertiesOption);
    QStringList l;
    QSet<QString> seen{start};
    const QStringList lines = screenText().split('\n');
    for (qsizetype i = lines.size(); i-- > qMax<qsizetype>(0, lines.size() - 5000) && l.size() < 200;) // the latest first
        for (auto it = word.globalMatch(lines[i]); it.hasNext();) {
            QString w = it.next().captured();
            while (w.endsWith('.')) w.chop(1);
            if (w.size() <= start.size() || !w.startsWith(start) || seen.contains(w)) continue;
            seen << w;
            l << w;
        }
    return l;
}

QVariantList TerminalView::find(const QString &needle, int limit) const
{
    QVariantList l;
    if (needle.isEmpty()) return l;
    QHash<QString, int> seen;
    const QStringList lines = screenText().split('\n');
    for (qsizetype i = lines.size(); i-- > 0 && l.size() < limit;)
        if (lines[i].contains(needle, Qt::CaseInsensitive)) { const QString line = lines[i].simplified().left(200); l << QVariantMap{{"line", line}, {"same", seen[line]++}}; }
    return l;
}

void TerminalView::pasteEscaped()
{
    if (const QString t = QGuiApplication::clipboard()->text(); !t.isEmpty()) pasteText(quoted(t));
}

void TerminalView::paste() { pasteText(QGuiApplication::clipboard()->text()); }

void TerminalView::pasteSelection()
{
    auto *cb = QGuiApplication::clipboard();
    pasteText(cb->text(cb->supportsSelection() ? QClipboard::Selection : QClipboard::Clipboard));
}

bool TerminalView::pasteText(const QString &text, bool confirmed)
{
    if (text.isEmpty()) return true;
    if (m_readOnly || m_gate) { emit inputBlocked(); return false; }
    if (ended()) return false;
    QByteArray in = text.toUtf8();
    const bool bracketed = mode(GHOSTTY_MODE_BRACKETED_PASTE) && !barred("brackets");
    if (!confirmed && !bracketed && config()->value("paste-protection").toBool()
        && !ghostty_paste_is_safe(in.constData(), size_t(in.size()))) {
        emit pasteNeedsConfirmation(text);
        return false;
    }
    QByteArray out(in.size() + 64, Qt::Uninitialized);
    size_t n = 0;
    if (ghostty_paste_encode(in.data(), size_t(in.size()), bracketed, reinterpret_cast<uint8_t *>(out.data()), size_t(out.size()), &n) != GHOSTTY_SUCCESS)
        return false;
    out.truncate(qsizetype(n));
    scrollBy(GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM, 0);
    if (!writeUser(out)) return false;
    emit typed(out);
    return true;
}

void TerminalView::selectAll()
{
    GhosttySelection s{};
    if (ghostty_terminal_select_all(m_term, &s) == GHOSTTY_SUCCESS) setSelection(&s);
}

bool TerminalView::outputOf(const Mark &m, GhosttySelection &out, uint32_t until) const
{
    GhosttyPointCoordinate at{};
    if (ghostty_tracked_grid_ref_point(m.ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) return false;
    // The output starts somewhere below the prompt and the command, however many rows those take.
    for (uint32_t y = at.y + 1; y < until; ++y) {
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_SCREEN;
        pt.value.coordinate = {0, y};
        GhosttyGridRef ref{};
        GhosttySelection s{};
        if (ghostty_terminal_grid_ref(m_term, pt, &ref) != GHOSTTY_SUCCESS) return false;
        if (ghostty_terminal_select_output(m_term, &ref, &s) != GHOSTTY_SUCCESS) continue;
        GhosttyPointCoordinate end{}, first{}, last{};
        if (m.end && ghostty_tracked_grid_ref_point(m.end, GHOSTTY_POINT_TAG_SCREEN, &end) == GHOSTTY_SUCCESS
            && ghostty_terminal_point_from_grid_ref(m_term, &s.start, GHOSTTY_POINT_TAG_SCREEN, &first) == GHOSTTY_SUCCESS
            && ghostty_terminal_point_from_grid_ref(m_term, &s.end, GHOSTTY_POINT_TAG_SCREEN, &last) == GHOSTTY_SUCCESS) {
            // What follows is from the shell: a sign for a line without an end, or what is to be done at every prompt
            qint64 cell = qint64(end.y) * m_cols + end.x - (m.whole ? 0 : 1);
            if (cell < qint64(first.y) * m_cols + first.x) return false;
            if (cell < qint64(last.y) * m_cols + last.x) {
                pt.value.coordinate = {uint16_t(cell % m_cols), uint32_t(cell / m_cols)};
                if (ghostty_terminal_grid_ref(m_term, pt, &s.end) != GHOSTTY_SUCCESS) return false;
            }
        }
        out = s;
        return true;
    }
    return false;
}

bool TerminalView::lastOutput(GhosttySelection &out) const
{
    // The prompt we are sitting at has run nothing yet, if it is there at all.
    uint32_t below = UINT32_MAX;
    for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
        if (it->manual) continue;
        if (it->at) return outputOf(*it, out, below);
        if (GhosttyPointCoordinate at{}; ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &at) == GHOSTTY_SUCCESS) below = at.y;
    }
    return false;
}

QString TerminalView::typedNow() const
{
    if (m_unechoed || m_commandRunning || m_marks.empty() || !shellJob().isEmpty()) return {}; // what was typed last is not there yet
    uint16_t x = 0, y = 0;
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &x);
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &y);
    for (int i = x; i < m_cols; ++i) {
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_ACTIVE;
        pt.value.coordinate = {uint16_t(i), y};
        GhosttyGridRef r{};
        GhosttyCell c = 0;
        uint32_t cp = 0;
        if (ghostty_terminal_grid_ref(m_term, pt, &r) == GHOSTTY_SUCCESS && ghostty_grid_ref_cell(&r, &c) == GHOSTTY_SUCCESS) ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
        if (cp > 0x20) return {}; // in the middle of it, or the shell suggests something itself
    }
    return typedCommand(true);
}

QVariantMap TerminalView::runAt(int row, bool output) const
{
    uint32_t below = UINT32_MAX;
    for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
        GhosttyPointCoordinate at{}, whole{};
        if (it->manual || ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &whole) != GHOSTTY_SUCCESS) continue;
        const uint32_t next = std::exchange(below, whole.y);
        if (it->command.isEmpty() || ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_VIEWPORT, &at) != GHOSTTY_SUCCESS) continue;
        // Prompts of several lines: the command is somewhere below.
        if (row < int(at.y) || row > int(at.y) + 3) continue;
        if (row != int(at.y) && !lineText(row, row).text.contains(it->command.section('\n', 0, 0).left(m_cols / 2))) continue;
        if (!output) return {{"command", it->command}};
        GhosttySelection s{};
        return {{"command", it->command}, {"output", outputOf(*it, s, next) ? selectionText(&s) : QString()}, {"exit_code", it->exit}};
    }
    return {};
}

void TerminalView::lookForCommand(QPointF pos)
{
    int row = -1;
    if (pos.x() >= 0 && config()->value("command-buttons").toBool() && !m_selecting) {
        const QPoint c = cellAt(pos, false);
        if (c.y() >= 0 && c.y() < m_rows && !runAt(c.y(), false).isEmpty()) row = c.y();
    }
    if (row != m_commandRow) { m_commandRow = row; emit commandUnderMouseChanged(); }
}

QVariantList TerminalView::runs(bool selected) const
{
    uint32_t first = 0, last = UINT32_MAX;
    if (selected) {
        GhosttySelection s{};
        GhosttyPointCoordinate a{}, b{};
        if (ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SELECTION, &s) != GHOSTTY_SUCCESS
            || ghostty_terminal_point_from_grid_ref(m_term, &s.start, GHOSTTY_POINT_TAG_SCREEN, &a) != GHOSTTY_SUCCESS
            || ghostty_terminal_point_from_grid_ref(m_term, &s.end, GHOSTTY_POINT_TAG_SCREEN, &b) != GHOSTTY_SUCCESS) return {};
        first = qMin(a.y, b.y);
        last = qMax(a.y, b.y);
    }
    // From the end: each reaches down to the prompt after it.
    QVariantList l;
    uint32_t below = UINT32_MAX;
    for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
        GhosttyPointCoordinate at{};
        if (it->manual || ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) continue;
        const uint32_t next = std::exchange(below, at.y);
        if (it->command.isEmpty() || it->exit < 0 || at.y > last || next <= first) continue;
        GhosttySelection s{};
        l.prepend(QVariantMap{{"command", it->command}, {"output", outputOf(*it, s, next) ? selectionText(&s) : QString()}, {"exit_code", it->exit}});
    }
    return l;
}

bool TerminalView::selectOutput()
{
    GhosttySelection s{};
    if (!lastOutput(s)) return false;
    setSelection(&s);
    return true;
}

// What was typed at a prompt. The cells know which they are.
bool TerminalView::commandOf(const Mark &m, GhosttySelection &out, uint32_t until) const // until: the row of the next prompt
{
    GhosttyPointCoordinate at{};
    if (ghostty_tracked_grid_ref_point(m.ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) return false;
    bool found = false;
    for (uint32_t y = at.y; y < until; ++y) {
        bool typed = false, printed = false;
        for (int x = 0; x < m_cols; ++x) {
            GhosttyPoint pt{};
            pt.tag = GHOSTTY_POINT_TAG_SCREEN;
            pt.value.coordinate = {uint16_t(x), y};
            GhosttyGridRef r{};
            GhosttyCell c = 0;
            GhosttyCellSemanticContent kind = GHOSTTY_CELL_SEMANTIC_OUTPUT;
            uint32_t cp = 0;
            if (ghostty_terminal_grid_ref(m_term, pt, &r) != GHOSTTY_SUCCESS || ghostty_grid_ref_cell(&r, &c) != GHOSTTY_SUCCESS) return found;
            ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
            if (cp <= 0x20) continue;
            ghostty_cell_get(c, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &kind);
            if (kind != GHOSTTY_CELL_SEMANTIC_INPUT) { printed |= kind == GHOSTTY_CELL_SEMANTIC_OUTPUT; continue; }
            if (!found) out.start = r;
            out.end = r;
            found = typed = true;
        }
        if ((found && !typed) || printed) break; // a prompt may have lines before it, but nothing that a program has said
    }
    return found;
}

bool TerminalView::selectCommand()
{
    uint32_t below = UINT32_MAX;
    for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) { // at some prompts nothing was typed
        GhosttyPointCoordinate at{};
        if (it->manual || ghostty_tracked_grid_ref_point(it->ref, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) continue;
        GhosttySelection s{};
        if (!commandOf(*it, s, std::exchange(below, at.y))) continue;
        setSelection(&s);
        return true;
    }
    return false;
}

bool TerminalView::copyLastOutput()
{
    GhosttySelection s{};
    if (!lastOutput(s)) return false;
    setSelection(&s);
    copy();
    return true;
}

QStringList TerminalView::visibleRows() const
{
    static const QRegularExpression blank(" +$");
    QStringList l;
    for (int y = 0; y < m_rows; ++y) l << lineText(y, y).text.remove(blank);
    return l;
}

TerminalView::Line TerminalView::lineText(int first, int last) const
{
    Line l;
    for (int y = first; y <= last; ++y) {
        for (int x = 0; x < m_cols; ++x) {
            GhosttyPoint pt{};
            pt.tag = GHOSTTY_POINT_TAG_VIEWPORT;
            pt.value.coordinate = {uint16_t(x), uint32_t(y)};
            GhosttyGridRef r{};
            GhosttyCell c = 0;
            uint32_t cp = 0;
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            if (ghostty_terminal_grid_ref(m_term, pt, &r) == GHOSTTY_SUCCESS && ghostty_grid_ref_cell(&r, &c) == GHOSTTY_SUCCESS) {
                ghostty_cell_get(c, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
                ghostty_cell_get(c, GHOSTTY_CELL_DATA_WIDE, &wide);
            }
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) continue;
            const QString text = cp >= 0x20 ? cluster(r) : QStringLiteral(" ");
            const int at = y * m_cols + x;
            l.text += text;
            l.cells.insert(l.cells.size(), text.size(), {at, at + (wide == GHOSTTY_CELL_WIDE_WIDE ? 1 : 0)});
            if (cp) l.written = l.text.size();
        }
    }
    return l;
}

TerminalView::Line TerminalView::lineAt(int row) const
{
    const auto wraps = [&](int y) {
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_VIEWPORT;
        pt.value.coordinate = {0, uint32_t(y)};
        GhosttyGridRef r{};
        GhosttyRow line = 0;
        bool w = false;
        return y >= 0 && y < m_rows && ghostty_terminal_grid_ref(m_term, pt, &r) == GHOSTTY_SUCCESS && ghostty_grid_ref_row(&r, &line) == GHOSTTY_SUCCESS
            && ghostty_row_get(line, GHOSTTY_ROW_DATA_WRAP, &w) == GHOSTTY_SUCCESS && w;
    };
    int first = row, last = row;
    while (wraps(first - 1)) --first;
    while (last < m_rows - 1 && wraps(last)) ++last;
    return lineText(first, last);
}

int TerminalView::unitAt(const Line &l, int cell)
{
    const auto it = std::lower_bound(l.cells.cbegin(), l.cells.cend(), cell, [](const auto &c, int at) { return c.second < at; });
    return it == l.cells.cend() || it->first > cell ? -1 : int(it - l.cells.cbegin());
}

QList<TerminalView::Span> TerminalView::spansOf(const Line &l, int from, int to) const
{
    QList<Span> spans;
    for (int i = from; i <= to; ++i) {
        const int row = l.cells[i].first / m_cols, a = l.cells[i].first % m_cols, b = l.cells[i].second % m_cols;
        if (!spans.isEmpty() && spans.last().row == row) spans.last().x1 = b;
        else spans.append({row, a, b, false});
    }
    return spans;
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

QString TerminalView::momentInView() const
{
    GhosttyTerminalScrollbar bar{};
    ghostty_terminal_get(m_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar);
    auto row = [](GhosttyTrackedGridRef ref) { GhosttyPointCoordinate at{}; return ghostty_tracked_grid_ref_point(ref, GHOSTTY_POINT_TAG_SCREEN, &at) == GHOSTTY_SUCCESS ? qint64(at.y) : -1; };
    const qint64 top = qint64(bar.offset);
    qint64 when = 0;
    QString command;
    // The command whose output is there, or the first one below
    for (auto it = m_marks.rbegin(); it != m_marks.rend(); ++it) {
        if (it->manual || !it->at) continue;
        const qint64 y = row(it->ref);
        if (y < 0 || (y > top + m_rows / 2 && when)) continue;
        when = it->at;
        command = it->command;
        if (y <= top) break;
    }
    for (auto it = m_times.rbegin(); it != m_times.rend(); ++it)
        if (const qint64 y = row(it->ref); y >= 0 && y <= top) { when = it->at; break; } // every line has its time
    if (!when) return {};
    const QDateTime at = QDateTime::fromMSecsSinceEpoch(when);
    return at.toString(at.date() == QDate::currentDate() ? "HH:mm:ss" : "d MMM HH:mm") + (command.isEmpty() ? QString() : "   " + command.simplified().left(60));
}

void TerminalView::clearScreen()
{
    // Drop history and let the shell repaint its prompt at the top.
    insert("\x1b[3J");
    if (!m_readOnly && !m_gate && shellJob().isEmpty()) writePty("\x0c");
    damage(true);
}

void TerminalView::resetTerminal()
{
    clearSelection();
    // A code that never ends, as from a binary file, would swallow all that follows
    m_tail.clear();
    m_itermData.clear();
    static constexpr uint8_t cancel = 0x18;
    ghostty_terminal_vt_write(m_term, &cancel, 1);
    ghostty_terminal_reset(m_term);
    damage(true);
    if (!m_readOnly && !m_gate) writePty("\x0c"); // the shell draws its prompt again; tmux would take it for a command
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

    if (!config()->value("link-url").toBool()) return {};
    // Plain text: look for something URL-shaped.
    const Line line = lineAt(cell.y());
    const int at = unitAt(line, cell.y() * m_cols + cell.x());
    if (at < 0) return {};
    static const QString shapes = QStringLiteral(
        R"((?i:https?://|file://|mailto:)[^\s<>"'`│┃║]+|(?<![\w./~-])(?:~|\.{1,2})?/[\w.+@%-]+(?:/[\w.+@%-]+)*(?::\d+)?)"
        // As compilers and grep print them. Only what exists is a link.
        R"(|(?<![\w./~-])[\w.+@%-]+(?:/[\w.+@%-]+)+(?::\d+)?|(?<![\w./~-])[\w+@%-][\w.+@%-]*\.\w+:\d+)");
    // Letters of any script first. Chinese and others leave no space around a name, so then only ours.
    static const QRegularExpression all[] = {QRegularExpression(shapes, QRegularExpression::UseUnicodePropertiesOption), QRegularExpression(shapes)};
    for (const QRegularExpression &re : all) for (auto it = re.globalMatch(line.text); it.hasNext();) {
        QString m;
        auto match = it.next();
        m = trimmedLink(match.captured());
        const int from = int(match.capturedStart()), to = from + int(m.size()) - 1;
        if (at < from || at > to) continue;
        if (!m.contains("://") && !m.startsWith("mailto:", Qt::CaseInsensitive)) {
            if (!m_sshHost.isEmpty()) return {}; // it is over there
            QString path = m;
            static const QRegularExpression behind(":(\\d+)$");
            const QString number = behind.match(path).captured(1);
            path.remove(behind);
            if (path.startsWith('~')) path.replace(0, 1, QDir::homePath());
            const QFileInfo info(QDir(currentDirectory()), path);
            if (!info.exists()) break;
            QUrl url = QUrl::fromLocalFile(info.absoluteFilePath());
            if (!number.isEmpty()) url.setFragment('L' + number);
            m = url.toString();
        }
        *spans += spansOf(line, from, to);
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
    if (link == m_link && spans == m_linkSpans) return; // the same address may stand there twice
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
    m_searchNew = true;
    m_searchTimer.start();
    searchTick();
}

void TerminalView::searchFor(const QString &needle, const QString &line, int same)
{
    m_searchLine = line;
    m_searchSame = same;
    search(needle);
}

// By what it says, not by its number: more may have been printed since somebody looked at the list.
void TerminalView::goToSearchedLine()
{
    const QString line = std::exchange(m_searchLine, {});
    if (line.isEmpty() || !m_searchTotal) return;
    qint64 before = -1;
    int same = m_searchSame;
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < m_searchTotal && t.elapsed() < 300; ++i) {
        GhosttySelection s{};
        GhosttyPointCoordinate at{};
        if (ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_SELECTED_MATCH, &s) != GHOSTTY_SUCCESS || ghostty_terminal_point_from_grid_ref(m_term, &s.start, GHOSTTY_POINT_TAG_SCREEN, &at) != GHOSTTY_SUCCESS) return;
        uint32_t first = at.y, last = at.y;
        while (first > 0 && wraps(GHOSTTY_POINT_TAG_SCREEN, first - 1)) --first;
        while (wraps(GHOSTTY_POINT_TAG_SCREEN, last)) ++last;
        if (before != first) {
            before = first;
            GhosttySelection whole = s;
            GhosttyPoint pt{};
            pt.tag = GHOSTTY_POINT_TAG_SCREEN;
            pt.value.coordinate = {0, first};
            const bool begins = ghostty_terminal_grid_ref(m_term, pt, &whole.start) == GHOSTTY_SUCCESS;
            pt.value.coordinate = {uint16_t(m_cols - 1), last};
            if (begins && ghostty_terminal_grid_ref(m_term, pt, &whole.end) == GHOSTTY_SUCCESS && selectionText(&whole).simplified().left(200) == line && same-- <= 0) break;
        }
        ghostty_search_select_next(m_search);
    }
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
    bool has = ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_SELECTED_INDEX, &index) == GHOSTTY_SUCCESS;
    // The first one found is shown, also if it took a while.
    if (total && std::exchange(m_searchNew, false) && !has) {
        ghostty_search_select_next(m_search);
        has = ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_SELECTED_INDEX, &index) == GHOSTTY_SUCCESS;
    }
    m_searchTotal = int(total);
    if (st == GHOSTTY_SEARCH_STATUS_COMPLETE && !m_searchLine.isEmpty()) {
        goToSearchedLine();
        has = ghostty_search_get(m_search, GHOSTTY_SEARCH_DATA_SELECTED_INDEX, &index) == GHOSTTY_SUCCESS;
    }
    m_searchIndex = has && total ? int(index) + 1 : 0;
    emit searchChanged();
    damage(true);
}

void TerminalView::searchNext(bool older)
{
    if (!m_search) return;
    m_searchNew = false;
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
    m_searchLine.clear();
    emit searchChanged();
    damage(true);
}

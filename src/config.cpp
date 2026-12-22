// itCRT - configuration file, themes and key bindings. GPL-3.0-or-later.
#include "config.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QKeySequence>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <ghostty/vt.h>

#ifdef Q_OS_MACOS
static constexpr bool kMac = true;
#else
static constexpr bool kMac = false;
#endif

namespace {
Config *g_instance = nullptr;

struct Def { const char *key; QVariant value; };

const QList<Def> &defs()
{
    static const QList<Def> d = {
        {"font-family", QStringLiteral("JetBrainsMono Nerd Font Mono")},
        {"font-size", kMac ? 14.0 : 12.0},
        {"line-height", 1.1},
        {"letter-spacing", 0.0},
        {"ligatures", true},
        {"bold-is-bright", false},
        {"theme", QStringLiteral("auto")}  /* auto: the look's own colors */,
        {"background-opacity", 1.0},
        {"window-padding", 14.0},
        {"window-width", 1040},
        {"window-height", 660},
        {"window-decoration", true},
        {"tab-bar", QStringLiteral("auto")},      // auto | always | never
        {"tab-position", QStringLiteral("top")},  // top | bottom | left | right
        {"tab-expand", QStringLiteral("hover")},  // vertical tabs: hover | always | never
        {"tab-width", 220},
        {"cursor-style", QStringLiteral("block")},
        {"cursor-blink", true},
        {"scrollback-lines", 100000},
        {"scroll-multiplier", 3.0},
        {"command", QString()},
        {"working-directory", QString()},
        {"shell-integration", true},
        {"copy-on-select", false},
        {"paste-protection", true},
        {"clipboard-write", true},
        {"option-as-alt", true},
        {"confirm-close", true},
        {"restore-session", false},
        {"notify-after", 10},
        {"visual-bell", true},
        {"command-marks", true},
        {"unfocused-split-opacity", 0.7},
        {"look", QStringLiteral("ibm-3278")},
        {"phosphor", 0.0},
        {"effects", true},
        {"effects-fps", 30},
        {"bloom", 0.0},
        {"persistence", 0.0},
        {"scanlines", 0.0},
        {"noise", 0.0},
        {"glow-line", 0.0},
        {"flicker", 0.0},
        {"rgb-shift", 0.0},
        {"vignette", 0.0},
    };
    return d;
}

// Flat, practical looks after cool-retro-term's modern profiles. The colors of
// each one live in resources/themes under the same name.
struct Look { const char *name; const char *title; QList<QPair<const char *, QVariant>> values; };

const QList<Look> &lookTable()
{
    static const QList<Look> p = {
        {"ibm-3278", "IBM 3278 Reborn", {{"phosphor", 1.0}, {"bloom", .22}, {"persistence", .35}}},
        {"neon-cyan", "Neon Cyan", {{"bloom", .60}, {"persistence", .10}, {"glow-line", .12}, {"noise", .03}}},
        {"ghost", "Ghost Terminal", {{"phosphor", .85}, {"bloom", .28}, {"persistence", .18}, {"noise", .03}}},
        {"plasma", "Plasma", {{"bloom", .70}, {"persistence", .10}, {"glow-line", .12}, {"rgb-shift", .15}, {"noise", .03}}},
        {"boring", "Boring", {{"bloom", .18}}},
        {"e-ink", "E-Ink", {{"phosphor", 1.0}, {"persistence", .45}}},
        {"amber", "Amber", {{"phosphor", 1.0}, {"bloom", .45}, {"persistence", .30}, {"scanlines", .12}}},
        {"midnight", "Midnight", {{"bloom", .25}, {"persistence", .10}, {"vignette", .15}}},
        {"plain", "Plain (no effects)", {}},
    };
    return p;
}

QStringList defaultBindings()
{
    QStringList b;
    if (kMac) {
        b = {"cmd+t=new_tab", "cmd+w=close_pane", "cmd+shift+w=close_window", "cmd+n=new_window", "cmd+q=quit",
             "ctrl+tab=next_tab", "ctrl+shift+tab=previous_tab", "cmd+shift+]=next_tab", "cmd+shift+[=previous_tab",
             "cmd+d=split_right", "cmd+shift+d=split_down", "cmd+]=next_pane", "cmd+[=previous_pane",
             "cmd+alt+left=focus_left", "cmd+alt+right=focus_right", "cmd+alt+up=focus_up", "cmd+alt+down=focus_down",
             "cmd+shift+enter=toggle_zoom", "cmd+ctrl+equal=equalize_panes", "cmd+alt+i=toggle_broadcast",
             "cmd+c=copy", "cmd+v=paste", "cmd+a=select_all", "cmd+f=search", "cmd+shift+p=command_palette",
             "cmd+comma=settings", "cmd+shift+comma=reload_config", "cmd+equal=increase_font", "cmd+plus=increase_font",
             "cmd+minus=decrease_font", "cmd+0=reset_font", "cmd+up=previous_prompt", "cmd+down=next_prompt",
             "cmd+shift+a=copy_last_output", "cmd+k=clear", "cmd+home=scroll_top", "cmd+end=scroll_bottom",
             "cmd+pageup=scroll_page_up", "cmd+pagedown=scroll_page_down", "cmd+ctrl+f=toggle_fullscreen",
             "cmd+shift+e=next_look", "cmd+shift+i=rename_tab"};
        for (int i = 1; i <= 8; ++i) b << QStringLiteral("cmd+%1=goto_tab:%1").arg(i);
        b << "cmd+9=last_tab";
    } else {
        b = {"ctrl+shift+t=new_tab", "ctrl+shift+w=close_pane", "ctrl+shift+q=close_window", "ctrl+shift+n=new_window",
             "ctrl+tab=next_tab", "ctrl+shift+tab=previous_tab", "ctrl+pagedown=next_tab", "ctrl+pageup=previous_tab",
             "ctrl+shift+d=split_right", "ctrl+shift+e=split_down", "ctrl+shift+]=next_pane", "ctrl+shift+[=previous_pane",
             "ctrl+alt+left=focus_left", "ctrl+alt+right=focus_right", "ctrl+alt+up=focus_up", "ctrl+alt+down=focus_down",
             "ctrl+shift+enter=toggle_zoom", "ctrl+shift+equal=equalize_panes", "ctrl+shift+b=toggle_broadcast",
             "ctrl+shift+c=copy", "ctrl+shift+v=paste", "shift+insert=paste_selection", "ctrl+shift+a=select_all",
             "ctrl+shift+f=search", "ctrl+shift+p=command_palette", "ctrl+comma=settings",
             "ctrl+shift+comma=reload_config", "ctrl+equal=increase_font", "ctrl+plus=increase_font",
             "ctrl+minus=decrease_font", "ctrl+0=reset_font", "ctrl+shift+up=previous_prompt",
             "ctrl+shift+down=next_prompt", "ctrl+shift+o=copy_last_output", "ctrl+shift+k=clear",
             "shift+home=scroll_top", "shift+end=scroll_bottom", "shift+pageup=scroll_page_up",
             "shift+pagedown=scroll_page_down", "f11=toggle_fullscreen", "ctrl+shift+g=next_look",
             "ctrl+shift+r=rename_tab"};
        for (int i = 1; i <= 8; ++i) b << QStringLiteral("alt+%1=goto_tab:%1").arg(i);
        b << "alt+9=last_tab";
    }
    return b;
}

QString camel(const QString &key)
{
    QString out;
    bool up = false;
    for (QChar c : key) {
        if (c == '-') { up = true; continue; }
        out += up ? c.toUpper() : c;
        up = false;
    }
    return out;
}

int keyFromName(const QString &n)
{
    static const QHash<QString, int> named = {
        {"enter", Qt::Key_Return}, {"return", Qt::Key_Return}, {"tab", Qt::Key_Tab}, {"space", Qt::Key_Space},
        {"escape", Qt::Key_Escape}, {"esc", Qt::Key_Escape}, {"backspace", Qt::Key_Backspace},
        {"delete", Qt::Key_Delete}, {"insert", Qt::Key_Insert}, {"home", Qt::Key_Home}, {"end", Qt::Key_End},
        {"pageup", Qt::Key_PageUp}, {"page_up", Qt::Key_PageUp}, {"pagedown", Qt::Key_PageDown},
        {"page_down", Qt::Key_PageDown}, {"up", Qt::Key_Up}, {"down", Qt::Key_Down}, {"left", Qt::Key_Left},
        {"right", Qt::Key_Right}, {"plus", Qt::Key_Plus}, {"minus", Qt::Key_Minus}, {"equal", Qt::Key_Equal},
        {"comma", Qt::Key_Comma}, {"period", Qt::Key_Period}, {"slash", Qt::Key_Slash},
        {"semicolon", Qt::Key_Semicolon}, {"grave", Qt::Key_QuoteLeft}, {"backslash", Qt::Key_Backslash}};
    if (auto it = named.find(n); it != named.end()) return *it;
    static const QRegularExpression fkey(QStringLiteral("^f([0-9]{1,2})$"));
    if (auto m = fkey.match(n); m.hasMatch()) return Qt::Key_F1 + m.captured(1).toInt() - 1;
    if (n.size() == 1) return n.at(0).toUpper().unicode();
    return 0;
}

// Shifted punctuation arrives as the shifted symbol; bindings name the base key.
int baseKey(int key)
{
    static const QHash<int, int> m = {
        {Qt::Key_Enter, Qt::Key_Return}, {Qt::Key_Backtab, Qt::Key_Tab}, {Qt::Key_BraceLeft, Qt::Key_BracketLeft},
        {Qt::Key_BraceRight, Qt::Key_BracketRight}, {Qt::Key_Less, Qt::Key_Comma}, {Qt::Key_Greater, Qt::Key_Period},
        {Qt::Key_Question, Qt::Key_Slash}, {Qt::Key_Colon, Qt::Key_Semicolon}, {Qt::Key_AsciiTilde, Qt::Key_QuoteLeft},
        {Qt::Key_Bar, Qt::Key_Backslash}, {Qt::Key_Underscore, Qt::Key_Minus}};
    return m.value(key, key);
}

QString unquote(QString v)
{
    v = v.trimmed();
    if (v.size() >= 2 && v.startsWith('"') && v.endsWith('"')) v = v.mid(1, v.size() - 2);
    return v;
}

QColor parseColor(const QString &v)
{
    const QByteArray b = v.toUtf8();
    GhosttyColorRgb c;
    if (ghostty_color_parse(b.constData(), size_t(b.size()), &c) == GHOSTTY_SUCCESS) return QColor(c.r, c.g, c.b);
    return QColor::fromString(v.startsWith('#') ? v : '#' + v);
}

QStringList themeDirs()
{
    const QString home = QDir::homePath();
    return {home + "/.config/itcrt/themes", ":/itcrt/themes", home + "/.config/ghostty/themes",
            "/usr/share/ghostty/themes", "/usr/local/share/ghostty/themes",
            "/Applications/Ghostty.app/Contents/Resources/ghostty/themes"};
}

void fillPalette(Theme &t)
{
    GhosttyColorRgb p[256];
    ghostty_color_palette_default(p);
    for (int i = 0; i < 256; ++i) t.palette[size_t(i)] = QColor(p[i].r, p[i].g, p[i].b);
}
} // namespace

Config *Config::instance() { return g_instance; }

Config::Config(const QString &path, QObject *parent)
    : QObject(parent), m_path(path),
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
      m_opts(QQmlPropertyMap::create(this))
#else
      m_opts(new QQmlPropertyMap(this))
#endif
{
    g_instance = this;
    for (const Def &d : defs()) m_opts->insert(camel(d.key), d.value);
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(60);
    connect(&m_reloadTimer, &QTimer::timeout, this, [this] {
        // Unsaved changes would be undone; saving them brings us back here.
        if (m_pending.isEmpty()) load();
    });
    m_flushTimer.setSingleShot(true);
    m_flushTimer.setInterval(400);
    connect(&m_flushTimer, &QTimer::timeout, this, &Config::flush);
    connect(qApp, &QCoreApplication::aboutToQuit, this, &Config::flush);
    // Editors usually replace the file, so watch the folder as well.
    auto poke = [this] {
        if (m_pending.isEmpty()) m_reloadTimer.start();
    };
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, poke);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, poke);
    ensureFile();
    m_watcher.addPath(QFileInfo(m_path).absolutePath());
    load();
}

void Config::ensureFile()
{
    if (QFile::exists(m_path)) return;
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QFile::copy(QStringLiteral(":/itcrt/config.default"), m_path);
    QFile::setPermissions(m_path, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
}

QVariant Config::value(const QString &key) const { return m_values.value(key); }

QColor Config::accent() const
{
    if (m_values.value("phosphor").toDouble() > 0.5) return m_theme.foreground;
    return m_theme.palette[4];
}

bool Config::applyThemeLine(Theme &t, const QString &key, const QString &value)
{
    if (key == "palette") {
        const QByteArray b = value.toUtf8();
        uint8_t i = 0;
        GhosttyColorRgb c;
        if (ghostty_color_parse_palette_entry(b.constData(), size_t(b.size()), &i, &c) != GHOSTTY_SUCCESS) return false;
        t.palette[i] = QColor(c.r, c.g, c.b);
        return true;
    }
    QColor *slot = key == "background" ? &t.background : key == "foreground" ? &t.foreground
        : key == "cursor-color" ? &t.cursor : key == "cursor-text" ? &t.cursorText
        : key == "selection-background" ? &t.selectionBackground
        : key == "selection-foreground" ? &t.selectionForeground : nullptr;
    if (!slot) return false;
    const QColor c = parseColor(value);
    if (!c.isValid()) return false;
    *slot = c;
    return true;
}

std::optional<Theme> Config::loadTheme(const QString &name) const
{
    QString file;
    if (QDir::isAbsolutePath(name) || name.startsWith("~/")) {
        file = name.startsWith("~/") ? QDir::homePath() + name.mid(1) : name;
    } else {
        for (const QString &d : themeDirs())
            for (const QString &ext : {QString(), QStringLiteral(".itermcolors")})
                if (file.isEmpty() && QFileInfo(d + '/' + name + ext).isFile()) file = d + '/' + name + ext;
    }
    QFile f(file);
    if (file.isEmpty() || !f.open(QIODevice::ReadOnly)) return std::nullopt;
    Theme t;
    fillPalette(t);

    if (file.endsWith(".itermcolors")) { // iTerm2: an XML property list
        QXmlStreamReader x(&f);
        QString color, component;
        double rgb[3] = {};
        int depth = 0;
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement()) {
                if (x.name() == u"dict") {
                    ++depth;
                } else if (x.name() == u"key") {
                    (depth == 1 ? color : component) = x.readElementText();
                } else if (x.name() == u"real" || x.name() == u"integer") {
                    const double v = x.readElementText().toDouble();
                    if (component.startsWith("Red")) rgb[0] = v;
                    if (component.startsWith("Green")) rgb[1] = v;
                    if (component.startsWith("Blue")) rgb[2] = v;
                }
            } else if (x.isEndElement() && x.name() == u"dict" && depth-- == 2) {
                const QColor c = QColor::fromRgbF(float(qBound(0., rgb[0], 1.)), float(qBound(0., rgb[1], 1.)),
                                                  float(qBound(0., rgb[2], 1.)));
                static const QRegularExpression ansi(QStringLiteral("^Ansi (\\d+) Color$"));
                if (auto m = ansi.match(color); m.hasMatch() && m.captured(1).toInt() < 16)
                    t.palette[size_t(m.captured(1).toInt())] = c;
                else if (color == "Background Color") t.background = c;
                else if (color == "Foreground Color") t.foreground = c;
                else if (color == "Cursor Color") t.cursor = c;
                else if (color == "Cursor Text Color") t.cursorText = c;
                else if (color == "Selection Color") t.selectionBackground = c;
                else if (color == "Selected Text Color") t.selectionForeground = c;
            }
        }
        if (x.hasError()) return std::nullopt;
        return t;
    }

    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        const qsizetype eq = line.indexOf('=');
        if (line.startsWith('#') || eq < 0) continue;
        applyThemeLine(t, line.left(eq).trimmed(), unquote(line.mid(eq + 1)));
    }
    return t;
}

void Config::bind(const QString &spec)
{
    // "ctrl+shift+t=new_tab". The action may itself contain '='.
    const qsizetype eq = spec.indexOf('=', 1);
    if (spec == "clear") { m_bindings.clear(); return; }
    if (eq < 0) { m_errors << tr("keybind \"%1\" has no action").arg(spec); return; }
    Qt::KeyboardModifiers mods;
    int key = 0;
    for (const QString &raw : spec.left(eq).split('+')) {
        const QString p = raw.trimmed().toLower();
        // Qt calls the Command key "Control" on macOS and Control "Meta".
        if (p == "ctrl" || p == "control") mods |= kMac ? Qt::MetaModifier : Qt::ControlModifier;
        else if (p == "cmd" || p == "super" || p == "command") mods |= kMac ? Qt::ControlModifier : Qt::MetaModifier;
        else if (p == "alt" || p == "opt" || p == "option") mods |= Qt::AltModifier;
        else if (p == "shift") mods |= Qt::ShiftModifier;
        else key = keyFromName(p);
    }
    if (!key) { m_errors << tr("keybind \"%1\" has an unknown key").arg(spec); return; }
    const QKeyCombination c(mods, Qt::Key(key));
    const QString action = spec.mid(eq + 1).trimmed();
    m_bindings.removeIf([&](const auto &b) { return b.first == c; });
    if (action != "unbind") m_bindings.append({c, action});
}

QString Config::actionFor(const QKeyEvent *e) const
{
    const auto mods = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    auto find = [&](Qt::KeyboardModifiers m, int k) -> QString {
        const QKeyCombination c(m, Qt::Key(k));
        for (const auto &b : m_bindings)
            if (b.first == c) return b.second;
        return {};
    };
    QString a = find(mods, baseKey(e->key()));
    if (!a.isEmpty()) return a;
    if (mods & Qt::ShiftModifier) {
        if (e->key() == Qt::Key_Plus) {
            // "+" is shift+equal on many layouts, and people mean either.
            a = find(mods, Qt::Key_Equal);
            if (a.isEmpty()) a = find(mods & ~Qt::ShiftModifier, Qt::Key_Plus);
        }
    }
    return a;
}

QString Config::shortcutFor(const QString &action) const
{
    for (const auto &b : m_bindings)
        if (b.second == action) return QKeySequence(b.first).toString(QKeySequence::NativeText);
    return {};
}

void Config::reload() { flush(); load(); }

void Config::load()
{
    if (!m_watcher.files().contains(m_path)) m_watcher.addPath(m_path);
    m_errors.clear();
    m_lists.clear();
    m_bindings.clear();
    for (const QString &b : defaultBindings()) bind(b);

    QHash<QString, QVariant> kinds;
    for (const Def &d : defs()) kinds.insert(d.key, d.value);

    QHash<QString, QVariant> user;
    QList<QPair<QString, QString>> themeLines;
    QFile f(m_path);
    if (f.open(QIODevice::ReadOnly)) {
        int n = 0;
        while (!f.atEnd()) {
            ++n;
            const QString line = QString::fromUtf8(f.readLine()).trimmed();
            if (line.isEmpty() || line.startsWith('#')) continue;
            const qsizetype eq = line.indexOf('=');
            const QString key = line.left(eq < 0 ? line.size() : eq).trimmed();
            const QString val = eq < 0 ? QString() : unquote(line.mid(eq + 1));
            static const QStringList themeKeys = {"palette", "background", "foreground", "cursor-color", "cursor-text",
                                                  "selection-background", "selection-foreground"};
            if (eq < 0) m_errors << tr("line %1: expected \"key = value\"").arg(n);
            else if (key == "keybind") bind(val);
            else if (key == "env") m_lists[key] << val;
            else if (themeKeys.contains(key)) themeLines.append({key, val});
            else if (!kinds.contains(key)) m_errors << tr("line %1: unknown option \"%2\"").arg(n).arg(key);
            else {
                bool ok = true;
                QVariant v;
                switch (kinds[key].typeId()) {
                case QMetaType::Bool:
                    v = val == "true";
                    ok = val == "true" || val == "false";
                    break;
                case QMetaType::Int: v = val.toInt(&ok); break;
                case QMetaType::Double: v = val.toDouble(&ok); break;
                default: v = val;
                }
                if (ok) user.insert(key, v);
                else m_errors << tr("line %1: \"%2\" is not a valid value for %3").arg(n).arg(val, key);
            }
        }
    }

    // Defaults, then the preset, then whatever the file says explicitly.
    m_values = kinds;
    const QString look = user.value("look", kinds["look"]).toString();
    QString themeName = user.value("theme", kinds["theme"]).toString();
    const bool ownColors = themeName == "auto";
    bool known = false;
    for (const Look &p : lookTable()) {
        if (look != p.name) continue;
        known = true;
        for (const auto &v : p.values)
            // Recoloring belongs to the look's own colors, not to a chosen theme.
            if (ownColors || qstrcmp(v.first, "phosphor") != 0) m_values.insert(v.first, v.second);
    }
    if (!known) m_errors << tr("unknown look \"%1\"").arg(look);
    if (ownColors) themeName = known ? look : QStringLiteral("boring");
    m_values.insert(user);

    if (auto t = loadTheme(themeName)) {
        m_theme = *t;
    } else {
        m_errors << tr("theme \"%1\" was not found").arg(themeName);
        m_theme = Theme();
        fillPalette(m_theme);
    }
    for (const auto &l : themeLines)
        if (!applyThemeLine(m_theme, l.first, l.second))
            m_errors << tr("\"%1\" is not a valid value for %2").arg(l.second, l.first);

    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it) {
        const QString k = camel(it.key());
        if (m_opts->value(k) != it.value()) m_opts->insert(k, it.value());
    }
    emit changed();
}

void Config::set(const QString &key, const QVariant &wanted)
{
    // Actions arrive as text; give the value the type its option has.
    QVariant value = wanted;
    for (const Def &d : defs())
        if (key == d.key && value.typeId() == QMetaType::QString) value.convert(d.value.metaType());
    QString text = value.toString();
    if (value.typeId() == QMetaType::Double) text = QString::number(value.toDouble(), 'g', 4);
    m_pending.removeIf([&](const auto &p) { return p.first == key; });
    m_pending.append({key, text});
    // Show it right away; the file follows once the slider rests.
    m_values.insert(key, value);
    m_opts->insert(camel(key), value);
    emit changed();
    m_flushTimer.start();
}

void Config::flush()
{
    if (m_pending.isEmpty()) return;
    QStringList lines;
    QFile in(m_path);
    if (in.open(QIODevice::ReadOnly)) {
        lines = QString::fromUtf8(in.readAll()).split('\n');
        if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
        in.close();
    } else if (in.exists()) {
        return; // unreadable: do not replace what we cannot see
    }
    for (const auto &p : std::as_const(m_pending)) {
        if (p.second.isNull()) continue;
        // The last assignment wins when loading, so that is the one to change.
        qsizetype at = -1;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const qsizetype eq = lines[i].indexOf('=');
            if (eq > 0 && lines[i].left(eq).trimmed() == p.first) at = i;
        }
        const QString line = p.first + " = " + p.second;
        if (at >= 0) lines[at] = line;
        else lines << line;
    }
    m_pending.clear();
    QSaveFile out(m_path);
    if (!out.open(QIODevice::WriteOnly)) return;
    out.write((lines.join('\n') + '\n').toUtf8());
    out.commit();
}

void Config::applyLook(const QString &name)
{
    flush();
    // Explicit effect lines would mask the look. Comment them out, so that
    // hand-tuned values can still be found and brought back.
    static const QStringList masked = {"theme", "phosphor", "bloom", "persistence", "scanlines", "noise",
                                       "glow-line", "flicker", "rgb-shift", "vignette"};
    QFile in(m_path);
    if (in.open(QIODevice::ReadOnly)) {
        QStringList lines = QString::fromUtf8(in.readAll()).split('\n');
        in.close();
        bool touched = false;
        for (QString &l : lines) {
            if (!masked.contains(l.section('=', 0, 0).trimmed())) continue;
            l.prepend("# ");
            touched = true;
        }
        if (touched) {
            QSaveFile out(m_path);
            if (!out.open(QIODevice::WriteOnly)) return;
            out.write(lines.join('\n').toUtf8());
            out.commit();
        }
    }
    set("look", name);
    flush();
    load();
}

void Config::nextLook()
{
    const auto &t = lookTable();
    qsizetype i = 0;
    while (i < t.size() && value("look").toString() != t[i].name) ++i;
    applyLook(t[(i + 1) % t.size()].name);
}

QVariantList Config::looks() const
{
    QVariantList l;
    for (const Look &p : lookTable()) l << QVariantMap{{"name", p.name}, {"title", p.title}};
    return l;
}

QStringList Config::themes() const
{
    QStringList l;
    for (const QString &d : themeDirs())
        for (const QFileInfo &i : QDir(d).entryInfoList(QDir::Files))
            l << (i.suffix() == "itermcolors" ? i.completeBaseName() : i.fileName());
    l.removeDuplicates();
    l.sort(Qt::CaseInsensitive);
    return l;
}

QVariantList Config::themeSwatch(const QString &name) const
{
    QVariantList l;
    if (auto t = loadTheme(name)) {
        l << t->background << t->foreground;
        for (size_t i = 1; i < 7; ++i) l << t->palette[i];
    }
    return l;
}

QStringList Config::monospaceFonts() const
{
    QStringList l;
    for (const QString &f : QFontDatabase::families())
        if (!QFontDatabase::isPrivateFamily(f) && QFontDatabase::isFixedPitch(f)) l << f;
    return l;
}

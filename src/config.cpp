// axeTerm - configuration file, themes and key bindings. GPL-3.0-or-later.
#include "config.h"
#include "platform.h"
#include "fonts.h"
#include "writer.h"
#include <QCoreApplication>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QStyleHints>
#include <QProcess>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>
#include <QRegularExpression>
#include <QBuffer>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlQuery>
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
        {"baseline-shift", 0.0},
        {"ligatures", true},
        {"right-to-left", true},          // Hebrew, Arabic and the like as they are read
        {"font-width", 1.0},
        {"font-pixels", 0},  // pixel fonts: their real height, enlarged to font-size
        {"bold-is-bright", false},
        {"font-family-bold", QString()},  // empty: made from font-family
        {"font-family-italic", QString()},
        {"font-family-bold-italic", QString()},
        {"font-feature", QString()},      // ss01, cv02, -calt
        {"font-thicken", false},
        {"underline-offset", 0.0},
        {"underline-thickness", 0},       // 0: by size
        {"minimum-contrast", 1.0},        // WCAG ratio, 1 to 21
        {"faint-opacity", 0.5},
        {"bold-color", QString()},
        {"accent-color", QString()},
        {"link-color", QString()},
        {"underline-color", QString()},
        {"badge-color", QString()},
        {"cursor-guide-color", QString()},
        {"search-foreground", QString()},
        {"search-selected-foreground", QString()},
        {"tab-bar-background", QString()},
        {"tab-bar-foreground", QString()},
        {"status-bar-background", QString()},
        {"status-bar-foreground", QString()},
        {"palette-generate", false},      // colors 16 to 255 out of the first sixteen
        {"palette-harmonious", false},
        {"search-background", QString()},
        {"search-selected-background", QString()},
        {"background-image", QString()},
        {"background-image-opacity", 0.35},
        {"background-image-fit", QStringLiteral("cover")},
        {"theme", QStringLiteral("auto")}  /* auto: the look's own colors */,
        {"background-opacity", 1.0},
        {"background-blur", false},       // what shines through is out of focus, where the desktop can do that
        {"window-padding", 14.0},
        {"window-padding-x", -1.0},       // -1: window-padding
        {"window-padding-y", -1.0},
        {"window-padding-balance", false},
        {"window-padding-color", QStringLiteral("extend")}, // extend: that of the cells beside it | background
        {"background-opacity-cells", false},                // cells with a color of their own are see-through, too
        {"custom-shader", QString()},     // Shadertoy-style files, separated by commas
        {"custom-shader-animation", true},
        {"undo-timeout", 5},              // seconds a closed tab lives on
        {"keep-running", kMac},           // without a window: for --toggle, and in the Dock of a Mac
        {"secure-keyboard-entry", false}, // a Mac: no other program hears what is typed
        {"notify-focused", false},
        {"text-blink", true},
        {"smart-cursor-color", false},
        {"font-style", QString()},        // Medium, Light...
        {"font-style-bold", QString()},   // and for these; "none" draws them like the rest
        {"font-style-italic", QString()},
        {"font-style-bold-italic", QString()},
        {"font-variation", QString()},    // wght=450
        {"strikethrough-offset", 0.0},
        {"split-preserve-zoom", false},
        {"inherit-font-size", true},
        {"click-repeat-interval", 0},     // ms; 0: the system's
        {"mouse-shift-capture", false},
        {"title-report", false},
        {"idle-text", QString()},
        {"idle-after", 60},
        {"window-width", 1040},
        {"window-height", 660},
        {"window-decoration", true},
        {"tab-bar", QStringLiteral("always")},    // always | auto (hides a single tab) | never
        {"tab-position", QStringLiteral("top")},  // top | bottom | left | right
        {"tab-expand", QStringLiteral("hover")},  // vertical tabs: hover | always | never
        {"tab-width", 220},
        {"tab-title", QStringLiteral("title")},         // title | folder | process
        {"tab-numbers", true},
        {"tab-status-colors", true},                    // blue works, yellow waits, green done, red failed
        {"tab-activity", true},                         // spinner and new-output dot
        {"tab-new-position", QStringLiteral("end")},    // end | current
        {"tab-close-focus", QStringLiteral("right")},   // right | left
        {"tab-inherit-directory", true},
        {"split-inherit-directory", true},
        {"window-inherit-directory", true},
        {"window-title", QString()},                    // {title} {folder} {process} {host} {user}
        {"window-state", QStringLiteral("normal")},     // normal | maximized | fullscreen
        {"resize-overlay", QStringLiteral("after-first")},
        {"resize-overlay-position", QStringLiteral("center")},
        {"resize-overlay-duration", 750},               // milliseconds
        {"focus-follows-mouse", false},
        {"split-divider-color", QString()},
        {"split-divider-width", 1},
        {"active-pane-border", false},
        {"unfocused-split-fill", QString()},
        {"scrollbar", QStringLiteral("auto")},          // auto | always | never
        {"badge", QString()},
        {"badge-opacity", 0.22},
        {"badge-size", 0.12},
        {"status-bar", false},
        {"status-bar-panes", false},     // one below each pane instead of one for all
        {"status-bar-items", QStringLiteral("folder git agent process plugins load memory clock")},
        {"command-times", false},
        {"line-times", false},
        {"grapheme-width-method", QStringLiteral("unicode")}, // or legacy: every character for itself
        {"sticky-command", true},          // whose output you scroll through, at the top
        {"pane-titles", false},
        {"double-click", QStringLiteral("word")},
        {"log-format", QStringLiteral("raw")},
        {"archive-directory", QString()},  // the text of a pane when it closes
        {"after-exit", QStringLiteral("close")},
        {"save-history", false},           // commands and copied texts, on disk
        {"offer-passwords", false},        // when a program asks for one
        {"unfocused-window-dim", 0.0},
        {"background-image-interval", 300}, // seconds, when background-image is a folder
        {"clipboard-codepoint-map", QString()}, // U+2500-U+257F=U+002D
        {"bell-volume", 1.0},
        {"triggers", true},                // all of them
        {"toolbelt", false},
        {"toolbelt-width", 240},
        {"toolbelt-items", QStringLiteral("notes folders commands jobs")},
        {"open-links-in", QStringLiteral("browser")},
        {"font-codepoint-map", QString()}, // U+E000-U+F8FF=Symbols Nerd Font, ...
        {"key-remap", QString()},          // super=ctrl, ctrl=super
        {"drop-down-edge", QStringLiteral("top")},
        {"drop-down-size", 45},            // percent of the screen
        {"drop-down-autohide", true},
        {"drop-down-screen", QStringLiteral("mouse")}, // mouse, primary, or the name of one, such as DP-1
        {"instant-replay", 4},           // megabytes for each pane, 0 is off
        {"paste-tab-width", 4},
        {"cursor-style", QStringLiteral("block")},
        {"cursor-blink", true},
        {"cursor-blink-interval", 530},
        {"cursor-opacity", 1.0},
        {"cursor-thickness", 0},          // 0: by display scale
        {"cursor-guide", false},
        {"cursor-hide-unfocused", false},
        {"cursor-click-to-move", true},
        {"scrollback-lines", 100000},
        {"scroll-multiplier", 3.0},
        {"command", QString()},
        {"working-directory", QString()},
        {"initial-command", QString()},   // for the first tab only
        {"initial-text", QString()},      // typed into every new shell
        {"ai-command", QString()},        // claude, codex, or a command that takes the question on its standard input
        {"ai-redact", true},
        {"ai-agents", QStringLiteral("claude codex gemini aider opencode goose amp cursor-agent copilot crush")},
        {"ai-tab-titles", true},
        {"ai-status", true},
        {"ai-notify", true},
        {"api", false},                   // scripts may read and control panes
        {"default-profile", QString()},
        {"ssh-integration", true},
        {"programs-in-tabs", false},     // what "axeterm -e" opens is a tab of the window used last
        {"ssh-splits", false},            // splits and tabs open on the same server
        {"term", QStringLiteral("xterm-256color")},  // known to every host you may ssh into
        {"wait-after-command", false},
        {"enquiry-response", QString()},
        {"log-directory", QString()},
        {"open-with", QString()},         // code -g {file}:{line}
        {"image-storage-limit", 256},     // MB
        {"shell-integration", true},
        {"copy-on-select", false},
        {"copy-trim", true},
        {"selection-clear-on-typing", true},
        {"selection-clear-on-copy", false},
        {"selection-word-chars", QString()},  // where double-click stops; empty: the usual
        {"right-click", QStringLiteral("menu")},
        {"middle-click", QStringLiteral("selection")},
        {"mouse-reporting", true},
        {"programs-may-not", QString()}, // of barrable() below
        {"mouse-hide-while-typing", true},
        {"wheel-zoom", true},
        {"scroll-on-keystroke", true},
        {"scroll-on-output", false},
        {"link-url", true},
        {"link-previews", true},
        {"clipboard-read", false},
        {"check-for-updates", false},     // once a day, by itself
        {"desktop-notifications", true},
        {"ignore-notifications", QString()}, // a pattern: those of programs that match it are not shown
        {"bell-sound", QString()},        // system, or a sound file
        {"bell-attention", true},
        {"bell-count", true},            // how often it rang while you were away, in the title and on the icon
        {"done-sound", QString()},       // for "alert when this command ends": system, or a file
        {"failed-sound", QString()},
        {"bell-ignore", QString()},      // programs whose bell is not heard
        {"paste-protection", true},
        {"clipboard-write", true},
        {"wheel-up-text", QString()},     // typed for each line in full-screen programs without mouse support, such as "k"
        {"wheel-down-text", QString()},
        {"suggest-commands", false},      // the rest of an earlier command, behind the cursor
        {"command-buttons", true},        // on the line of a command, under the pointer
        {"cursor-trail", false},          // a jump of the cursor leaves something for the eye to follow
        {"split-navigation-wraps", false},
        {"log-name", QStringLiteral("axeterm-{date}-{time}-{id}")},
        {"tmux-clipboard", true},         // what is copied in an attached tmux is copied here
        {"option-as-alt", true},
        {"alt-side", QStringLiteral("both")}, // which one programs hear; the other writes what the layout says
        {"confirm-close", true},
        {"restore-session", true},
        {"restore-lines", 10000},         // of each pane; 0: only windows, tabs and splits
        {"restore-at-once", true},        // after a crash
        {"notify-after", 10},
        {"visual-bell", true},
        {"command-marks", true},
        {"unfocused-split-opacity", 0.7},
        {"look", QStringLiteral("ibm-3278")},
        {"phosphor", 0.0},
        {"text-color", QString()},   // empty: the look's
        {"screen-color", QString()},
        {"effects", true},
        {"effects-fps", 30},
        // The scales are cool-retro-term's, so its values can be used as they are.
        {"brightness", 0.5},
        {"contrast", 1.0},
        {"saturation", 0.0},
        {"bloom", 0.0},
        {"persistence", 0.0},
        {"scanlines", 0.0},
        {"noise", 0.0},
        {"glow-line", 0.0},
        {"flicker", 0.0},
        {"jitter", 0.0},
        {"horizontal-sync", 0.0},
        {"rgb-shift", 0.0},
        {"ambient", 0.0},
        {"vignette", 0.0},
        {"glow-radius", 40.0},
        {"glow-line-speed", 1.0},
        {"glow-line-size", 120.0},
        {"scanline-size", 3.0},
        {"scanlines-over-text", false},
        {"soft-text", false},  // draw text at 100 % and let the display scale enlarge it
        {"text-blur", 0.0},
        {"scanline-style", QStringLiteral("lines")},  // lines | pixels | subpixels
    };
    return d;
}

// What the options that are one of a few words may say.
static bool barrable(const QString &words)
{
    static const QStringList all{"title", "clicks", "wheel", "focus", "scroll", "brackets", "cursor"};
    const auto l = words.split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts);
    return std::all_of(l.begin(), l.end(), [](const QString &w) { return all.contains(w); });
}

const QHash<QString, QStringList> &choices()
{
    static const QHash<QString, QStringList> c = {
        {"tab-bar", {"always", "auto", "never"}}, {"tab-position", {"top", "bottom", "left", "right"}},
        {"tab-expand", {"hover", "always", "never"}}, {"tab-title", {"title", "folder", "process"}},
        {"tab-new-position", {"end", "current"}}, {"tab-close-focus", {"right", "left"}},
        {"cursor-style", {"block", "bar", "underline"}}, {"scanline-style", {"lines", "pixels", "subpixels"}},
        {"window-state", {"normal", "maximized", "fullscreen"}}, {"resize-overlay", {"always", "after-first", "never"}},
        {"resize-overlay-position", {"center", "top-left", "top-center", "top-right", "bottom-left", "bottom-center", "bottom-right"}}, {"window-padding-color", {"extend", "background"}},
        {"scrollbar", {"auto", "always", "never"}}, {"open-links-in", {"browser", "pane"}}, {"double-click", {"word", "smart"}}, {"log-format", {"raw", "plain", "asciinema"}}, {"after-exit", {"close", "keep", "restart"}}, {"alt-side", {"both", "left", "right"}}, {"drop-down-edge", {"top", "bottom", "left", "right"}}, {"background-image-fit", {"cover", "contain", "stretch", "tile", "center"}},
        {"right-click", {"menu", "paste", "copy", "copy-or-paste", "ignore"}},
        {"middle-click", {"selection", "clipboard", "ignore"}}, {"grapheme-width-method", {"unicode", "legacy"}}};
    return c;
}

// Colors with a line of their own. They are shown as they are: a look colors
// what programs draw, not what somebody picked by hand.
const QStringList kThemeKeys = {"palette", "background", "foreground", "cursor-color", "cursor-text", "selection-background", "selection-foreground"};
const QStringList kColorKeys = {"accent-color", "link-color", "underline-color", "badge-color", "cursor-guide-color", "search-foreground", "search-selected-foreground", "tab-bar-background", "tab-bar-foreground", "status-bar-background", "status-bar-foreground",
    "bold-color", "search-background", "search-selected-background", "split-divider-color", "unfocused-split-fill"};

// Everything that makes a look; the rest of the options are left alone by one.
const QStringList &lookKeys()
{
    static const QStringList k = {"theme", "phosphor", "text-color", "screen-color", "contrast", "saturation", "brightness",
        "bloom", "glow-radius", "persistence", "scanlines", "scanline-size", "scanlines-over-text", "scanline-style", "soft-text", "text-blur", "bold-is-bright", "noise", "glow-line", "glow-line-speed",
        "glow-line-size", "flicker", "jitter", "horizontal-sync", "rgb-shift", "ambient", "vignette"};
    static const QStringList all = k + kColorKeys + QStringList{"palette-generate", "palette-harmonious"};
    return all;
}

// cool-retro-term's own profiles, value for value, minus curvature and bezel.
QList<Look> builtinLooks()
{
    using S = QString;
    return {
        {"ibm-3278", "IBM 3278 Reborn", {{"text-color", S("#3cff7a")}, {"screen-color", S("#000000")}, {"soft-text", true}, {"bold-is-bright", true}, {"phosphor", 1.0}, {"bloom", 0.2}, {"brightness", 0.5}, {"persistence", 0.5}, {"contrast", 0.8}, {"ambient", 0.2}}},
        {"neon-cyan", "Neon Cyan", {{"text-color", S("#52f7ff")}, {"screen-color", S("#001018")}, {"soft-text", true}, {"bold-is-bright", true}, {"bloom", 0.6}, {"brightness", 0.6}, {"persistence", 0.1}, {"contrast", 0.9}, {"saturation", 0.6}, {"ambient", 0.1}, {"glow-line", 0.2}, {"noise", 0.1}, {"flicker", 0.1}, {"jitter", 0.1}}},
        {"ghost", "Ghost Terminal", {{"text-color", S("#a6b3c0")}, {"screen-color", S("#0b1014")}, {"soft-text", true}, {"bold-is-bright", true}, {"phosphor", 1.0}, {"bloom", 0.3}, {"brightness", 0.6}, {"persistence", 0.2}, {"contrast", 0.5}, {"ambient", 0.3}, {"glow-line", 0.1}, {"noise", 0.1}}},
        {"plasma", "Plasma", {{"text-color", S("#ff9bd6")}, {"screen-color", S("#070014")}, {"soft-text", true}, {"bold-is-bright", true}, {"bloom", 0.7}, {"brightness", 0.6}, {"persistence", 0.1}, {"contrast", 0.8}, {"saturation", 0.8}, {"ambient", 0.1}, {"glow-line", 0.2}, {"noise", 0.1}, {"flicker", 0.1}, {"jitter", 0.1}, {"rgb-shift", 0.1}}},
        {"boring", "Boring", {{"text-color", S("#ffffff")}, {"screen-color", S("#000000")}, {"soft-text", true}, {"bold-is-bright", true}, {"bloom", 0.5}, {"brightness", 0.5}, {"persistence", 0.05}, {"contrast", 0.8}, {"ambient", 0.1}, {"glow-line", 0.1}}},
        {"e-ink", "E-Ink", {{"text-color", S("#101010")}, {"screen-color", S("#f2f2ec")}, {"soft-text", true}, {"bold-is-bright", true}, {"phosphor", 1.0}, {"brightness", 1.0}, {"persistence", 0.6}, {"contrast", 0.5}, {"ambient", 0.6}}},
        {"amber", "Default Amber", {{"text-color", S("#ff8100")}, {"screen-color", S("#000000")}, {"soft-text", true}, {"bold-is-bright", true}, {"phosphor", 0.8}, {"bloom", 0.6}, {"brightness", 0.5}, {"persistence", 0.3}, {"contrast", 0.8}, {"saturation", 0.2}, {"ambient", 0.3}, {"glow-line", 0.2}, {"noise", 0.1}, {"flicker", 0.1}, {"jitter", 0.2}, {"horizontal-sync", 0.1}}},
        {"green", "Monochrome Green", {{"text-color", S("#0ccc68")}, {"screen-color", S("#000000")}, {"soft-text", true}, {"bold-is-bright", true}, {"phosphor", 1.0}, {"bloom", 0.5}, {"brightness", 0.5}, {"persistence", 0.3}, {"contrast", 0.8}, {"ambient", 0.3}, {"glow-line", 0.2}, {"noise", 0.1}, {"flicker", 0.1}, {"jitter", 0.2}, {"horizontal-sync", 0.1}}},
        {"deep-blue", "Deep Blue", {{"text-color", S("#7fb4ff")}, {"screen-color", S("#000000")}, {"soft-text", true}, {"bold-is-bright", true}, {"bloom", 0.6}, {"brightness", 0.5}, {"persistence", 0.3}, {"contrast", 0.8}, {"saturation", 0.2}, {"glow-line", 0.2}, {"noise", 0.1}, {"flicker", 0.1}, {"jitter", 0.2}, {"horizontal-sync", 0.1}}},
        {"midnight", "Midnight", {{"theme", S("midnight")}, {"bloom", 0.3}, {"glow-line", 0.1}, {"persistence", 0.1}, {"ambient", 0.1}}},
        {"plain", "Plain (no effects)", {{"theme", S("plain")}}},
    };
}

// What programs see while a look colors the screen: its "cool-retro-term" scheme.
Theme rawTheme();

QStringList defaultBindings()
{
    QStringList b;
    if (kMac) { // as in the menus of iTerm2, which MacMenu.qml has as well. The first with cmd is the one the menu shows
        b = {"cmd+t=new_tab", "cmd+alt+t=new_tab_beside", "cmd+alt+shift+t=new_tab_same", "cmd+n=new_window", "cmd+alt+shift+n=new_window_same", "cmd+alt+n=new_float",
             "cmd+w=close_pane", "cmd+alt+w=close_tab", "cmd+shift+w=close_window", "cmd+shift+t=reopen_tab", "cmd+q=quit", "cmd+m=minimize", "cmd+shift+0=toggle_maximize",
             "ctrl+tab=next_tab", "ctrl+shift+tab=previous_tab", "cmd+shift+]=next_tab", "cmd+shift+[=previous_tab", "cmd+ctrl+shift+]=next_group", "cmd+ctrl+shift+[=previous_group",
             "cmd+alt+shift+]=move_tab_right", "cmd+alt+shift+[=move_tab_left", "cmd+alt+shift+right=move_tab_right", "cmd+alt+shift+left=move_tab_left",
             "cmd+d=split_right", "cmd+shift+d=split_down", "cmd+alt+shift+v=split_with:right", "cmd+alt+shift+h=split_with:down", "cmd+]=next_pane", "cmd+[=previous_pane",
             "cmd+alt+left=focus_left", "cmd+alt+right=focus_right", "cmd+alt+up=focus_up", "cmd+alt+down=focus_down",
             "cmd+ctrl+left=resize_split:left", "cmd+ctrl+right=resize_split:right", "cmd+ctrl+up=resize_split:up", "cmd+ctrl+down=resize_split:down",
             "cmd+shift+enter=toggle_zoom", "cmd+ctrl+equal=equalize_panes",
             "cmd+alt+i=toggle_broadcast", "cmd+shift+i=toggle_broadcast_all", "cmd+alt+shift+i=broadcast_off", "cmd+ctrl+alt+shift+i=toggle_hears",
             "cmd+ctrl+shift+d=tmux_detach", "cmd+ctrl+shift+t=tmux_window", "cmd+ctrl+shift+enter=tmux_sessions",
             "cmd+c=copy", "cmd+v=paste", "cmd+a=select_all", "cmd+z=edit:undo", "cmd+shift+z=edit:redo", "cmd+x=edit:cut",
             "cmd+alt+c=copy_as:styled", "cmd+shift+c=copy_mode", "cmd+shift+v=paste_selection", "cmd+alt+v=paste_edited", "cmd+shift+h=paste_history",
             "cmd+shift+a=select_output", "cmd+ctrl+c=copy_last_output", "cmd+j=show_selection", "cmd+alt+o=open_selection", "cmd+alt+e=read", "cmd+s=save_selection",
             "cmd+f=search", "cmd+g=next_match", "cmd+shift+g=previous_match", "cmd+e=search_selection", "cmd+alt+shift+e=clear_search", "cmd+shift+f=search_all",
             "cmd+alt+shift+f=filter", "cmd+alt+u=links",
             "cmd+shift+m=set_mark", "cmd+shift+j=jump_to_mark", "cmd+shift+down=next_mark:any", "cmd+shift+up=previous_mark:any", "cmd+alt+m=annotate",
             "cmd+alt+shift+down=next_note", "cmd+alt+shift+up=previous_note", "cmd+alt+a=alert_when_done", "cmd+shift+l=fold", "cmd+alt+shift+l=fold:all",
             "cmd+k=clear", "cmd+shift+k=clear_scrollback", "cmd+alt+k=clear_replay", "cmd+l=clear_above:selection", "cmd+alt+l=clear_above:prompt", "cmd+r=reset",
             "cmd+up=previous_prompt", "cmd+down=next_prompt", "cmd+home=scroll_top", "cmd+end=scroll_bottom", "cmd+pageup=scroll_page_up", "cmd+pagedown=scroll_page_down",
             "cmd+ctrl+f=toggle_fullscreen", "cmd+shift+b=toggle_toolbelt", "cmd+u=toggle_opacity", "cmd+slash=find_cursor", "cmd+alt+semicolon=toggle:cursor-guide",
             "cmd+shift+e=toggle_line_times", "cmd+alt+shift+y=toggle:suggest-commands", "cmd+shift+o=open_quickly", "cmd+alt+b=instant_replay",
             "cmd+plus=increase_font", "cmd+equal=increase_font", "cmd+minus=decrease_font", "cmd+0=reset_font", "cmd+alt+0=reset_size",
             "cmd+comma=settings", "cmd+i=settings", "cmd+o=settings:terminal", "cmd+shift+comma=reload_config", "cmd+shift+p=command_palette",
             "cmd+semicolon=autocomplete", "cmd+shift+semicolon=command_history", "cmd+alt+slash=recent_folders", "cmd+shift+period=composer",
             "cmd+alt+r=coprocess", "cmd+alt+shift+r=stop_coprocess", "cmd+alt+shift+b=bury_tab", "cmd+alt+f=password",
             "cmd+shift+s=save_arrangement", "cmd+alt+shift+s=save_window", "cmd+p=print:screen", "cmd+alt+p=print:selection", "cmd+alt+shift+p=print:all",
             "cmd+y=ai_ask", "cmd+alt+y=ai_explain", "cmd+shift+y=agents", "cmd+alt+shift+c=agents", "cmd+ctrl+j=next_agent",
             "cmd+shift+slash=help", "cmd+shift+backslash=tab_overview", "cmd+shift+minus=toggle:drop-down-autohide", "cmd+ctrl+e=next_look", "cmd+ctrl+r=rename_tab", "cmd+ctrl+i=inspector"};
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
             "ctrl+shift+r=rename_tab", "ctrl+shift+z=reopen_tab", "ctrl+shift+space=copy_mode", "ctrl+shift+h=paste_history",
             "ctrl+shift+semicolon=autocomplete", "ctrl+shift+m=set_mark", "ctrl+shift+period=composer", "ctrl+shift+backslash=tab_overview",
             "ctrl+alt+f=search_all", "ctrl+shift+i=inspector", "ctrl+shift+y=ai_ask", "ctrl+shift+l=agents", "ctrl+shift+j=next_agent", "ctrl+shift+pageup=move_tab_left",
             "ctrl+shift+pagedown=move_tab_right", "ctrl+alt+shift+left=resize_split:left",
             "ctrl+alt+shift+right=resize_split:right", "ctrl+alt+shift+up=resize_split:up",
             "ctrl+alt+shift+down=resize_split:down"};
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

// "ctrl+shift+t". Nothing if the key is unknown.
std::optional<QKeyCombination> parseChord(const QString &text)
{
    Qt::KeyboardModifiers mods;
    int key = 0;
    bool known = true;
    for (const QString &raw : text.split('+')) {
        const QString p = raw.trimmed().toLower();
        // Qt calls the Command key "Control" on macOS and Control "Meta".
        if (p == "ctrl" || p == "control") mods |= kMac ? Qt::MetaModifier : Qt::ControlModifier;
        else if (p == "cmd" || p == "super" || p == "command") mods |= kMac ? Qt::ControlModifier : Qt::MetaModifier;
        else if (p == "alt" || p == "opt" || p == "option") mods |= Qt::AltModifier;
        else if (p == "shift") mods |= Qt::ShiftModifier;
        else if (key || !(key = keyFromName(p))) known = false; // one key, and each of its helpers by its right name: "ctrol+x" is not x
    }
    if (!key || !known) return std::nullopt;
    return QKeyCombination(mods, Qt::Key(key));
}

static Qt::KeyboardModifier modifierFromName(const QString &n)
{
    if (n == "ctrl" || n == "control") return kMac ? Qt::MetaModifier : Qt::ControlModifier;
    if (n == "cmd" || n == "super" || n == "command") return kMac ? Qt::ControlModifier : Qt::MetaModifier;
    if (n == "alt" || n == "opt" || n == "option") return Qt::AltModifier;
    return n == "shift" ? Qt::ShiftModifier : Qt::NoModifier;
}

// The other way around. Empty for keys the file has no name for.
QString chordName(QKeyCombination c)
{
    static const QStringList names = {"enter", "tab", "space", "escape", "backspace", "delete", "insert", "home", "end",
                                      "pageup", "pagedown", "up", "down", "left", "right", "plus", "minus", "equal",
                                      "comma", "period", "slash", "semicolon", "grave", "backslash"};
    const int key = c.key();
    QString name;
    for (const QString &n : names)
        if (keyFromName(n) == key) name = n;
    if (name.isEmpty() && key >= Qt::Key_F1 && key <= Qt::Key_F35) name = 'f' + QString::number(key - Qt::Key_F1 + 1);
    if (name.isEmpty() && key > 0x20 && key < 0xffff) name = QString(QChar(key)).toLower();
    if (name.isEmpty()) return {};
    QString out;
    if (c.keyboardModifiers() & (kMac ? Qt::MetaModifier : Qt::ControlModifier)) out += "ctrl+";
    if (c.keyboardModifiers() & (kMac ? Qt::ControlModifier : Qt::MetaModifier)) out += kMac ? "cmd+" : "super+";
    if (c.keyboardModifiers() & Qt::AltModifier) out += "alt+";
    if (c.keyboardModifiers() & Qt::ShiftModifier) out += "shift+";
    out += name;
    const auto back = parseChord(out);
    return back && *back == c ? out : QString();
}

// The chords an action has before the file says anything.
QStringList defaultChords(const QString &action)
{
    QStringList l;
    for (const QString &b : defaultBindings())
        if (b.mid(b.indexOf('=', 1) + 1) == action) l << b.left(b.indexOf('=', 1));
    return l;
}

constexpr auto kChordModifiers = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;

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
    return {home + "/.config/axeterm/themes", ":/axeterm/themes", home + "/.config/ghostty/themes",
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

namespace {
Theme rawTheme()
{
    static const char *ansi[16] = {"#000000", "#ff2b2b", "#1cac78", "#f8d568", "#2b6cc4", "#ff1dce", "#18a7b5", "#b3b3b3",
                                   "#6a6a6a", "#fd5e53", "#a8e4a0", "#fefe22", "#9aceeb", "#fc74fd", "#eceabe", "#ffffff"};
    Theme t;
    fillPalette(t);
    for (size_t i = 0; i < 16; ++i) t.palette[i] = QColor(ansi[i]);
    t.background = Qt::black;
    t.foreground = Qt::white;
    return t;
}
}

QColor Tint::map(const QColor &c) const
{
    const double in[3] = {c.redF(), c.greenF(), c.blueF()};
    const double grey = 0.21 * in[0] + 0.72 * in[1] + 0.04 * in[2];
    double out[3];
    for (int i = 0; i < 3; ++i)
        out[i] = background[i] * (1 - grey) + grey * font[i] * (1 - chroma) + in[i] * font[i] * chroma;
    return QColor::fromRgbF(float(qBound(0., out[0], 1.)), float(qBound(0., out[1], 1.)), float(qBound(0., out[2], 1.)));
}

Tint Config::makeTint(const QHash<QString, QVariant> &v)
{
    Tint t;
    t.on = true;
    t.chroma = 1 - qBound(0.0, v.value("phosphor", 0.0).toDouble(), 1.0);
    const double contrast = v.value("contrast", 1.0).toDouble(), saturation = v.value("saturation", 0.0).toDouble();
    QColor f = parseColor(v.value("text-color").toString()), b = parseColor(v.value("screen-color").toString());
    if (!f.isValid()) f = Qt::white;
    if (!b.isValid()) b = Qt::black;
    const double fc[3] = {f.red() / 256., f.green() / 256., f.blue() / 256.}, bc[3] = {b.red() / 256., b.green() / 256., b.blue() / 256.};
    const double k = 0.7 + 0.3 * contrast;
    for (int i = 0; i < 3; ++i) {
        const double s = fc[i] * (1 - saturation / 2) + saturation / 2;
        t.font[i] = bc[i] * (1 - k) + s * k;
        t.background[i] = s * (1 - k) + bc[i] * k;
    }
    return t;
}

double Config::fontPixels() const { return m_values.value("font-size").toDouble() * (kMac ? 1.0 : 96.0 / 72.0); }

// The colors of these options, with single ones on top of them, in that order
Config::Painted Config::paint(const QHash<QString, QVariant> &values, const QList<ColorLines> &lines) const
{
    Painted p;
    const QString name = themeNow(values.value("theme", "auto").toString());
    if (name == "auto") {
        p.tint = makeTint(values);
        p.theme = rawTheme();
    }
    if (!p.tint.on) {
        if (auto t = loadTheme(name)) {
            p.theme = *t;
        } else {
            p.wrong << tr("theme \"%1\" was not found").arg(name);
            p.theme = Theme();
            fillPalette(p.theme);
            p.found = false;
        }
    }
    for (const ColorLines &some : lines)
        for (const auto &l : some) {
            if (!applyThemeLine(p.theme, l.first, l.second)) {
                p.wrong << tr("\"%1\" is not a valid value for %2").arg(l.second, l.first);
                continue;
            }
            p.literal << (l.first == "background" ? Background : l.first == "foreground" ? Foreground : l.first == "cursor-color" ? Cursor
                          : l.first == "palette" ? l.second.section('=', 0, 0).trimmed().toInt() : None);
        }
    if (p.tint.on) { // what programs draw blends between the colors that are really there
        auto put = [](double (&to)[3], const QColor &c) { to[0] = c.redF(); to[1] = c.greenF(); to[2] = c.blueF(); };
        if (p.literal.contains(Background)) put(p.tint.background, p.theme.background);
        if (p.literal.contains(Foreground)) put(p.tint.font, p.theme.foreground);
    }
    return p;
}

void Config::buildColors()
{
    const Painted p = paint(m_values, {m_lookLines, m_inherited, m_themeLines});
    m_theme = p.theme;
    m_tint = p.tint;
    m_literal = p.literal;
    m_errors << p.wrong;
    if (m_values.value("palette-generate").toBool()) {
        GhosttyColorRgb p[256];
        auto rgb = [](const QColor &c) { return GhosttyColorRgb{uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue())}; };
        for (size_t i = 0; i < 256; ++i) p[i] = rgb(m_theme.palette[i]);
        const GhosttyColorRgb bg = rgb(m_theme.background), fg = rgb(m_theme.foreground);
        const auto own = m_theme.palette;
        ghostty_color_palette_generate(p, nullptr, &bg, &fg, m_values.value("palette-harmonious").toBool(), p);
        for (int i = 16; i < 256; ++i) m_theme.palette[size_t(i)] = literal(i) ? own[size_t(i)] : QColor(p[i].r, p[i].g, p[i].b);
    }
}

Config *Config::instance() { return g_instance; }

// A property map needs its owner, and each kind of Config has the same.
static QQmlPropertyMap *newOptions(QObject *owner)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
    return QQmlPropertyMap::create(owner);
#else
    return new QQmlPropertyMap(owner);
#endif
}

Config::Config(const QString &path, QObject *parent) : QObject(parent), m_path(path), m_opts(newOptions(this))
{
    g_instance = this;
    ensureFile();
    init();
}

Config::Config(const QString &path, Config *base)
    : QObject(base), m_path(path), m_name(QFileInfo(path).completeBaseName()), m_base(base), m_opts(newOptions(this))
{
    init();
    connect(base, &Config::changed, this, [this] { save(); load(); });
}

void Config::init()
{
    QVariantHash all; // at once: Qt describes all of them anew with every new one
    for (const Def &d : defs()) all.insert(camel(d.key), d.value);
    m_opts->insert(all);
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(60);
    connect(&m_reloadTimer, &QTimer::timeout, this, [this] {
        // Unsaved changes would be undone; saving them brings us back here.
        if (m_pending.isEmpty() || !m_unsaved.isEmpty()) load(); // see watch()
    });
    m_flushTimer.setSingleShot(true);
    m_flushTimer.setInterval(400);
    connect(&m_flushTimer, &QTimer::timeout, this, &Config::save);
    connect(qApp, &QCoreApplication::aboutToQuit, this, &Config::flush);
    // Editors usually replace the file, so watch the folder as well.
    auto poke = [this] {
        if (m_pending.isEmpty() || !m_unsaved.isEmpty()) m_reloadTimer.start();
    };
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, poke);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this, poke] { if (lookOfFiles() != m_looked) poke(); });
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (!m_values.value("theme").toString().contains("light:")) return;
        m_errors.clear();
        load();
    });
    load();
}

QString Config::profileFile(const QString &name)
{
    if (name.isEmpty() || name.contains('/') || name.startsWith('.')) return {};
    return QFileInfo(g_instance->m_path).absolutePath() + "/profiles/" + name + ".conf";
}

QStringList Config::profiles() const
{
    QStringList l;
    for (const QFileInfo &i : QDir(QFileInfo(g_instance->m_path).absolutePath() + "/profiles").entryInfoList({"*.conf"}, QDir::Files, QDir::Name)) l << i.completeBaseName();
    return l;
}

Config *Config::profile(const QString &name)
{
    if (m_base) return m_base->profile(name);
    if (Config *c = m_profiles.value(name)) return c;
    const QString file = profileFile(name);
    if (file.isEmpty() || !QFileInfo(file).isFile()) return this;
    auto *c = new Config(file, this);
    connect(c, &Config::said, this, &Config::said);
    return m_profiles[name] = c;
}

static QString slug(const QString &title);
QString Config::createProfile(const QString &title)
{
    const QString name = slug(title), file = profileFile(name);
    if (file.isEmpty()) return {};
    if (QFile::exists(file)) return {}; // names that differ in signs only are the same file
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write("# Profile. Everything that is not here is as in the main configuration.\n");
    f.close();
    emit g_instance->profilesChanged();
    return name;
}

bool Config::deleteProfile(const QString &name)
{
    const QString file = profileFile(name);
    Writer::disk().waitFor("config " + file); // or it would be there again
    if (file.isEmpty() || !QFile::moveToTrash(file)) return false;
    if (Config *c = g_instance->m_profiles.take(name)) {
        c->disconnect();
        c->m_pending.clear();
        c->m_left.clear();
        emit g_instance->profilesChanged(); // whoever uses it lets go of it now
        c->deleteLater();
    } else emit g_instance->profilesChanged();
    return true;
}

void Config::ensureFile()
{
    if (QFile::exists(m_path)) return;
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QFile::copy(QStringLiteral(":/axeterm/config.default"), m_path);
    QFile::setPermissions(m_path, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
}

QVariant Config::value(const QString &key) const { return m_values.value(key); }

QColor Config::accent() const
{
    if (const QColor own = colorOption("accent-color"); own.isValid()) return own;
    if (m_tint.on) return foreground();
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

// "light:one,dark:other" follows the desktop.
QString Config::themeNow(const QString &name)
{
    if (!name.contains("light:") || !name.contains("dark:")) return name;
    const QString want = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light ? "light:" : "dark:";
    for (const QString &part : name.split(','))
        if (part.trimmed().startsWith(want)) return part.trimmed().mid(want.size()).trimmed();
    return name;
}

QString Config::themeFile(const QString &name)
{
    if (QDir::isAbsolutePath(name)) return name;
    if (name.startsWith("~/")) return QDir::homePath() + name.mid(1);
    if (!name.isEmpty()) for (const QString &d : themeDirs())
        for (const QString &ext : {QString(), QStringLiteral(".itermcolors")})
            if (QFileInfo(d + '/' + name + ext).isFile()) return d + '/' + name + ext;
    return {};
}

std::optional<Theme> Config::loadTheme(const QString &name) const
{
    const QString file = themeFile(name);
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

static bool sameAction(const QString &bound, const QString &action) { return bound == action || bound == "performable:" + action; }
static QString written(const QString &value);
static QString included(const QString &from, QString other);
QString Config::sequenceName(const Sequence &s) { QStringList l; for (const QKeyCombination &c : s.keys) l << chordName(c); return l.contains(QString()) ? QString() : l.join('>'); }

void Config::bind(const QString &spec)
{
    Keys k{std::move(m_bindings), std::move(m_sequences)};
    if (const QString wrong = bindIn(k, spec); !wrong.isNull()) m_errors << wrong;
    m_bindings = std::move(k.one);
    m_sequences = std::move(k.several);
}

QString Config::bindIn(Keys &keys, const QString &spec) // what is wrong with it
{
    // "ctrl+shift+t=new_tab". The action may itself contain '='.
    const qsizetype eq = spec.indexOf('=', 1);
    if (spec == "clear") { keys = {}; return {}; }
    if (eq < 0) return tr("keybind \"%1\" has no action").arg(spec);
    const QString action = spec.mid(eq + 1).trimmed();
    // "ctrl+a>n=new_tab": one chord after the other, like tmux's prefix.
    Sequence s{{}, action};
    for (const QString &step : spec.left(eq).split('>')) {
        const auto c = parseChord(step);
        if (!c) return tr("keybind \"%1\" has an unknown key").arg(spec);
        s.keys << *c;
    }
    if (s.keys.size() > 1) {
        keys.several.removeIf([&](const Sequence &o) { return o.keys == s.keys; });
        if (action != "unbind") keys.several.append(s);
        return {};
    }
    keys.one.removeIf([&](const auto &b) { return b.first == s.keys[0]; });
    if (action != "unbind") keys.one.append({s.keys[0], action});
    return {};
}

// The sequence that this key begins, for another action than this one: then the key is waiting for the next one, and does nothing by itself.
QString Config::begins(int key, int modifiers, const QString &action) const
{
    const QKeyCombination c(Qt::KeyboardModifiers(modifiers) & kChordModifiers, Qt::Key(baseKey(key)));
    for (const Sequence &s : m_sequences) if (s.keys.value(0) == c && !sameAction(s.action, action)) return shortcutFor(s.action);
    return {};
}

QString Config::sequenceFor(QList<QKeyCombination> &typed, const QKeyEvent *e, bool *pending) const
{
    *pending = false;
    if (m_sequences.isEmpty()) { typed.clear(); return {}; }
    typed << QKeyCombination(e->modifiers() & kChordModifiers, Qt::Key(baseKey(e->key())));
    for (const Sequence &s : m_sequences) if (s.keys == typed) { typed.clear(); return s.action; }
    for (const Sequence &s : m_sequences) {
        *pending |= s.keys.size() > typed.size() && s.keys.first(typed.size()) == typed;
    }
    if (!*pending) typed.clear();
    return {};
}

QString Config::actionFor(const QKeyEvent *e) const
{
    const auto mods = e->modifiers() & kChordModifiers;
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

// "performable:copy" is copy, with a condition.

QString Config::shortcutFor(const QString &action) const
{
    for (const auto &b : m_bindings)
        if (sameAction(b.second, action)) return QKeySequence(b.first).toString(QKeySequence::NativeText);
    for (const Sequence &s : m_sequences) {
        if (!sameAction(s.action, action)) continue;
        QStringList l;
        for (const QKeyCombination &c : s.keys) l << QKeySequence(c).toString(QKeySequence::NativeText);
        return l.join(' ');
    }
    return {};
}

// The key that a menu shows for it, as QKeySequence writes them down. Those with cmd go before others there. Nothing if the key only begins a longer one.
QString Config::menuKey(const QString &action) const
{
    std::optional<QKeyCombination> best;
    const auto cmd = [](QKeyCombination c) { return kMac && (c.keyboardModifiers() & Qt::ControlModifier); };
    for (const auto &b : m_bindings) if (sameAction(b.second, action) && (!best || (cmd(b.first) && !cmd(*best)))) best = b.first;
    if (!best) return {};
    for (const Sequence &s : m_sequences) if (!s.keys.isEmpty() && s.keys[0] == *best) return {};
    return QKeySequence(*best).toString(QKeySequence::PortableText);
}

QString Config::actionForChord(int key, int modifiers) const
{
    const QKeyCombination c(Qt::KeyboardModifiers(modifiers) & kChordModifiers, Qt::Key(baseKey(key)));
    for (const auto &b : m_bindings)
        if (b.first == c) return b.second;
    return {};
}

bool Config::setShortcut(const QString &action, int key, int modifiers)
{
    QString chord;
    if (key) {
        chord = chordName(QKeyCombination(Qt::KeyboardModifiers(modifiers) & kChordModifiers, Qt::Key(baseKey(key))));
        if (chord.isEmpty() || !begins(key, modifiers, action).isEmpty()) return false;
    }
    return replaceBindings(action, chord, false);
}

void Config::resetShortcut(const QString &action) { replaceBindings(action, {}, true); }

bool Config::shortcutChanged(const QString &action) const
{
    QList<QKeyCombination> now, before;
    for (const auto &b : m_bindings)
        if (sameAction(b.second, action)) now << b.first;
    for (const Sequence &s : m_sequences) if (sameAction(s.action, action)) return true; // none by default
    for (const QString &d : defaultChords(action)) before << *parseChord(d);
    return now.size() != before.size() || !std::all_of(now.cbegin(), now.cend(), [&](auto c) { return before.contains(c); });
}

// All keys as these lines and the files they include leave them
void Config::keysOf(const QString &path, const QStringList &lines, Keys &keys, int depth)
{
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        const qsizetype eq = line.indexOf('=');
        if (eq < 0 || line.startsWith('#')) continue;
        const QString key = line.left(eq).trimmed(), val = unquote(line.mid(eq + 1));
        if (key == "keybind") bindIn(keys, val);
        else if (QByteArray all; key == "config-file" && depth < 8) if (const QString other = included(path, val); readText(other, &all)) keysOf(other, QString::fromUtf8(all).split('\n'), keys, depth + 1);
    }
}

// New keys for an action, or none, or with "reset" those it has without us. Lines about other actions stay, even where the new ones
// override them, so that putting this action back gives the others their keys back too.
bool Config::replaceBindings(const QString &action, const QString &chord, bool reset)
{
    const Change c = [action, chord, reset, path = m_path, base = QPointer<Config>(m_base)](QStringList &lines) {
        const auto spec = [](const QString &line) { const qsizetype eq = line.indexOf('='); return eq >= 0 && line.left(eq).trimmed() == "keybind" ? unquote(line.mid(eq + 1)) : QString(); };
        const auto all = [&](const QStringList &from) { // as text: those that do this
            Keys k;
            if (base) k = {base->m_bindings, base->m_sequences}; else for (const QString &b : defaultBindings()) bindIn(k, b);
            keysOf(path, from, k, 0);
            QStringList l;
            for (const auto &b : std::as_const(k.one)) if (sameAction(b.second, action)) l << chordName(b.first);
            for (const Sequence &s : std::as_const(k.several)) if (sameAction(s.action, action)) l << sequenceName(s);
            l.removeAll(QString());
            return l;
        };
        const auto same = [](const QString &a, const QString &b) {
            const QStringList x = a.split('>'), y = b.split('>');
            return x.size() == y.size() && std::equal(x.cbegin(), x.cend(), y.cbegin(), [](const QString &i, const QString &j) { return parseChord(i) && parseChord(i) == parseChord(j); });
        };
        const auto among = [&](const QStringList &l, const QString &one) { return std::any_of(l.cbegin(), l.cend(), [&](const QString &o) { return same(o, one); }); };
        QStringList others = lines; // what it has without any line of this file: by default, from the main settings, from included files
        others.removeIf([&](const QString &l) { const QString s = spec(l); return !s.isEmpty() && s != "clear"; });
        const QStringList before = defaultChords(action) + all(others);
        lines.removeIf([&](const QString &line) {
            const QString s = spec(line);
            const qsizetype at = s.indexOf('=', 1);
            if (at < 0) return false;
            const QString what = s.mid(at + 1).trimmed();
            return sameAction(what, action) || (what == "unbind" && among(before, s.left(at)));
        });
        if (reset) return;
        // Freed keys go first: a later line may have given them to something else.
        qsizetype first = 0;
        while (first < lines.size() && lines[first].section('=', 0, 0).trimmed() != "keybind") ++first;
        QStringList freed;
        for (const QString &b : before) if (!same(b, chord) && !among(freed, b)) { freed << b; lines.insert(first++, "keybind = " + b + "=unbind"); }
        for (const QString &b : all(lines)) if (!same(b, chord)) lines << "keybind = " + b + "=unbind"; // from a file that is included further down
        if (!chord.isEmpty()) lines << "keybind = " + chord + '=' + action;
    };
    if (!change(c)) { emit changed(); return false; }
    load();
    return true;
}

// Adds or removes one "key = value" line of an option that may be repeated.
void Config::setListed(const QString &key, const QString &value, bool on)
{
    if (value.contains('\n') || list(key).contains(value) == on) return;
    const Change c = [key, value, on](QStringList &lines) {
        const auto is = [&](const QString &l) { return l.section('=', 0, 0).trimmed() == key && unquote(l.section('=', 1)) == value; };
        if (!on) lines.removeIf(is);
        else if (std::none_of(lines.cbegin(), lines.cend(), is)) lines << key + " = " + written(value);
    };
    if (change(c)) load();
    else emit changed();
}

// A color of the palette as it appears on the screen.
QColor Config::ink(int index) const
{
    const QColor c = m_theme.palette[size_t(qBound(0, index, 255))];
    return m_tint.on && !literal(index) ? m_tint.map(c) : c;
}

void Config::reload() { save(); load(); }

// "?": no matter if it is missing
static QString included(const QString &from, QString other)
{
    if (other.startsWith('?')) other.remove(0, 1);
    if (other.startsWith("~/")) other.replace(0, 1, QDir::homePath());
    return QDir(QFileInfo(from).absolutePath()).absoluteFilePath(other);
}

// The value of an option from its text. ok: whether it may be that
static QVariant parsed(const QString &key, const QString &val, const QVariant &kind, bool *ok)
{
    *ok = true;
    switch (kind.typeId()) {
    case QMetaType::Bool: *ok = val == "true" || val == "false"; return val == "true";
    case QMetaType::Int: return val.toInt(ok);
    case QMetaType::Double: return val.toDouble(ok);
    }
    if (choices().contains(key)) *ok = choices()[key].contains(val);
    else if (key == "programs-may-not") *ok = barrable(val);
    else if (kColorKeys.contains(key) || key == "text-color" || key == "screen-color") *ok = val.isEmpty() || parseColor(val).isValid();
    return val;
}

void Config::readFile(const QString &path, int depth, const QHash<QString, QVariant> &kinds, QHash<QString, QVariant> &user)
{
    QByteArray all;
    if (depth) watch(path);
    if (!readText(path, &all)) {
        if (depth) m_errors << tr("could not read %1").arg(path);
        return;
    }
    if (!depth && !m_left.isEmpty()) all = rewritten(all, m_left); // what could not be saved so far holds all the same
    QBuffer f(&all);
    f.open(QIODevice::ReadOnly);
    const QString in = depth ? QFileInfo(path).fileName() + ' ' : QString();
    int n = 0;
    while (!f.atEnd()) {
        ++n;
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        const qsizetype eq = line.indexOf('=');
        const QString key = line.left(eq < 0 ? line.size() : eq).trimmed();
        const QString val = eq < 0 ? QString() : unquote(line.mid(eq + 1));
        static const QStringList lists = {"env", "snippet", "profile", "palette-entry"};
        if (eq < 0) m_errors << in + tr("line %1: expected \"key = value\"").arg(n);
        else if (key == "keybind") bind(val);
        else if (key == "config-file") {
            const QString other = included(path, val);
            if (depth >= 8) m_errors << in + tr("line %1: too many files include each other").arg(n);
            else if (!val.startsWith('?') || QFile::exists(other)) readFile(other, depth + 1, kinds, user);
            else watch(other); // it may come
        }
        else if (key == "trigger") {
            // "highlight:#ffcc00 WARN.*", "notify done$", "run:\"notify-send \\\"$1\\\"\" (\\w+) failed"
            static const QRegularExpression parts(R"(^([\w-]+)(?::("(?:[^"\\]|\\.)*"|\S*))?\s+(.+)$)");
            const auto m = parts.match(val);
            QString text = m.captured(2);
            if (text.size() > 1 && text.startsWith('"')) text = text.mid(1, text.size() - 2).replace("\\\"", "\"");
            const Trigger t{m.captured(1), m.captured(1).startsWith("highlight") ? parseColor(text) : QColor(), QRegularExpression(m.captured(3)), text};
            static const QStringList bare{"notify", "bell", "mark", "capture", "stop"}, needy{"title", "send", "run", "password"};
            const bool known = bare.contains(t.kind) || (needy.contains(t.kind) && !text.isEmpty())
                || ((t.kind == "highlight" || t.kind == "highlight-line") && t.color.isValid());
            if (known && t.pattern.isValid() && !t.pattern.pattern().isEmpty()) m_triggers.append(t);
            else m_errors << in + tr("line %1: a trigger is an action like \"notify\", \"highlight:#color\" or \"run:command\", then a pattern").arg(n);
        }
        else if (key == "smart-select" || key == "ask-before") {
            if (QRegularExpression(val).isValid() && !val.isEmpty()) m_lists[key] << val;
            else m_errors << in + tr("line %1: not a regular expression").arg(n);
        }
        else if (key == "plugin") { if (!m_lists[key].contains(val)) m_lists[key] << val; }
        else if (key == "rule") {
            // "process:ssh tab-color=#ff0000 badge=REMOTE"
            QStringList words = Platform::splitWords(val);
            const QString test = words.isEmpty() ? QString() : words.takeFirst();
            Rule r{test.section(':', 0, 0), QRegularExpression(QRegularExpression::wildcardToRegularExpression(
                       test.section(':', 1).replace(QRegularExpression("^~(?=/|$)"), QDir::homePath()), QRegularExpression::NonPathWildcardConversion)), {}};
            bool ok = QStringList{"folder", "process", "title", "host"}.contains(r.what) && !words.isEmpty();
            for (const QString &w : std::as_const(words)) {
                const QString k = w.section('=', 0, 0), v = w.section('=', 1);
                if (k == "tab-color" || k == "tint") ok &= parseColor(v).isValid();
                else ok &= (k == "badge" || k == "title" || k == "profile") && w.contains('=');
                r.then.insert(k == "tab-color" ? "tabColor" : k, v);
            }
            if (ok) m_rules.append(r);
            else m_errors << in + tr("line %1: a rule is folder:, process:, title: or host:, then tab-color=, tint=, badge=, title= or profile=").arg(n);
        }
        else if (lists.contains(key)) {
            if (val.indexOf('=') > 0) m_lists[key] << val;
            else m_errors << in + tr("line %1: %2 needs \"name=value\"").arg(n).arg(key);
        }
        else if (kThemeKeys.contains(key)) m_themeLines.append({key, val});
        else if (!kinds.contains(key)) m_errors << in + tr("line %1: unknown option \"%2\"").arg(n).arg(key);
        else {
            bool ok = true;
            const QVariant v = parsed(key, val, kinds[key], &ok);
            if (ok) user.insert(key, v);
            else m_errors << in + tr("line %1: \"%2\" is not a valid value for %3").arg(n).arg(val, key);
        }
    }
}

void Config::load()
{
    m_watched.clear();
    m_wanted.clear();
    watch(m_path);
    m_errors.clear();
    if (m_pending.isEmpty() && m_left.isEmpty()) m_unsaved.clear();
    loadLooks();
    m_lists.clear();
    m_bindings.clear();
    const QList<Sequence> before = std::exchange(m_sequences, {});
    m_triggers.clear();
    m_rules.clear();
    if (!m_base) for (const QString &b : defaultBindings()) bind(b);
    else {
        m_bindings = m_base->m_bindings;
        m_sequences = m_base->m_sequences;
        m_triggers = m_base->m_triggers;
        m_rules = m_base->m_rules;
        m_lists = m_base->m_lists;
    }

    QHash<QString, QVariant> kinds;
    for (const Def &d : defs()) kinds.insert(d.key, d.value);

    QHash<QString, QVariant> user;
    m_themeLines.clear();
    m_lookLines.clear();
    readFile(m_path, 0, kinds, user);
    for (const auto &p : std::as_const(m_pending)) { // and what is about to be
        const QString key = p.first.section('#', 0, 0), index = p.first.section('#', 1);
        if (kThemeKeys.contains(key)) {
            m_themeLines.removeIf([&](const auto &l) { return l.first == key && (index.isEmpty() || l.second.section('=', 0, 0).trimmed() == index); });
            if (!p.second.isNull()) m_themeLines.append({key, index.isEmpty() ? p.second : index + '=' + p.second});
        } else if (p.second.isNull()) user.remove(key);
        else if (QVariant v(p.second); kinds.contains(key) && v.convert(kinds[key].metaType())) user.insert(key, v);
    }

    for (const Sequence &s : std::as_const(m_sequences)) for (const Sequence &l : std::as_const(m_sequences))
        if (l.keys.size() > s.keys.size() && l.keys.first(s.keys.size()) == s.keys) m_errors << tr("keybind \"%1\" can never be typed: \"%2\" comes first").arg(sequenceName(l), sequenceName(s));

    // Defaults, then the preset, then whatever the file says explicitly.
    m_values = kinds;
    m_user = user;
    if (m_base) {
        QHash<QString, QVariant> all = m_base->effective();
        auto lines = m_base->m_themeLines;
        if (user.contains("look")) { // another look is another look, not the old one's colors
            for (const QString &k : lookKeys()) all.remove(k);
            lines.clear();
        }
        all.insert(user);
        user = all;
        m_inherited = lines;
    }
    const QString look = user.value("look", kinds["look"]).toString();
    if (const Look *l = this->look(look)) {
        m_lookLines = l->colors;
        const bool ownColors = !user.contains("theme") || user["theme"].toString() == "auto";
        for (auto it = l->values.cbegin(); it != l->values.cend(); ++it)
            // Recoloring belongs to the look's own colors, not to a chosen theme.
            if (ownColors || it.key() != "phosphor") m_values.insert(it.key(), it.value());
    } else {
        m_errors << tr("unknown look \"%1\"").arg(look);
    }
    m_values.insert(user);
    buildColors();

    for (const char *k : {"font-family", "font-family-bold", "font-family-italic", "font-family-bold-italic"}) Fonts::need(value(k).toString()); // before anybody asks for it
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it) {
        const QString k = camel(it.key());
        if (m_opts->value(k) != it.value()) m_opts->insert(k, it.value());
    }
    static int count = 0;
    if (!m_sequencesAsOf || m_sequences != before) m_sequencesAsOf = ++count;
    const QString theme = themeNow(m_values["theme"].toString()), file = themeFile(theme);
    if (!file.isEmpty()) watch(file);
    else if (theme != "auto") watch(themeDirs().first() + '/' + theme); // it may come
    followFiles();
    emit changed();
}

static QString nearest(const QString &file) // folder that is there
{
    QString dir = QFileInfo(file).absolutePath();
    while (!QFileInfo(dir).isDir() && dir.size() > 1) dir = QFileInfo(dir).absolutePath();
    return dir;
}

// Some editors write into a file, others put a new one in its place. The latter is a change of the folder; of the nearest one, if it is not there yet.
void Config::watch(const QString &file)
{
    if (file.startsWith(':')) return; // it came with us
    if (!m_wanted.contains(file)) m_wanted << file;
    if (QFile::exists(file)) m_watched << file;
    m_watched << nearest(file);
}

QByteArray Config::lookOfFiles() const
{
    QByteArray all;
    const auto add = [&all](const QFileInfo &i) { all += i.filePath().toUtf8() + ' ' + QByteArray::number(i.size()) + ' ' + QByteArray::number(i.lastModified().toMSecsSinceEpoch()) + '\n'; };
    for (const QString &f : m_wanted) { add(QFileInfo(f)); all += nearest(f).toUtf8() + '\n'; }
    for (const QFileInfo &i : QDir(looksDir()).entryInfoList({"*.look"}, QDir::Files, QDir::Name)) add(i);
    return all;
}

void Config::followFiles()
{
    m_looked = lookOfFiles();
    const QStringList now = m_watcher.files() + m_watcher.directories();
    QStringList gone, come;
    for (const QString &p : now) if (!m_watched.contains(p)) gone << p;
    for (const QString &p : std::as_const(m_watched)) if (!now.contains(p)) come << p;
    if (!gone.isEmpty()) m_watcher.removePaths(gone);
    if (!come.isEmpty()) m_watcher.addPaths(come);
}

static int paletteIndex(const QString &value);
bool Config::set(const QString &key, const QVariant &wanted)
{
    if (kThemeKeys.contains(key)) {
        if (Theme t; !applyThemeLine(t, key, wanted.typeId() == QMetaType::QColor ? wanted.value<QColor>().name() : wanted.toString().trimmed())) return false;
        if (key == "palette") setPalette(paletteIndex(wanted.toString()), parseColor(wanted.toString().section('=', 1).trimmed()));
        else setThemeColor(key, wanted.typeId() == QMetaType::QColor ? wanted.value<QColor>() : parseColor(wanted.toString()));
        return true;
    }
    if (!m_values.contains(key)) return false;
    // Actions arrive as text; give the value the type its option has.
    QVariant value = wanted;
    if (value.typeId() == QMetaType::QString) {
        bool ok = !value.toString().contains('\n');
        for (const Def &d : defs()) if (key == d.key && ok) value = parsed(key, value.toString(), d.value, &ok);
        if (!ok) return false;
    }
    QString text = value.toString();
    if (value.typeId() == QMetaType::Double) text = QString::number(value.toDouble(), 'g', 6);
    m_pending.removeIf([&](const auto &p) { return p.first == key; });
    m_pending.append({key, text});
    // Show it right away; the file follows once the slider rests.
    m_values.insert(key, value);
    m_user.insert(key, value);
    if (key.startsWith("font-family")) Fonts::need(value.toString());
    m_opts->insert(camel(key), value);
    buildColors();
    emit changed();
    m_flushTimer.start();
    return true;
}

// What these files will say in a moment: they are written in the background, see Writer. Only until it is there: then the disk
// has the word again, because somebody else may write as well. known: what may be there until then, because it is from us or was there when we began.
struct OnWay { QByteArray text; int count = 0; QByteArrayList known; };
static QHash<QString, OnWay> g_onWay;
static std::mutex g_onWayLock;

bool Config::readText(const QString &path, QByteArray *all)
{
    {
        const std::lock_guard<std::mutex> l(g_onWayLock);
        if (const auto it = g_onWay.constFind(path); it != g_onWay.cend()) { *all = it->text; return true; }
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    *all = f.readAll();
    return f.error() == QFileDevice::NoError;
}

QByteArray Config::rewritten(const QByteArray &all, const QList<Change> &changes)
{
    QStringList lines = QString::fromUtf8(all).split('\n');
    if (lines.last().isEmpty()) lines.removeLast();
    for (const Change &c : changes) c(lines);
    return (lines.join('\n') + '\n').toUtf8();
}

// Makes these changes, in the background. False: that cannot work, which is known at once. If it turns out later, or if somebody else has
// written the file meanwhile, they are made once more: that is why this is about changes, and not about what the file is to say.
bool Config::write(const QList<Change> &changes)
{
    static const auto say = [](const QString &path, const QString &why) { return why.isNull() ? QString() : tr("Not saved: %1 cannot be written (%2)").arg(path, why); };
    static const auto wrong = [](const QSaveFile &f) { return f.errorString().isEmpty() ? QString("") : f.errorString(); };
    QByteArray before;
    if (!readText(m_path, &before) && QFile::exists(m_path)) { // never write over what we could not read
        m_unsaved = tr("Not saved: %1 cannot be read").arg(m_path);
        return false;
    }
    { // whether it may be written at all can be said at once
        QSaveFile out(m_path);
        m_unsaved = say(m_path, out.open(QIODevice::WriteOnly) ? QString() : wrong(out));
        out.cancelWriting();
        if (!m_unsaved.isEmpty()) return false;
    }
    static int count = 0;
    const QByteArray all = rewritten(before, changes);
    m_lastSent = ++count;
    for (const Change &c : changes) m_sent.append({count, c});
    {
        const std::lock_guard<std::mutex> l(g_onWayLock);
        OnWay &now = g_onWay[m_path];
        now.text = all;
        now.count = count;
        now.known << before;
    }
    Writer::disk().start([me = QPointer<Config>(this), path = m_path, all, mine = count]() -> Writer::Then {
        QByteArray there;
        if (QFile f(path); f.exists() && (!f.open(QIODevice::ReadOnly) || (there = f.readAll(), f.error() != QFileDevice::NoError))) there = "?"; // it will not be known
        bool ours = false;
        {
            const std::lock_guard<std::mutex> l(g_onWayLock);
            ours = g_onWay.value(path).known.contains(there);
        }
        QSaveFile out(path);
        const bool ok = ours && out.open(QIODevice::WriteOnly) && out.write(all) == all.size() && out.commit();
        {
            const std::lock_guard<std::mutex> l(g_onWayLock);
            if (g_onWay.value(path).count == mine) g_onWay.remove(path);
        }
        return [me, path, mine, ours, ok, why = ok || !ours ? QString() : wrong(out)] {
            if (!me) return;
            if (ok) { me->m_sent.removeIf([mine](const auto &s) { return s.first <= mine; }); return; }
            if (me->m_lastSent != mine) return; // there is a newer one, with all of this in it
            QList<Change> again;
            for (const auto &s : std::exchange(me->m_sent, {})) again << s.second;
            const bool sent = !ours && me->write(again); // somebody else has written it: what they did stays, and ours comes on top
            if (!sent) me->m_left = again + me->m_left;
            const QString unsaved = ours ? say(path, why) : me->m_unsaved;
            me->load(); // what the file says, and that on top of it
            me->m_unsaved = unsaved;
            emit me->changed();
        };
    }, "config " + m_path, Writer::Same);
    return true;
}

// What cannot be written now goes along with the next change that can.
bool Config::change(const Change &c)
{
    save();
    return write({c});
}

// Which color a line "palette = 3=#ff0000" is about, however it is written; -1 for none
static int paletteIndex(const QString &value)
{
    bool ok = false;
    const int n = unquote(value).section('=', 0, 0).trimmed().toInt(&ok);
    return ok ? n : -1;
}

// Does this file, or one that it includes, say something about the option? index: only about this color of the palette
bool Config::setsLater(const QString &file, const QString &key, int index, int depth)
{
    QByteArray all;
    if (depth > 8 || !readText(file, &all)) return false;
    for (const QString &raw : QString::fromUtf8(all).split('\n')) {
        const QString line = raw.trimmed();
        const qsizetype eq = line.indexOf('=');
        if (eq <= 0 || line.startsWith('#')) continue;
        const QString k = line.left(eq).trimmed(), v = line.mid(eq + 1).trimmed();
        if (k == key && (index < 0 || paletteIndex(v) == index)) return true;
        if (k == "config-file" && setsLater(included(file, unquote(v)), key, index, depth + 1)) return true;
    }
    return false;
}

// What an included file says stays as it is, because others may include it as well. But whoever changes that here has to know.
void Config::tellIncluded(const QStringList &keys, int index)
{
    QByteArray all;
    if (!readText(m_path, &all)) return;
    for (const QString &raw : QString::fromUtf8(all).split('\n')) {
        if (raw.section('=', 0, 0).trimmed() != "config-file") continue;
        const QString file = included(m_path, unquote(raw.section('=', 1).trimmed()));
        QStringList held;
        for (const QString &k : keys) if (setsLater(file, k, index)) held << k;
        if (held.isEmpty()) continue;
        const QString more = held.size() > 4 ? tr(" and %n more", nullptr, int(held.size() - 3)).replace("%n", QString::number(held.size() - 3)) : QString();
        emit said(tr("%1 still sets %2").arg(QFileInfo(file).fileName(), (more.isEmpty() ? held : held.first(3)).join(", ") + more));
        return;
    }
}

void Config::flush()
{
    save();
    Writer::disk().waitForDone();
    for (int i = 0; i < 5 && !m_sent.isEmpty(); ++i) Writer::disk().waitForDone(); // somebody else was faster, and it is written again
}

// The text of an option as the file has it, so that the same comes out of it: quotes around all of it would be taken off, and spaces.
static QString written(const QString &value) { return unquote(value) == value ? value : '"' + value + '"'; }

// key: "palette#3" is the line "palette = 3=...". No text: that option is to say nothing any more.
void Config::setLine(const QString &path, QStringList &lines, const QString &what, const QString &text)
{
    const qsizetype hash = what.indexOf('#');
    const QString key = what.left(hash < 0 ? what.size() : hash);
    const int index = hash < 0 ? -1 : what.mid(hash + 1).toInt();
    // The last assignment wins when loading, so that is the one to change.
    qsizetype at = -1;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const qsizetype eq = lines[i].indexOf('=');
        if (eq <= 0) continue;
        const QString k = lines[i].left(eq).trimmed(), v = lines[i].mid(eq + 1).trimmed();
        // A file included further down would have the last word: ours moves behind it.
        if (at >= 0 && !text.isNull() && k == "config-file" && setsLater(included(path, unquote(v)), key, index)) {
            lines.removeAt(at);
            at = -1;
            --i;
        }
        if (k != key || (index >= 0 && paletteIndex(v) != index)) continue;
        at = i;
        if (text.isNull()) lines[i].prepend("# ");
    }
    if (text.isNull()) return;
    const QString line = key + " = " + (index < 0 ? written(text) : QString::number(index) + '=' + text);
    if (at >= 0) lines[at] = line;
    else lines << line;
}

void Config::save()
{
    if (m_pending.isEmpty() && m_left.isEmpty()) return;
    QList<Change> all = m_left;
    if (!m_pending.isEmpty()) all << [path = m_path, what = m_pending](QStringList &lines) { for (const auto &p : what) setLine(path, lines, p.first, p.second); };
    // What was not saved stays with us, for the next try.
    const bool ok = write(all);
    m_left = ok ? QList<Change>() : all;
    m_pending.clear();
    if (!ok) emit changed();
}

void Config::applyLook(const QString &name)
{
    // Explicit effect lines would mask the look. Comment them out, so that
    // hand-tuned values can still be found and brought back.
    const Change c = [path = m_path, name](QStringList &lines) {
        for (QString &l : lines) if (const QString key = l.section('=', 0, 0).trimmed(); lookKeys().contains(key) || kThemeKeys.contains(key)) l.prepend("# ");
        setLine(path, lines, "look", name);
    };
    if (!change(c)) m_left << c; // it can be seen all the same, and is saved when that is possible
    load();
    tellIncluded(lookKeys() + kThemeKeys);
}

void Config::nextLook()
{
    qsizetype i = 0;
    while (i < m_looks.size() && value("look").toString() != m_looks[i].name) ++i;
    applyLook(m_looks[(i + 1) % m_looks.size()].name);
}

QVariantList Config::looks() const
{
    QVariantList l;
    for (const Look &p : m_looks) l << QVariantMap{{"name", p.name}, {"title", p.title}, {"own", p.own}};
    return l;
}

const Look *Config::look(const QString &name) const
{
    for (const Look &l : m_looks)
        if (l.name == name) return &l;
    return nullptr;
}

QString Config::looksDir() const { return QFileInfo(g_instance->m_path).absolutePath() + "/looks"; }

void Config::loadLooks()
{
    m_looks = builtinLooks();
    watch(looksDir() + "/any.look");
    QHash<QString, QVariant> kinds;
    for (const Def &d : defs()) kinds.insert(d.key, d.value);
    for (const QFileInfo &i : QDir(looksDir()).entryInfoList({"*.look"}, QDir::Files, QDir::Name)) {
        watch(i.filePath());
        QFile f(i.filePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        Look l;
        l.name = l.title = i.completeBaseName();
        l.own = true;
        while (!f.atEnd()) {
            const QString line = QString::fromUtf8(f.readLine()).trimmed();
            const qsizetype eq = line.indexOf('=');
            if (line.startsWith('#') || eq < 0) continue;
            const QString key = line.left(eq).trimmed();
            QVariant v = unquote(line.mid(eq + 1));
            if (key == "title") l.title = v.toString();
            else if (kThemeKeys.contains(key)) l.colors.append({key, v.toString()});
            else if (lookKeys().contains(key) && v.convert(kinds[key].metaType())) l.values.insert(key, v);
        }
        m_looks.removeIf([&](const Look &o) { return o.name == l.name; }); // yours wins
        m_looks.append(l);
    }
}

static QString slug(const QString &title)
{
    QString s;
    for (QChar c : title.toLower()) s += c.isLetterOrNumber() ? c : QChar('-');
    static const QRegularExpression dashes("-+");
    s.replace(dashes, "-");
    while (s.startsWith('-')) s.remove(0, 1);
    while (s.endsWith('-')) s.chop(1);
    return s.left(60);
}

static QByteArray lookText(const QString &title, const QHash<QString, QVariant> &values, const QList<QPair<QString, QString>> &colors = {})
{
    QByteArray all = ("title = " + title + '\n').toUtf8();
    for (const QString &k : lookKeys()) {
        const QVariant v = values.value(k);
        if (!v.isValid() || (v.typeId() == QMetaType::QString && v.toString().isEmpty())) continue;
        const QString s = v.typeId() == QMetaType::Double ? QString::number(v.toDouble(), 'g', 6) : v.toString();
        all += (k + " = " + s + '\n').toUtf8();
    }
    // The last one counts. What it replaces would only grow with every time this is saved.
    QSet<QString> seen;
    QByteArrayList lines;
    for (auto c = colors.crbegin(); c != colors.crend(); ++c) {
        const QString what = c->first == "palette" ? c->first + QString::number(paletteIndex(c->second)) : c->first;
        if (seen.contains(what)) continue;
        seen.insert(what);
        lines.prepend((c->first + " = " + c->second + '\n').toUtf8());
    }
    return all + lines.join();
}

static bool writeLook(const QString &file, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(text) == text.size() && f.commit();
}

static QByteArray readLook(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool Config::hasLook(const QString &title) const
{
    return std::any_of(m_looks.cbegin(), m_looks.cend(), [t = title.simplified()](const Look &l) { return l.own && l.title == t; });
}

QString Config::saveLook(const QString &wanted)
{
    const QString title = wanted.simplified(), base = slug(title);
    if (base.isEmpty()) return {};
    // Different names may come out alike as that of a file. Only the look of this very name is replaced.
    QString name = base;
    if (const auto there = std::find_if(m_looks.cbegin(), m_looks.cend(), [&](const Look &l) { return l.own && l.title == title; }); there != m_looks.cend()) name = there->name;
    else for (int i = 2; QFile::exists(looksDir() + '/' + name + ".look"); ++i) name = base + '-' + QString::number(i);
    if (!writeLook(looksDir() + '/' + name + ".look", lookText(title, m_values, m_lookLines + m_inherited + m_themeLines))) return {};
    load();
    applyLook(name);
    return name;
}

void Config::deleteLook(const QString &name)
{
    const Look *l = look(name);
    if (!l || !l->own) return;
    const bool current = value("look").toString() == name;
    if (!QFile::moveToTrash(looksDir() + '/' + name + ".look")) return;
    load();
    if (current) applyLook("ibm-3278");
}

// The parts of a cool-retro-term profile that make a look.
static QHash<QString, QVariant> fromCrtProfile(const QJsonObject &o)
{
    QHash<QString, QVariant> v;
    static const QHash<QString, QString> map = {{"ambientLight", "ambient"}, {"bloom", "bloom"}, {"brightness", "brightness"},
        {"burnIn", "persistence"}, {"contrast", "contrast"}, {"flickering", "flicker"}, {"glowingLine", "glow-line"},
        {"horizontalSync", "horizontal-sync"}, {"jitter", "jitter"}, {"rgbShift", "rgb-shift"},
        {"saturationColor", "saturation"}, {"staticNoise", "noise"}};
    for (auto it = map.cbegin(); it != map.cend(); ++it)
        if (o.contains(it.key())) v.insert(it.value(), qBound(0.0, o[it.key()].toDouble(), 1.0));
    if (!o.contains("fontColor")) return v;
    v.insert("phosphor", 1 - qBound(0.0, o["chromaColor"].toDouble(), 1.0));
    v.insert("text-color", o["fontColor"].toString());
    v.insert("screen-color", o["backgroundColor"].toString());
    const int raster = o["rasterization"].toInt();
    v.insert("scanlines", raster >= 1 && raster <= 3 ? 1.0 : 0.0);
    v.insert("soft-text", true);
    v.insert("bold-is-bright", true);
    v.insert("scanlines-over-text", true); // the original only knows this way
    v.insert("scanline-style", raster == 2 ? "pixels" : raster == 3 ? "subpixels" : "lines");
    return v;
}

QString Config::importCrt(bool *ok)
{
    if (ok) *ok = false;
    // Qt names the file after the MD5 of the database name, "coolretroterm2".
#ifdef Q_OS_MACOS
    const QString base = QDir::homePath() + "/Library/Application Support";
#else
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#endif
    const QString file = base + "/cool-retro-term/cool-retro-term/QML/OfflineStorage/Databases/a55f2c6526126b3c7148ad10f51eef95.sqlite";
    if (!QFile::exists(file)) return tr("No cool-retro-term settings found");
    QJsonObject profile, settings;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "crt");
        db.setDatabaseName(file);
        db.setConnectOptions("QSQLITE_OPEN_READONLY");
        if (db.open()) {
            QSqlQuery q("SELECT setting, value FROM settings", db);
            while (q.next()) {
                const QJsonObject o = QJsonDocument::fromJson(q.value(1).toString().toUtf8()).object();
                if (q.value(0) == "_CURRENT_PROFILE") profile = o;
                if (q.value(0) == "_CURRENT_SETTINGS") settings = o;
            }
            q.finish();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase("crt");
    const auto lookValues = fromCrtProfile(profile);
    if (lookValues.isEmpty()) return tr("cool-retro-term has not saved its settings yet: it does when its last window closes");

    // Its font table: internal name, family, native height of pixel fonts, base width.
    struct F { const char *name, *family; int pixels; double width; };
    static const F fonts[] = {
        {"TERMINESS_SCALED", "Terminess Nerd Font Mono", 12, 1}, {"BIGBLUE_TERMINAL_SCALED", "BigBlueTerm437 Nerd Font Mono", 12, 1},
        {"EXCELSIOR_SCALED", "Fixedsys Excelsior 3.01-L2", 16, 1}, {"GREYBEARD_SCALED", "Greybeard 16px", 16, 1},
        {"COMMODORE_PET_SCALED", "Pet Me", 8, .5}, {"GOHU_11_SCALED", "GohuFont 11 Nerd Font Mono", 11, 1},
        {"COZETTE_SCALED", "CozetteVector", 13, 1}, {"UNSCII_8_SCALED", "unscii-8", 8, .5},
        {"UNSCII_8_THIN_SCALED", "unscii-8-thin", 8, .5}, {"UNSCII_16_SCALED", "unscii", 16, 1},
        {"APPLE_II_SCALED", "Print Char 21", 8, .5}, {"ATARI_400_SCALED", "Atari Classic", 8, .5},
        {"COMMODORE_64_SCALED", "Pet Me 64", 8, .5}, {"IBM_EGA_8x8", "PxPlus IBM EGA 8x8", 8, .5},
        {"IBM_VGA_8x16", "PxPlus IBM VGA 8x16", 16, 1}, {"DEPARTURE_MONO_SCALED", "DepartureMono Nerd Font Mono", 11, 1},
        {"TERMINESS", "Terminess Nerd Font Mono", 0, 1}, {"HACK", "Hack Nerd Font Mono", 0, 1},
        {"FIRA_CODE", "FiraCode Nerd Font Mono", 0, 1}, {"IOSEVKA", "IosevkaTerm Nerd Font Mono", 0, 1},
        {"JETBRAINS_MONO", "JetBrainsMono Nerd Font Mono", 0, 1}, {"IBM_3278", "3270 Nerd Font Mono", 0, 1},
        {"SOURCE_CODE_PRO", "SauceCodePro Nerd Font Mono", 0, 1}, {"OPENDYSLEXIC", "OpenDyslexicM Nerd Font Mono", 0, 1}};
    const int raster = profile["rasterization"].toInt();
    QString family = profile["fontName"].toString();
    int pixels = 0;
    double width = profile["fontWidth"].toDouble(1);
    if (profile["fontSource"].toInt() == 0) {
        // Pixel fonts belong to its retro modes and smooth ones to "modern"; a
        // name from the other group falls back to the first of the right one.
        const F *use = nullptr;
        for (const F &f : fonts)
            if (family == f.name && (f.pixels == 0) == (raster == 4)) use = &f;
        if (!use) use = raster == 4 ? &fonts[16] : &fonts[0];
        family = use->family;
        pixels = use->pixels;
        width *= use->width;
    }

    const double target = 32 * 0.75 * settings["fontScaling"].toDouble(1), factor = profile["lineSpacing"].toDouble(0.1);
    const double spacing = std::round(target * factor);
    double size = int(target), lineHeight = 1, zoom = 1;
    QFont f(family);
    f.setPixelSize(pixels ? pixels : int(target));
    const QFontMetrics fm(f);
    if (pixels) {
        // Pixel fonts are stretched to letters half as wide as they are tall.
        const QFontMetricsF exact(f);
        const double m = exact.horizontalAdvance(QLatin1Char('M'));
        if (m > 0 && exact.height() > 0) width = profile["fontWidth"].toDouble(1) * qBound(0.25, 0.5 * exact.height() / m, 2.0);
        const double extra = std::round(pixels * factor);
        zoom = (target + spacing) / (pixels + extra);
        size = pixels * zoom;
        lineHeight = (fm.height() + spacing) / fm.height(); // spacing is enlarged along with the font
    } else {
        lineHeight = (fm.height() + spacing) / fm.height();
    }

    QHash<QString, QVariant> look = lookValues;
    if (look["scanlines"].toDouble() > 0) {
        // It fades them out when a font pixel gets close to a screen pixel.
        const double x = qBound(0.0, (zoom * (qGuiApp ? qGuiApp->devicePixelRatio() : 1) - 2) / 2, 1.0);
        look["scanlines"] = x * x * (3 - 2 * x);
    }
    look["scanline-size"] = qMax(2.0, zoom);
    look["glow-line-size"] = 120 * zoom;
    save();
    const QString name = addLook("My CRT", "my-crt", look);
    if (name.isEmpty()) return tr("Could not write %1").arg(looksDir());
    load();
    applyLook(name);
    const double radius = 4 + 116 * profile["screenRadius"].toDouble();
    set("font-family", family);
    set("font-pixels", pixels);
    set("font-width", width);
    set("font-size", kMac ? size : size * 72 / 96);
    set("line-height", lineHeight);
    set("letter-spacing", 0.0);
    set("baseline-shift", spacing / 2); // it puts all of the spacing above the text
    // Its margin is cut to whole font pixels, and the terminal adds one of its own.
    const double margin = 1 + 39 * profile["margin"].toDouble() + (1 - M_SQRT1_2) * radius;
    set("window-padding", (std::floor(margin / zoom) + 1) * zoom);
    set("cursor-blink", profile["blinkingCursor"].toBool());
    set("cursor-style", "block");
    set("background-opacity", 0.7 + 0.3 * profile["windowOpacity"].toDouble(1));
    if (settings["useCustomCommand"].toBool() && !settings["customCommand"].toString().isEmpty())
        set("command", settings["customCommand"].toString());
    flush(); // whether that worked is known when it is there
    if (!m_unsaved.isEmpty()) return tr("The look \"%1\" is there, but the settings that go with it are not. %2").arg(this->look(name)->title, m_unsaved);
    load();
    if (ok) *ok = true;
    return tr("Copied your cool-retro-term settings as the look \"%1\"").arg(this->look(name)->title);
}

// It replaces nothing. If it is there already, that is the one.
QString Config::addLook(const QString &title, const QString &base, const QHash<QString, QVariant> &v, const QList<QPair<QString, QString>> &colors)
{
    for (int i = 1; ; ++i) {
        const QString more = i > 1 ? QString::number(i) : QString(), name = i > 1 ? base + '-' + more : base, file = looksDir() + '/' + name + ".look";
        const QByteArray text = lookText(i > 1 ? title + ' ' + more : title, v, colors);
        if (!QFile::exists(file)) return writeLook(file, text) ? name : QString();
        if (readLook(file) == text) return name;
    }
}

QString Config::importLook(const QUrl &url)
{
    QFile f(url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (!f.open(QIODevice::ReadOnly) || f.size() > 1 << 20) return {};
    const QByteArray data = f.readAll();
    QString title = QFileInfo(f).completeBaseName();
    QHash<QString, QVariant> v;
    QList<QPair<QString, QString>> colors; // in their order; there may be many of the palette
    const QJsonObject o = QJsonDocument::fromJson(data).object();
    if (!o.isEmpty()) {
        v = fromCrtProfile(o);
        if (v.isEmpty()) return {};
        if (o.contains("name")) title = o["name"].toString();
    } else {
        for (const QByteArray &raw : data.split('\n')) {
            const QString line = QString::fromUtf8(raw).trimmed();
            const qsizetype eq = line.indexOf('=');
            if (line.startsWith('#') || eq < 0) continue;
            const QString key = line.left(eq).trimmed(), val = unquote(line.mid(eq + 1));
            if (key == "title") title = val;
            else if (lookKeys().contains(key)) v.insert(key, val);
            else if (kThemeKeys.contains(key) && parseColor((key == "palette" ? val.section('=', 1) : val).trimmed()).isValid()) colors.append({key, val});
        }
        if (v.isEmpty() && colors.isEmpty()) return {};
    }
    title = title.simplified();
    const QString base = slug(title);
    if (base.isEmpty()) return {};
    const QString name = addLook(title, base, v, colors);
    if (name.isEmpty()) return {};
    load();
    applyLook(name);
    return name;
}

void Config::unset(const QString &key)
{
    m_pending.removeIf([&](const auto &p) { return p.first == key; });
    m_pending.append({key, QString()});
    save();
    load();
    const QString index = key.section('#', 1);
    if (isSet(key)) tellIncluded({key.section('#', 0, 0)}, index.isEmpty() ? -1 : index.toInt());
}

QColor Config::color(const QString &which) const
{
    if (which == "text" || which == "screen") {
        const QColor c = parseColor(m_values.value(which + "-color").toString());
        return c.isValid() ? c : which == "text" ? QColor(Qt::white) : QColor(Qt::black);
    }
    return m_theme.palette[size_t(qBound(0, which.toInt(), 255))];
}

bool Config::isSet(const QString &key) const
{
    const QString name = key.section('#', 0, 0), index = key.section('#', 1);
    return m_user.contains(key) || std::any_of(m_themeLines.cbegin(), m_themeLines.cend(), [&](const auto &l) {
        return l.first == name && (index.isEmpty() || l.second.section('=', 0, 0).trimmed() == index);
    });
}

void Config::setThemeColor(const QString &key, const QColor &color)
{
    if (!color.isValid()) return;
    m_themeLines.removeIf([&](const auto &l) { return l.first == key; });
    m_themeLines.append({key, color.name()});
    m_pending.removeIf([&](const auto &p) { return p.first == key; });
    m_pending.append({key, color.name()});
    buildColors();
    emit changed();
    m_flushTimer.start();
}

void Config::setPalette(int index, const QColor &color)
{
    if (index < 0 || index > 255 || !color.isValid()) return;
    const QString n = QString::number(index);
    m_themeLines.removeIf([&](const auto &l) { return l.first == "palette" && paletteIndex(l.second) == index; });
    m_themeLines.append({"palette", n + '=' + color.name()});
    m_pending.removeIf([&](const auto &p) { return p.first == "palette#" + n; });
    m_pending.append({"palette#" + n, color.name()});
    buildColors();
    emit changed();
    m_flushTimer.start();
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

// Background, text, and six of the palette: as the terminal would show them
QVariantList Config::themeSwatch(const QString &name) const
{
    const Look *k = look(name);
    const Painted p = k ? paint(k->values, {k->colors}) : paint({{"theme", name}}, {});
    if (!p.found) return {};
    const auto shown = [&](int which, const QColor &c) { return p.tint.on && !p.literal.contains(which) ? p.tint.map(c) : c; };
    QVariantList l{shown(Background, p.theme.background), shown(Foreground, p.theme.foreground)};
    for (int i = 1; i < 7; ++i) l << shown(i, p.theme.palette[size_t(i)]);
    return l;
}

QColor Config::colorOption(const QString &key) const
{
    if (kThemeKeys.contains(key)) {
        QString v;
        for (const auto *lines : {&m_lookLines, &m_inherited, &m_themeLines})
            for (const auto &l : *lines)
                if (l.first == key) v = l.second;
        return v.isEmpty() ? QColor() : parseColor(v);
    }
    const QString v = m_values.value(key).toString();
    return v.isEmpty() ? QColor() : parseColor(v);
}

QVariantMap Config::rulesFor(const QString &folder, const QString &process, const QString &title, const QString &host) const
{
    QVariantMap m;
    for (const Rule &r : m_rules)
        if (r.pattern.match(r.what == "folder" ? folder : r.what == "process" ? process : r.what == "host" ? host : title).hasMatch()) m.insert(r.then);
    return m;
}

QVariantList Config::entries(const QString &key) const
{
    QVariantList l;
    for (const QString &e : list(key)) l << QVariantMap{{"name", e.section('=', 0, 0).trimmed()}, {"value", e.section('=', 1).trimmed()}};
    return l;
}

QStringList Config::monospaceFonts() const
{
    Fonts::all();
    QStringList l;
    for (const QString &f : QFontDatabase::families())
        if (!QFontDatabase::isPrivateFamily(f) && QFontDatabase::isFixedPitch(f)) l << f;
    return l;
}

// "super=ctrl, ctrl=super": all at once, so that two can trade places.
Qt::KeyboardModifiers Config::remapped(Qt::KeyboardModifiers held) const
{
    Qt::KeyboardModifiers out = held;
    const QStringList pairs = value("key-remap").toString().toLower().split(',', Qt::SkipEmptyParts);
    for (const QString &p : pairs) if (held & modifierFromName(p.section('=', 0, 0).trimmed())) out &= ~Qt::KeyboardModifiers(modifierFromName(p.section('=', 0, 0).trimmed()));
    for (const QString &p : pairs) if (held & modifierFromName(p.section('=', 0, 0).trimmed())) out |= modifierFromName(p.section('=', 1).trimmed());
    return out;
}

QString Config::addLine(const QString &key, const QString &value)
{
    if (value.trimmed().isEmpty() || value.contains('\n')) return tr("needs a value");
    const qsizetype wrong = m_errors.size();
    const QString line = key + " = " + value.trimmed();
    if (!change([line](QStringList &lines) { lines << line; })) return m_unsaved;
    load();
    if (m_errors.size() <= wrong) return {};
    const QString why = m_errors.last(); // not something to leave behind
    if (change([line](QStringList &lines) { if (const qsizetype at = lines.lastIndexOf(line); at >= 0) lines.removeAt(at); })) load();
    return why;
}

# Configuration

The file is `~/.config/itcrt/config` on both systems, one `key = value` per line, `#` for comments. It is applied when saved.
Mistakes are reported in the window and at the top of the settings panel.

## Looks and effects

| Option | Default | |
|---|---|---|
| `look` | `ibm-3278` | `ibm-3278` `neon-cyan` `ghost` `plasma` `boring` `e-ink` `amber` `midnight` `plain` |
| `theme` | `auto` | `auto` uses the look's colors. Or a bundled, Ghostty or iTerm2 theme, or a path |
| `effects` | `true` | Master switch |
| `effects-fps` | `30` | Frame rate of animated effects. Nothing is drawn while a look is still |
| `phosphor` | by look | 0 to 1: how far all colors are pulled towards the look's single color |
| `bloom` `persistence` `scanlines` `noise` `glow-line` `flicker` `rgb-shift` `vignette` | by look | 0 to 1 |

`background`, `foreground`, `cursor-color`, `cursor-text`, `selection-background`, `selection-foreground` and
`palette = 0=#112233` override single colors. Put your own themes in `~/.config/itcrt/themes`.

## Text and cursor

| Option | Default | |
|---|---|---|
| `font-family` | `JetBrainsMono Nerd Font Mono` | Also bundled: IosevkaTerm, FiraCode, Hack, 3270 (all Nerd Font Mono) |
| `font-size` | `12` (macOS `14`) | |
| `line-height` | `1.1` | |
| `letter-spacing` | `0` | Pixels |
| `ligatures` | `true` | |
| `bold-is-bright` | `false` | |
| `cursor-style` | `block` | `block` `bar` `underline` |
| `cursor-blink` | `true` | |

## Tabs and window

| Option | Default | |
|---|---|---|
| `tab-position` | `top` | `top` `bottom` `left` `right` |
| `tab-expand` | `hover` | Vertical tabs: `hover` `always` `never` |
| `tab-width` | `220` | Width of expanded vertical tabs |
| `tab-bar` | `auto` | `auto` hides a single tab; `always` `never` |
| `window-width` `window-height` `window-padding` | `1040` `660` `14` | |
| `window-decoration` | `true` | |
| `background-opacity` | `1` | |
| `unfocused-split-opacity` | `0.7` | |

## Behavior

| Option | Default | |
|---|---|---|
| `command` | login shell | |
| `working-directory` | home | Starting `itcrt` from a shell uses that folder |
| `env` | | `env = NAME=value`, repeatable |
| `shell-integration` | `true` | |
| `command-marks` | `true` | Ticks beside prompts, red after a failure |
| `notify-after` | `10` | Notify when a command this long (seconds) ends out of sight; `0` is off |
| `scrollback-lines` | `100000` | |
| `scroll-multiplier` | `3` | |
| `copy-on-select` | `false` | On Linux, selecting always fills the middle-click clipboard |
| `paste-protection` | `true` | Ask before pasting several lines into a program that would run them |
| `clipboard-write` | `true` | Let programs set the clipboard (OSC 52) |
| `confirm-close` | `true` | Ask when something is still running |
| `restore-session` | `false` | Bring back tabs, splits and folders |
| `visual-bell` | `true` | |
| `option-as-alt` | `true` | macOS |

## Shortcuts

`keybind = ctrl+shift+s=split_right` adds or replaces one, `keybind = f11=unbind` frees the keys, `keybind = clear` drops
all defaults. `text:` types something: `keybind = ctrl+shift+l=text:git log\r`.

| Action | Linux | macOS |
|---|---|---|
| `new_tab` / `new_window` | Ctrl+Shift+T / N | ⌘T / ⌘N |
| `close_pane` / `close_window` | Ctrl+Shift+W / Q | ⌘W / ⇧⌘W |
| `next_tab` / `previous_tab` | Ctrl+Tab / Ctrl+Shift+Tab | same, or ⇧⌘] / ⇧⌘[ |
| `goto_tab:1`…`8`, `last_tab` | Alt+1…8, Alt+9 | ⌘1…8, ⌘9 |
| `rename_tab` | Ctrl+Shift+R | ⇧⌘I |
| `split_right` / `split_down` | Ctrl+Shift+D / E | ⌘D / ⇧⌘D |
| `focus_left` `_right` `_up` `_down` | Ctrl+Alt+arrows | ⌥⌘arrows |
| `next_pane` / `previous_pane` | Ctrl+Shift+] / [ | ⌘] / ⌘[ |
| `toggle_zoom` / `equalize_panes` | Ctrl+Shift+Enter / = | ⇧⌘Enter / ⌃⌘= |
| `toggle_broadcast` | Ctrl+Shift+B | ⌥⌘I |
| `copy` / `paste` / `select_all` | Ctrl+Shift+C / V / A | ⌘C / ⌘V / ⌘A |
| `copy_last_output` | Ctrl+Shift+O | ⇧⌘A |
| `search` | Ctrl+Shift+F | ⌘F |
| `command_palette` / `settings` | Ctrl+Shift+P / Ctrl+, | ⇧⌘P / ⌘, |
| `previous_prompt` / `next_prompt` | Ctrl+Shift+↑ / ↓ | ⌘↑ / ⌘↓ |
| `next_look` | Ctrl+Shift+G | ⇧⌘E |
| `increase_font` / `decrease_font` / `reset_font` | Ctrl+= / - / 0 | ⌘= / - / 0 |
| `scroll_page_up` / `_down` / `scroll_top` / `_bottom` | Shift+PgUp / PgDn / Home / End | ⌘PgUp / PgDn / Home / End |
| `clear` | Ctrl+Shift+K | ⌘K |
| `toggle_fullscreen` | F11 | ⌃⌘F |

Without a default: `toggle_effects`, `look:plasma`, `set:tab-position=left`, `reset`, `open_config`, `screenshot:/path.png`.

**Mouse:** Ctrl+click (⌘ on macOS) opens links and paths, Alt+drag selects a block, Shift+drag selects inside programs that
use the mouse, Ctrl+wheel zooms.

## From scripts

`itcrt --action new_tab` runs any action in the itCRT that is already open. `itcrt --toggle` shows or hides it, or starts it:
bind that to a key in your desktop for a drop-down terminal. `itcrt -e htop` runs a program.

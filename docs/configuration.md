# Configuration

The file is `~/.config/itcrt/config` on both systems, one `key = value` per line, `#` for comments. It is applied when saved.
Mistakes are reported in the window and at the top of the settings panel.

## Looks and effects

The built-in looks are cool-retro-term's profiles, value for value and measured against it, without the curvature and the
bezel. All scales are the same as in cool-retro-term, so its numbers can be copied.

| Option | |
|---|---|
| `look` | `ibm-3278` (default) `neon-cyan` `ghost` `plasma` `boring` `e-ink` `amber` `green` `deep-blue` `midnight` `plain`, or one of yours |
| `text-color` `screen-color` | The two colors a look is made of, as `#rrggbb` |
| `phosphor` | 1 turns everything into the text color, 0 lets the colors programs use show through |
| `contrast` `saturation` `brightness` | 0 to 1; brightness is neutral at 0.5 |
| `bloom` `glow-radius` | Glow, and how far it reaches (0 to 100, normally 40) |
| `ambient` | Room light on the glass |
| `persistence` | Afterglow |
| `glow-line` `glow-line-speed` `glow-line-size` | The band of light moving down: strength, speed (1 is normal) and height |
| `scanlines` `scanline-size` | Strength, and thickness in pixels |
| `scanlines-over-text` | `false` keeps letters solid with the lines behind them; `true` cuts through them, as cool-retro-term does |
| `scanline-style` | `lines` `pixels` `subpixels`, when they go over the text |
| `noise` `flicker` `jitter` `horizontal-sync` `rgb-shift` `vignette` | 0 to 1 |
| `theme` | `auto` uses the look's colors. Or a bundled, Ghostty or iTerm2 theme, or a path |
| `effects` `effects-fps` | Master switch, and the frame rate of moving effects (30). A look without any draws nothing while idle |

**Make your own:** change anything in the settings panel, type a name and press Save. Values can be dragged or typed, and ↺
puts a single one back. Looks are small text files in `~/.config/itcrt/looks`, easy to share. Import reads them, and profiles
exported from cool-retro-term. "Copy everything from my cool-retro-term", or `itcrt --import-crt`, takes over its colors, effects,
font, size and spacing; close cool-retro-term first, because it saves only then.

With a `theme`, `background`, `foreground`, `cursor-color`, `cursor-text`, `selection-background`, `selection-foreground` and
`palette = 0=#112233` override single colors; `palette` works for looks too. Put your own themes in `~/.config/itcrt/themes`.

## Text and cursor

| Option | Default | |
|---|---|---|
| `font-family` | `JetBrainsMono Nerd Font Mono` | All of cool-retro-term's fonts are bundled, pixel fonts included |
| `font-size` | `12` (macOS `14`) | |
| `line-height` | `1.1` | |
| `letter-spacing` | `0` | Pixels |
| `baseline-shift` | `0` | Moves text down within its row, in pixels |
| `font-width` | `1` | Stretch |
| `font-pixels` | `0` | For pixel fonts: their real height (Terminess 12, VGA 8x16 16...), enlarged to `font-size` |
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

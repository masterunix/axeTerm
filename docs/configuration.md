# Configuration

The file is `~/.config/axeterm/config` on both systems, one `key = value` per line, `#` for comments. It is applied when saved.
Mistakes are reported in the window and at the top of the settings panel, where the search field finds options by name or key.
`config-file = other.conf` reads another file at that point (`?other.conf`: if it exists), relative to this one.
axeTerm never changes an included file. If one still sets what you put back or what another look would bring, a message says which.

## Looks and effects

A look is a set of colors and effects. Start from a built-in one and change anything you like.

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
| `scanlines-over-text` | `false` keeps letters solid with the lines behind them; `true` cuts through them |
| `scanline-style` | `lines` `pixels` `subpixels`, when they go over the text |
| `soft-text` | Softer letters, as on a tube: drawn at 100 % and enlarged with the display scale, or blurred a little on a display at 100 % |
| `text-blur` | More softness, 0 to 2 pixels |
| `noise` `flicker` `jitter` `horizontal-sync` `rgb-shift` `vignette` | 0 to 1 |
| `theme` | `auto` uses the look's colors. Or a bundled, Ghostty or iTerm2 theme, or a path. `light:one,dark:other` follows the desktop |
| `minimum-contrast` | Keeps text readable on any background: a WCAG ratio from 1 (off) to 21 |
| `faint-opacity` | How strong faint text is (0.5) |
| `background-image` `background-image-opacity` `background-image-fit` | A picture behind the text; fit is `cover` `contain` `stretch` `tile` `center`. Single-color looks color it too |
| `effects` `effects-fps` | Master switch, and the frame rate of moving effects (30). A look without any draws nothing while idle |

**Make your own:** change anything in the settings panel, type a name and press Save. Values can be dragged or typed, and ↺
puts a single one back. Looks are small text files in `~/.config/axeterm/looks`, easy to share. Import reads them, and profiles
exported from cool-retro-term. "Copy everything from my cool-retro-term", or `axeterm --import-crt`, takes over its colors, effects,
font, size and spacing; close cool-retro-term first, because it saves only then.

### Exact colors

A look colors what programs draw. A color you choose yourself is shown exactly as you chose it, in any look or theme, and saved
looks keep it: `background` `foreground` `bold-color` `cursor-color` `cursor-text` `cursor-guide-color` `selection-background`
`selection-foreground` `search-background` `search-foreground` `search-selected-background` `search-selected-foreground` `link-color`
`underline-color` `accent-color` `tab-bar-background` `tab-bar-foreground` `status-bar-background` `status-bar-foreground` `badge-color`
`split-divider-color` `unfocused-split-fill`, and `palette = 0=#112233` for 0 to 255. `palette-generate = true` derives colors 16 to 255
from the first sixteen; `palette-harmonious` keeps their order in light themes. Choosing another look puts these lines aside as
comments. Put your own themes in `~/.config/axeterm/themes`.

### Your own shaders

`custom-shader = water.glsl, glow.glsl` runs Shadertoy-style files (`mainImage`, `iChannel0`, `iTime`, `iResolution`) over the picture, one
after the other, with Ghostty's `iCurrentCursor`, `iPreviousCursor`, `iTimeCursorChange` and color uniforms. It needs Qt's `qsb`
(package `qt6-shadertools`). `custom-shader-animation = false` stops the clock.

## Text and cursor

| Option | Default | |
|---|---|---|
| `font-family` | `JetBrainsMono Nerd Font Mono` | Many are bundled, pixel fonts included |
| `font-size` | `12` (macOS `14`) | |
| `line-height` | `1.1` | |
| `letter-spacing` | `0` | Pixels |
| `baseline-shift` | `0` | Moves text down within its row, in pixels |
| `font-width` | `1` | Stretch |
| `font-pixels` | `0` | For pixel fonts: their real height (Terminess 12, VGA 8x16 16...), enlarged to `font-size` |
| `ligatures` | `true` | |
| `right-to-left` | `true` | Hebrew, Arabic and the like as they are read, with joined letters. Lines still begin at the left, and the columns of a table stay in place |
| `bold-is-bright` | by look | Bold text takes the bright version of its color |
| `font-family-bold` `font-family-italic` `font-family-bold-italic` | | Other families for these; empty uses `font-family` |
| `font-feature` | | OpenType features: `ss01, cv02=3, -calt` |
| `font-style` `font-variation` | | A style by name (`Medium`), or axes of a variable font (`wght=450`) |
| `font-style-bold` `font-style-italic` `font-style-bold-italic` | | The same for these; `none` draws them like the rest |
| `text-blink` `inherit-font-size` | `true` | Blinking text; new panes keep the size you zoomed to |
| `strikethrough-offset` | `0` | Pixels |
| `smart-cursor-color` | `false` | The cursor takes the color of the letter under it |
| `font-thicken` | `false` | Heavier strokes |
| `underline-offset` `underline-thickness` | `0` | Pixels; thickness 0 goes by the font size |
| `cursor-style` | `block` | `block` `bar` `underline` |
| `cursor-blink` `cursor-blink-interval` | `true` `530` | Milliseconds |
| `cursor-opacity` `cursor-thickness` | `1` `0` | Thickness of the bar and underline in pixels; 0 is automatic |
| `cursor-guide` | `false` | Lights up the line the cursor is on |
| `cursor-hide-unfocused` | `false` | Instead of the hollow block |
| `font-codepoint-map` | | Fonts for some characters: `U+E000-U+F8FF=Symbols Nerd Font, U+2500-U+257F=Iosevka` |
| `grapheme-width-method` | `unicode` | Emoji made of several characters (👩‍💻), flags and accents take the room of one. `legacy`: as old programs count, every character for itself |

## Tabs and window

| Option | Default | |
|---|---|---|
| `tab-position` | `top` | `top` `bottom` `left` `right` |
| `tab-expand` | `hover` | Vertical tabs: `hover` `always` `never` |
| `tab-width` | `220` | Width of expanded vertical tabs |
| `tab-bar` | `always` | Tabs, with buttons for splits, search, commands and settings. `auto` hides a single tab; `never` |
| `tab-title` | `title` | `title` `folder` `process` |
| `tab-numbers` `tab-activity` | `true` | Numbers; the spinner and the dot for new output |
| `tab-new-position` `tab-close-focus` | `end` `right` | New tabs at the `end` or after the `current` one; which neighbor follows a closed tab |
| `programs-in-tabs` | `false` | What somebody opens with `axeterm -e program` is a tab in the window you used last. For one of them: `axeterm --tab -e program` |
| `status-bar` `status-bar-items` | `false` | A line at the bottom: `folder git changes agent process tmux tmux-status size plugins cpu cpu-graph load memory memory-graph network network-graph battery clock host user`; `clock:ddd_HH:mm:ss` for a format of your own; other words are shown as they are |
| `status-bar-panes` | `false` | One below each pane instead |
| `badge` `badge-opacity` `badge-size` | | Large faint text in the corner: `{title} {folder} {path} {process} {host} {user} {size}` |
| `window-title` | the tab's | The same placeholders |
| `window-state` | `normal` | `maximized` `fullscreen` |
| `scrollbar` | `auto` | `always` `never` |
| `resize-overlay` | `after-first` | Shows columns × rows: `always` `after-first` `never` |
| `focus-follows-mouse` `active-pane-border` | `false` | |
| `split-divider-width` | `1` | |
| `split-preserve-zoom` | `false` | Stay zoomed when splitting |
| `undo-timeout` | `5` | Seconds a closed tab keeps running, so that reopening it brings back the same shell |
| `keep-running` | `false` (macOS `true`) | Stay when the last window is closed: ready for `--toggle`, and on a Mac in the Dock, where a click opens a new one |
| `secure-keyboard-entry` | `false` | macOS: while axeTerm is in front, no other program hears what you type. Also in the axeTerm menu |
| `window-padding-x` `window-padding-y` | `-1` | Sides, and top and bottom; -1 goes by `window-padding` |
| `window-padding-balance` | `false` | Centers the text in what is left over |
| `window-padding-color` | `extend` | The edge takes the color of the cells beside it, above and below only from rows that have a color from end to end; `background` leaves it alone |
| `background-opacity-cells` | `false` | `background-opacity` also counts for cells that have a color of their own |
| `resize-overlay-position` `resize-overlay-duration` | `center` `750` | Where the size shows while it changes (`top-left` … `bottom-right`), and for how many milliseconds |
| `window-width` `window-height` `window-padding` | `1040` `660` `14` | |
| `window-decoration` | `true` | |
| `background-opacity` | `1` | Less than 1 lets shine through what is behind the window. In the settings it is "Transparency", which counts the other way: 0.3 there is 0.7 here |
| `background-blur` | `false` | What shines through is out of focus. KDE Plasma and macOS do that when they are asked; Hyprland goes by its own setting (`decoration.blur`). Other desktops need `ext-background-effect-v1` for it |
| `unfocused-split-opacity` | `0.7` | |

## Behavior

| Option | Default | |
|---|---|---|
| `command` | login shell | |
| `working-directory` | home | Starting `axeterm` from a shell uses that folder |
| `initial-command` `initial-text` | | What the first tab runs; what is typed into every new shell (`fastfetch\r`) |
| `tab-inherit-directory` `split-inherit-directory` `window-inherit-directory` | `true` | Start in the folder of the pane you came from |
| `wait-after-command` | `false` | Keep a pane open when its program ends |
| `term` | `xterm-256color` | |
| `log-name` | `axeterm-{date}-{time}-{id}` | Name of the file, also with `{folder}` `{process}` `{title}` `{host}`, as they are when it begins. A recording never goes into the file of another: it gets a number |
| `log-directory` | | Record every pane into a file there |
| `open-with` | | Opens files you Ctrl+click, also names like `src/main.c:12`: `code -g {file}:{line}`. Without it their folder is shown |
| `paste-tab-width` | `4` | Spaces for each tab in "Paste with tabs as spaces" |
| `open-links-in` | `browser` | `pane` opens web links beside the terminal |
| `toolbelt` | `false` | A panel at the side. `toolbelt-items` says what is in it: `notes folders commands jobs caught snippets marks`; `toolbelt-width` how wide |
| `tab-status-colors` | `true` | A stripe on each tab: blue works, yellow waits for you, green is done, red failed |
| `triggers` | `true` | `false` turns all of them off |
| `sticky-command` | `true` | While you scroll through the output of a command, the command stays at the top. A click goes to it |
| `pane-titles` | `false` | A title on every split |
| `double-click` | `word` | `smart` takes whole links, paths, mail addresses and quoted text. `smart-select = <regex>` adds your own, repeatable |
| `log-format` | `raw` | What is logged: `plain` without colors, `asciinema` to play it again |
| `archive-directory` | | Keeps the text of every pane there when it closes |
| `after-exit` | `close` | When the shell ends: `keep` the pane, or `restart` |
| `save-history` | `false` | Remembers commands and copied texts, in files only you can read |
| `offer-passwords` | `false` | Opens your saved passwords when a program asks for one |
| `unfocused-window-dim` | `0` | How far windows in the background step back, up to 0.9 |
| `background-image-interval` | `300` | Seconds for each picture, when `background-image` is a folder |
| `clipboard-codepoint-map` | | Changes characters when copying: `U+2500-U+257F=U+002D` |
| `bell-volume` | `1` | |
| `palette-entry` | | `palette-entry = Deploy=text:make deploy\r`, repeatable: your own lines in the command palette |
| `line-times` | `false` | When each line was printed, at the right edge, also for what was there before you turn it on |
| `command-times` | `false` | When each command ran and how long it took, at the right edge |
| `enquiry-response` `image-storage-limit` | `256` | The answer to ENQ; megabytes for pictures |
| `env` | | `env = NAME=value`, repeatable |
| `shell-integration` | `true` | Prompts, commands and folders are known by themselves in bash, zsh, fish and nushell. In elvish, put `use ghostty-integration` into `rc.elv`; it does not tell where typed text begins, so suggestions and `ask-before` do not work there |
| `command-marks` | `true` | Ticks beside prompts, red after a failure |
| `notify-after` | `10` | Notify when a command this long (seconds) ends out of sight; `0` is off |
| `scrollback-lines` | `100000` | |
| `scroll-multiplier` | `3` | |
| `copy-on-select` | `false` | On Linux, selecting always fills the middle-click clipboard |
| `paste-protection` | `true` | Ask before pasting several lines into a program that would run them |
| `tmux-clipboard` | `true` | What is copied in an attached tmux is copied here, too |
| `clipboard-write` `clipboard-read` | `true` `false` | Let programs set, or see, the clipboard (OSC 52) |
| `copy-trim` | `true` | Leaves out spaces at the ends of lines |
| `selection-clear-on-typing` `selection-clear-on-copy` | `true` `false` | |
| `selection-word-chars` | | Characters that end a word for double-click |
| `right-click` | `menu` | `paste` `copy` `copy-or-paste` `ignore` |
| `middle-click` | `selection` | `clipboard` `ignore` |
| `cursor-click-to-move` | `true` | A click in the command line moves the cursor there (needs shell integration) |
| `wheel-up-text` `wheel-down-text` | | Typed for each line of the wheel in full-screen programs that do not use the mouse, such as `k` and `j` |
| `suggest-commands` | `false` | Shows behind the cursor how an earlier command went on; Right or End takes it. From this window and the history of your shell, nothing leaves the computer |
| `command-buttons` | `true` | On a command under the pointer: copy it, copy or fold its output, type it again |
| `cursor-trail` | `false` | A jump of the cursor leaves a trail for a moment |
| `split-navigation-wraps` | `false` | Going left from the leftmost pane leads to the rightmost |
| `mouse-reporting` `mouse-hide-while-typing` `wheel-zoom` | `true` | |
| `scroll-on-keystroke` `scroll-on-output` | `true` `false` | |
| `link-url` `link-previews` | `true` | Find links in plain text; show where they lead |
| `programs-may-not` | | What is kept from programs, any of: `title` (change it), `clicks`, `wheel` (get them; the rest of the mouse still works), `focus` (learn when you come and go), `scroll` (get arrow keys for the wheel), `brackets` (mark what is pasted), `cursor` (change its shape and blinking) |
| `mouse-shift-capture` `click-repeat-interval` | `false` `0` | Programs may ask for Shift+mouse; milliseconds for a double-click, 0 is the system's |
| `idle-text` `idle-after` | `60` | Typed after that many idle seconds, to keep a connection open |
| `title-report` | `false` | Programs may read the title back; not safe with untrusted output |
| `notify-focused` | `false` | Notify about the tab in view, too |
| `desktop-notifications` | `true` | Let programs notify you |
| `ignore-notifications` | | A pattern; what programs say that matches it is not shown |
| `bell-ignore` | | Programs whose bell is not heard, such as `vim less` |
| `bell-sound` `bell-attention` | `true` | `system` or a sound file; mark the window as urgent |
| `bell-count` | `true` | Show how often it rang while you were in another window, in the title and on the icon where the desktop can |
| `confirm-close` | `true` | Ask when something is still running, also suspended (Ctrl+Z) or, with `shell-integration`, in the background (`&`) |
| `restore-session` | `true` | Bring windows back at the next start, see below |
| `restore-lines` | `10000` | Lines of text each pane gets back; `0` keeps no text on the disk |
| `restore-at-once` | `true` | After a crash the windows come back by themselves, a second later |
| `visual-bell` | `true` | |
| `option-as-alt` | `true` | macOS |
| `alt-side` | `both` | `left` or `right`: only that Alt key is sent to programs, the other one writes what the keyboard layout says |
| `ask-before` | | A pattern, repeatable: a command that matches is only run after you said so again. For example `ask-before = rm -\w*r\w*f` and `ask-before = git push.*(-f\b\|--force)` (needs shell integration) |
| `done-sound` `failed-sound` | | For "Alert when this command ends": `system` or a sound file |

## Triggers, rules, snippets, commands

Each can be repeated.

```
trigger = highlight:#ffcc00 WARN.*      # colors what matches
trigger = notify ^Build (done|failed)   # tells you when such a line is printed
trigger = bell panic                    # rings
trigger = mark:"tests" ^== RUN          # marks the line, with a note if you like
trigger = highlight-line:#803030 ^FATAL # colors the whole line
trigger = title:"Building \1" ^build (\w+)
trigger = send:y\r ^Continue\?          # types an answer
trigger = password:server ^Password:    # types a saved password
trigger = capture ^error:               # collects the line, see "Lines caught by triggers"
trigger = run:"notify-send \"$1\"" ^done (.*)
trigger = stop ^debug                   # no later trigger sees this line
rule = process:ssh* tab-color=#ff0000 badge=REMOTE
rule = folder:~/prod* tint=#ff0000 badge=PROD
snippet = Last commits=git log --oneline -20\r
profile = Server=ssh me@server
```

In `title`, `send`, `notify` and `mark`, `\0` is what matched and `\1` to `\9` are the groups. `run` gets them as `$0` to `$9`, so output
can never become a command.

A rule holds while the pane's `folder:`, `process:`, `title:` or `host:` fits, and sets `tab-color`, `tint`, `badge`, `title` or
`profile`. Snippets are typed, and a `profile =` line opens a new tab with that command; both are in the command palette.

## Going back, and keeping things

- **Instant replay** steps back through what a pane showed, also what a full-screen program has painted over since. `instant-replay` is the
  memory for it in megabytes per pane, 4 by default and 0 for off. Nothing is written to disk.
- **Recordings**: "Save a recording" writes what the replay holds to a file in asciinema's format, "Play a recording…" shows one.
- **Notes**: "Write a note on this line…" puts one at the right edge, "Marks and notes…" lists them all.
- **Passwords** are kept in the system's keychain (libsecret on Linux, Keychain on macOS); axeTerm only stores their names. A password is
  typed where a program asks for one; anywhere else you are asked first. "Save a password…" adds one.
- **Hidden tabs** keep running out of sight: "Hide tab, keep it running" and "Hidden tabs…".
- **Web pages** open beside the terminal with "Open a web page beside this…". Logins stay, and pages get no permissions such as camera or
  location. This needs Qt WebEngine to be installed; without it the page opens in your browser.
- **Floating panes** lie above the others: "Float pane, or put it back" lifts one, its title drags it, the corner resizes it, and
  "Show or hide floating panes" clears the view.
- **Tab groups**: "Put tab into a group…" keeps tabs together under a name. A click on the name folds them away.
  A name such as `work/api` is the group "api" inside the group "work"; "Put group into another group…" does that to a whole one.
- **Coprocess**: a command that reads what the pane prints, and whose output is typed into it.

## Profiles

A profile is a set of settings on top of the main ones: another look, font, shell or folder for some of your work. Make one in Settings,
where the menu at the top also chooses which profile you are changing. Each is a file in `~/.config/axeterm/profiles`, written like the
main one, and holds only what differs:

```
# ~/.config/axeterm/profiles/work.conf
look = midnight
working-directory = ~/Work
```

"New tab with a profile…" in the command palette opens one, `profile:work` and `set_profile:work` do it from a shortcut, and
`default-profile = work` uses it for every new tab. With a rule it follows what you do: `rule = host:prod* profile=careful`.

## Servers

With shell integration on, `ssh` from an axeTerm shell works as always and brings along what axeTerm needs: prompts, folders, command
times and agents on the server show up as if they were here. Nothing stays installed there.

- New tabs and splits are on this computer. "New tab on the same server" and "Split on the same server" are in the palette; with `ssh-splits = true` all of them go there.
- Drop files on the pane to upload them into its folder. axeTerm asks first.
- "Download a file from the server…" fetches one into your downloads. Nothing there is overwritten.
- When the connection breaks, Enter connects again.
- "Log in to a server…" lists the names from your ssh configuration.

| Option | Default | |
|---|---|---|
| `ssh-integration` | `true` | Off: `ssh` is left alone |
| `ssh-splits` | `false` | New tabs and splits open on the same server. Without it they are on this computer; "New tab on the same server" and "Split on the same server" are in the palette |

### tmux

"Open tmux with its windows as tabs" attaches to the session `main`, or starts it. Its windows are tabs and its panes are panes, so
scrolling, selecting and shortcuts work as usual, and what you open or close happens in tmux too. `tmux -CC` does the same from any
shell, also on a server. "Detach from tmux" leaves everything running.

With tmux 3.2 or later axeTerm knows what runs in each of its panes: closing one asks first, as everywhere, and rules, `bell-ignore`,
agents, folders and the list of jobs work there too. Closing the window only detaches.

## AI

| Option | Default | |
|---|---|---|
| `ai-command` | | Who answers: `claude`, `codex`, or any command that reads the question from its standard input |
| `ai-redact` | `true` | Takes passwords and keys out of what is sent, where they can be recognized |
| `ai-status` `ai-tab-titles` | `true` | Tabs show what an agent is doing, and are named after its task |
| `ai-notify` | `true` | Tells you when an agent out of sight waits for you, is done, or failed |
| `ai-agents` | `claude codex gemini ...` | Programs that count as agents |
| `plugin` | | `plugin = name` turns on a plugin from `~/.config/axeterm/plugins`; can be repeated |
| `api` | `false` | Lets scripts and MCP clients read and control panes |

More in [ai.md](ai.md) and [plugins.md](plugins.md).

## Updates

"Check for updates…" in the command palette, or in the axeTerm menu on a Mac, asks GitHub what is new since your version and shows it. *Download* takes you to the page of the new
release; install it as you did the first time.

If you built axeTerm yourself, it shows the changes since then, and *Update* brings them into the folder it was built from, builds it there, runs all the tests and installs it, in a tab
where you can watch. If anything goes wrong the version you have stays.

Either way your open windows keep the old version until you say `axeterm --restart` (or press Enter, after an update in a tab). What runs in them goes on.
`check-for-updates = true` looks once a day by itself and only says so. Otherwise axeTerm never asks anybody.

If a window ever stands still for more than two seconds, axeTerm writes down which of its functions it was in, in `~/.local/state/axeterm/standstills`. There is no text of yours in it, and it
goes nowhere; it is what a bug report needs.

## Shortcuts

Settings, Keys: click a shortcut and press the new one, which replaces all the action had. Or in the file:
`keybind = ctrl+shift+s=split_right` adds or replaces one, `keybind = f11=unbind` frees the keys, `keybind = clear` drops
all defaults. `ctrl+b>c=new_tab` needs one key after the other, like tmux. `ctrl+c=performable:copy` copies when something is
selected and otherwise leaves the key to the program. `key-remap = super=ctrl, ctrl=super` makes modifiers trade places everywhere in axeTerm,
or in the panes of a profile that says so.
`text:` types something: `keybind = ctrl+shift+l=text:git log\r`.

| Action | Linux | macOS |
|---|---|---|
| `new_tab` / `new_window` | Ctrl+Shift+T / N | ⌘T / ⌘N |
| `close_pane` / `close_window` | Ctrl+Shift+W / Q | ⌘W / ⇧⌘W |
| `next_tab` / `previous_tab` | Ctrl+Tab / Ctrl+Shift+Tab | same, or ⇧⌘] / ⇧⌘[ |
| `goto_tab:1`…`8`, `last_tab` | Alt+1…8, Alt+9 | ⌘1…8, ⌘9 |
| `rename_tab` / `reopen_tab` | Ctrl+Shift+R / Z | ⌃⌘R / ⇧⌘T |
| `move_tab_left` / `move_tab_right` | Ctrl+Shift+PgUp / PgDn | ⌥⇧⌘← / →, or ⌥⇧⌘[ / ] |
| `split_right` / `split_down` | Ctrl+Shift+D / E | ⌘D / ⇧⌘D |
| `focus_left` `_right` `_up` `_down` | Ctrl+Alt+arrows | ⌥⌘arrows |
| `resize_split:left` (`right` `up` `down`; `left,80` for pixels) | Ctrl+Alt+Shift+arrows | ⌃⌘arrows |
| `next_pane` / `previous_pane` | Ctrl+Shift+] / [ | ⌘] / ⌘[ |
| `toggle_zoom` / `equalize_panes` | Ctrl+Shift+Enter / = | ⇧⌘Enter / ⌃⌘= |
| `toggle_broadcast` | Ctrl+Shift+B | ⌥⌘I |
| `copy` / `paste` / `select_all` | Ctrl+Shift+C / V / A | ⌘C / ⌘V / ⌘A |
| `copy_last_output` | Ctrl+Shift+O | ⌃⌘C (⇧⌘A selects it) |
| `search` | Ctrl+Shift+F | ⌘F |
| `command_palette` / `settings` | Ctrl+Shift+P / Ctrl+, | ⇧⌘P / ⌘, |
| `previous_prompt` / `next_prompt` | Ctrl+Shift+↑ / ↓ | ⌘↑ / ⌘↓ |
| `next_look` | Ctrl+Shift+G | ⌃⌘E |
| `increase_font` / `decrease_font` / `reset_font` | Ctrl+= / - / 0 | ⌘= / - / 0 |
| `scroll_page_up` / `_down` / `scroll_top` / `_bottom` | Shift+PgUp / PgDn / Home / End | ⌘PgUp / PgDn / Home / End |
| `clear` | Ctrl+Shift+K | ⌘K |
| `copy_mode`: select with arrows or hjkl, `v`, `y` | Ctrl+Shift+Space | ⇧⌘C |
| `ai_ask` / `agents` / `next_agent` | Ctrl+Shift+Y / L / J | ⌘Y / ⇧⌘Y / ⌃⌘J |
| `autocomplete` / `paste_history` | Ctrl+Shift+; / H | ⌘; / ⇧⌘H |
| `composer` / `search_all` | Ctrl+Shift+. / Ctrl+Alt+F | ⇧⌘. / ⇧⌘F |
| `set_mark` / `tab_overview` / `inspector` | Ctrl+Shift+M / \\ / I | ⇧⌘M / ⇧⌘\\ / ⌃⌘I |
| `toggle_fullscreen` | F11 | ⌃⌘F |

On a Mac the menus at the top of the screen are those of iTerm2, with the same keys, and they show the keys you choose here. Hold Option while a menu is open for more.

Without a default (on a Mac most of these have the key iTerm2 gives them): `settings:keys` (or `look` `text` `window` `terminal`), `toggle_effects`, `look:plasma`, `set:tab-position=left`, `reset`, `open_config`, `screenshot:/path.png`,
`split_left`, `split_up`, `duplicate_tab`, `close_other_tabs`, `close_tabs_after`, `pick_tab_color`, `pick_text_color`, `pick_screen_color`, `tab_color:#rrggbb`, `clear_history` (commands and copied texts, also on the disk), `paste_selection`, `reload_config`, `quit`, `set_tab_title:name`,
`search_selection`, `paste_escaped`, `copy_title`, `copy_path`, `open_folder`, `save_output`, `toggle_logging`, `alert_when_done`,
`toggle_read_only`, `toggle_mouse_reporting`, `toggle_status_bar`, `toggle_tab_bar`, `toggle_decoration`, `toggle_opacity`,
`open_quickly`, `recent_folders`, `instant_replay`, `annotate:note`, `marks`, `clear_marks`, `links`, `filter`, `captured_output`, `restart`, `bury_tab`, `buried_tabs`,
`pane_to_new_tab`, `pane_to_new_window`, `pane_to_tab`, `swap_pane:left`, `toggle_broadcast_all`, `coprocess:command`, `stop_coprocess`, `password:name`, `save_password`,
`forget_password`, `copy_as:styled` (`html` `codes` `line` `base64`), `paste_as:line` (`spaces` `plain` `base64` `decoded`), `paste_file`, `paste_edited`,
`broadcast_off`, `toggle_hears`, `new_tab_beside`, `new_tab_same`, `new_window_same`, `duplicate_window`, `split_with:right` (`down`; asks for a profile), `previous_group`, `tmux_window`, `ssh_disconnect`,
`save_selection:file`, `open_selection`, `select_output`, `select_command`, `next_match`, `previous_match`, `clear_search`, `jump_to_mark`, `clear_scrollback`, `reset_charset`, `reset_size`, `edit:undo` (`redo` `cut`), `toggle:cursor-guide` (any option that is on or off),
`toggle_tool:notes`, `mode:Bracketed paste`, `rename_window:title`, `minimize`, `bring_all_to_front`, `save_window:name`, `load_arrangement`, `window_style:centered` (`normal` `fullscreen` `maximized` `plain` `top` `bottom` `left` `right`, `full-top` and so on; `-plain` after it for no
title bar), `arrange_windows:row` (`cascade`), `resize_window:wider` (`narrower` `taller` `shorter`), `connect_claude`, `check_updates`, `about`, `help`, `tab_to_new_window`, `tab_to_window` (`tab_to_window:pane` to the window that has this one), `merge_windows`, `next_group`, `move_float:left`, `clear_replay`, `save_recording`, `play_recording:file`, `modes`, `download:file`,
`add_trigger`, `toggle_triggers`, `new_script`, `scripts_folder`, `print:screen` (`selection` `all` `color`), `copy_last_command`, `show_as:json` (`decoded` `encoded`),
`find_cursor`, `show_selection`, `last_used_tab`, `goto_pane:2`, `stay_awake`, `smart_select`, `float_pane`, `new_float`, `toggle_floats`, `group_tab:name`, `ungroup_tab`, `nest_group:name`, `unnest_group`, `fold_group:name`, `script:name`, `toggle_line_times`, `toggle_toolbelt`, `browser:address`, `profiles`, `profile:name`, `set_profile:name`, `ssh`, `ssh:server`, `new_local_tab`, `new_tab_there`, `split_there:right`, `tmux`, `tmux:session`, `tmux_detach`,
`ai_explain`, `ai_fix`, `ai_command`, `previous_mark`, `next_mark`, `command_history`, `paste_slowly`, `search:text`, `adjust_selection:left`, `save_arrangement:name`,
`restore_arrangement:name`, `reopen_window`, `restart_axeterm`, `switch_tab` (`switch_tab:back`), `tmux_sessions`, `lock_size`, `next_note`, `previous_note`, `copy_last_run` (`copy_last_run:markdown`), `copy_runs` (`copy_runs:markdown` `html` `commands` `output`; those the selection touches, or all), `show_changes`, `read` (Markdown and tables, also those of `df`, `ls -l` or `docker ps`, as they are meant to look), `fold` (`fold:selection` `fold:output` `fold:all`), `unfold`, `clear_above`, `pin_tab`, `choose_tabs`, `close_chosen_tabs`, `group_chosen_tabs:name`, `chain:new_tab|split_right`, `toggle_maximize`, `scroll_lines:-5`, `set_font_size:14`, `run:htop`, `esc:` and `csi:`.

**Many windows, or one:** `merge_windows` ("Bring all windows together") turns the tabs of all other windows into tabs of the one you are in, also when each window
is an axeTerm of its own, as on Omarchy. What runs in them goes on, and what you look at stays in front. The drop-down window stays what it is, and so do windows that
were opened for a program or with a `--class`, `--title` or `--hold`. `tab_to_new_window` is the way back. `search_all` finds text in every tab of every window, and Enter takes you there.

**Mouse:** right-click a tab for its menu, drag it away from the bar for a window of its own or onto another window to put it there (`tab_to_window` does that without the
mouse), Ctrl+click or Shift+click to choose
several and move, group, pin or close them together, Ctrl+click (⌘ on macOS) opens links and paths, Alt+drag selects a block, Shift+drag selects inside programs that
use the mouse, Ctrl+wheel zooms.

`axeterm --save-arrangement work` ("Save windows as…") saves all open windows: size, tabs (hidden ones too), groups, splits, folders, text sizes, and which pane is in front or zoomed;
not the text. The drop-down and windows that were opened for one program are left out; "Save this window as…" takes any. On Hyprland their workspaces and places come along. `axeterm --arrangement work` starts with them, "Open saved windows…" adds them to those that are open.

## Windows come back

Close axeTerm, let it crash, or restart the computer: the next start opens your windows as they were, with tabs, groups, splits, folders,
sizes, the text in every pane and the marks beside the prompts. On Hyprland, several windows return to their workspaces, floating, pinned,
maximized or full screen as they were. Pictures in the text come back too, the latest 64 MB of them in each pane.

- **After a crash, or when axeTerm is killed,** the programs in the panes have kept running, and the new windows show them. They open by
  themselves a second later, or with the next start if `restore-at-once = false`, if axeTerm had not even run for half a minute, or if it was
  ended with `killall axeterm`. The action `restart_axeterm` does the same on purpose, for example to change to a newer version, and `axeterm --restart` does it for all windows.
  The old windows stay until the new ones are there; on Hyprland and KDE Plasma each takes the exact place of its old one. Should the new version not
  start, the old one goes on.
- **After an ordinary goodbye** shells start again in their folders. Chats with Claude Code and Codex go on where they were, and so do ssh
  logins. Any other command that was running stands at the prompt again; Enter runs it.
- Tabs you have closed can be opened again after a restart as well (`reopen_tab`).
- Windows closed within ten seconds of the last one belong together and all come back. One you closed earlier does not; `reopen_window`
  brings it back for two days. A window whose last shell ended with `exit` is gone for good.
- `axeterm -e program`, and windows with a `--class`, `--title` or `--hold` of their own, open without bringing anything back.

What is needed for this is in `~/.local/state/axeterm/sessions`, in files only you can read. That includes the text on your screen and the pictures in
it. Set `restore-lines = 0` to keep both out of it, or `restore-session = false` to remember nothing.

## Folding

`fold` hides the output of the command in view, or the selected lines, behind one line that says how many there are. A click on it brings them
back, and so does `unfold` for all of them. `fold:all` does it to every finished command. `clear_above` removes what is above the selection, or
above the last prompt. Folds survive a restart. Pictures in the text are lost when it is folded, and in tmux panes it does not work.

## Switching tabs in the order you used them

`switch_tab` goes to the tab used last. Hold the modifier to see all tabs live and press again for older ones; letting go chooses. For Ctrl+Tab:

```
keybind = ctrl+tab=switch_tab
keybind = ctrl+shift+tab=switch_tab:back
```

## A window that drops down

`axeterm --drop-down` shows a terminal at an edge of the screen, over everything else, and hides it again; what runs in it goes on. Bind it to
a key in your desktop, in Hyprland for example with `bind = SUPER ALT, grave, exec, axeterm --drop-down`. It uses the layer shell on Wayland if
axeTerm was built with layer-shell-qt, and an ordinary window without a frame elsewhere.

| Option | Default | |
|---|---|---|
| `drop-down-edge` | `top` | `bottom` `left` `right` |
| `drop-down-size` | `45` | Percent of the screen |
| `drop-down-screen` | `mouse` | `primary`, or the name of a screen, such as `DP-1` |
| `drop-down-autohide` | `true` | Hides when you go somewhere else |

## From scripts

`axeterm --action new_tab` runs any action in the window that was used last. `axeterm --toggle` shows or hides it, or starts it:
 `axeterm -e htop` runs a program; add `--hold` to keep the window when it
has ended, or `--title` to name it. With `--tab` it is a tab in the window you used last, and `programs-in-tabs = true` does that for everybody who opens axeTerm
with a program (`-e`), unless it asks for a `--class` of its own. A program in a tab gets the environment of that axeTerm, not of whoever has started it.

"Make axeTerm the default terminal" in the command palette, or in the axeTerm menu on a Mac, opens it wherever your desktop wants a terminal. On Linux that is a line in
`~/.config/xdg-terminals.list`, which desktops with `xdg-terminal-exec` go by; on a Mac, axeTerm then opens programs and `.command` files.

On a Mac, drop a folder on the icon in the Dock, or say `open -a axeterm FOLDER`, and a tab opens there. Programs and scripts run after a question, and so do `ssh://` links; `x-man-page://` links show the manual, and `.cast` files are played.

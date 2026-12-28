<p align="center"><img src="resources/icon.svg" width="112" alt=""></p>

<h1 align="center">axeTerm</h1>

<p align="center">A fast, modern terminal with the glow of a CRT, built for working alongside AI agents.<br>For Linux and macOS.</p>

<p align="center"><img src="docs/screenshot.png" alt="axeTerm with an AI agent at work in one tab and another waiting for an answer" width="900"></p>

axeTerm is a terminal for people who live in one. It keeps track of what runs in every tab, gives you tabs, splits, search and shell
integration that work from the first start, and draws it all with a phosphor glow that you can tune to your taste or switch off.

## Highlights

**It knows what your agents are doing.** Run Claude Code or Codex in a tab, and the tab takes the name of the task and shows whether the
agent is working, waiting for you, or done. One shortcut takes you to the one that needs you. [More](docs/ai.md)

**Ask about what is on the screen.** Explain an error, fix the last command, or describe the command you need. axeTerm uses the AI
program you already have, and a suggestion only runs if you run it.

**Looks you can make your own.** Eleven built-in looks from amber to e-ink, every effect adjustable, and every color exactly the one you
pick. Bring your own themes and shaders, and save the result as a look to share.

**Tabs and splits that stay out of the way.** Put tabs on any edge. Vertical ones fold into a slim rail. Close a tab by mistake, and
reopening it brings back the same running shell.

**A shell that explains itself.** See when each command ran, how long it took and whether it failed. Jump between prompts, copy the
output of the last command, click into the command line to move the cursor.

**Nothing is lost.** Step back in time to see what a pane showed before, leave notes on lines, hide a tab while it keeps working, and move
panes between tabs and windows without stopping what runs in them.

**At home on your servers.** Log in with ssh and prompts, folders and agents over there show up as they do here. New splits open on the
same server, dropped files are uploaded, and a lost connection is one key away. Tmux sessions open as ordinary tabs and panes.
[More](docs/configuration.md#servers)

**Made to be extended.** Write plugins in any language, automate it with a few lines of Python, control panes from scripts, or connect AI apps through the built-in MCP server.
[More](docs/plugins.md)

There are also profiles, a command palette, keyboard selection, triggers, inline images, ligatures, right-to-left text, session restore, and a settings panel with a
search field. All settings live in one text file and apply as you save it.

## Install

There are no packages yet, so axeTerm is built from source. You need CMake, a C++20 compiler, Qt 6.7 or later with Quick and Shader
Tools, and [Zig 0.17](https://ziglang.org/download/).

```sh
git clone https://github.com/masterunix/axeTerm.git && cd axeTerm
scripts/build-core.sh     # the terminal core. Only needed once, takes a few minutes
scripts/update-app.sh     # builds, tests and installs axeTerm for your user
```

On Linux this installs to `~/.local`, on macOS to `~/Applications`. With Homebrew, `brew install cmake zig qtbase qtdeclarative
qtshadertools qtwebengine` brings all of it, web pages in panes included. If you have a certificate from Apple,
`AXETERM_SIGN="Developer ID Application" scripts/update-app.sh` signs the app with it, and macOS remembers what you allowed axeTerm to do
when you update.

## First steps

| | Linux | macOS |
|---|---|---|
| Settings | Ctrl+, | ⌘, |
| Command palette | Ctrl+Shift+P | ⇧⌘P |
| New tab, split right, split down | Ctrl+Shift+T, D, E | ⌘T, ⌘D, ⇧⌘D |
| Ask AI | Ctrl+Shift+Y | ⌘Y |
| Go to the agent that needs you | Ctrl+Shift+J | ⌃⌘J |

Every option and shortcut is in [docs/configuration.md](docs/configuration.md).

## Not supported yet

Windows and Sixel images.

## License

axeTerm is free software under the GPL, version 3 or later. The bundled fonts have their own licenses.

## Inspirations and thanks

axeTerm began as a fork of [cool-retro-term](https://github.com/Swordfish90/cool-retro-term) by Filippo Scognamiglio (GPL-3.0), whose
original sources are still in `app/`. The terminal core, libghostty-vt, and the shell integration come from
[Ghostty](https://github.com/ghostty-org/ghostty) by Mitchell Hashimoto and contributors (MIT; the zsh script is GPL-3.0, from Kitty).
[iTerm2](https://iterm2.com) inspired many of the conveniences.

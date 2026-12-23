<p align="center"><img src="resources/icon.svg" width="112" alt=""></p>

<h1 align="center">axeTerm</h1>

<p align="center">A fast, modern terminal with the glow of a CRT, built for working alongside AI agents.<br>For Linux and macOS.</p>

<p align="center"><img src="docs/screenshot.png" alt="axeTerm with an AI agent at work in one tab and another waiting for an answer" width="900"></p>

axeTerm pairs [Ghostty](https://ghostty.org)'s terminal core with the phosphor looks of
[cool-retro-term](https://github.com/Swordfish90/cool-retro-term). You can have the glow, the scanlines and the afterglow, or turn all of it
off. Either way you get tabs, splits, search and shell integration that work from the first start.

## Highlights

**It knows what your agents are doing.** Run Claude Code or Codex in a tab, and the tab takes the name of the task and shows whether the
agent is working, waiting for you, or done. One shortcut takes you to the one that needs you. [More](docs/ai.md)

**Ask about what is on the screen.** Explain an error, fix the last command, or describe the command you need. axeTerm uses the AI
program you already have, and a suggestion only runs if you run it.

**Looks you can make your own.** Eleven built-in looks from amber to e-ink, every effect adjustable, and every color exactly the one you
pick. Ghostty themes, iTerm2 color schemes and Shadertoy shaders work too.

**Tabs and splits that stay out of the way.** Put tabs on any edge. Vertical ones fold into a slim rail. Close a tab by mistake, and
reopening it brings back the same running shell.

**A shell that explains itself.** See when each command ran, how long it took and whether it failed. Jump between prompts, copy the
output of the last command, click into the command line to move the cursor.

**Made to be extended.** Write plugins in any language, control panes from scripts, or connect AI apps through the built-in MCP server.
[More](docs/plugins.md)

There is also a command palette, keyboard selection, triggers, inline images, ligatures, session restore, and a settings panel with a
search field. All settings live in one text file and apply as you save it.

## Install

There are no packages yet, so axeTerm is built from source. You need CMake, a C++20 compiler, Qt 6.7 or later with Quick, Shader Tools and
Qt 5 Compat, and [Zig 0.17](https://ziglang.org/download/).

```sh
git clone https://github.com/masterunix/axeTerm.git && cd axeTerm
scripts/build-core.sh     # Ghostty's core. Only needed once, takes a few minutes
scripts/update-app.sh     # builds, tests and installs axeTerm for your user
```

On Linux this installs to `~/.local`, on macOS to `~/Applications`. The macOS version is built from the same source but has not been
tested on a Mac yet.

## First steps

| | Linux | macOS |
|---|---|---|
| Settings | Ctrl+, | ⌘, |
| Command palette | Ctrl+Shift+P | ⇧⌘P |
| New tab, split right, split down | Ctrl+Shift+T, D, E | ⌘T, ⌘D, ⇧⌘D |
| Ask AI | Ctrl+Shift+Y | ⌘Y |
| Go to the agent that needs you | Ctrl+Shift+J | ⇧⌘J |

Every option and shortcut is in [docs/configuration.md](docs/configuration.md).

## Not supported yet

Windows, Sixel images, and tmux control mode.

## Credits and license

axeTerm is free software under the GPL, version 3 or later. It began as a fork of cool-retro-term by Filippo Scognamiglio (GPL-3.0), whose
original sources are still in `app/`. The terminal core, libghostty-vt, and the shell integration come from Ghostty by Mitchell
Hashimoto and contributors (MIT; the zsh script is GPL-3.0, from Kitty). The bundled fonts have their own licenses. Many ideas came from
[iTerm2](https://iterm2.com); none of its code is used.

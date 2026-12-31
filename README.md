<p align="center"><img src="resources/icons/256.png" width="128" alt=""></p>

<h1 align="center">axeTerm</h1>

<p align="center"><b>A fast terminal with the glow of an old screen, made for working with AI agents.</b><br>For Linux and macOS.</p>

<p align="center">
  <a href="https://github.com/masterunix/axeTerm/releases/latest"><img src="https://img.shields.io/github/v/release/masterunix/axeTerm?label=release&color=1f9e8f" alt="Latest release"></a>
  <a href="https://github.com/masterunix/axeTerm/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/masterunix/axeTerm/ci.yml?branch=master&label=tests" alt="Tests"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-4c8eda" alt="License: GPL 3.0"></a>
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#what-it-does">What it does</a> ·
  <a href="#first-steps">First steps</a> ·
  <a href="docs/configuration.md">Configuration</a> ·
  <a href="docs/ai.md">Working with AI</a> ·
  <a href="docs/plugins.md">Plugins and scripts</a> ·
  <a href="CHANGELOG.md">What is new</a>
</p>

<p align="center"><img src="docs/images/hero.webp" width="100%" alt="axeTerm with five tabs at the side. In one an AI agent runs tests, in another one waits for an answer; beside them a shell and a graph."></p>

axeTerm is a terminal for people who spend their day in one. Every tab tells you what goes on in it: which agent is working, which one
waits for your answer, which command failed. It brings your windows back after a restart, keeps your programs running through a crash, and
draws everything with a phosphor glow that you can tune to your taste or switch off.

## What it does

### See what your agents are doing

Run Claude Code, Codex or another agent in a tab. The tab takes the name of the task and shows whether the agent is working, waits for you,
is done or has failed, and which step it is at. If one needs you while you are elsewhere, you get a notification, and one shortcut takes you
there. The list of agents covers every tab and window and tells what each of them has changed in its repository.
[More about working with AI](docs/ai.md)

<p align="center"><img src="docs/images/agents.webp" width="100%" alt="The list of agents: one waits for an answer, one is done, two are working, each with its folder, its step and the lines it changed"></p>

### Give it a look of your own

There are eleven looks, from amber to e-ink, and nothing about them is fixed: glow, scan lines, afterglow, the color of every part. Save
what you made under a name, and share it as a small text file. Themes for Ghostty and iTerm2 work, and so do shaders written for Shadertoy.
Prefer it plain? `look = plain` has no effects at all, and draws nothing while nothing happens.

<p align="center"><img src="docs/images/looks.webp" width="100%" alt="Nine of the looks side by side: amber, neon-cyan, plasma, ibm-3278, e-ink, deep-blue, green, midnight and ghost"></p>

### Keep an eye on every tab

Put tabs on any edge of the window. At the side they fold into a slim rail, or stay open and show what each agent is doing. Group them, pin
them, color them, or drag them into another window. Split a tab as often as you like, let a pane float above the others, or look at all tabs
at once. Whatever runs in a pane keeps running wherever you move it, and a tab you have just closed by mistake comes back with everything
still running in it.

<p align="center"><img src="docs/images/overview.webp" width="100%" alt="All tabs at once, each as a small live picture with its name"></p>

### Read your shell at a glance

Every command has a mark beside it, red if it failed. If you like, you also see when it ran and how long it took. Jump from prompt to prompt,
fold long output into one line, copy what the last command printed, or click into the command line to move the cursor. When a long command
ends while you are elsewhere, axeTerm tells you. This works in bash, zsh and fish without any setup.

<p align="center"><img src="docs/images/shell.webp" width="100%" alt="Commands with their times at the right edge, folded output, a failed command with a red mark, and the rest of an earlier command suggested behind the cursor"></p>

### Never lose your place

Quit, or restart the computer: the next start opens your windows as they were, with tabs, splits, folders and text. If axeTerm itself should
crash, the programs in it keep running, and the new window shows them. Updates work the same way: `axeterm --restart` changes to the new
version in the middle of a build. And if something has scrolled away or was painted over, instant replay steps back through what a pane
showed before.

### Ask about what is on the screen

Have an error explained, the last command fixed, or a command written from a description. axeTerm asks the AI program you already use, such as
Claude Code, Codex or a model on your own computer. A suggestion is put at your prompt and never runs by itself. Nothing is sent before you
ask, and passwords and keys are taken out first where they can be recognized.

<p align="center"><img src="docs/images/ai.webp" width="100%" alt="A failed test at the left, and at the right the explanation, with code that can be copied or put at the prompt"></p>

### Feel at home on your servers

`ssh` works as always, and prompts, folders, command times and agents over there show up as if they were here. Nothing stays installed on the
server. One click puts another tab or split on the same machine, files you drop on a pane are uploaded, and when the connection breaks, Enter brings it back.
tmux sessions open as ordinary tabs and panes, on your computer or over there. [More about servers](docs/configuration.md#servers)

### Change anything, and see it at once

Everything is in a settings panel with a search field, and in one text file that applies as soon as you save it. Profiles have another look,
font, shell or folder for some of your work. Rules switch by themselves: red for production, for instance.

<p align="center"><img src="docs/images/settings.webp" width="100%" alt="The settings panel with all looks to choose from, and colors below"></p>

### Make it do more

Write plugins in any language, automate your windows with a few lines of Python, or control panes from shell scripts. AI apps can look into
your terminal through the MCP server that comes along, if you allow it. [More about plugins and scripts](docs/plugins.md)

```python
import axeterm

async def main(app):
    pane = await app.new_tab()
    await pane.send_line("make test")
    done = await pane.wait_for("command_finished")
    await app.say("Tests passed" if done["exit_code"] == 0 else "Tests failed")

axeterm.run(main)
```

### And there is more

- **Find anything:** search in a pane or in every tab of every window, and a command palette for all there is.
- **Type less:** suggestions from your history, completion from what is on the screen, snippets, and a box for writing long commands.
- **Stay safe:** a question before pasting several lines, before commands you name (`rm -rf`, `git push --force`), and before closing what still runs.
- **Passwords** from the keychain of your system, typed where a program asks for one.
- **Triggers** that color, collect or answer lines, tell you about them, or run something.
- **Text as it should be:** ligatures, emoji, right-to-left scripts, images in the text, and Markdown and tables in a view that is easy to read.
- **Notes** on lines, recordings of a session, logs, and an archive of closed panes.
- **A window that drops down** from the edge of the screen, input to many panes at once, web pages beside the terminal, and graphs for processor, memory and network in the status bar.
- **On a Mac** a complete menu bar with the shortcuts you expect there, secure keyboard entry, and services.

## Install

### Arch Linux, Omarchy and relatives

```sh
curl -LO https://github.com/masterunix/axeTerm/releases/latest/download/axeterm-x86_64.pkg.tar.zst
sudo pacman -U axeterm-x86_64.pkg.tar.zst
```

### Fedora 44 or later

```sh
sudo dnf install https://github.com/masterunix/axeTerm/releases/latest/download/axeterm-x86_64.rpm
```

### Debian 13, Ubuntu 26.04 or later

```sh
curl -LO https://github.com/masterunix/axeTerm/releases/latest/download/axeterm-amd64.deb
sudo apt install ./axeterm-amd64.deb
```

### Any other Linux

This one brings everything along and goes into your home folder. It runs on systems from 2022 or later, such as Ubuntu 22.04 and Debian 12.

```sh
curl -L https://github.com/masterunix/axeTerm/releases/latest/download/axeterm-linux-x86_64.tar.xz | tar xJ
axeterm/install.sh
```

`axeterm/install.sh --remove` takes it away again.

### macOS 13 or later

Download [axeterm-macos.dmg](https://github.com/masterunix/axeTerm/releases/latest/download/axeterm-macos.dmg), for Apple silicon and Intel, and
drag axeTerm into your Applications folder. Apple has not checked this app yet, so macOS stops it the first time: open System Settings, Privacy &
Security, and choose *Open Anyway*.

### From source

<details>
<summary>For other processors, or to change something</summary>

You need CMake, a C++20 compiler, Qt 6.8 or later with Quick and Shader Tools, and [Zig 0.17](https://ziglang.org/download/).

| | |
|---|---|
| Arch Linux | `sudo pacman -S --needed base-devel git cmake zig qt6-declarative qt6-shadertools wayland layer-shell-qt` |
| macOS | `brew install cmake zig qtbase qtdeclarative qtshadertools qtwebengine` |

```sh
git clone https://github.com/masterunix/axeTerm.git && cd axeTerm
scripts/build-core.sh     # the terminal core, once. Takes a few minutes
scripts/update-app.sh     # builds, runs all tests, and installs axeTerm for you
```

It goes into `~/.local` on Linux and into `~/Applications` on a Mac. With a certificate from Apple,
`AXETERM_SIGN="Developer ID Application" scripts/update-app.sh` signs it, and macOS remembers what you allowed it to do when you update.

</details>

### Updates

*Check for updates…* in the command palette, or in the axeTerm menu on a Mac, tells you what is new and takes you to the download. If you built
axeTerm yourself, it fetches, builds, tests and installs the new version. Open windows change over with `axeterm --restart`, and what runs in
them goes on.

## First steps

| | Linux | macOS |
|---|---|---|
| Settings | Ctrl+, | ⌘, |
| All commands | Ctrl+Shift+P | ⇧⌘P |
| New tab | Ctrl+Shift+T | ⌘T |
| Split right, split down | Ctrl+Shift+D, Ctrl+Shift+E | ⌘D, ⇧⌘D |
| Go to another pane | Ctrl+Alt+arrows | ⌥⌘arrows |
| Find | Ctrl+Shift+F | ⌘F |
| Ask AI | Ctrl+Shift+Y | ⌘Y |
| All agents, the one that needs you | Ctrl+Shift+L, Ctrl+Shift+J | ⇧⌘Y, ⌃⌘J |
| Next look | Ctrl+Shift+G | ⌃⌘E |

Every shortcut can be changed in the settings. If you prefer a file, this is a good start:

```ini
# ~/.config/axeterm/config
look = amber
tab-position = left
tab-expand = always
status-bar = true
command-times = true
suggest-commands = true
ask-before = rm -\w*r\w*f
rule = host:prod* tab-color=#ff0000 badge=PRODUCTION
keybind = ctrl+shift+s=split_right
```

[Configuration](docs/configuration.md) has every option and every shortcut, [Working with AI](docs/ai.md) is about agents and questions, and
[Plugins and scripts](docs/plugins.md) about extending it.

## Privacy

axeTerm collects nothing and sends nothing by itself. It goes online when you check for updates, or once a day if you switch that on. Questions
to an AI go to the program you chose, through your own account. What it keeps to bring your windows back stays on your computer, in files only
you can read, and can be switched off.

## License

axeTerm is free software under the [GNU General Public License, version 3](LICENSE) or later. The fonts that come along
have [licenses of their own](resources/fonts/README.md).

## Thanks

axeTerm began as a fork of [cool-retro-term](https://github.com/Swordfish90/cool-retro-term) by Filippo Scognamiglio (GPL-3.0). Many of its looks, and the
way they glow, come from there. The terminal core, libghostty-vt, and the shell integration come from [Ghostty](https://github.com/ghostty-org/ghostty)
by Mitchell Hashimoto and contributors (MIT; the script for zsh is GPL-3.0, from Kitty). [iTerm2](https://iterm2.com) inspired many of the
conveniences.

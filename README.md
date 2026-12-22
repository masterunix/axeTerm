<img src="resources/icon.svg" width="96" align="left" alt="">

# itCRT

A modern terminal for Linux and macOS with a phosphor glow: the practical looks of
[cool-retro-term](https://github.com/Swordfish90/cool-retro-term), the terminal core of
[Ghostty](https://github.com/ghostty-org/ghostty), and the conveniences of [iTerm2](https://iterm2.com).
Flat and sharp. No bezel, no curvature.

- **Looks:** cool-retro-term's IBM 3278 Reborn, Neon Cyan, Ghost Terminal, Plasma, Boring, E-Ink, Amber, Green and Deep Blue
  with the same glow, afterglow, noise and falling line, checked against the original pixel by pixel.
- **Make your own:** pick any color, tune every effect, save it as a look, or import a cool-retro-term profile.
- **Tabs on any edge.** Vertical tabs are a slim rail that opens on hover without reflowing your text. Drag to reorder,
  double-click to rename; tabs show running commands, failures and new output.
- **Split panes** with zoom, directional focus and typing into all of them at once.
- **Shift+Enter works**, along with every other key combination, through the Kitty keyboard protocol.
- **Shell integration** for zsh, bash and fish with nothing to set up: jump between prompts, copy the last command's output,
  see which commands failed, get told when long ones finish.
- **Command palette, search, links, inline images** (Kitty and iTerm2 protocols), ligatures, emoji.
- **One text file for settings**, applied as you save it, or a settings panel that edits that file and keeps your comments.
  Reads Ghostty themes and `.itermcolors` files.

## Build

Needs CMake, a C++20 compiler, Qt 6.7 or later (Quick, Shader Tools, Qt 5 Compat) and [Zig 0.17](https://ziglang.org/download/).

```sh
scripts/build-core.sh                 # Ghostty's core, once; takes several minutes
cmake -S . -B out && cmake --build out --parallel
ctest --test-dir out                  # optional
cmake --install out --prefix ~/.local # Linux; on macOS open out/itcrt.app
```

`scripts/update-app.sh` does all of it and installs the result only if the tests pass.

See [docs/configuration.md](docs/configuration.md) for every option and shortcut.

## Not there yet

Sixel images, tmux control mode, triggers, and Windows. The macOS build has not been tried on a Mac yet.

## License and credits

GPL-3.0-or-later. Built on cool-retro-term by Filippo Scognamiglio (GPL-3.0; its original sources are still in `app/`),
libghostty-vt and shell integration from Ghostty by Mitchell Hashimoto and contributors (MIT; the zsh script is GPL-3.0,
from Kitty), and the bundled fonts under their own licenses. iTerm2 inspired features; none of its code is used.

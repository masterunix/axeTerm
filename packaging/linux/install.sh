#!/bin/sh
# install.sh: puts this axeTerm into ~/.local, for you alone. install.sh --remove takes it away again; your settings stay.
set -eu
here=$(cd "$(dirname "$0")" && pwd); to="$HOME/.local/opt/axeterm"; bin="$HOME/.local/bin"; share="$HOME/.local/share"
if [ "${1:-}" = --remove ]; then
    for t in axeterm axectl axeterm-mcp; do [ "$(readlink "$bin/$t" 2>/dev/null)" = "$to/bin/$t" ] && rm "$bin/$t"; done
    rm -rf "$to" "$share/applications/axeterm.desktop" "$share/icons/hicolor/256x256/apps/axeterm.png"
    echo "axeTerm is gone. Its settings are still in ~/.config/axeterm."; exit
fi
mkdir -p "$HOME/.local/opt" "$bin" "$share/applications" "$share/icons/hicolor/256x256/apps"
rm -rf "$to.new"; cp -r "$here" "$to.new"; rm -rf "$to.old"; [ ! -e "$to" ] || mv "$to" "$to.old"; mv "$to.new" "$to"; rm -rf "$to.old" # one that runs goes on
for t in axeterm axectl axeterm-mcp; do ln -sf "$to/bin/$t" "$bin/$t"; done
sed "s|^Exec=axeterm|Exec=$bin/axeterm|" "$to/share/applications/axeterm.desktop" > "$share/applications/axeterm.desktop"
cp "$to/share/icons/hicolor/256x256/apps/axeterm.png" "$share/icons/hicolor/256x256/apps/"
echo "Installed. Start it from your launcher, or with: axeterm"
case ":$PATH:" in *":$bin:"*) ;; *) echo "($bin is not on your PATH yet)";; esac

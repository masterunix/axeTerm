#!/usr/bin/env bash
# Build, test, and only if everything passes, install axeTerm for this user.
# Running windows keep the old version until they are restarted: axeterm --restart
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
build=${AXETERM_BUILD:-$root/../build}
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release >/dev/null
# Without a number make starts every compiler at once, and the computer has no room left for anything else.
nice cmake --build "$build" --parallel "$(getconf _NPROCESSORS_ONLN)"
ctest --test-dir "$build" --output-on-failure --parallel 6
stage=$(mktemp -d "$build/stage.XXXXXX") # on the disk: /tmp may be small
trap 'rm -rf "$stage"' EXIT
if [ "$(uname)" = Darwin ]; then
    cmake --install "$build" --prefix "$stage" >/dev/null
    # Without a signature on all of it macOS forgets what the app was allowed to do. "-" is one without a name. With that of a certificate, as in
    # AXETERM_SIGN="Developer ID Application", it remembers after an update as well.
    for part in Contents/MacOS/axectl Contents/MacOS/axeterm-mcp .; do
        codesign --force --sign "${AXETERM_SIGN:--}" "$stage/axeterm.app/$part" || {
            echo "Not installed: could not sign it as ${AXETERM_SIGN:--}. Over ssh the keys are out of reach, a terminal on the Mac itself can use them." >&2
            exit 1
        }
    done
    codesign --verify --strict "$stage/axeterm.app"
    mkdir -p "$HOME/Applications"
    # The one that runs keeps its files, wherever they are moved to.
    if [ -e "$HOME/Applications/axeterm.app" ]; then mv "$HOME/Applications/axeterm.app" "$stage/before.app"; fi
    mv "$stage/axeterm.app" "$HOME/Applications/axeterm.app"
    echo "Installed ~/Applications/axeterm.app"
    exit
fi
DESTDIR=$stage cmake --install "$build" --prefix "$HOME/.local" >/dev/null
apps=$HOME/.local/share/applications
# Launchers do not always have ~/.local/bin on their PATH.
sed -i "s|^Exec=axeterm|Exec=$HOME/.local/bin/axeterm|" "$stage$apps/axeterm.desktop"
mkdir -p "$HOME/.local/bin"
# Renaming into place is safe while the old binary is running.
cp "$stage$HOME/.local/bin/axeterm" "$HOME/.local/bin/.axeterm.new"
mv -f "$HOME/.local/bin/.axeterm.new" "$HOME/.local/bin/axeterm"
for tool in axectl axeterm-mcp; do
    cp "$stage$HOME/.local/bin/$tool" "$HOME/.local/bin/.$tool.new"
    mv -f "$HOME/.local/bin/.$tool.new" "$HOME/.local/bin/$tool"
done
cp -r "$stage$HOME/.local/share/." "$HOME/.local/share/"
# Until December 2026 this was called itCRT.
rm -f "$HOME/.local/bin/itcrt" "$apps/itcrt.desktop" "$HOME/.local/share/icons/hicolor/256x256/apps/itcrt.png"
command -v update-desktop-database >/dev/null && update-desktop-database "$apps" || true
echo "Installed $("$HOME/.local/bin/axeterm" --version)"
echo "Open windows keep the old version. \"axeterm --restart\" changes them over; what runs in them goes on."

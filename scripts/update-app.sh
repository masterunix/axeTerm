#!/usr/bin/env bash
# Build, test, and only if everything passes, install itCRT for this user.
# Running windows keep the old version until they are closed.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
build=${ITCRT_BUILD:-$root/../build}
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$build" --parallel
ctest --test-dir "$build" --output-on-failure --parallel 2
if [ "$(uname)" = Darwin ]; then
    cmake --install "$build" --prefix "$HOME/Applications"
    echo "Installed ~/Applications/itcrt.app"
    exit
fi
stage=$(mktemp -d)
DESTDIR=$stage cmake --install "$build" --prefix "$HOME/.local" >/dev/null
apps=$HOME/.local/share/applications
# Launchers do not always have ~/.local/bin on their PATH.
sed -i "s|^Exec=itcrt|Exec=$HOME/.local/bin/itcrt|" "$stage$apps/itcrt.desktop"
mkdir -p "$HOME/.local/bin"
# Renaming into place is safe while the old binary is running.
cp "$stage$HOME/.local/bin/itcrt" "$HOME/.local/bin/.itcrt.new"
mv -f "$HOME/.local/bin/.itcrt.new" "$HOME/.local/bin/itcrt"
cp -r "$stage$HOME/.local/share/." "$HOME/.local/share/"
command -v update-desktop-database >/dev/null && update-desktop-database "$apps" || true
echo "Installed $("$HOME/.local/bin/itcrt" --version)"

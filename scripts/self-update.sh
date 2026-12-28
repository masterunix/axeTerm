#!/usr/bin/env bash
# self-update.sh [build folder]: what "Check for updates…" runs in a tab. Brings the newest axeTerm into the folder that this one was built from, then
# builds, tests and installs it. The version you have stays until all of that has worked.
set -euo pipefail
cd "$(dirname "$0")/.."
say() { printf '\n\033[1m%s\033[0m\n' "$*"; }
stop() { printf '\n%s\nThe version you have stays.\n' "$*" >&2; exit 1; }
command -v git >/dev/null && command -v cmake >/dev/null || stop "This needs git and CMake."
[ -z "$(git status --porcelain --untracked-files=no)" ] || stop "There are changes in $PWD that are not committed, and the new version would be on top of them."
before=$(git rev-parse HEAD)
say "Fetching the newest version"
git fetch --quiet origin master || stop "It could not be fetched."
git merge-base --is-ancestor HEAD FETCH_HEAD || stop "$PWD has commits of its own that are not on GitHub."
git merge --quiet --ff-only FETCH_HEAD || stop "It could not be put into $PWD."
git --no-pager log --no-decorate --format='  %s' "$before..HEAD"
core=$(sed -n 's/^rev=//p' scripts/build-core.sh)
if [ "$(cat deps/ghostty-vt/revision 2>/dev/null || git -C deps/ghostty rev-parse HEAD 2>/dev/null)" != "$core" ] && [ ! -d ../deps/ghostty-vt ]; then
    command -v zig >/dev/null || stop "The terminal core has changed as well, and that needs Zig: https://ziglang.org/download/"
    say "Building the terminal core, which takes a few minutes"
    scripts/build-core.sh || stop "The terminal core could not be built."
fi
say "Building, testing and installing"
AXETERM_BUILD=${1:-$PWD/../build} scripts/update-app.sh || stop "Something in the new version does not work here."
say "Done. Press Enter to change over to it now, what runs in your tabs goes on. Or close this tab, and do it another time."
read -r _ || exit 0
if [ "$(uname)" = Darwin ]; then exec "$HOME/Applications/axeterm.app/Contents/MacOS/axeterm" --restart; else exec "$HOME/.local/bin/axeterm" --restart; fi

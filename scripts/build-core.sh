#!/usr/bin/env bash
# Builds Ghostty's terminal core (libghostty-vt) at the revision axeTerm is
# tested with, into deps/ghostty-vt or the folder in AXETERM_CORE. Needs git and Zig 0.17.
set -euo pipefail
rev=29aa6810edae6940382e7377da66bfebcb913715
root=$(cd "$(dirname "$0")/.." && pwd)
src=${GHOSTTY_SOURCE:-$root/deps/ghostty}
to=${AXETERM_CORE:-$root/deps/ghostty-vt}
zig version >/dev/null 2>&1 || { echo "Zig 0.17 is required: https://ziglang.org/download/" >&2; exit 1; }
if [ ! -d "$src" ]; then git init -q "$src"; fi
if [ -z "${GHOSTTY_SOURCE:-}" ] && [ "$(git -C "$src" rev-parse -q --verify HEAD || true)" != "$rev" ]; then # it may be an earlier one
    git -C "$src" fetch -q --depth 1 https://github.com/ghostty-org/ghostty.git "$rev"
    git -C "$src" checkout -q FETCH_HEAD
fi
cd "$src"
# AXETERM_CPU=baseline makes a library for any machine, not just this one.
zig build ${AXETERM_CPU:+-Dcpu=$AXETERM_CPU} -Demit-lib-vt -Doptimize=ReleaseFast --prefix "$to" "$@"
echo "$rev" > "$to/revision"
echo "Installed in $to"

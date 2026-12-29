#!/bin/bash
# works.sh FOLDER: starts the axeTerm in that folder with a home of its own. Does a shell run in it, do its panels open, does it complain about anything?
# On a computer with a screen it shows a window for some seconds.
set -euo pipefail
dir=$1; home=$(mktemp -d /tmp/axe.XXXXXX); mkdir -p -m 700 "$home/run" "$home/.config/axeterm" "$home/Library/Application Support"; log=$home/log; a= # a short one: addresses may not be long
trap '[ -z "$a" ] || kill $a 2>/dev/null; rm -rf "$home" 2>/dev/null || true' EXIT
printf 'api = true\nconfirm-close = false\nrestore-session = false\n' > "$home/.config/axeterm/config"
clean=(env -i HOME="$home" CFFIXED_USER_HOME="$home" XDG_RUNTIME_DIR="$home/run" PATH=/usr/bin:/bin:/usr/sbin:/sbin LANG=C.UTF-8 SHELL=/bin/bash TMPDIR="${TMPDIR:-/tmp}")
[ "$(uname)" = Darwin ] || clean+=(QT_QPA_PLATFORM=offscreen QSG_RHI_BACKEND=null)
echo "version: $("${clean[@]}" "$dir/axeterm" --version)"
"${clean[@]}" "$dir/axeterm" > "$log" 2>&1 & a=$!
ctl() { "${clean[@]}" "$dir/axectl" "$@"; }
fail() { echo "$1" >&2; cat "$log" >&2; exit 1; }
id=
for _ in $(seq 120); do id=$(ctl list 2>/dev/null | sed -nE 's/.*"pane":"([^"]+)".*/\1/p' | head -1 || true); [ -z "$id" ] || break; kill -0 $a 2>/dev/null || fail "it ended"; sleep .25; done
[ -n "$id" ] || fail "no pane after 30 seconds"
sleep 1
for what in settings settings command_palette command_palette split_right tab_overview tab_overview play_recording; do ctl action $what > /dev/null || fail "$what does not work"; sleep .3; done
ctl send $'echo it-works-$((40+2))\r' "$id" > /dev/null
for _ in $(seq 60); do ctl text "$id" | grep -q it-works-42 && break; sleep .25; done
ctl text "$id" | grep -q it-works-42 || fail "no shell answered"
kill -0 $a || fail "it ended"
bad=$(grep -iE "error|is not installed|cannot|failed|unable|could not" "$log" | grep -viE "dbus|portal|QFSFileEngine|propagat" | sort -u || true)
[ -z "$bad" ] || fail "it complains"
echo "a shell runs in it, and it has nothing to complain about"

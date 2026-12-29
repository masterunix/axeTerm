#!/bin/bash
# works.sh FOLDER: starts the axeTerm in that folder with a home of its own. Does a shell run in it, do its panels open, does it complain about anything,
# and does what runs in it go on when it is killed? On a computer with a screen it shows a window for some seconds.
set -euo pipefail
dir=$1; home=$(mktemp -d /tmp/axe.XXXXXX); mkdir -p -m 700 "$home/run" "$home/.config/axeterm" "$home/Library/Application Support"; log=$home/log; a= pid= # a short one: addresses may not be long
trap 'set +e; ctl action quit >/dev/null 2>&1; sleep 1; for p in $a $pid; do kill $p 2>/dev/null; done; rm -rf "$home" 2>/dev/null || true' EXIT # a goodbye also ends what keeps the programs
printf 'api = true\nconfirm-close = false\n' > "$home/.config/axeterm/config"
clean=(env -i HOME="$home" CFFIXED_USER_HOME="$home" XDG_RUNTIME_DIR="$home/run" PATH=/usr/bin:/bin:/usr/sbin:/sbin LANG=C.UTF-8 SHELL=/bin/bash TMPDIR="${TMPDIR:-/tmp}")
[ "$(uname)" = Darwin ] || clean+=(QT_QPA_PLATFORM=offscreen QSG_RHI_BACKEND=null)
ctl() { "${clean[@]}" "$dir/axectl" "$@"; }
fail() { echo "$1" >&2; cat "$log" >&2; exit 1; }
start() { "${clean[@]}" "$dir/axeterm" >> "$log" 2>&1 & a=$!; }
pane() { for _ in $(seq 120); do id=$(ctl list 2>/dev/null | sed -nE 's/.*"pane":"([^"]+)".*/\1/p' | head -1 || true); [ -z "$id" ] || return 0; kill -0 $a 2>/dev/null || fail "it ended"; sleep .25; done; fail "no pane after 30 seconds"; }
shows() { for _ in $(seq 60); do ctl text "$id" 2>/dev/null | grep -qE "$1" && return 0; sleep .25; done; ctl text "$id" >&2; fail "$2"; }
echo "version: $("${clean[@]}" "$dir/axeterm" --version)"
start; pane; first=$id; sleep 1
for what in settings settings command_palette command_palette split_right tab_overview tab_overview play_recording; do ctl action $what > /dev/null || fail "$what does not work"; sleep .3; done
ctl send $'echo it-works-$((40+2))\r' "$id" > /dev/null; shows it-works-42 "no shell answered"
ctl send $'sleep 987 & echo pid-$(jobs -p)-\r' "$id" > /dev/null; shows 'pid-[0-9]+-' "nothing runs in the background"
pid=$(ctl text "$id" | grep -oE 'pid-[0-9]+-' | tail -1 | tr -dc 0-9); sleep 3 # by then what is on the screen is on the disk
kill -0 $a || fail "it ended"
bad=$(grep -iE "error|is not installed|cannot|failed|unable|could not" "$log" | grep -viE "dbus|portal|QFSFileEngine|propagat" | sort -u || true)
[ -z "$bad" ] || fail "it complains"
echo "a shell runs in it, and it has nothing to complain about"
kill -9 $a; wait $a 2>/dev/null || true; sleep 1
kill -0 "$pid" 2>/dev/null || fail "what ran in it ended with it"
start; pane; id=$first; shows it-works-42 "the text did not come back"
ctl send $'jobs; echo still-$((40+3))\r' "$id" > /dev/null; shows still-43 "the shell did not go on"; shows 'sleep 987' "it is another shell"
echo "killed, it came back with the same shell"

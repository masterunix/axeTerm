#!/bin/sh
# part.sh <test program> <n> <of>: every <of>th test function, so that the parts can run side by side.
# Asked for its functions, a test program ends without tidying up.
room=$(mktemp -d) || exit 1
all=$(TMPDIR=$room "$1" -functions 2>/dev/null | sed 's/()//' | awk -v n="$2" -v of="$3" 'NR % of == n')
rm -rf "$room"
[ -n "$all" ] || { echo "no tests found in $1"; exit 1; }
exec "$1" $all

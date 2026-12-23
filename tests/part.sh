#!/bin/sh
# part.sh <test program> <n> <of>: every <of>th test function, so that the parts can run side by side.
all=$("$1" -functions 2>/dev/null | sed 's/()//' | awk -v n="$2" -v of="$3" 'NR % of == n')
[ -n "$all" ] || { echo "no tests found in $1"; exit 1; }
exec "$1" $all

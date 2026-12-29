#!/bin/bash
# try.sh [DMG]: does the app in it work, for both kinds of Macs, without anything else installed? Shows a window for some seconds.
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d); trap 'hdiutil detach -quiet "$tmp/disk" || true; rm -rf "$tmp"' EXIT
hdiutil attach -quiet -nobrowse -readonly -mountpoint "$tmp/disk" "${1:-dist/axeterm-macos.dmg}"
ditto "$tmp/disk/axeterm.app" "$tmp/axeterm.app"; app=$tmp/axeterm.app
codesign --verify --deep --strict "$app"
find "$app/Contents" -type f \( -name "*.dylib" -o -path "*/MacOS/*" -o -path "*/Versions/A/Qt*" \) | while read -r f; do
    kinds=$(lipo -archs "$f" 2>/dev/null) || continue
    [[ $kinds == *x86_64* && $kinds == *arm64* ]] || { echo "${f#"$app/"} is only for $kinds" >&2; exit 1; }
done
for f in axeterm axectl axeterm-mcp; do if grep -aoE "/(home|Users)/[a-z]+/[ -~]{0,60}" "$app/Contents/MacOS/$f" | grep -v "^/home/linuxbrew/" | sort -u; then echo "$f tells where it was built" >&2; exit 1; fi; done
bash packaging/works.sh "$app/Contents/MacOS"
if [ -n "${CI:-}" ]; then # the way the Finder opens it, with a folder. Only where nobody sits in front of it: it uses the real home
    mkdir -p "$HOME/.config/axeterm" "$tmp/a folder"; echo "api = true" > "$HOME/.config/axeterm/config"
    open -a "$app" "$tmp/a folder"
    ctl=$app/Contents/MacOS/axectl
    for _ in $(seq 80); do "$ctl" list 2>/dev/null | grep -q "/a folder" && break; sleep .5; done
    "$ctl" list | tee /dev/stderr | grep -q "/a folder" || { echo "\"open -a\" does not bring it to the folder" >&2; exit 1; }
    [ "$("$ctl" list | grep -o '"pane":' | wc -l)" -eq 1 ] || { echo "there is an empty tab beside it" >&2; exit 1; }
    echo "\"open -a\" opens a folder"
    "$ctl" action close_window > /dev/null; for _ in $(seq 40); do "$ctl" list 2>/dev/null | grep -q '"pane":' || break; sleep .5; done; sleep 1
    pgrep -x axeterm > /dev/null || { echo "it does not stay in the Dock without a window" >&2; exit 1; }
    open -a "$app" # says the same to one that runs as a click on its icon
    for _ in $(seq 40); do "$ctl" list 2>/dev/null | grep -q '"pane":' && break; sleep .5; done
    "$ctl" list | grep -q '"pane":' || { echo "a click on the icon does not open a window" >&2; exit 1; }
    pkill -x axeterm; echo "it stays in the Dock, and a click there opens a window"
fi

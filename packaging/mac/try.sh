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

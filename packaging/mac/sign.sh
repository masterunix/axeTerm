#!/bin/bash
# sign.sh [APP or DMG]: signs axeTerm for the Mac and packs it into dist/axeterm-macos.dmg. Without an argument it takes the one of the latest release.
#   AXETERM_SIGN="Developer ID Application" signs it with that certificate, so that macOS opens it without a warning. Otherwise nobody's name is on it.
#   AXETERM_NOTARY=axeterm has Apple check it, which macOS wants for what is downloaded. The name is that of a login kept in the keychain. Once, before the first time:
#       xcrun notarytool store-credentials axeterm --apple-id YOU@EXAMPLE.ORG --team-id YOUR-TEAM
#   Keys are only within reach in a terminal on the Mac itself, not over ssh.
set -euo pipefail
cd "$(dirname "$0")/../.."
who=${AXETERM_SIGN:--}; from=${1:-}; mkdir -p dist; tmp=$(mktemp -d); at=
trap '[ -z "$at" ] || hdiutil detach -quiet "$at" || true; rm -rf "$tmp"' EXIT
if [ -z "$from" ]; then from=$tmp/latest.dmg; curl -fL# -o "$from" https://github.com/masterunix/axeTerm/releases/latest/download/axeterm-macos.dmg; fi
case $from in *.dmg) at=$tmp/disk; hdiutil attach -quiet -nobrowse -readonly -mountpoint "$at" "$from"; from=$at/axeterm.app;; esac
mkdir "$tmp/dmg"; ditto "$from" "$tmp/dmg/axeterm.app"; app=$tmp/dmg/axeterm.app
how=(--force --sign "$who"); [ "$who" = - ] || how+=(--timestamp --options runtime)
# From the inside out, or what is outside vouches for something that changes
find "$app/Contents" -type f \( -name "*.dylib" -o -name "*.so" \) -print0 | xargs -0 codesign "${how[@]}" 2>&1 | grep -v "replacing existing" || true
for f in "$app"/Contents/Frameworks/*.framework; do codesign "${how[@]}" "$f" 2>&1 | grep -v "replacing existing" || true; done
for f in "$app/Contents/MacOS/axectl" "$app/Contents/MacOS/axeterm-mcp"; do codesign "${how[@]}" "$f"; done
rights=(); [ "$who" = - ] || rights=(--entitlements packaging/mac/entitlements.plist)
codesign "${how[@]}" ${rights[@]+"${rights[@]}"} "$app"
codesign --verify --deep --strict "$app"
notarize() { xcrun notarytool submit "$1" --keychain-profile "$AXETERM_NOTARY" --wait; }
if [ -n "${AXETERM_NOTARY:-}" ]; then ditto -c -k --keepParent "$app" "$tmp/app.zip"; notarize "$tmp/app.zip"; xcrun stapler staple "$app"; fi
ln -s /Applications "$tmp/dmg/Applications"; rm -f dist/axeterm-macos.dmg
for i in 1 2 3 4 5; do hdiutil create -quiet -volname axeTerm -srcfolder "$tmp/dmg" -format ULFO -ov dist/axeterm-macos.dmg && break; [ $i -lt 5 ] || exit 1; sleep 5; done # it is busy at times
if [ "$who" != - ]; then codesign --sign "$who" --timestamp dist/axeterm-macos.dmg; fi
if [ -n "${AXETERM_NOTARY:-}" ]; then notarize dist/axeterm-macos.dmg; xcrun stapler staple dist/axeterm-macos.dmg; spctl --assess --type open --context context:primary-signature -v dist/axeterm-macos.dmg; fi
echo "Made $PWD/dist/axeterm-macos.dmg ($(du -h dist/axeterm-macos.dmg | cut -f1 | tr -d ' '))"

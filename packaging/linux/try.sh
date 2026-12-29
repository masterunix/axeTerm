#!/bin/bash
# try.sh FILE: installs that package in a clean container, the way somebody would, and sees whether it works:
#   docker run --rm -v "$PWD:/src:ro" -v "$PWD/dist:/out:ro" debian:trixie bash /src/packaging/linux/try.sh axeterm-amd64.deb
set -euo pipefail
p=/out/$(basename "$1"); export DEBIAN_FRONTEND=noninteractive HOME=/root; bin=/usr/bin
fetch() { for _ in 1 2 3; do "$@" > /tmp/fetched 2>&1 && return; sleep 5; done; tail -20 /tmp/fetched >&2; return 1; }
case $p in
*.pkg.tar.zst) fetch pacman -Syu --noconfirm; fetch pacman -U --noconfirm "$p";;
*.deb) fetch apt-get update -q; fetch apt-get install -q -y --no-install-recommends "$p";;
*.rpm) fetch dnf install -q -y "$p";;
*.tar.xz) # what any desktop has
    if command -v apt-get >/dev/null; then fetch apt-get update -q; fetch apt-get install -q -y --no-install-recommends xz-utils libgl1 libegl1 libfontconfig1 libglib2.0-0 || fetch apt-get install -q -y --no-install-recommends xz-utils libgl1 libegl1 libfontconfig1 libglib2.0-0t64
    elif command -v dnf >/dev/null; then fetch dnf install -q -y xz tar mesa-libGL mesa-libEGL fontconfig glib2
    elif command -v pacman >/dev/null; then fetch pacman -Syu --noconfirm libglvnd fontconfig glib2; fi
    mkdir /tmp/x; tar xf "$p" -C /tmp/x; bash /tmp/x/*/install.sh; bin=/root/.local/bin;;
esac
. /etc/os-release; echo "$(basename "$p") on ${PRETTY_NAME:-$ID}"
for f in axeterm axectl axeterm-mcp; do missing=$(ldd "$(readlink -f "$bin/$f")" | grep "not found" || true); [ -z "$missing" ] || { echo "$f misses $missing" >&2; exit 1; }; done
for f in axeterm axectl axeterm-mcp; do if grep -aoE "/(home|Users)/[a-z]+/[ -~]{0,60}" "$(readlink -f "$bin/$f")" | grep -v "^/home/linuxbrew/" | sort -u; then echo "$f tells where it was built" >&2; exit 1; fi; done
for s in 16 24 32 48 64 96 128 256 512; do [ -s "${bin%/bin}/share/icons/hicolor/${s}x$s/apps/axeterm.png" ] || { echo "no icon of $s pixels" >&2; exit 1; }; done
bash /src/packaging/works.sh "$bin"

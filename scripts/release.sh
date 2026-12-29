#!/usr/bin/env bash
# release.sh 0.2.0: makes a release of what is on master. Write what is new into CHANGELOG.md first, under "## 0.2.0": those lines are
# what "Check for updates" shows. GitHub then builds and tries all packages and puts them into a draft. Look at it, and publish it with
#   gh release edit v0.2.0 --draft=false
set -euo pipefail
cd "$(dirname "$0")/.."
version=${1:-}
no() { echo "$1" >&2; exit 1; }
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || no "Which version? Three numbers, such as 0.2.0"
[ "$(git symbolic-ref -q --short HEAD)" = master ] || no "Releases are made from master."
[ -z "$(git status --porcelain --untracked-files=no)" ] || no "Commit your changes first."
git fetch -q origin master
[ "$(git rev-parse HEAD)" = "$(git rev-parse FETCH_HEAD)" ] || no "This is not what is on GitHub. Push or pull first."
[ -z "$(git ls-remote origin "refs/tags/v$version")" ] || no "v$version exists already."
grep -q "^## $version\$" CHANGELOG.md || no "CHANGELOG.md has no \"## $version\" yet."
put() { sed "$1" "$2" > "$2.new" && cat "$2.new" > "$2" && rm "$2.new"; }
put "s/^project(axeTerm VERSION [0-9.]*/project(axeTerm VERSION $version/" CMakeLists.txt
put "s/^pkgver=.*/pkgver=$version/" packaging/arch/PKGBUILD
put "s|<release version=[^>]*>|<release version=\"$version\" date=\"$(date -u +%F)\"/>|" resources/io.github.masterunix.axeterm.metainfo.xml
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then git commit -qam "Release $version"; fi
git tag -a "v$version" -m "axeTerm $version"
git push -q origin master "v$version"
echo "v$version is on its way: https://github.com/masterunix/axeTerm/actions/workflows/release.yml"

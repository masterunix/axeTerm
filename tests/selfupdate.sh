#!/bin/sh
# selfupdate.sh: the script behind "Check for updates…", with a GitHub of its own in a folder. What it builds only writes down that it was asked.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd); d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
export HOME="$d" GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_AUTHOR_NAME=a GIT_AUTHOR_EMAIL=a@example.org GIT_COMMITTER_NAME=a GIT_COMMITTER_EMAIL=a@example.org
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE 2>/dev/null || true
git init -q "$d/hub"; cd "$d/hub"; git checkout -q -b master; mkdir scripts; cp "$here/scripts/self-update.sh" scripts/
printf '#!/bin/sh\necho "app $AXETERM_BUILD" >> "$HOME/log"; [ ! -e "$HOME/broken" ]\n' > scripts/update-app.sh
printf '#!/bin/sh\nrev=one\necho core >> "$HOME/log"; mkdir -p deps/ghostty-vt; sed -n s/^rev=//p "$0" > deps/ghostty-vt/revision\n' > scripts/build-core.sh
chmod +x scripts/*; echo /deps > .gitignore; git add -A; git commit -q -m First; git clone -q "$d/hub" "$d/mine"
more() { (cd "$d/hub"; echo "$1" >> file; git add -A; git commit -q -m "$1"); }
run() { : > "$d/log"; bash "$d/mine/scripts/self-update.sh" "$d/out" < /dev/null > "$d/said" 2>&1; }
want() { [ "$(cat "$d/log")" = "$1" ] || { echo "$2: it did \"$(cat "$d/log")\", not \"$1\""; cat "$d/said"; exit 1; }; }
has() { grep -q "$1" "$d/said" || { echo "it does not say \"$1\":"; cat "$d/said"; exit 1; }; }
both=$(printf 'core\napp %s/out' "$d")
more "Second thing"; run || { cat "$d/said"; exit 1; }; want "$both" "the first time"; has "Second thing"; has "Press Enter"; [ -e "$d/mine/file" ]
more "Third thing"; run; want "app $d/out" "the core is the same"; has "Third thing"
sed 's/^rev=one/rev=two/' "$d/hub/scripts/build-core.sh" > "$d/x"; cat "$d/x" > "$d/hub/scripts/build-core.sh"; more "Another core"; run; want "$both" "another core"
touch "$d/broken"; more "A bad one"; if run; then echo "a version that does not work was taken for good"; exit 1; fi; has "does not work here"; has "The version you have stays"; rm "$d/broken"
echo mine >> "$d/mine/file"; more "Fifth"; if run; then echo "it went over changes"; exit 1; fi; want "" "with changes"; has "not committed"; grep -q mine "$d/mine/file"
(cd "$d/mine"; git commit -q -a -m "My own"); if run; then echo "it went over commits"; exit 1; fi; want "" "with commits"; has "commits of its own"
mv "$d/hub" "$d/elsewhere"; (cd "$d/mine"; git reset -q --hard HEAD~1); if run; then echo "there was nothing to fetch"; exit 1; fi; want "" "without GitHub"; has "could not be fetched"
echo "all of it"

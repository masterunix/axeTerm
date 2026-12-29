#!/bin/bash
# build.sh: makes dist/axeterm-macos.dmg, an app with everything it needs inside, for Apple silicon and Intel, from macOS 13 on.
# Needs Xcode, Zig 0.17, and the Qt of qt.io with Shader Tools in QTDIR; that of Homebrew only fits the Mac it is on.
# GitHub does this for every release. It has no certificate on it then: that is what sign.sh is for.
set -euo pipefail
cd "$(dirname "$0")/../.."
qt=${QTDIR:-${QT_ROOT_DIR:-}}; [ -x "$qt/bin/macdeployqt" ] || { echo "QTDIR has to name the Qt of qt.io, such as ~/Qt/6.10.1/macos" >&2; exit 1; }
least=13.0
for cpu in aarch64 x86_64; do # the terminal core, once for each kind of Mac
    [ -f "deps/mac-$cpu/lib/libghostty-vt.a" ] || AXETERM_CPU=baseline AXETERM_CORE="$PWD/deps/mac-$cpu" scripts/build-core.sh "-Dtarget=$cpu-macos.$least"
done
rm -rf deps/mac; cp -R deps/mac-aarch64 deps/mac
lipo -create deps/mac-aarch64/lib/libghostty-vt.a deps/mac-x86_64/lib/libghostty-vt.a -output deps/mac/lib/libghostty-vt.a
cmake -S . -B out/mac -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qt" -DGHOSTTY_VT_PREFIX="$PWD/deps/mac" -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=$least -DAXETERM_RELEASE=ON -DAXETERM_TESTS=OFF
cmake --build out/mac --parallel "$(sysctl -n hw.ncpu)"
stage=out/mac/stage; rm -rf $stage; cmake --install out/mac --prefix $stage --strip >/dev/null; app=$stage/axeterm.app
"$qt/bin/macdeployqt" $app -qmldir=ui -executable=$app/Contents/MacOS/axeterm-mcp -verbose=1 2>&1 | grep -v "QtWebEngine" || true
find $app/Contents/PlugIns/sqldrivers -name "*.dylib" ! -name libqsqlite.dylib -delete # the others want clients of databases nobody asks here
# Styles that are never chosen, what nobody imports, and then the parts of Qt that only those needed
(cd $app/Contents/Resources/qml && rm -rf QtQml/XmlListModel QtQuick/{LocalStorage,Particles,VectorImage,tooling,NativeStyle} QtQuick/Controls/{FluentWinUI3,Imagine,Material,Universal,iOS,macOS,designer})
rm -rf $app/Contents/PlugIns/{networkinformation,styles}
for f in $app/Contents/PlugIns/quick/*.dylib; do [ -n "$(find $app/Contents/Resources/qml -name "$(basename "$f")")" ] || rm "$f"; done
for i in 1 2 3 4; do
    find $app/Contents -type f \( -name "*.dylib" -o -path "*/MacOS/*" -o -path "*/Versions/A/Qt*" \) -print0 | xargs -0 -n1 otool -L | grep -v ":$" | grep -oE "Qt[A-Za-z0-9]+\.framework" | sort | uniq -c > out/mac/needed
    for f in $app/Contents/Frameworks/Qt*.framework; do n=$(basename "$f"); [ "$(awk -v n="$n" '$2 == n {print $1}' out/mac/needed)" -gt 2 ] 2>/dev/null || rm -rf "$f"; done # it names itself, once for each kind of Mac
done
strange=$(find $app -type f \( -perm -u+x -o -name "*.dylib" \) -exec otool -L {} + 2>/dev/null | grep -E "^\s" | grep -vE "@rpath|@executable_path|@loader_path|/System/Library|/usr/lib/" | sort -u || true)
[ -z "$strange" ] || { echo "It would only run on this Mac:" >&2; echo "$strange" >&2; exit 1; }
packaging/mac/sign.sh $app

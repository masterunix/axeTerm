#!/bin/bash
# build.sh arch|deb|rpm|portable: makes that package, in a container of the distribution it is for. release.sh and GitHub start it so:
#   docker run --rm -v "$PWD:/src:ro" -v "$PWD/dist:/out" debian:trixie bash /src/packaging/linux/build.sh deb
# The terminal core has to be there already, in deps/ghostty-vt: scripts/build-core.sh -Dtarget=x86_64-linux-gnu.2.34 with AXETERM_CPU=baseline.
set -euo pipefail
kind=$1
version=$(sed -nE 's/^project\(axeTerm VERSION ([0-9.]+).*/\1/p' /src/CMakeLists.txt)
fetch() { for i in 1 2 3; do "$@" && return; sleep 5; done; return 1; } # mirrors have bad days
source_() { mkdir -p /work; cd /src; tar c --exclude=./.git --exclude=./out --exclude=./dist --exclude=./deps/ghostty . | tar x -C /work; cd /work; }
build() { cmake -S . -B out -DCMAKE_BUILD_TYPE=Release -DAXETERM_RELEASE=ON -DAXETERM_TESTS=OFF "$@"; cmake --build out --parallel "$(nproc)"; }
case $kind in
arch)
    fetch pacman -Syu --noconfirm --needed base-devel cmake qt6-base qt6-declarative qt6-shadertools layer-shell-qt wayland >/dev/null
    source_; useradd -m build; mkdir /pkg; cp packaging/arch/PKGBUILD /pkg/
    tar czf "/pkg/axeTerm-$version.tar.gz" --transform "s,^\.,axeTerm-$version," -C /work .
    chown -R build /pkg; su build -c "cd /pkg && sed -i 's/^pkgver=.*/pkgver=$version/' PKGBUILD && PKGEXT=.pkg.tar.zst PACKAGER='axeTerm <https://github.com/masterunix/axeTerm>' makepkg --skipinteg --nodeps"
    cp /pkg/axeterm-"$version"-*-x86_64.pkg.tar.zst /out/axeterm-x86_64.pkg.tar.zst;; # no version in the names: so there is one address for the latest
deb)
    export DEBIAN_FRONTEND=noninteractive
    fetch apt-get update -q; fetch apt-get install -q -y --no-install-recommends build-essential cmake file dpkg-dev pkg-config qt6-base-dev qt6-declarative-dev qt6-shadertools-dev qt6-shader-baker \
        libgl-dev libxkbcommon-dev libwayland-dev libwayland-bin liblayershellqtinterface-dev >/dev/null
    source_; build -DCMAKE_INSTALL_PREFIX=/usr; (cd out && cpack -G DEB); cp out/axeterm_*.deb /out/axeterm-amd64.deb;;
rpm)
    fetch dnf install -q -y gcc-c++ cmake rpm-build pkgconf qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtshadertools-devel libxkbcommon-devel wayland-devel layer-shell-qt-devel
    source_; build -DCMAKE_INSTALL_PREFIX=/usr; (cd out && cpack -G RPM); cp out/axeterm-*.rpm /out/axeterm-x86_64.rpm;;
portable)
    # With a Qt of its own, for whatever has the glibc of 2022 or a later one. QTDIR may name a Qt of qt.io that is there already
    export DEBIAN_FRONTEND=noninteractive APPIMAGE_EXTRACT_AND_RUN=1
    fetch apt-get update -q; fetch apt-get install -q -y --no-install-recommends build-essential cmake file wget xz-utils ca-certificates patchelf pkg-config python3-venv libgl-dev libegl-dev libxkbcommon-dev \
        libxkbcommon-x11-0 libwayland-dev libwayland-bin libfontconfig1 libfreetype6 libdbus-1-3 libglib2.0-0 libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-render-util0 \
        libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libsm6 libice6 libgssapi-krb5-2 >/dev/null
    if [ ! -x "${QTDIR:-}/bin/qmake" ]; then
        python3 -m venv /aqt; fetch /aqt/bin/pip -q install aqtinstall
        fetch /aqt/bin/aqt install-qt linux desktop "${QT_VERSION:-6.10.1}" linux_gcc_64 -m qtshadertools -O /qt; QTDIR=$(echo /qt/6.*/gcc_64)
    fi
    source_; build -DCMAKE_PREFIX_PATH="$QTDIR" -DCMAKE_INSTALL_PREFIX=/usr; DESTDIR=/app cmake --install out --strip >/dev/null
    for t in linuxdeploy linuxdeploy-plugin-qt; do fetch wget -q -O "/usr/local/bin/$t" "https://github.com/linuxdeploy/$t/releases/download/continuous/$t-x86_64.AppImage"; chmod +x "/usr/local/bin/$t"; done
    find "$QTDIR/plugins/sqldrivers" -name "*.so" ! -name libqsqlite.so -delete # the others want clients of databases nobody asks here
    rm -rf "$QTDIR/plugins/networkinformation" "$QTDIR/plugins/platformthemes/libqgtk3.so" # these would bring half a desktop along
    mkdir /qml; cp ui/*.qml /qml/; rm /qml/BrowserView.qml /qml/WebProfile.qml # pages open in the browser: the engine for them is ten times as large as all the rest
    export QMAKE=$QTDIR/bin/qmake QML_SOURCES_PATHS=/qml LD_LIBRARY_PATH=$QTDIR/lib EXTRA_PLATFORM_PLUGINS="libqwayland.so;libqoffscreen.so"
    linuxdeploy --appdir /app --executable /app/usr/bin/axeterm --executable /app/usr/bin/axectl --executable /app/usr/bin/axeterm-mcp --desktop-file /app/usr/share/applications/axeterm.desktop --plugin qt \
        | grep -vE "Deploying|copyright|^\[qt/stdout\] *$"
    rm -rf /app/usr/translations /app/usr/qml/QtQml/XmlListModel /app/usr/qml/QtQuick/{LocalStorage,Particles,VectorImage,tooling} \
        /app/usr/qml/QtQuick/Controls/{FluentWinUI3,Imagine,Material,Universal,designer} # styles that are never chosen, and what nobody imports
    for p in wayland-shell-integration wayland-graphics-integration-client wayland-decoration-client; do # what the plugin does not know about
        [ -d "$QTDIR/plugins/$p" ] || continue
        mkdir -p "/app/usr/plugins/$p"
        for f in "$QTDIR/plugins/$p"/*.so; do cp "$f" "/app/usr/plugins/$p/"; patchelf --set-rpath '$ORIGIN/../../lib' "/app/usr/plugins/$p/$(basename "$f")"; done
    done
    for i in 1 2; do # and the parts of Qt that those need, and those of them
        find /app/usr/plugins /app/usr/lib -name "*.so*" -type f -print0 | xargs -0 -n1 ldd 2>/dev/null | awk -v q="$QTDIR/lib/" 'index($3, q) == 1 {print $3}' | sort -u > /tmp/need
        while read -r l; do [ -e "/app/usr/lib/$(basename "$l")" ] || { cp -L "$l" /app/usr/lib/; patchelf --set-rpath '$ORIGIN' "/app/usr/lib/$(basename "$l")"; }; done < /tmp/need
    done
    for i in 1 2 3 4; do # parts of Qt that only those needed
        find /app/usr -type f \( -name "*.so*" -o -path "/app/usr/bin/axe*" \) -print0 | xargs -0 -n1 patchelf --print-needed 2>/dev/null | sort -u > /tmp/needed
        for l in /app/usr/lib/libQt6*.so*; do grep -qx "$(basename "$l")" /tmp/needed || rm "$l"; done
    done
    for l in libcom_err.so.2 libgpg-error.so.0; do cp -L "$(ldconfig -p | awk -v l="$l" '$1 == l {print $NF; exit}')" /app/usr/lib/; done # linuxdeploy believes that everybody has these
    rm -rf /app/usr/share/doc; mv /app/usr /tmp/axeterm; cp packaging/linux/install.sh /tmp/axeterm/
    XZ_OPT=-T0 tar cJf /out/axeterm-linux-x86_64.tar.xz -C /tmp axeterm;;
*) echo "arch, deb, rpm or portable?" >&2; exit 1;;
esac
[ -z "${OWNER:-}" ] || chown "$OWNER" /out/*
ls -la /out

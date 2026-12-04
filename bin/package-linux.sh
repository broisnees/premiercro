#!/bin/sh
# Builds A1Edit with CMake and packages it for Linux:
#   dist/A1Edit-<arch>.AppImage  runs on most distributions, nothing to install
#   dist/a1edit_<version>_<arch>.deb  for Debian and Ubuntu: the same bundle in /opt/a1edit
#
#   bin/package-linux.sh [build-dir]
#
# Needs Qt 6 (qmake on PATH, or QT_ROOT set), CMake, Ninja, FFmpeg's
# development files and ffmpeg itself. linuxdeploy and its Qt plugin are
# downloaded into the build folder.
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
BUILD="${1:-$ROOT/build-linux}"
ARCH="$(uname -m)"
VERSION="$(sed -n 's/^project(a1edit VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
if [ -n "${QT_ROOT:-}" ]; then
    PATH="$QT_ROOT/bin:$PATH"
fi
mkdir -p "$BUILD" "$ROOT/dist"

cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DA1EDIT_TESTS=OFF -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$BUILD" --parallel

# ---- AppImage: Qt, its QML and plugins, FFmpeg and its codecs bundled ----
APPDIR="$BUILD/AppDir"
rm -rf "$APPDIR"
DESTDIR="$APPDIR" cmake --install "$BUILD"
# ffmpeg and ffprobe beside a1edit, which puts its own folder first on PATH.
cp "$(command -v ffmpeg)" "$APPDIR/usr/bin/ffmpeg"
cp "$(command -v ffprobe)" "$APPDIR/usr/bin/ffprobe"

TOOLS="$BUILD/tools"
mkdir -p "$TOOLS"
for tool in linuxdeploy linuxdeploy-plugin-qt; do
    if [ ! -x "$TOOLS/$tool-$ARCH.AppImage" ]; then
        curl -fsSL -o "$TOOLS/$tool-$ARCH.AppImage" \
            "https://github.com/linuxdeploy/$tool/releases/download/continuous/$tool-$ARCH.AppImage"
        chmod +x "$TOOLS/$tool-$ARCH.AppImage"
    fi
done
export PATH="$TOOLS:$PATH"
export QML_SOURCES_PATHS="$ROOT/src/qml"
export QMAKE="${QMAKE:-$(command -v qmake6 || command -v qmake)}"
# Wayland as well as X11, when this Qt has it.
QT_PLUGINS="$("$QMAKE" -query QT_INSTALL_PLUGINS)"
# The installed binary has no rpath: find this Qt's libraries, not the system's.
export LD_LIBRARY_PATH="$("$QMAKE" -query QT_INSTALL_LIBS)${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
WAYLAND_GL=""
if [ -e "$QT_PLUGINS/platforms/libqwayland-generic.so" ]; then
    export EXTRA_PLATFORM_PLUGINS="libqwayland-generic.so;libqwayland-egl.so"
    # OpenGL on Wayland goes through this client integration; linuxdeploy's
    # Qt plugin doesn't bundle it, and without it every OpenGL context fails
    # there, so the first start fell over and restarted itself on Vulkan.
    if [ -e "$QT_PLUGINS/wayland-graphics-integration-client/libqt-plugin-wayland-egl.so" ]; then
        WAYLAND_GL="$APPDIR/usr/plugins/wayland-graphics-integration-client"
        mkdir -p "$WAYLAND_GL"
        cp "$QT_PLUGINS/wayland-graphics-integration-client/libqt-plugin-wayland-egl.so" "$WAYLAND_GL/"
    fi
fi
export EXTRA_QT_MODULES="svg"
export APPIMAGE_EXTRACT_AND_RUN=1
export LDAI_OUTPUT="$ROOT/dist/A1Edit-$ARCH.AppImage"
rm -f "$LDAI_OUTPUT"
(cd "$BUILD" && "linuxdeploy-$ARCH.AppImage" --appdir "$APPDIR" \
    --executable "$APPDIR/usr/bin/a1edit" --executable "$APPDIR/usr/bin/ffmpeg" --executable "$APPDIR/usr/bin/ffprobe" \
    --desktop-file "$APPDIR/usr/share/applications/a1edit.desktop" \
    --icon-file "$APPDIR/usr/share/icons/hicolor/scalable/apps/a1edit.svg" \
    ${WAYLAND_GL:+--deploy-deps-only "$WAYLAND_GL"} \
    --plugin qt --output appimage)
# The AppImage must carry it, or OpenGL on Wayland is back to failing.
if [ -n "$WAYLAND_GL" ] && [ ! -e "$APPDIR/usr/plugins/wayland-graphics-integration-client/libqt-plugin-wayland-egl.so" ]; then
    echo "The Wayland OpenGL plugin didn't make it into the AppImage" >&2
    exit 1
fi

# ---- .deb: the bundle above in /opt/a1edit, so it doesn't need a Qt as new
# as A1Edit's from the distribution (Ubuntu 24.04 ships Qt 6.4) ----
case "$ARCH" in
    x86_64) DEBARCH=amd64 ;;
    aarch64) DEBARCH=arm64 ;;
    *) DEBARCH="$ARCH" ;;
esac
DEB="$BUILD/deb"
rm -rf "$DEB"
mkdir -p "$DEB/opt" "$DEB/usr/bin" "$DEB/usr/share/doc/a1edit"
cp -a "$APPDIR/usr" "$DEB/opt/a1edit"
cp -a "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons" "$APPDIR/usr/share/mime" "$DEB/usr/share/" 2>/dev/null || true
printf '#!/bin/sh\nexec /opt/a1edit/bin/a1edit "$@"\n' > "$DEB/usr/bin/a1edit"
chmod 755 "$DEB/usr/bin/a1edit"
install -m644 "$ROOT/LICENSE" "$DEB/usr/share/doc/a1edit/copyright"
mkdir -p "$DEB/DEBIAN"
cat > "$DEB/DEBIAN/control" <<CONTROL
Package: a1edit
Version: $VERSION
Architecture: $DEBARCH
Maintainer: Pane Labs <https://github.com/panelab>
Section: video
Priority: optional
Homepage: https://github.com/panelab/a1edit
Depends: libc6, libgl1, libegl1, libfontconfig1, libfreetype6, libxkbcommon0, libx11-6, libx11-xcb1, libglib2.0-0t64 | libglib2.0-0, libdbus-1-3
Installed-Size: $(du -sk "$DEB" | cut -f1)
Description: Video editor with a multitrack timeline
 A1Edit is a GPU-rendered non-linear video editor written in C++ and Qt
 Quick, with Lumetri-style color, a full audio mixer and FFmpeg export.
CONTROL
cat > "$DEB/DEBIAN/postinst" <<'POSTINST'
#!/bin/sh
set -e
if command -v update-mime-database >/dev/null; then update-mime-database /usr/share/mime || true; fi
if command -v update-desktop-database >/dev/null; then update-desktop-database -q || true; fi
POSTINST
chmod 755 "$DEB/DEBIAN/postinst"
dpkg-deb --root-owner-group -Zxz --build "$DEB" "$ROOT/dist/a1edit_${VERSION}_${DEBARCH}.deb" >/dev/null

echo "Packaged dist/A1Edit-$ARCH.AppImage and dist/a1edit_${VERSION}_${DEBARCH}.deb"

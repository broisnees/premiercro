#!/bin/sh
# Builds A1Edit.app with CMake and makes it self-contained: Qt and
# FFmpeg (from Homebrew, libraries and the ffmpeg and ffprobe programs)
# copied in by macdeployqt, the icon made from
# src/icon.svg, an ad-hoc signature, and a .dmg next to it.
#
#   bin/package-macos.sh [build-dir]
#
# Needs Qt 6 (qt-cmake and macdeployqt on PATH, or QT_ROOT set), Homebrew's
# ffmpeg and pkg-config, and rsvg-convert (brew install librsvg) for the icon.
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
BUILD="${1:-$ROOT/build-macos}"
mkdir -p "$BUILD"
if [ -n "${QT_ROOT:-}" ]; then
    PATH="$QT_ROOT/bin:$PATH"
fi

# The icon first, so CMake puts it in the bundle and Info.plist names it.
ICONSET="$BUILD/a1edit.iconset"
rm -rf "$ICONSET"
mkdir -p "$ICONSET"
for size in 16 32 128 256 512; do
    rsvg-convert -w "$size" -h "$size" "$ROOT/src/icon.svg" -o "$ICONSET/icon_${size}x${size}.png"
    double=$((size * 2))
    rsvg-convert -w "$double" -h "$double" "$ROOT/src/icon.svg" -o "$ICONSET/icon_${size}x${size}@2x.png"
done
iconutil -c icns "$ICONSET" -o "$BUILD/a1edit.icns"

cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DA1EDIT_TESTS=OFF \
      -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-12.0}"
cmake --build "$BUILD" --parallel

APP="$BUILD/A1Edit.app"
# macOS file names ignore case, so a1edit.app and A1Edit.app are usually
# the same folder: rename through a temporary name rather than copy.
rm -rf "$BUILD/A1Edit-package.app"
cp -R "$BUILD/a1edit.app" "$BUILD/A1Edit-package.app"
rm -rf "$APP"
mv "$BUILD/A1Edit-package.app" "$APP"
# CMake already copies the icon; this keeps a build made before the icon
# existed right too.
mkdir -p "$APP/Contents/Resources"
cp "$BUILD/a1edit.icns" "$APP/Contents/Resources/a1edit.icns"
/usr/libexec/PlistBuddy -c "Set :CFBundleIconFile a1edit.icns" "$APP/Contents/Info.plist" 2>/dev/null \
    || /usr/libexec/PlistBuddy -c "Add :CFBundleIconFile string a1edit.icns" "$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Add :NSMicrophoneUsageDescription string 'A1Edit records voice-over from the microphone.'" \
    "$APP/Contents/Info.plist" 2>/dev/null || true

# The ffmpeg and ffprobe programs go in beside a1edit (proxies, ingest,
# render previews, exports and media scans run them), so nobody has to
# install FFmpeg; the app puts its own folder first on PATH.
for tool in ffmpeg ffprobe; do
    src="$(command -v "$tool")" || { echo "$tool not found; brew install ffmpeg" >&2; exit 1; }
    # Homebrew's are symlinks into the Cellar; copy the real file.
    cp -L "$src" "$APP/Contents/MacOS/$tool"
    chmod 755 "$APP/Contents/MacOS/$tool"
done

# Qt's frameworks, the QML it imports, and every non-system dylib the app
# and the ffmpeg and ffprobe programs link (FFmpeg and its codecs from
# Homebrew).
macdeployqt "$APP" -qmldir="$ROOT/src/qml" -always-overwrite \
    -executable="$APP/Contents/MacOS/ffmpeg" -executable="$APP/Contents/MacOS/ffprobe"
codesign --force --deep --sign - "$APP"

DMG="$BUILD/A1Edit-$(uname -m).dmg"
rm -f "$DMG"
hdiutil create -volname A1Edit -srcfolder "$APP" -ov -format UDZO "$DMG" >/dev/null
echo "Packaged $APP and $DMG"

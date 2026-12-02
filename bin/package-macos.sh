#!/bin/sh
# Builds Premiercro.app with CMake and makes it self-contained: Qt and
# FFmpeg (from Homebrew) copied in by macdeployqt, the icon made from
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
ICONSET="$BUILD/premiercro.iconset"
rm -rf "$ICONSET"
mkdir -p "$ICONSET"
for size in 16 32 128 256 512; do
    rsvg-convert -w "$size" -h "$size" "$ROOT/src/icon.svg" -o "$ICONSET/icon_${size}x${size}.png"
    double=$((size * 2))
    rsvg-convert -w "$double" -h "$double" "$ROOT/src/icon.svg" -o "$ICONSET/icon_${size}x${size}@2x.png"
done
iconutil -c icns "$ICONSET" -o "$BUILD/premiercro.icns"

cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DPREMIERCRO_TESTS=OFF \
      -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-12.0}"
cmake --build "$BUILD" --parallel

APP="$BUILD/Premiercro.app"
rm -rf "$APP"
cp -R "$BUILD/premiercro.app" "$APP"
# CMake already copies the icon; this keeps a build made before the icon
# existed right too.
mkdir -p "$APP/Contents/Resources"
cp "$BUILD/premiercro.icns" "$APP/Contents/Resources/premiercro.icns"
/usr/libexec/PlistBuddy -c "Set :CFBundleIconFile premiercro.icns" "$APP/Contents/Info.plist" 2>/dev/null \
    || /usr/libexec/PlistBuddy -c "Add :CFBundleIconFile string premiercro.icns" "$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Add :NSMicrophoneUsageDescription string 'Premiercro records voice-over from the microphone.'" \
    "$APP/Contents/Info.plist" 2>/dev/null || true

# Qt's frameworks, the QML it imports, and every non-system dylib the app
# links (FFmpeg and its codecs from Homebrew).
macdeployqt "$APP" -qmldir="$ROOT/src/qml" -always-overwrite
codesign --force --deep --sign - "$APP"

DMG="$BUILD/Premiercro-$(uname -m).dmg"
rm -f "$DMG"
hdiutil create -volname Premiercro -srcfolder "$APP" -ov -format UDZO "$DMG" >/dev/null
echo "Packaged $APP and $DMG"

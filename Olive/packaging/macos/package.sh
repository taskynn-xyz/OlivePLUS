#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
VERSION="$(sed -n 's/^#define OLIVEPLUS_VERSION "\([^"]*\)"/\1/p' "$ROOT/Olive/global/version.h")"
if [ -z "$VERSION" ]; then
  echo "ERROR: Could not read OLIVEPLUS_VERSION from version.h"
  exit 1
fi
BUILD_DIR="${OLIVE_BUILD_DIR:-$ROOT/build}"
OUTPUT="${1:-$ROOT/OlivePLUS-macos.zip}"
case "$OUTPUT" in
  /*) ;;
  *) OUTPUT="$ROOT/$OUTPUT" ;;
esac

STAGE_ROOT="$ROOT/stage/macos"
APP="$STAGE_ROOT/OlivePLUS.app"
CONTENTS="$APP/Contents"
MACOS_DIR="$CONTENTS/MacOS"
EFFECTS_DIR="$CONTENTS/Resources/effects"

rm -rf "$STAGE_ROOT"
mkdir -p "$MACOS_DIR" "$CONTENTS/Resources" "$CONTENTS/Frameworks" \
  "$EFFECTS_DIR/motionblur" "$EFFECTS_DIR/community"
cp "$BUILD_DIR/Olive" "$MACOS_DIR/OlivePLUS"
chmod +x "$MACOS_DIR/OlivePLUS"
cp -R "$ROOT/Olive/effects/shaders/." "$EFFECTS_DIR/"
cp -R "$ROOT/Olive/effects/motionblur/." "$EFFECTS_DIR/motionblur/"
cp -R "$ROOT/Olive/effects/community/." "$EFFECTS_DIR/community/"
# Keep data out of Contents/MacOS (a code location for codesign). The app
# looks for effects next to its executable, so link to Resources/effects.
ln -s ../Resources/effects "$MACOS_DIR/effects"
cp "$ROOT/Olive/packaging/macos/olive.icns" "$CONTENTS/Resources/olive.icns"
cp "$ROOT/BUILD-NOTES.txt" "$CONTENTS/Resources/BUILD-NOTES.txt" 2>/dev/null || true
cp "$ROOT/Olive/LICENSE" "$CONTENTS/Resources/LICENSE.txt" 2>/dev/null || true

cat > "$CONTENTS/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleDevelopmentRegion</key>
  <string>en</string>
  <key>CFBundleDisplayName</key>
  <string>OlivePLUS</string>
  <key>CFBundleExecutable</key>
  <string>OlivePLUS</string>
  <key>CFBundleIconFile</key>
  <string>olive.icns</string>
  <key>CFBundleIdentifier</key>
  <string>org.olivevideoeditor.Olive</string>
  <key>CFBundleInfoDictionaryVersion</key>
  <string>6.0</string>
  <key>CFBundleName</key>
  <string>OlivePLUS</string>
  <key>CFBundlePackageType</key>
  <string>APPL</string>
  <key>CFBundleShortVersionString</key>
  <string>${VERSION}</string>
  <key>CFBundleVersion</key>
  <string>${VERSION}</string>
  <key>LSApplicationCategoryType</key>
  <string>public.app-category.video</string>
  <key>NSHighResolutionCapable</key>
  <true/>
  <key>NSPrincipalClass</key>
  <string>NSApplication</string>
</dict>
</plist>
PLIST

QT_PREFIX="$(brew --prefix qt@5)"
MACDEPLOYQT="$QT_PREFIX/bin/macdeployqt"
if [ ! -x "$MACDEPLOYQT" ]; then
  echo "ERROR: macdeployqt was not found at $MACDEPLOYQT"
  exit 1
fi

# Deploy the Qt frameworks and plugins into the app bundle.
"$MACDEPLOYQT" "$APP" -always-overwrite -verbose=2

# macdeployqt deploys Qt and copies non-Qt libraries, but copied libraries
# can still contain absolute Homebrew paths, external rpaths, or unresolved
# @rpath dependencies. Make the whole bundle self-contained.
python3 "$SCRIPT_DIR/bundle_deps.py" "$APP"

# Ad-hoc sign the finished bundle (the build is not notarized).
codesign --force --deep --sign - "$APP"

bash "$SCRIPT_DIR/verify.sh" "$APP"

mkdir -p "$(dirname "$OUTPUT")"
rm -f "$OUTPUT"
( cd "$STAGE_ROOT" && zip -qry "$OUTPUT" "OlivePLUS.app" )
unzip -tq "$OUTPUT"
echo "Created $OUTPUT"

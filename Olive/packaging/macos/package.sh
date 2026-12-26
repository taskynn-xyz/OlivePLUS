#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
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
EFFECTS_DIR="$MACOS_DIR/effects"

rm -rf "$STAGE_ROOT"
mkdir -p "$MACOS_DIR" "$CONTENTS/Resources" "$CONTENTS/Frameworks" \
  "$EFFECTS_DIR/motionblur" "$EFFECTS_DIR/community"
cp "$BUILD_DIR/Olive" "$MACOS_DIR/OlivePLUS"
chmod +x "$MACOS_DIR/OlivePLUS"
cp -R "$ROOT/Olive/effects/shaders/." "$EFFECTS_DIR/"
cp -R "$ROOT/Olive/effects/motionblur/." "$EFFECTS_DIR/motionblur/"
cp -R "$ROOT/Olive/effects/community/." "$EFFECTS_DIR/community/"
cp "$ROOT/Olive/packaging/macos/olive.icns" "$CONTENTS/Resources/olive.icns"
cp "$ROOT/BUILD-NOTES.txt" "$CONTENTS/Resources/BUILD-NOTES.txt" 2>/dev/null || true
cp "$ROOT/Olive/LICENSE" "$CONTENTS/Resources/LICENSE.txt" 2>/dev/null || true

cat > "$CONTENTS/Info.plist" <<'PLIST'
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
  <string>1.1.2</string>
  <key>CFBundleVersion</key>
  <string>1.1.2</string>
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

# macdeployqt only handles Qt. Bundle every other non-system dylib used by
# the executable, Qt frameworks, Qt plugins, and copied libraries.
BREW_PREFIX="$(brew --prefix)"
SEARCH_ARGS=(-s "$BREW_PREFIX/lib")
for dir in "$BREW_PREFIX"/opt/*/lib; do
  if [ -d "$dir" ]; then
    SEARCH_ARGS+=(-s "$dir")
  fi
done

BIN_ARGS=()
while IFS= read -r -d '' file; do
  case "$(file -b "$file")" in
    *Mach-O*) BIN_ARGS+=(-x "$file") ;;
  esac
done < <(find "$APP" -type f -print0)

if [ "${#BIN_ARGS[@]}" -eq 0 ]; then
  echo "ERROR: No Mach-O files were found in the app bundle."
  exit 1
fi

rm -rf "$CONTENTS/libs"
# "quit" on stdin prevents dylibbundler from waiting forever if it cannot
# resolve a dependency.
if ! printf 'quit\n' | dylibbundler -cd -b -of -ns \
    -d "$CONTENTS/libs" \
    -p "@executable_path/../libs/" \
    "${SEARCH_ARGS[@]}" \
    "${BIN_ARGS[@]}"; then
  echo "ERROR: Could not bundle all non-Qt libraries."
  exit 1
fi

# Ad-hoc sign the finished bundle (the build is not notarized).
codesign --force --deep --sign - "$APP"

bash "$SCRIPT_DIR/verify.sh" "$APP"

mkdir -p "$(dirname "$OUTPUT")"
rm -f "$OUTPUT"
( cd "$STAGE_ROOT" && zip -qry "$OUTPUT" "OlivePLUS.app" )
unzip -tq "$OUTPUT"
echo "Created $OUTPUT"

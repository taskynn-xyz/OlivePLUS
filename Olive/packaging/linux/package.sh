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
OUTPUT="${1:-$ROOT/OlivePLUS-linux-x64.tar.gz}"
case "$OUTPUT" in
  /*) ;;
  *) OUTPUT="$ROOT/$OUTPUT" ;;
esac

TOOLS_DIR="${RUNNER_TEMP:-${TMPDIR:-/tmp}}/oliveplus-linuxdeploy"
LINUXDEPLOY_URL="https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage"
QT_PLUGIN_URL="https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage"
APP_DIR="$ROOT/stage/linux/OlivePLUS-linux-x64"

mkdir -p "$TOOLS_DIR"
fetch_tool() {
  local url="$1" dest="$2"
  if [ ! -x "$dest" ]; then
    curl -fsSL --retry 3 "$url" -o "$dest.tmp"
    chmod +x "$dest.tmp"
    mv "$dest.tmp" "$dest"
  fi
}
fetch_tool "$LINUXDEPLOY_URL" "$TOOLS_DIR/linuxdeploy-x86_64.AppImage"
fetch_tool "$QT_PLUGIN_URL" "$TOOLS_DIR/linuxdeploy-plugin-qt-x86_64.AppImage"

rm -rf "$ROOT/stage/linux"
EFFECTS_DIR="$APP_DIR/usr/share/olive-editor/effects"
mkdir -p "$APP_DIR/usr/bin" "$EFFECTS_DIR/motionblur" "$EFFECTS_DIR/community"
cp "$BUILD_DIR/olive-editor" "$APP_DIR/usr/bin/olive-editor"
chmod +x "$APP_DIR/usr/bin/olive-editor"
cp -R "$ROOT/Olive/effects/shaders/." "$EFFECTS_DIR/"
cp -R "$ROOT/Olive/effects/motionblur/." "$EFFECTS_DIR/motionblur/"
cp -R "$ROOT/Olive/effects/community/." "$EFFECTS_DIR/community/"
cp "$ROOT/BUILD-NOTES.txt" "$APP_DIR/" 2>/dev/null || true
cp "$ROOT/Olive/LICENSE" "$APP_DIR/LICENSE.txt" 2>/dev/null || true

# GitHub runners have no FUSE, so run both AppImage tools with their
# extract-and-run mode. The Qt plugin is discovered next to linuxdeploy.
export APPIMAGE_EXTRACT_AND_RUN=1
export EXTRA_QT_MODULES="svg${EXTRA_QT_MODULES:+;$EXTRA_QT_MODULES}"
if [ -x /usr/lib/qt5/bin/qmake ]; then
  export QMAKE=/usr/lib/qt5/bin/qmake
fi

"$TOOLS_DIR/linuxdeploy-x86_64.AppImage" \
  --appdir "$APP_DIR" \
  --executable "$APP_DIR/usr/bin/olive-editor" \
  --desktop-file "$ROOT/Olive/packaging/linux/org.olivevideoeditor.Olive.desktop" \
  --icon-file "$ROOT/Olive/packaging/linux/icons/256x256/org.olivevideoeditor.Olive.png" \
  --plugin qt

# Make sure the application and its plugins do not silently use build-machine
# libraries for the key Qt/FFmpeg components.
LDD="$(ldd "$APP_DIR/usr/bin/olive-editor")"
if grep -q 'not found' <<< "$LDD"; then
  echo "$LDD"
  echo "ERROR: The packaged executable has missing libraries."
  exit 1
fi
for prefix in libQt5Core libQt5Gui libQt5Widgets libQt5Multimedia libQt5Network \
              libavcodec libavformat libavutil libavfilter libswscale libswresample; do
  line="$(awk -v p="^${prefix}\\.so" '$1 ~ p {print $1 " " $3}' <<< "$LDD")"
  if [ -z "$line" ]; then
    echo "ERROR: Required library not found: $prefix"
    exit 1
  fi
  while read -r name path; do
    case "$path" in
      "$APP_DIR"/*) ;;
      *) echo "ERROR: Library is not bundled: $name -> $path"; exit 1 ;;
    esac
  done <<< "$line"
done

test -x "$APP_DIR/AppRun"
HOME="$(mktemp -d)"
export HOME
VERSION_OUTPUT="$("$APP_DIR/AppRun" --version)"
echo "$VERSION_OUTPUT"
case "$VERSION_OUTPUT" in
  "OlivePLUS $VERSION"*) ;;
  *) echo "ERROR: Unexpected version output: expected OlivePLUS $VERSION"; exit 1 ;;
esac

mkdir -p "$(dirname "$OUTPUT")"
tar -C "$ROOT/stage/linux" -czf "$OUTPUT" "OlivePLUS-linux-x64"
tar -tzf "$OUTPUT" > /dev/null
echo "Created $OUTPUT"

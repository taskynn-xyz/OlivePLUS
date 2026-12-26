#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 2 ]; then
  echo "Usage: $0 <package-directory> <ffmpeg-bin-directory>" >&2
  exit 2
fi

APP_DIR="$(cd "$1" && pwd)"
FFMPEG_BIN="$(cd "$2" && pwd)"
OBJDUMP="${OBJDUMP:-objdump}"
SYSTEM_DLLS="advapi32 avicap32 bcrypt cfgmgr32 comdlg32 crypt32 d2d1 d3d9 d3d11 d3dcompiler_47 dnsapi dwmapi dxgi dxva2 dwrite evr gdi32 imm32 iphlpapi kernel32 mf mfplat mfreadwrite mpr msvcrt netapi32 ntdll odbc32 ole32 oleaut32 opengl32 rpcrt4 setupapi shell32 shlwapi user32 userenv usp10 uxtheme version winmm winspool winspool.drv wtsapi32 ws2_32"

declare -A SEEN=()
declare -A SYSTEM=()
for name in $SYSTEM_DLLS; do SYSTEM["$name"]=1; SYSTEM["${name,,}.dll"]=1; done

queue=()
while IFS= read -r -d '' file; do queue+=("$file"); done < <(
  find "$APP_DIR" -maxdepth 1 -type f \( -iname '*.dll' -o -iname '*.exe' \) -print0
)
plugins=(
  plugins/platforms/qwindows.dll
  plugins/audio/qtaudio_windows.dll
  plugins/mediaservice/dsengine.dll
  plugins/mediaservice/qtmedia_audioengine.dll
  plugins/mediaservice/wmfengine.dll
  plugins/iconengines/qsvgicon.dll
  plugins/imageformats/qgif.dll
  plugins/imageformats/qico.dll
  plugins/imageformats/qjpeg.dll
  plugins/imageformats/qsvg.dll
  plugins/styles/qwindowsvistastyle.dll
)
for rel in "${plugins[@]}"; do
  [ ! -f "$APP_DIR/$rel" ] || queue+=("$APP_DIR/$rel")
done

index=0
while [ "$index" -lt "${#queue[@]}" ]; do
  binary="${queue[$index]}"
  index=$((index + 1))
  key="${binary,,}"
  [ -n "${SEEN[$key]:-}" ] && continue
  SEEN[$key]=1

  while IFS= read -r dep; do
    [ -n "$dep" ] || continue
    lower="${dep,,}"
    base="${lower%.dll}"
    [[ "$lower" == api-ms-win-* || "$lower" == ext-ms-win-* ]] && continue
    [ -n "${SYSTEM[$base]:-}" ] && continue
    [ -n "${SYSTEM[$lower]:-}" ] && continue
    [ -f "$APP_DIR/$dep" ] && continue

    source=""
    for dir in "$FFMPEG_BIN" /ucrt64/bin; do
      if [ -f "$dir/$dep" ]; then
        source="$dir/$dep"
        break
      fi
    done
    if [ -z "$source" ]; then
      echo "ERROR: Missing Windows dependency $dep imported by ${binary#"$APP_DIR"/}" >&2
      exit 1
    fi
    cp -n "$source" "$APP_DIR/$dep"
    printf 'Bundled %s (needed by %s)\n' "$dep" "${binary#"$APP_DIR"/}"
    queue+=("$APP_DIR/$dep")
  done < <("$OBJDUMP" -p "$binary" | sed -n 's/^[[:space:]]*DLL Name:[[:space:]]*//p')
done

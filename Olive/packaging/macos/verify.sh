#!/usr/bin/env bash
set -eo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
VERSION="$(sed -n 's/^#define OLIVEPLUS_VERSION "\([^"]*\)"/\1/p' "$ROOT/Olive/global/version.h")"
if [ -z "$VERSION" ]; then
  echo "ERROR: Could not read OLIVEPLUS_VERSION from version.h"
  exit 1
fi

APP="${1:?usage: verify.sh path/to/OlivePLUS.app}"
APP="$(cd "$(dirname "$APP")" && pwd)/$(basename "$APP")"
EXE="$APP/Contents/MacOS/OlivePLUS"

if [ ! -x "$EXE" ]; then
  echo "ERROR: Missing app executable: $EXE"
  exit 1
fi
if [ ! -d "$APP/Contents/MacOS/effects/community" ] || \
   [ ! -d "$APP/Contents/MacOS/effects/motionblur" ]; then
  echo "ERROR: The app bundle is missing its effects."
  exit 1
fi

codesign --verify --deep --strict "$APP"

failed=0
while IFS= read -r -d '' file; do
  case "$(file -b "$file" 2>/dev/null || true)" in
    *Mach-O*) ;;
    *) continue ;;
  esac

  file_dir="$(dirname "$file")"
  # otool -L lists a dylib's own install name first. It is not a dependency,
  # so skip it when it matches the file's install name.
  install_id="$(otool -D "$file" 2>/dev/null | awk 'NR == 2 { print; exit }')"
  rpaths=()
  while IFS= read -r rp; do
    if [ -n "$rp" ]; then
      rpaths+=("$rp")
    fi
  done < <(otool -l "$file" | awk '
    /cmd LC_RPATH/ { waiting = 1; next }
    waiting && /^[[:space:]]*path / { print $2; waiting = 0 }
  ')

  if [ "${#rpaths[@]}" -gt 0 ]; then
    for rp in "${rpaths[@]}"; do
      case "$rp" in
        @executable_path/*|@loader_path/*) ;;
        *)
          echo "ERROR: $file has an external rpath: $rp"
          failed=1
          ;;
      esac
    done
  fi

  while IFS= read -r dep; do
    if [ -z "$dep" ]; then
      continue
    fi
    if [ -n "$install_id" ] && [ "$dep" = "$install_id" ]; then
      continue
    fi
    case "$dep" in
      /usr/lib/*|/System/Library/*)
        ;;
      @executable_path/*)
        target="$APP/Contents/MacOS/${dep#@executable_path/}"
        if [ ! -e "$target" ]; then
          echo "ERROR: $file links to missing library: $dep"
          failed=1
        fi
        ;;
      @loader_path/*)
        target="$file_dir/${dep#@loader_path/}"
        if [ ! -e "$target" ]; then
          echo "ERROR: $file links to missing library: $dep"
          failed=1
        fi
        ;;
      @rpath/*)
        suffix="${dep#@rpath/}"
        found=0
        if [ "${#rpaths[@]}" -gt 0 ]; then
          for rp in "${rpaths[@]}"; do
            case "$rp" in
              @executable_path/*) rdir="$APP/Contents/MacOS/${rp#@executable_path/}" ;;
              @loader_path/*) rdir="$file_dir/${rp#@loader_path/}" ;;
              *) continue ;;
            esac
            if [ -e "$rdir/$suffix" ]; then
              found=1
              break
            fi
          done
        fi
        if [ "$found" -ne 1 ]; then
          echo "ERROR: $file links to an unresolved library: $dep"
          failed=1
        fi
        ;;
      *)
        echo "ERROR: $file links to an external library: $dep"
        failed=1
        ;;
    esac
  done < <(otool -L "$file" | awk 'NR > 1 && NF >= 2 { print $1 }')
done < <(find "$APP" -type f -print0)

if [ "$failed" -ne 0 ]; then
  echo "ERROR: The app bundle is not self-contained."
  exit 1
fi

CLEAN_HOME="$(mktemp -d "${TMPDIR:-/tmp}/oliveplus-verify.XXXXXX")"
trap 'rm -rf "$CLEAN_HOME"' EXIT
VERSION_OUTPUT="$(env -i HOME="$CLEAN_HOME" TMPDIR="$CLEAN_HOME" \
  PATH="/usr/bin:/bin:/usr/sbin:/sbin" "$EXE" --version)"
echo "Verified bundle: $VERSION_OUTPUT"
case "$VERSION_OUTPUT" in
  "OlivePLUS $VERSION"*) ;;
  *) echo "ERROR: Unexpected version output: expected OlivePLUS $VERSION"; exit 1 ;;
esac

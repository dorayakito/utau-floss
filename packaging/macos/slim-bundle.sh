#!/usr/bin/env bash
# Makes a deployed .app smaller without taking anything the program uses:
#   - Qt plugins for formats the program never opens (TIFF, WebP, PDF, HEIF, JPEG 2000...) are removed,
#     and with them the Qt frameworks only those plugins needed;
#   - every Mach-O file keeps only the processor of this build (Qt ships both in one file);
#   - local symbols are stripped;
#   - the bundle is signed again (ad hoc): changing a file breaks its signature, and on Apple
#     silicon a binary with a broken signature is not allowed to start.
#
# Usage: slim-bundle.sh <path/to/App.app> <arch: arm64|x86_64|universal>  (universal keeps both)
set -euo pipefail

APP=$1
ARCH=$2
CONTENTS="$APP/Contents"
before=$(du -sk "$APP" | cut -f1)

# Image formats: the voicebank pictures are PNG, JPEG, GIF or BMP, and the icons SVG or ICNS.
for plugin in qtiff qwebp qwbmp qtga qpdf qmacheif qmacjp2 qjp2; do
    rm -f "$CONTENTS"/PlugIns/imageformats/lib${plugin}.dylib
done
# Virtual keyboards, positioning, sensors and the like are not used by a desktop editor.
for dir in virtualkeyboard position sensors geometryloaders sceneparsers renderers qmltooling; do
    rm -rf "$CONTENTS/PlugIns/$dir"
done

# Mach-O files of the bundle (the program, the frameworks, the plugins, other libraries).
machos() {
    find "$CONTENTS" -type f \( -perm -u+x -o -name '*.dylib' \) -print0 |
        while IFS= read -r -d '' f; do
            if file -b "$f" | grep -q 'Mach-O'; then printf '%s\0' "$f"; fi
        done
}

# What a file links to, without its own install name (otool -L lists that first for a library).
deps() {
    local id
    id=$(otool -D "$1" 2>/dev/null | tail -n +2)
    otool -L "$1" 2>/dev/null | tail -n +2 | awk '{print $1}' | { if [ -n "$id" ]; then grep -vxF "$id"; else cat; fi; } || true
}

# Frameworks nothing refers to any more (only removed plugins needed them).
while :; do
    removed=0
    refs=$(machos | while IFS= read -r -d '' f; do deps "$f"; done | grep -E '@rpath|@executable_path|@loader_path' | sed 's|.*/||' | sort -u)
    for fw in "$CONTENTS"/Frameworks/*.framework; do
        [ -d "$fw" ] || continue
        name=$(basename "$fw" .framework)
        if ! grep -qx "$name" <<<"$refs"; then
            echo "Unused framework: $name"
            rm -rf "$fw"
            removed=1
        fi
    done
    [ "$removed" = 1 ] || break
done

# One processor per file, local symbols out.
machos | while IFS= read -r -d '' f; do
    if [ "$ARCH" != universal ] && [ "$(lipo -archs "$f" 2>/dev/null | wc -w)" -gt 1 ]; then
        lipo -thin "$ARCH" "$f" -output "$f.thin" && mv "$f.thin" "$f"
    fi
    strip -x "$f" 2>/dev/null || true
done

# Everything the bundle refers to must still be inside it.
missing=0
while IFS= read -r -d '' f; do
    while read -r dep; do
        case "$dep" in
            @rpath/*|@executable_path/*|@loader_path/*)
                base=${dep##*/}
                if ! find "$CONTENTS/Frameworks" "$CONTENTS/PlugIns" -name "$base" -print -quit 2>/dev/null | grep -q .; then
                    echo "Missing in the bundle: $dep (from $f)" >&2
                    missing=1
                fi ;;
        esac
    done < <(deps "$f")
done < <(machos)
[ "$missing" = 0 ]

codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"

after=$(du -sk "$APP" | cut -f1)
echo "Bundle: $((before / 1024)) MB -> $((after / 1024)) MB"

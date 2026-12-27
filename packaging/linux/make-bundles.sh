#!/usr/bin/env bash
# Builds the self-contained Linux downloads: an AppImage and a tar.xz with the same content.
# Qt and its plugins are copied in, so nothing has to be installed on the user's system.
#
# Usage: make-bundles.sh <version> <arch: x86_64|aarch64> <build dir> <Qt prefix> <output dir>
#   e.g. make-bundles.sh 0.1.0 x86_64 build ~/Qt/6.8.3/gcc_64 dist
set -euo pipefail

SCRIPT=$(realpath "$0")

VERSION=$1
ARCH=$2
BUILD=$(realpath "$3")
QT_PREFIX=$(realpath "$4")
OUT=$(realpath -m "$5")
mkdir -p "$OUT"

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
APPDIR="$WORK/utau-floss"

# The same install tree as the other platforms, under usr/, plus the files AppImage needs at the root.
cmake --install "$BUILD" --prefix "$APPDIR/usr"
cp "$APPDIR/usr/share/applications/utau-rt.desktop" "$APPDIR/utau-rt.desktop"
cp "$APPDIR/usr/share/icons/hicolor/scalable/apps/utau-rt.svg" "$APPDIR/utau-rt.svg"

# linuxdeploy copies the shared libraries (Qt included) next to the program and writes the AppImage.
TOOLS="$WORK/tools"
mkdir -p "$TOOLS"
curl -fsSL -o "$TOOLS/linuxdeploy" \
    "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$ARCH.AppImage"
curl -fsSL -o "$TOOLS/linuxdeploy-plugin-qt" \
    "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-$ARCH.AppImage"
chmod +x "$TOOLS/linuxdeploy" "$TOOLS/linuxdeploy-plugin-qt"

# AppImage tools run from a FUSE mount; extract-and-run works on runners without FUSE.
export APPIMAGE_EXTRACT_AND_RUN=1
export PATH="$TOOLS:$QT_PREFIX/bin:$PATH"
# linuxdeploy looks for the Qt libraries (libQt6Network.so.6 and the others) in the library path.
export LD_LIBRARY_PATH="$QT_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QMAKE="$QT_PREFIX/bin/qmake"
# xcb is deployed by default; offscreen too, so the bundle can be started headless (CI smoke test).
export EXTRA_PLATFORM_PLUGINS="libqoffscreen.so"
export OUTPUT="$WORK/utau-floss-$VERSION-linux-$ARCH.AppImage"

(
    cd "$WORK"
    # First the libraries and Qt plugins only; the AppImage is written after the pruning below.
    linuxdeploy --appdir "$APPDIR" \
        --executable "$APPDIR/usr/bin/utau-rt" \
        --desktop-file "$APPDIR/utau-rt.desktop" \
        --icon-file "$APPDIR/utau-rt.svg" \
        --plugin qt
)

# Image formats the program never opens (the voicebank pictures are PNG, JPEG, GIF or BMP), and
# the libraries only they brought in.
for plugin in qtiff qwebp qwbmp qtga qpdf qjp2 qicns; do
    rm -f "$APPDIR"/usr/plugins/imageformats/lib${plugin}.so
done
for lib in libtiff libwebp libwebpdemux libwebpmux libsharpyuv libjbig libLerc libdeflate libQt6Pdf libjasper; do
    rm -f "$APPDIR"/usr/lib/${lib}.so*
done
# Qt's own translations: the program has its own (src/ui/app/Translator.cpp).
rm -rf "$APPDIR/usr/translations"
# The language data of ICU, which Qt brings in: only what the program needs. Before the AppImage is
# written, which copies no library that is already here.
icu=$(find "$APPDIR/usr/lib" -name 'libicudata.so.*' -type f)
if [ -n "$icu" ]; then
    python3 "$(dirname "$SCRIPT")/slim-icu.py" "$icu" "$WORK/icudata"
    mv "$WORK/icudata" "$icu"
fi
# Every program and library inside must still find what it links to.
missing=$(find "$APPDIR/usr" -type f \( -name '*.so*' -o -path '*/bin/*' \) -exec sh -c 'file -b "$1" | grep -q ELF && echo "$1"' _ {} \; |
    while read -r f; do LD_LIBRARY_PATH="$APPDIR/usr/lib" ldd "$f" 2>/dev/null | grep 'not found' | sed "s|^|$f: |"; done || true)
if [ -n "$missing" ]; then
    echo "Libraries missing after pruning:" >&2
    echo "$missing" >&2
    exit 1
fi

(
    cd "$WORK"
    linuxdeploy --appdir "$APPDIR" --output appimage
)
test -s "$OUTPUT"
if [ -n "$icu" ] && [ "$(stat -c %s "$icu")" -gt 10000000 ]; then
    echo "The complete ICU data came back while the AppImage was written" >&2
    exit 1
fi
mv "$OUTPUT" "$OUT/"

# The same tree as a tar.xz (smaller than gzip): extract it and run ./utau-floss/AppRun.
XZ_OPT="-9 -T0" tar -C "$WORK" -cJf "$OUT/utau-floss-$VERSION-linux-$ARCH.tar.xz" utau-floss

ls -l "$OUT"

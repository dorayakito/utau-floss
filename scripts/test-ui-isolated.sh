#!/usr/bin/env bash
# Runs UiTests without touching the program's real preferences. On macOS QSettings cannot be redirected,
# so the suite is built from a copy of the sources in which the preferences have another name.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISO="$REPO/build-ui-iso" # ignored by git (/build-*/)
COPY="$ISO/src-copy"
mkdir -p "$COPY"
rsync -a --delete --exclude '/.git' --exclude '/build' --exclude '/build-*' "$REPO/" "$COPY/"

pair='("utau-rt", "utau-rt"|QStringLiteral\("utau-rt"\), QStringLiteral\("utau-rt"\))'
{ grep -rlE "$pair" "$COPY/src" "$COPY/tests" || true; } | while read -r file; do
    sed -E "s/$pair/\"utau-scratch\", \"utau-scratch\"/g" "$file" >"$file.tmp" && mv "$file.tmp" "$file"
done
if grep -rnE "$pair" "$COPY/src" "$COPY/tests"; then
    echo "Isolation failed: the lines above still name the real preferences" >&2
    exit 1
fi

extra=()
yaml="$REPO/build/_deps/yaml-cpp-src"
[[ -d "$yaml" ]] && extra+=("-DFETCHCONTENT_SOURCE_DIR_YAML-CPP=$yaml")
cmake -S "$COPY" -B "$ISO/build" -DCMAKE_BUILD_TYPE=Release ${extra[@]+"${extra[@]}"} >"$ISO/build.log"
cmake --build "$ISO/build" --target utau_Ui_tests --parallel 4 >>"$ISO/build.log"
ctest --test-dir "$ISO/build" -R UiTests --output-on-failure

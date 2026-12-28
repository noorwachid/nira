#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${OUT_DIR:-${1:-$SCRIPT_DIR/../nirasea}}"
NIRA_BIN="${NIRA_BIN:-$SCRIPT_DIR/compiler/build/release/bin/nira}"

if [ ! -x "$NIRA_BIN" ]; then
	if command -v nira >/dev/null 2>&1; then
		NIRA_BIN="$(command -v nira)"
	else
		echo "error: nira compiler not found at $NIRA_BIN or in PATH" >&2
		exit 1
	fi
fi

PLATFORMS=("linux" "macos" "windows")

echo "==> Generating unity C sources in $OUT_DIR"
for platform in "${PLATFORMS[@]}"; do
	platform_dir="$OUT_DIR/$platform"
	mkdir -p "$platform_dir"
	echo "  -> $platform"
	"$NIRA_BIN" build --release --unity --emit-c --target "$platform" -o "$platform_dir/compiler.c" --working-directory "$SCRIPT_DIR/compiler"
	"$NIRA_BIN" build --release --unity --emit-c --target "$platform" -o "$platform_dir/ls.c" --working-directory "$SCRIPT_DIR/ls"
	"$NIRA_BIN" build --release --unity --emit-c --target "$platform" -o "$platform_dir/test.c" --working-directory "$SCRIPT_DIR/test"
done

echo ""
echo "Generated unity C files:"
for platform in "${PLATFORMS[@]}"; do
	echo "  $OUT_DIR/$platform/compiler.c"
	echo "  $OUT_DIR/$platform/ls.c"
	echo "  $OUT_DIR/$platform/test.c"
done
echo ""
echo "Compile on another machine with:"
echo "  Linux / macOS:"
echo "    gcc -O2 \"$OUT_DIR/<platform>/compiler.c\" -o nira -lm"
echo "    gcc -O2 \"$OUT_DIR/<platform>/ls.c\" -o nira-ls -lm"
echo "    gcc -O2 \"$OUT_DIR/<platform>/test.c\" -o nira-test -lm"
echo "  Windows:"
echo "    gcc -O2 \"$OUT_DIR/windows/compiler.c\" -o nira.exe"
echo "    gcc -O2 \"$OUT_DIR/windows/ls.c\" -o nira-ls.exe"
echo "    gcc -O2 \"$OUT_DIR/windows/test.c\" -o nira-test.exe"

CURRENT_DIR="$(pwd)"

echo -e "\n==> Commit the changes"
cd "$OUT_DIR" && git add . && git commit -m 'update toolkit' && cd "$CURRENT_DIR"

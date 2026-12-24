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

mkdir -p "$OUT_DIR"

echo "==> Generating unity C sources in $OUT_DIR"
"$NIRA_BIN" build --release --unity --emit-c -o "$OUT_DIR/compiler.c" --working-directory "$SCRIPT_DIR/compiler"
"$NIRA_BIN" build --release --unity --emit-c -o "$OUT_DIR/ls.c" --working-directory "$SCRIPT_DIR/ls"
"$NIRA_BIN" build --release --unity --emit-c -o "$OUT_DIR/test.c" --working-directory "$SCRIPT_DIR/test"

echo ""
echo "Generated unity C files:"
echo "  $OUT_DIR/compiler.c"
echo "  $OUT_DIR/ls.c"
echo "  $OUT_DIR/test.c"
echo ""
echo "Compile on another machine with:"
echo "  gcc -O2 \"$OUT_DIR/compiler.c\" -o nira -lm"
echo "  gcc -O2 \"$OUT_DIR/ls.c\" -o nira-ls -lm"
echo "  gcc -O2 \"$OUT_DIR/test.c\" -o nira-test -lm"

CURRENT_DIR="$(pwd)"

echo -e "\n==> Commit the changes"
cd $OUT_DIR && git add . && git commit -m 'update toolkit' && cd $CURRENT_DIR

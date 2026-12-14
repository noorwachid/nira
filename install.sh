#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PREFIX="${PREFIX:-$HOME/.local}"
BIN_DIR="$PREFIX/bin"
RUNTIME_DIR="$PREFIX/share/nira/runtime"
STAGE_COMPILER="$SCRIPT_DIR/compiler/build/release/bin/nira"

if [ ! -x "$STAGE_COMPILER" ]; then
	if command -v nira >/dev/null 2>&1; then
		STAGE_COMPILER="$(command -v nira)"
	else
		echo "error: bootstrap nira compiler not found at $STAGE_COMPILER or in PATH" >&2
		exit 1
	fi
fi

CC_BIN=""
if command -v gcc >/dev/null 2>&1; then
	CC_BIN="gcc"
elif command -v clang >/dev/null 2>&1; then
	CC_BIN="clang"
else
	echo "error: no C compiler (gcc or clang) found in PATH" >&2
	exit 1
fi

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

RUNTIME_C_SHIMS=(
	"$SCRIPT_DIR/runtime/conv/c/conv_shim.c"
	"$SCRIPT_DIR/runtime/disk/c/linux_disk_shim.c"
	"$SCRIPT_DIR/runtime/io/c/linux_io_shim.c"
	"$SCRIPT_DIR/runtime/process/c/linux_process_shim.c"
)

echo "==> Building standalone nira compiler..."
"$STAGE_COMPILER" build --release --emit-c -o "$TMP_DIR/nira.c" --working-directory "$SCRIPT_DIR/compiler"
"$CC_BIN" -O2 -rdynamic "$TMP_DIR/nira.c" "${RUNTIME_C_SHIMS[@]}" -o "$TMP_DIR/nira" -lm

echo "==> Building standalone nira-ls language server..."
"$TMP_DIR/nira" build --release --emit-c -o "$TMP_DIR/nira-ls.c" --working-directory "$SCRIPT_DIR/ls"
"$CC_BIN" -O2 -rdynamic "$TMP_DIR/nira-ls.c" "${RUNTIME_C_SHIMS[@]}" -o "$TMP_DIR/nira-ls" -lm

echo "==> Building standalone nira-test runner..."
"$TMP_DIR/nira" build --release --emit-c -o "$TMP_DIR/nira-test.c" --working-directory "$SCRIPT_DIR/test"
"$CC_BIN" -O2 -rdynamic "$TMP_DIR/nira-test.c" "${RUNTIME_C_SHIMS[@]}" -o "$TMP_DIR/nira-test" -lm

echo "==> Installing binaries to $BIN_DIR..."
mkdir -p "$BIN_DIR"
install -m 755 "$TMP_DIR/nira" "$BIN_DIR/nira"
install -m 755 "$TMP_DIR/nira-ls" "$BIN_DIR/nira-ls"
install -m 755 "$TMP_DIR/nira-test" "$BIN_DIR/nira-test"

echo "==> Installing runtime packages to $RUNTIME_DIR..."
rm -rf "$RUNTIME_DIR"
mkdir -p "$RUNTIME_DIR"
for pkg in "$SCRIPT_DIR"/runtime/*; do
	if [ -d "$pkg" ]; then
		pkg_name="$(basename "$pkg")"
		mkdir -p "$RUNTIME_DIR/$pkg_name"
		cp -r "$pkg"/* "$RUNTIME_DIR/$pkg_name/"
		rm -rf "$RUNTIME_DIR/$pkg_name/build"
	fi
done

if [ -d "$SCRIPT_DIR/test/common" ]; then
	mkdir -p "$RUNTIME_DIR/TestSuite"
	cp -r "$SCRIPT_DIR/test/common"/* "$RUNTIME_DIR/TestSuite/"
	rm -rf "$RUNTIME_DIR/TestSuite/build"
fi

echo ""
echo "Installed successfully:"
echo "  nira      -> $BIN_DIR/nira"
echo "  nira-ls   -> $BIN_DIR/nira-ls"
echo "  nira-test -> $BIN_DIR/nira-test"
echo "  runtime   -> $RUNTIME_DIR"

case ":$PATH:" in
	*":$BIN_DIR:"*) ;;
	*)
		echo ""
		echo "Note: add $BIN_DIR to your PATH (e.g. export PATH=\"$BIN_DIR:\$PATH\")"
		;;
esac

#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

UNAME_S="$(uname -s)"
case "$UNAME_S" in
	Linux*)
		HOST_PLATFORM="linux"
		;;
	Darwin*)
		HOST_PLATFORM="macos"
		;;
	MINGW*|MSYS*|CYGWIN*|Windows_NT*)
		HOST_PLATFORM="windows"
		;;
	*)
		echo "error: unsupported host OS: $UNAME_S" >&2
		exit 1
		;;
esac

EXE_EXT=""
LINK_LIBS=(-lm)
if [ "$HOST_PLATFORM" = "windows" ]; then
	EXE_EXT=".exe"
	LINK_LIBS=()
fi

USER_PREFIX="${PREFIX:-}"
PREFIX="${PREFIX:-$HOME/.local}"
BIN_DIR="$PREFIX/bin"
RUNTIME_DIR="$PREFIX/share/nira/runtime"
if [ "$HOST_PLATFORM" = "windows" ] && [ -z "$USER_PREFIX" ]; then
	if [ -n "${LOCALAPPDATA:-}" ]; then
		BIN_DIR="$LOCALAPPDATA/nira/bin"
		RUNTIME_DIR="$LOCALAPPDATA/nira/runtime"
	elif [ -n "${USERPROFILE:-}" ]; then
		BIN_DIR="$USERPROFILE/.local/bin"
		RUNTIME_DIR="$USERPROFILE/.local/share/nira/runtime"
	fi
fi

STAGE_COMPILER="$SCRIPT_DIR/compiler/build/debug/bin/nira${EXE_EXT}"
BOOTSTRAP_DIR="$SCRIPT_DIR/../nirasea"
BOOTSTRAP_C="$BOOTSTRAP_DIR/$HOST_PLATFORM/compiler.c"
BOOTSTRAP_C_LEGACY="$BOOTSTRAP_DIR/compiler.c"
BOOTSTRAP_REPO="https://github.com/noorwachid/nirasea.git"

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

if [ ! -x "$STAGE_COMPILER" ]; then
	if command -v nira >/dev/null 2>&1; then
		STAGE_COMPILER="$(command -v nira)"
	else
		if [ ! -e "$BOOTSTRAP_DIR" ]; then
			if ! command -v git >/dev/null 2>&1; then
				echo "error: git is required to clone $BOOTSTRAP_REPO" >&2
				exit 1
			fi
			echo "==> Cloning nirasea bootstrap compiler to $BOOTSTRAP_DIR..."
			git clone "$BOOTSTRAP_REPO" "$BOOTSTRAP_DIR"
		fi
		if [ ! -f "$BOOTSTRAP_C" ] && [ "$HOST_PLATFORM" = "linux" ] && [ -f "$BOOTSTRAP_C_LEGACY" ]; then
			BOOTSTRAP_C="$BOOTSTRAP_C_LEGACY"
		fi
		if [ -f "$BOOTSTRAP_C" ]; then
			echo "==> Bootstrapping nira compiler from $BOOTSTRAP_C..."
			"$CC_BIN" -O2 "$BOOTSTRAP_C" -o "$TMP_DIR/bootstrap-nira${EXE_EXT}" ${LINK_LIBS[@]+"${LINK_LIBS[@]}"}
			STAGE_COMPILER="$TMP_DIR/bootstrap-nira${EXE_EXT}"
		else
			echo "error: bootstrap nira compiler not found at $STAGE_COMPILER, in PATH, or at $BOOTSTRAP_C" >&2
			exit 1
		fi
	fi
fi

INSTALL_ARGS=()
if [ "$PREFIX" = "/usr/local" ]; then
	INSTALL_ARGS+=(--system)
fi

echo "==> Building and installing nira compiler..."
"$STAGE_COMPILER" install ${INSTALL_ARGS[@]+"${INSTALL_ARGS[@]}"} "$SCRIPT_DIR/compiler"

echo "==> Building and installing nira-ls language server..."
"$STAGE_COMPILER" install ${INSTALL_ARGS[@]+"${INSTALL_ARGS[@]}"} "$SCRIPT_DIR/ls"

echo "==> Building and installing nira-test runner..."
"$STAGE_COMPILER" install ${INSTALL_ARGS[@]+"${INSTALL_ARGS[@]}"} "$SCRIPT_DIR/test"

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
echo "  nira      -> $BIN_DIR/nira${EXE_EXT}"
echo "  nira-ls   -> $BIN_DIR/nira-ls${EXE_EXT}"
echo "  nira-test -> $BIN_DIR/nira-test${EXE_EXT}"
echo "  runtime   -> $RUNTIME_DIR"

case ":$PATH:" in
	*":$BIN_DIR:"*) ;;
	*)
		echo ""
		echo "Note: add $BIN_DIR to your PATH (e.g. export PATH=\"$BIN_DIR:\$PATH\")"
		;;
esac

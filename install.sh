#!/usr/bin/env bash
set -euo pipefail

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

NIRA_REPO="${NIRA_REPO:-https://github.com/noorwachid/nira.git}"
BOOTSTRAP_REPO="${BOOTSTRAP_REPO:-https://github.com/noorwachid/nirasea.git}"

install_tcc() {
	if [ "${NIRA_INSTALL_TCC:-1}" = "0" ] || command -v tcc >/dev/null 2>&1; then
		return 0
	fi

	local priv=()
	if [ "$HOST_PLATFORM" = "linux" ]; then
		if [ "$(id -u)" -ne 0 ]; then
			if command -v sudo >/dev/null 2>&1; then
				priv=(sudo)
			elif command -v doas >/dev/null 2>&1; then
				priv=(doas)
			else
				echo "note: skipping tcc installation (no root, sudo, or doas available)"
				return 0
			fi
		fi

		local mgr=""
		local cmd=()
		if command -v apt-get >/dev/null 2>&1; then
			mgr="apt-get"
			echo "==> Installing tcc via $mgr to speed up builds..."
			if ! ${priv[@]+"${priv[@]}"} apt-get install -y tcc; then
				${priv[@]+"${priv[@]}"} apt-get update && ${priv[@]+"${priv[@]}"} apt-get install -y tcc || echo "warning: failed to install tcc via $mgr; continuing without tcc" >&2
			fi
			return 0
		elif command -v pacman >/dev/null 2>&1; then
			mgr="pacman"
			cmd=(${priv[@]+"${priv[@]}"} pacman -S --noconfirm --needed tcc)
		elif command -v dnf >/dev/null 2>&1; then
			mgr="dnf"
			cmd=(${priv[@]+"${priv[@]}"} dnf install -y tcc)
		elif command -v zypper >/dev/null 2>&1; then
			mgr="zypper"
			cmd=(${priv[@]+"${priv[@]}"} zypper install -y tcc)
		elif command -v apk >/dev/null 2>&1; then
			mgr="apk"
			cmd=(${priv[@]+"${priv[@]}"} apk add tcc)
		elif command -v xbps-install >/dev/null 2>&1; then
			mgr="xbps-install"
			cmd=(${priv[@]+"${priv[@]}"} xbps-install -Sy tcc)
		else
			return 0
		fi

		echo "==> Installing tcc via $mgr to speed up builds..."
		"${cmd[@]}" || echo "warning: failed to install tcc via $mgr; continuing without tcc" >&2
	elif [ "$HOST_PLATFORM" = "macos" ]; then
		if command -v brew >/dev/null 2>&1; then
			echo "==> Installing tcc via brew to speed up builds..."
			brew install tcc || echo "warning: failed to install tcc via brew; continuing without tcc" >&2
		fi
	fi
}

install_tcc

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

SCRIPT_DIR=""
if [ -n "${BASH_SOURCE[0]:-}" ] && [ -f "${BASH_SOURCE[0]}" ]; then
	SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
fi

REPO_DIR=""
if [ -n "$SCRIPT_DIR" ] && [ -f "$SCRIPT_DIR/compiler/package.wk" ] && [ -d "$SCRIPT_DIR/runtime" ]; then
	REPO_DIR="$SCRIPT_DIR"
else
	if ! command -v git >/dev/null 2>&1; then
		echo "error: git is required to clone $NIRA_REPO" >&2
		exit 1
	fi
	REPO_DIR="$TMP_DIR/nira"
	echo "==> Cloning nira repository from $NIRA_REPO..."
	git clone --depth 1 "$NIRA_REPO" "$REPO_DIR"
fi

STAGE_COMPILER=""
LOCAL_DEBUG_COMPILER="$REPO_DIR/compiler/build/debug/bin/nira${EXE_EXT}"
if [ "${NIRA_BOOTSTRAP:-0}" != "1" ]; then
	if [ -x "$LOCAL_DEBUG_COMPILER" ]; then
		STAGE_COMPILER="$LOCAL_DEBUG_COMPILER"
	elif command -v nira >/dev/null 2>&1; then
		STAGE_COMPILER="$(command -v nira)"
	fi
fi

if [ -z "$STAGE_COMPILER" ]; then
	BOOTSTRAP_DIR="$REPO_DIR/../nirasea"
	if [ ! -d "$BOOTSTRAP_DIR" ]; then
		if ! command -v git >/dev/null 2>&1; then
			echo "error: git is required to clone $BOOTSTRAP_REPO" >&2
			exit 1
		fi
		BOOTSTRAP_DIR="$TMP_DIR/nirasea"
		echo "==> Cloning nirasea bootstrap compiler from $BOOTSTRAP_REPO..."
		git clone --depth 1 "$BOOTSTRAP_REPO" "$BOOTSTRAP_DIR"
	fi

	BOOTSTRAP_C="$BOOTSTRAP_DIR/$HOST_PLATFORM/compiler.c"
	BOOTSTRAP_C_LEGACY="$BOOTSTRAP_DIR/compiler.c"
	if [ ! -f "$BOOTSTRAP_C" ] && [ "$HOST_PLATFORM" = "linux" ] && [ -f "$BOOTSTRAP_C_LEGACY" ]; then
		BOOTSTRAP_C="$BOOTSTRAP_C_LEGACY"
	fi
	if [ ! -f "$BOOTSTRAP_C" ]; then
		echo "error: bootstrap compiler source not found at $BOOTSTRAP_C" >&2
		exit 1
	fi

	echo "==> Building bootstrap compiler from $BOOTSTRAP_C..."
	"$CC_BIN" -O2 "$BOOTSTRAP_C" -o "$TMP_DIR/bootstrap-nira${EXE_EXT}" ${LINK_LIBS[@]+"${LINK_LIBS[@]}"}
	STAGE_COMPILER="$TMP_DIR/bootstrap-nira${EXE_EXT}"
fi

INSTALL_ARGS=()
if [ "$PREFIX" = "/usr/local" ]; then
	INSTALL_ARGS+=(--system)
fi

echo "==> Building and installing nira compiler..."
"$STAGE_COMPILER" install ${INSTALL_ARGS[@]+"${INSTALL_ARGS[@]}"} "$REPO_DIR/compiler"

BUILT_COMPILER="$REPO_DIR/compiler/build/release/bin/nira${EXE_EXT}"
if [ -x "$BUILT_COMPILER" ]; then
	STAGE_COMPILER="$BUILT_COMPILER"
fi

echo "==> Building and installing nira-ls language server..."
"$STAGE_COMPILER" install ${INSTALL_ARGS[@]+"${INSTALL_ARGS[@]}"} "$REPO_DIR/ls"

echo "==> Building and installing nira-test runner..."
"$STAGE_COMPILER" install ${INSTALL_ARGS[@]+"${INSTALL_ARGS[@]}"} "$REPO_DIR/test"

echo "==> Installing runtime packages to $RUNTIME_DIR..."
rm -rf "$RUNTIME_DIR"
mkdir -p "$RUNTIME_DIR"
for pkg in "$REPO_DIR"/runtime/*; do
	if [ -d "$pkg" ]; then
		pkg_name="$(basename "$pkg")"
		mkdir -p "$RUNTIME_DIR/$pkg_name"
		cp -r "$pkg"/* "$RUNTIME_DIR/$pkg_name/"
		rm -rf "$RUNTIME_DIR/$pkg_name/build"
	fi
done

if [ -d "$REPO_DIR/test/common" ]; then
	mkdir -p "$RUNTIME_DIR/TestSuite"
	cp -r "$REPO_DIR/test/common"/* "$RUNTIME_DIR/TestSuite/"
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

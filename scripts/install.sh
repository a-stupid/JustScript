#!/usr/bin/env sh
# JustScript one-line installer (macOS / Linux / MSYS2 / WSL)
# Usage:
#   curl -fsSL https://raw.githubusercontent.com/a-stupid/JustScript/main/scripts/install.sh | sh
#   curl -fsSL https://raw.githubusercontent.com/a-stupid/JustScript/main/scripts/install.sh | sh -s -- --with-vsix
#   curl -fsSL https://raw.githubusercontent.com/a-stupid/JustScript/main/scripts/install.sh | sh -s -- --uninstall
set -eu

REPO="${JUST_REPO:-a-stupid/JustScript}"
REF="${JUST_REF:-main}"
WITH_VSIX="${JUST_INSTALL_VSIX:-0}"
DO_UNINSTALL=0
USER_PREFIX="${PREFIX:-}"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --with-vsix)
            WITH_VSIX=1
            ;;
        --uninstall)
            DO_UNINSTALL=1
            ;;
        --prefix)
            shift
            if [ "$#" -eq 0 ]; then
                echo "Error: --prefix requires a directory path" >&2
                exit 1
            fi
            USER_PREFIX="$1"
            ;;
        --prefix=*)
            USER_PREFIX="${1#--prefix=}"
            ;;
        --ref)
            shift
            if [ "$#" -eq 0 ]; then
                echo "Error: --ref requires a branch/tag name" >&2
                exit 1
            fi
            REF="$1"
            ;;
        -h|--help)
            cat <<'EOF'
JustScript Installer

Options:
  --prefix <dir>   Install directory (default: /opt/homebrew on Apple Silicon,
                   /usr/local if writable, otherwise ~/.local)
  --with-vsix      Also build & install the VS Code extension (.vsix)
  --ref <branch>   Git branch or tag to install (default: main)
  --uninstall      Remove installed JustScript files
  -h, --help       Show this help
EOF
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 1
            ;;
    esac
    shift
done

OS="$(uname -s 2>/dev/null || echo Unknown)"
ARCH="$(uname -m 2>/dev/null || echo unknown)"
EXE=""
case "$OS" in
    MINGW*|MSYS*|CYGWIN*)
        EXE=".exe"
        ;;
esac

# Choose sensible default PREFIX (never fails with permission denied)
if [ -n "$USER_PREFIX" ]; then
    INSTALL_PREFIX="$USER_PREFIX"
elif [ "$OS" = "Darwin" ] && [ -d "/opt/homebrew/bin" ] && [ -w "/opt/homebrew/bin" ]; then
    INSTALL_PREFIX="/opt/homebrew"
elif [ -d "/usr/local/bin" ] && [ -w "/usr/local/bin" ]; then
    INSTALL_PREFIX="/usr/local"
else
    INSTALL_PREFIX="$HOME/.local"
fi

if [ "$DO_UNINSTALL" = "1" ]; then
    echo "Uninstalling JustScript from $INSTALL_PREFIX..."
    rm -f "$INSTALL_PREFIX/bin/just$EXE" \
          "$INSTALL_PREFIX/bin/just-ls$EXE" \
          "$INSTALL_PREFIX/lib/libjustscript.a" \
          "$INSTALL_PREFIX/include/justscript.h" \
          "$INSTALL_PREFIX/lib/pkgconfig/justscript.pc"
    echo "[ok] Uninstalled JustScript from $INSTALL_PREFIX"
    exit 0
fi

# Check required build tools
if ! command -v make >/dev/null 2>&1; then
    echo "Error: 'make' is required to build JustScript." >&2
    if [ "$OS" = "Darwin" ]; then
        echo "Install Xcode Command Line Tools: xcode-select --install" >&2
    else
        echo "Install build tools (e.g. sudo apt-get install -y make clang)" >&2
    fi
    exit 1
fi

CC_BIN="${CC:-}"
if [ -z "$CC_BIN" ]; then
    if command -v clang >/dev/null 2>&1; then
        CC_BIN="clang"
    elif command -v gcc >/dev/null 2>&1; then
        CC_BIN="gcc"
    else
        echo "Error: A C23 compiler ('clang' recommended) is required." >&2
        if [ "$OS" = "Darwin" ]; then
            echo "Install Xcode Command Line Tools: xcode-select --install" >&2
        else
            echo "Install clang (e.g. sudo apt-get install -y clang)" >&2
        fi
        exit 1
    fi
fi

# Pick downloader (curl or wget)
DOWNLOADER=""
if command -v curl >/dev/null 2>&1; then
    DOWNLOADER="curl"
elif command -v wget >/dev/null 2>&1; then
    DOWNLOADER="wget"
else
    echo "Error: 'curl' or 'wget' is required." >&2
    exit 1
fi

TMP_DIR="$(mktemp -d 2>/dev/null || mktemp -d -t justscript)"
cleanup() {
    rm -rf "$TMP_DIR"
}
trap cleanup EXIT INT TERM

TAR_URL="https://github.com/$REPO/archive/refs/heads/$REF.tar.gz"
TAR_FILE="$TMP_DIR/justscript.tar.gz"

echo "==> Installing JustScript ($REPO @ $REF) for $OS ($ARCH)"
echo "==> Target prefix: $INSTALL_PREFIX"
echo "==> Downloading source archive..."
if [ "$DOWNLOADER" = "curl" ]; then
    curl -fsSL "$TAR_URL" -o "$TAR_FILE"
else
    wget -qO "$TAR_FILE" "$TAR_URL"
fi

echo "==> Extracting..."
tar -xzf "$TAR_FILE" -C "$TMP_DIR"
SRC_DIR="$(find "$TMP_DIR" -mindepth 1 -maxdepth 1 -type d | head -n 1)"
if [ -z "$SRC_DIR" ] || [ ! -f "$SRC_DIR/Makefile" ]; then
    echo "Error: Failed to locate extracted JustScript source directory." >&2
    exit 1
fi

echo "==> Building & installing with $CC_BIN..."
make -C "$SRC_DIR" CC="$CC_BIN" PREFIX="$INSTALL_PREFIX" install

if [ "$WITH_VSIX" = "1" ]; then
    if command -v python3 >/dev/null 2>&1; then
        echo "==> Building & installing VS Code extension (.vsix)..."
        make -C "$SRC_DIR" install-vsix
    else
        echo "Note: python3 not found; skipping VS Code .vsix build." >&2
    fi
fi

echo ""
echo "==> Verification:"
"$INSTALL_PREFIX/bin/just$EXE" --version

case ":$PATH:" in
    *":$INSTALL_PREFIX/bin:"*)
        echo "[ok] Ready! Try running: just --help"
        ;;
    *)
        echo ""
        echo "Note: '$INSTALL_PREFIX/bin' is not currently in your PATH."
        if [ "$OS" = "Darwin" ]; then
            echo "Add it to ~/.zshrc:"
            echo "  echo 'export PATH=\"$INSTALL_PREFIX/bin:\$PATH\"' >> ~/.zshrc && source ~/.zshrc"
        else
            echo "Add it to ~/.bashrc or ~/.zshrc:"
            echo "  export PATH=\"$INSTALL_PREFIX/bin:\$PATH\""
        fi
        ;;
esac

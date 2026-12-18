#!/bin/bash
# =============================================================================
# trusscli Build Script (macOS)
# =============================================================================
# Double-click this script to build trusscli (TrussC Hub GUI +
# the trusscli command-line tool — same binary, different entry points).
#
# NOTE: If macOS blocks this script, right-click and select "Open"
# =============================================================================

if [ "$(uname)" != "Darwin" ]; then
    echo "ERROR: This script is for macOS. On Linux use tools/build_linux.sh; on Windows use tools/build_win.bat."
    exit 1
fi

# Move to script directory
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

# Defaults preserve interactive builds.
NO_DEPS=false
NON_INTERACTIVE=false
NO_LAUNCH=false
JOBS=""
usage() {
    cat <<EOF
Usage: $0 [options]
  --no-deps          Skip dependency installation (no-op on macOS)
  --jobs N           Use N parallel build jobs (positive integer)
  --non-interactive  Decline installation prompts and skip close waits
  --no-launch        Do not launch the GUI after building
  -h, --help         Show this help
EOF
}
while [ "$#" -gt 0 ]; do
    case "$1" in
        --no-deps) NO_DEPS=true ;;
        --non-interactive) NON_INTERACTIVE=true ;;
        --no-launch) NO_LAUNCH=true ;;
        --jobs)
            if [[ ! "${2:-}" =~ ^[0-9]+$ || ! "${2:-}" =~ [1-9] ]]; then
                echo "ERROR: --jobs requires a positive integer." >&2
                usage
                exit 1
            fi
            JOBS="$2"
            shift
            ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: Unknown option: $1" >&2; usage; exit 1 ;;
    esac
    shift
done

echo "=========================================="
echo "  trusscli Build Script"
echo "=========================================="
echo ""

# Build the ordinary TrussC project beside this script.
SOURCE_DIR="$SCRIPT_DIR/trusscli"

# Create build folder
if [ ! -d "$SOURCE_DIR/build" ]; then
    echo "Creating build directory..."
    mkdir -p "$SOURCE_DIR/build"
fi

cd "$SOURCE_DIR/build"

# CMake configuration
# Pass configured launchers explicitly so restored CMake caches pick up CI's
# timing/cache launcher too (environment defaults apply only to a fresh cache).
LAUNCHER_ARGS=()
for lang in C CXX OBJC OBJCXX; do
    launcher_var="CMAKE_${lang}_COMPILER_LAUNCHER"
    if [ -n "${!launcher_var:-}" ]; then
        LAUNCHER_ARGS+=("-D${launcher_var}=${!launcher_var}")
    fi
done
echo "Running CMake..."
cmake .. -DCMAKE_BUILD_TYPE=MinSizeRel "${LAUNCHER_ARGS[@]}"
if [ $? -ne 0 ]; then
    echo ""
    echo "ERROR: CMake configuration failed!"
    echo "Please make sure CMake is installed."
    echo "  brew install cmake"
    echo ""
    if [ "$NON_INTERACTIVE" = false ]; then
        read -p "Press Enter to close..."
    fi
    exit 1
fi

# Build
# Unix Makefiles treats a bare --parallel as make -j (unlimited). Match the
# machine's CPU count by default, while honoring CMake's explicit job override.
if [ -z "$JOBS" ]; then
    JOBS="${CMAKE_BUILD_PARALLEL_LEVEL:-$(sysctl -n hw.ncpu)}"
fi
echo ""
echo "Building (parallel jobs: $JOBS)..."
cmake --build . --config MinSizeRel --parallel "$JOBS"
if [ $? -ne 0 ]; then
    echo ""
    echo "ERROR: Build failed!"
    echo ""
    if [ "$NON_INTERACTIVE" = false ]; then
        read -p "Press Enter to close..."
    fi
    exit 1
fi

# Keep the CLI entry point next to the app bundle.
rm -f "$SCRIPT_DIR/trusscli.app"
ln -sf "TrussC Hub.app/Contents/MacOS/TrussC Hub" "$SOURCE_DIR/bin/trusscli"

# Retire the old build directory after a successful build. The old output
# directory (tools/bin) is retired after the PATH step below.
if [ -d "$SCRIPT_DIR/build" ]; then
    rm -rf "$SCRIPT_DIR/build"
fi

# Install symlink to /usr/local/bin so trusscli is on PATH
# Skip only if it already points to THIS binary
BIN_TARGET="$SOURCE_DIR/bin/TrussC Hub.app/Contents/MacOS/TrussC Hub"
CURRENT_LINK=$(readlink /usr/local/bin/trusscli 2>/dev/null)
if [ "$CURRENT_LINK" = "$BIN_TARGET" ]; then
    INSTALL_PATH_LINK="skip"
elif [[ "$CURRENT_LINK" == "$SCRIPT_DIR/bin/"* ]]; then
    # The existing opt-in also covers moving this checkout's binary.
    if [ -w /usr/local/bin ] || [ "$NON_INTERACTIVE" = false ]; then
        INSTALL_PATH_LINK="y"
    else
        printf 'To migrate trusscli on PATH, run: sudo ln -sf "%s" /usr/local/bin/trusscli\n' "$BIN_TARGET"
        INSTALL_PATH_LINK="skip"
    fi
else
    echo ""
    if [ "$NON_INTERACTIVE" = false ]; then
        read -r -p "Add trusscli to PATH via /usr/local/bin? [y/N]: " INSTALL_PATH_LINK
    else
        INSTALL_PATH_LINK="n"
    fi
fi
case "$INSTALL_PATH_LINK" in
    [yY]|[yY][eE][sS])
        LINK_PATH="/usr/local/bin/trusscli"
        BIN_TARGET="$SOURCE_DIR/bin/TrussC Hub.app/Contents/MacOS/TrussC Hub"
        # /usr/local/bin may not exist on a clean Apple Silicon install
        if [ ! -d "/usr/local/bin" ]; then
            echo "  /usr/local/bin does not exist — creating it (requires sudo)."
            sudo mkdir -p /usr/local/bin
        fi
        if [ -w "/usr/local/bin" ]; then
            ln -sf "$BIN_TARGET" "$LINK_PATH"
        else
            echo "  /usr/local/bin requires sudo — you may be prompted for your password."
            sudo ln -sf "$BIN_TARGET" "$LINK_PATH"
        fi
        if [ $? -eq 0 ]; then
            echo "  Symlink: $LINK_PATH -> $BIN_TARGET"
        else
            echo "  ERROR: Failed to create symlink."
        fi
        ;;
    *)
        echo "Skipped PATH symlink installation."
        ;;
esac

# Retire the old output directory (tools/bin). If /usr/local/bin/trusscli
# still goes through it (the move above was skipped or failed, e.g. an
# unattended upgrade without write access to /usr/local/bin), keep it as
# links to the new build so trusscli stays on PATH; the next interactive
# build moves the PATH link and removes the folder.
OLD_BIN_DIR="$SCRIPT_DIR/bin"
if [ -e "$OLD_BIN_DIR" ] || [ -L "$OLD_BIN_DIR" ]; then
    rm -rf "$OLD_BIN_DIR"
    if [[ "$(readlink /usr/local/bin/trusscli 2>/dev/null)" == "$OLD_BIN_DIR/"* ]]; then
        mkdir -p "$OLD_BIN_DIR"
        ln -s "../trusscli/bin/TrussC Hub.app" "$OLD_BIN_DIR/TrussC Hub.app"
        ln -s "../trusscli/bin/trusscli" "$OLD_BIN_DIR/trusscli"
        echo "Kept tools/bin as links to tools/trusscli/bin until /usr/local/bin/trusscli is moved."
    fi
fi

# Enable shell tab completion
# Skip if already configured in shell rc file
# Use $SHELL (user's login shell), not $BASH_VERSION (script interpreter)
if echo "$SHELL" | grep -q 'zsh'; then
    SHELL_RC="$HOME/.zshrc"
    SHELL_TYPE="zsh"
else
    # Never create a bash login file that would shadow .bash_login or .profile.
    if [ -f "$HOME/.bash_profile" ]; then
        SHELL_RC="$HOME/.bash_profile"
    elif [ -f "$HOME/.bashrc" ]; then
        SHELL_RC="$HOME/.bashrc"
    else
        SHELL_RC=""
    fi
    SHELL_TYPE="bash"
fi

if [ -z "$SHELL_RC" ]; then
    echo "To enable tab completion, add this line to your shell rc file:"
    echo "eval \"\$(trusscli completion $SHELL_TYPE)\""
elif grep -q 'trusscli completion' "$SHELL_RC" 2>/dev/null; then
    echo "Shell completion already configured."
else
    echo ""
    if [ "$NON_INTERACTIVE" = false ]; then
        read -r -p "Enable tab completion for trusscli? [y/N]: " INSTALL_COMPLETION
    else
        INSTALL_COMPLETION="n"
    fi
    case "$INSTALL_COMPLETION" in
        [yY]|[yY][eE][sS])
            echo "" >> "$SHELL_RC"
            echo '# TrussC CLI tab completion' >> "$SHELL_RC"
            echo "eval \"\$(trusscli completion $SHELL_TYPE)\"" >> "$SHELL_RC"
            echo "  Added to $SHELL_RC — restart your shell or run: source $SHELL_RC"
            ;;
        *)
            echo "Skipped. To enable later: eval \"\$(trusscli completion $SHELL_TYPE)\""
            ;;
    esac
fi

echo ""
echo "=========================================="
echo "  Build completed successfully!"
echo "=========================================="
echo ""
if [ "$NO_LAUNCH" = false ]; then
    echo "Launching TrussC Hub..."
    open "$SOURCE_DIR/bin/TrussC Hub.app"
fi

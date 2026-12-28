#!/usr/bin/env bash
#
# Build the Remote Control plugin against the system fooyin (/usr/bin/fooyin).
#
# Usage:
#   ./scripts/build.sh            # Build only
#   ./scripts/build.sh --clean    # Remove the build dir first
#   ./scripts/build.sh --install  # Install to ~/.local/lib/fooyin/plugins after build
#
# The Ubuntu/Mint fooyin package does not ship development headers. Builds
# therefore use the matching SDK in FOOYIN_SDK, defaulting to:
#   /home/dewi/newhome/fooyin-0.16.2-dev
# That prefix is built from fooyin commit 400c61be7, the exact commit of the
# installed 0.16.2.g400c61be package. The installed plugin's RUNPATH is patched
# back to the package runtime library directory (/usr/lib/fooyin).
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$PROJECT_DIR/build"
PLUGIN_INSTALL_DIR="$HOME/.local/lib/fooyin/plugins"
SDK_PREFIX="${FOOYIN_SDK:-/home/dewi/newhome/fooyin-0.16.2-dev}"
RUNTIME_LIBRARY_DIR="/usr/lib/fooyin"

DO_CLEAN=false
DO_INSTALL=false
for arg in "$@"; do
    case "$arg" in
        --clean)   DO_CLEAN=true ;;
        --install) DO_INSTALL=true ;;
        --help|-h) grep '^#' "$0" | sed 's/^# \?//'; exit 0 ;;
        *) echo "Unknown argument: $arg" >&2; exit 1 ;;
    esac
done

if [[ ! -d "$SDK_PREFIX/lib/cmake/fooyin" ]]; then
    echo "Fooyin SDK not found at $SDK_PREFIX" >&2
    echo "Set FOOYIN_SDK to a prefix with lib/cmake/fooyin (see README)." >&2
    exit 1
fi

if $DO_CLEAN; then
    rm -rf "$BUILD_DIR"
fi

cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_PREFIX_PATH="$SDK_PREFIX" \
    -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR"

echo "Built: $BUILD_DIR/fyplugin_remotecontrolplugin.so"

if $DO_INSTALL; then
    mkdir -p "$PLUGIN_INSTALL_DIR"
    cp "$BUILD_DIR/fyplugin_remotecontrolplugin.so" "$PLUGIN_INSTALL_DIR/"
    # The SDK links against its own library dir; retarget to the package runtime.
    patchelf --set-rpath "$RUNTIME_LIBRARY_DIR" \
        "$PLUGIN_INSTALL_DIR/fyplugin_remotecontrolplugin.so"
    echo "Installed: $PLUGIN_INSTALL_DIR/fyplugin_remotecontrolplugin.so (rpath $RUNTIME_LIBRARY_DIR)"
fi

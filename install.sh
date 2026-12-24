#!/usr/bin/env bash
# ─────────────────────────────────────────────────────────────────────────────
# install.sh -- install Naomi for this user. No root; all under ~/.local.
#
#   ~/.local/lib/naomi/naomi   the binary
#   ~/.local/bin/naomi         a link to it, for the command line
#   ~/.local/share/...         desktop entry and icons (install-desktop.sh)
#
# Builds first (./build.sh is incremental). Safe while Naomi runs: the binary is
# replaced, not overwritten; quit and reopen Naomi to use the new one.
#
# ./install.sh --release    build an optimised copy in build-release/, install that
# ./install.sh --default    and make Naomi what opens text and code
# ./install.sh --uninstall  take it all out. The recent list stays
# (~/.local/share/naomi).
# ─────────────────────────────────────────────────────────────────────────────
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"

# --release (see above) may go anywhere on the line: note it, drop it from the
# options the rest of this script reads.
RELEASE=0
DEFAULT=()
BUILD_TREE=build
rel_args=()
for a in "$@"; do
    if [ "$a" = --release ]; then RELEASE=1; BUILD_TREE=build-release
    elif [ "$a" = --default ]; then DEFAULT=(--default)
    else rel_args+=("$a"); fi
done
set -- ${rel_args[@]+"${rel_args[@]}"}

# A build-release/ made in another folder (the project moved) makes CMake refuse.
# It is only a build folder: start it fresh.
if [ "$RELEASE" = 1 ] && [ -f build-release/CMakeCache.txt ]; then
    was="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' build-release/CMakeCache.txt)"
    if [ "$(realpath -m "$was")" != "$(realpath .)" ]; then
        echo "build-release/ was made for $was -- starting it fresh"
        rm -rf build-release
    fi
fi

LIB="$HOME/.local/lib/naomi"
BIN="$HOME/.local/bin"

if [ "${1:-}" = "--uninstall" ]; then
    ./install-desktop.sh --uninstall
    rm -f "$BIN/naomi"
    rm -rf "$LIB"
    echo ""
    echo "Naomi uninstalled. Kept: ~/.local/share/naomi (recents) and ~/.local/state/naomi (unsaved text, if any)."
    exit 0
fi

if [ "$RELEASE" = 1 ]; then
    [ "${SKIP_DEPS:-0}" = 1 ] || ./build.sh --deps
    cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
    cmake --build build-release --target naomi -j"$(nproc)"
else
    ./build.sh
fi
[ -f $BUILD_TREE/naomi ] || { echo "Missing $BUILD_TREE/naomi after the build." >&2; exit 1; }

mkdir -p "$LIB" "$BIN"
# Copy beside, then rename: a running Naomi keeps its old file, nothing is
# half-written ("Text file busy" never happens).
install -m 755 $BUILD_TREE/naomi "$LIB/.naomi.new" && mv -f "$LIB/.naomi.new" "$LIB/naomi"
ln -sfn "$LIB/naomi" "$BIN/naomi"
echo "Installed: $LIB/naomi, linked from $BIN/naomi"
case ":$PATH:" in *":$BIN:"*) ;; *) echo "Note: $BIN is not on your PATH, so typing 'naomi' won't find it yet." ;; esac
echo ""

APP_EXEC="$LIB/naomi" ./install-desktop.sh ${DEFAULT[@]+"${DEFAULT[@]}"}

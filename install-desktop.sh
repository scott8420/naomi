#!/usr/bin/env bash
# ─────────────────────────────────────────────────────────────────────────────
# install-desktop.sh -- make Naomi findable by GNOME: the .desktop entry (app
# grid, "Open With" for text and code) and the icons. Run by install.sh; alone,
# it points at the build tree's binary. All under ~/.local/share; no root.
# `--uninstall` takes it out.
# ─────────────────────────────────────────────────────────────────────────────
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"

APP_ID="io.github.scott8420.Naomi"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
APPS="$DATA/applications"
ICONS="$DATA/icons/hicolor/scalable/apps"
SYMBOLIC="$DATA/icons/hicolor/symbolic/apps"

refresh() {
    if command -v update-desktop-database >/dev/null; then update-desktop-database "$APPS" || true; fi
    if command -v gtk4-update-icon-cache >/dev/null; then gtk4-update-icon-cache -qtf "$DATA/icons/hicolor" || true; fi
}

if [ "${1:-}" = "--uninstall" ]; then
    rm -f "$APPS/$APP_ID.desktop" "$ICONS/$APP_ID.svg" "$SYMBOLIC/$APP_ID-symbolic.svg"
    refresh
    echo "Removed Naomi's desktop entry and icons."
    exit 0
fi

APP_EXEC="${APP_EXEC:-$(pwd)/build/naomi}"
if [ ! -x "$APP_EXEC" ]; then
    echo "No binary at $APP_EXEC -- run ./build.sh (or ./install.sh) first." >&2
    exit 1
fi

mkdir -p "$APPS" "$ICONS" "$SYMBOLIC"
sed "s|@EXEC@|$APP_EXEC|g" "data/$APP_ID.desktop.in" > "$APPS/$APP_ID.desktop"
cp "data/$APP_ID.svg" "$ICONS/$APP_ID.svg"
cp resources/icons/scalable/apps/naomi-logo-symbolic.svg "$SYMBOLIC/$APP_ID-symbolic.svg"
refresh

echo "Installed:"
echo "  $APPS/$APP_ID.desktop"
echo "  $ICONS/$APP_ID.svg"

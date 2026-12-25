#!/usr/bin/env bash
# ─────────────────────────────────────────────────────────────────────────────
# install-desktop.sh -- make Naomi findable by GNOME: the .desktop entry (app
# grid, "Open With" for text and code), the icons, and the kind of file that
# NAME.naomi is, so that a double click opens the project. Run by install.sh; alone,
# it points at the build tree's binary. All under ~/.local/share; no root.
# `--uninstall` takes it out.
# `--default` also makes Naomi what opens text and code, for you alone. Web
# pages and pictures (HTML, SVG) stay with the program that shows them.
# ─────────────────────────────────────────────────────────────────────────────
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"

APP_ID="io.github.scott8420.Naomi"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
APPS="$DATA/applications"
ICONS="$DATA/icons/hicolor/scalable/apps"
SMALL="$DATA/icons/hicolor/16x16/apps"
SYMBOLIC="$DATA/icons/hicolor/symbolic/apps"
KINDS="$DATA/mime"

refresh() {
    if command -v update-mime-database >/dev/null && [ -d "$KINDS/packages" ]; then update-mime-database "$KINDS" || true; fi
    if command -v update-desktop-database >/dev/null; then update-desktop-database "$APPS" || true; fi
    if command -v gtk4-update-icon-cache >/dev/null; then gtk4-update-icon-cache -qtf "$DATA/icons/hicolor" || true; fi
}

if [ "${1:-}" = "--uninstall" ]; then
    rm -f "$APPS/$APP_ID.desktop" "$ICONS/$APP_ID.svg" "$SMALL/$APP_ID.svg" "$SYMBOLIC/$APP_ID-symbolic.svg" "$KINDS/packages/$APP_ID.xml"
    refresh
    echo "Removed Naomi's desktop entry and icons."
    exit 0
fi

APP_EXEC="${APP_EXEC:-$(pwd)/build/naomi}"
if [ ! -x "$APP_EXEC" ]; then
    echo "No binary at $APP_EXEC -- run ./build.sh (or ./install.sh) first." >&2
    exit 1
fi

mkdir -p "$APPS" "$ICONS" "$SMALL" "$SYMBOLIC" "$KINDS/packages"
sed "s|@EXEC@|$APP_EXEC|g" "data/$APP_ID.desktop.in" > "$APPS/$APP_ID.desktop"
cp "data/$APP_ID.svg" "$ICONS/$APP_ID.svg"
cp "data/$APP_ID-16.svg" "$SMALL/$APP_ID.svg"   # drawn plainer: the border would blur
cp resources/icons/scalable/apps/naomi-logo-symbolic.svg "$SYMBOLIC/$APP_ID-symbolic.svg"
cp "data/$APP_ID.xml" "$KINDS/packages/$APP_ID.xml"
refresh

echo "Installed:"
echo "  $APPS/$APP_ID.desktop"
echo "  $ICONS/$APP_ID.svg"

if [ "${1:-}" = "--default" ]; then
    if ! command -v xdg-mime >/dev/null; then
        echo "xdg-mime is missing, so Naomi is not the default yet (it is in xdg-utils)." >&2
        exit 1
    fi
    types="$(sed -n 's/^MimeType=//p' "data/$APP_ID.desktop.in" | tr ';' '\n' | grep -vxE 'text/html|')"
    # shellcheck disable=SC2086  # a list of types, one word each
    xdg-mime default "$APP_ID.desktop" $types
    echo ""
    echo "Naomi now opens text and code. To choose another: right click a file, Open With."
fi

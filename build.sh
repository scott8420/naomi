#!/usr/bin/env bash
# Naomi build. Deps (Ubuntu/Debian): libgtkmm-4.0-dev libgtksourceview-5-dev libwebkitgtk-6.0-dev libvte-2.91-gtk4-dev libmd4c-dev libspdlog-dev cmake g++.
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"

# ── Dependencies ──────────────────────────────────────────────────────────────
# If something the build needs is missing, say what it is and print the line
# that installs it. This never installs anything itself.
#   ./build.sh --deps        only check; lists the optional extras too
#   SKIP_DEPS=1 ./build.sh   build without checking
# req/opt | test (any one passing will do) | what it is | Fedora | Debian/Ubuntu | Arch
DEPS=(
    "req|cmd:cmake|cmake (runs the build)|cmake|cmake|cmake"
    "req|cmd:c++|a C++ compiler|gcc-c++|g++|gcc"
    "req|cmd:make,cmd:ninja|make|make|make|make"
    "req|cmd:pkg-config|pkg-config (finds libraries)|pkgconf-pkg-config|pkg-config|pkgconf"
    "req|cmd:glib-compile-resources|GLib tools (pack the icons)|glib2-devel|libglib2.0-dev-bin|glib2-devel"
    "req|pc:gtkmm-4.0|gtkmm 4 (the windows and buttons)|gtkmm4.0-devel|libgtkmm-4.0-dev|gtkmm-4.0"
    "req|pc:gtksourceview-5|GtkSourceView 5 (colours the code)|gtksourceview5-devel|libgtksourceview-5-dev|gtksourceview5"
    "req|pc:libpcre2-8|PCRE2 (finds text; GLib uses it too)|pcre2-devel|libpcre2-dev|pcre2"
    "req|pc:spdlog,hdr:spdlog/spdlog.h|spdlog (logging)|spdlog-devel|libspdlog-dev|spdlog"
    "req|pc:md4c|md4c (reads Markdown)|md4c-devel|libmd4c-dev|md4c"
    "req|pc:webkitgtk-6.0|WebKitGTK 6 (shows the preview)|webkitgtk6.0-devel|libwebkitgtk-6.0-dev|webkitgtk-6.0"
    "req|pc:vte-2.91-gtk4|VTE for GTK 4 (the terminal)|vte291-gtk4-devel|libvte-2.91-gtk4-dev|vte4"
    "opt|cmd:clangd|clangd (marks errors in C and C++ while you type)|clang-tools-extra|clangd|clang"
    "opt|cmd:gopls|gopls (the same in Go)|gopls|gopls|gopls"
    "opt|cmd:go|go (gopls needs it)|golang|golang-go|go"
    "opt|cmd:bash-language-server|bash-language-server (knows the names in shell scripts)|nodejs-bash-language-server|-|bash-language-server"
    "opt|cmd:shellcheck|ShellCheck (finds the errors in shell scripts)|ShellCheck|shellcheck|shellcheck"
    "opt|cmd:pylsp|pylsp (knows the names in Python)|python3-lsp-server|python3-pylsp|python-lsp-server"
    "opt|cmd:pyflakes,cmd:pyflakes3|pyflakes (finds the errors in Python)|python3-pyflakes|python3-pyflakes|python-pyflakes"
    "opt|cmd:gdb|gdb (runs a program step by step)|gdb|gdb|gdb"
    "opt|cmd:clang-format|clang-format (formats C and C++)|clang-tools-extra|clang-format|clang"
    "opt|cmd:black|black (formats Python)|black|black|python-black"
    "opt|cmd:shfmt|shfmt (formats shell scripts)|-|shfmt|shfmt"
    "opt|cmd:cmake-format|cmake-format (formats CMake)|cmakelang|cmake-format|-"
    "opt|cmd:jq|jq (formats JSON)|jq|jq|jq"
    "opt|cmd:xmllint|xmllint (formats XML and SVG)|libxml2|libxml2-utils|libxml2"
)

dep_found() {   # dep_found "kind:name,kind:name" -- true if any one is here
    local t m IFS=,
    for t in $1; do
        case $t in
            cmd:*)  if command -v "${t#cmd:}" >/dev/null 2>&1; then return 0; fi ;;
            pc:*)   if pkg-config --exists "${t#pc:}" >/dev/null 2>&1; then return 0; fi ;;
            hdr:*)  if echo "#include <${t#hdr:}>" | "${CXX:-c++}" -E -x c++ - >/dev/null 2>&1; then return 0; fi ;;
            perl:*) m="${t#perl:}"
                    if perl -e "use ${m// /; use };" >/dev/null 2>&1; then return 0; fi ;;
        esac
    done
    return 1
}

check_deps() {   # check_deps req|opt -- lists what's missing; true if nothing is
    local want=$1 col=0 tool="" ids="" row need test what fed deb arch pkg
    local lacking=() pkgs=()
    if [ -r /etc/os-release ]; then ids=" $(. /etc/os-release; echo "${ID:-} ${ID_LIKE:-}") "; fi
    case $ids in
        *" fedora "*|*" rhel "*)   tool="sudo dnf install"; col=1 ;;
        *" debian "*|*" ubuntu "*) tool="sudo apt install"; col=2 ;;
        *" arch "*)                tool="sudo pacman -S --needed"; col=3 ;;
    esac
    for row in "${DEPS[@]}"; do
        IFS='|' read -r need test what fed deb arch <<< "$row"
        if [ "$need" != "$want" ] || dep_found "$test"; then continue; fi
        case $col in 1) pkg=$fed ;; 2) pkg=$deb ;; 3) pkg=$arch ;; *) pkg="-" ;; esac
        if [ $col != 0 ] && [ "$pkg" = "-" ]; then what="$what -- not packaged for this system"; fi
        lacking+=("$what")
        if [ "$pkg" != "-" ] && [[ " ${pkgs[*]-} " != *" $pkg "* ]]; then pkgs+=("$pkg"); fi
    done
    if [ ${#lacking[@]} -eq 0 ]; then return 0; fi
    echo ""
    if [ "$want" = req ]; then echo "Naomi needs these before it can build:"
    else echo "Optional -- Naomi builds without these, but does more with them:"; fi
    echo ""
    printf '    %s\n' "${lacking[@]}"
    echo ""
    if [ ${#pkgs[@]} -gt 0 ]; then
        echo "To install:"
        echo ""
        echo "    $tool ${pkgs[*]}"
        echo ""
    elif [ $col = 0 ]; then
        echo "Install the development packages for these with your system's package manager."
        echo ""
    fi
    return 1
}

if [ "${1:-}" = "--deps" ]; then
    ok=0
    if check_deps req; then echo "Naomi: everything needed to build is installed."; else ok=1; fi
    check_deps opt || true
    exit $ok
elif [ "${SKIP_DEPS:-0}" != 1 ] && ! check_deps req; then
    echo "Then run this again. (Nothing was installed or built."
    echo "To build without this check: SKIP_DEPS=1 ./build.sh)"
    exit 1
fi
# ──────────────────────────────────────────────────────────────────────────────

cmake -B build
cmake --build build -- -j"$(nproc)"
echo ""
echo "Built: ./build/naomi  and  ./build/naomi_selftest"
echo "Smoke: ./build/naomi_selftest"

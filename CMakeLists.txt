cmake_minimum_required(VERSION 3.20)
project(naomi VERSION 0.24.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTKMM REQUIRED IMPORTED_TARGET gtkmm-4.0)
pkg_check_modules(GTKSOURCE REQUIRED IMPORTED_TARGET gtksourceview-5)
pkg_check_modules(PCRE2 REQUIRED IMPORTED_TARGET libpcre2-8)   # GLib brings it: no new package
pkg_check_modules(MD4C REQUIRED IMPORTED_TARGET md4c)
pkg_check_modules(WEBKIT REQUIRED IMPORTED_TARGET webkitgtk-6.0>=2.40)
pkg_check_modules(VTE REQUIRED IMPORTED_TARGET vte-2.91-gtk4>=0.76)
find_package(spdlog REQUIRED)

# ── naomi_core -- everything with a rule in it, and no GTK ─────────────────────
# No gtkmm on this library's link line, BY DESIGN: a stray UI include under
# core/ fails to compile, so the core stays testable without a display.
add_library(naomi_core STATIC
    src/core/TextCodec.cpp     # bytes <-> text: encoding, BOM, line endings
    src/core/TextFile.cpp      # reading a file; saving it without losing it
    src/core/DiskNews.cpp      # something else wrote to an open file: what to do
    src/core/Unsaved.cpp       # unsaved text, kept where a crash can't reach it
    src/core/OpenTarget.cpp    # FILE:LINE
    src/core/Document.cpp      # open / untitled / dirty, the title
    src/core/Recents.cpp
    src/core/Palette.cpp       # the palette file: names -> the code's colours
    src/core/PaletteShelf.cpp  # which palettes there are; copying a shipped one
    src/core/Settings.cpp      # settings.json
    src/core/Files.cpp         # new, rename, duplicate, Trash; never over anything
    src/core/Search.cpp        # what matches, in a text and across the folder; what a replace changes
    src/core/Diff.cpp          # one text to another in small edits
    src/core/Compare.cpp       # two texts side by side, row by row; what is Plunk's
    src/core/Proc.cpp          # the one door for running a program
    src/core/Spawn.cpp         # starting it: Proc's and Talk's
    src/core/Talk.cpp          # one that is kept running and spoken to
    src/core/Rpc.cpp           # message after message on its pipe (LSP, DAP)
    src/core/Servers.cpp       # which language server for what, and how a file is built
    src/core/Lsp.cpp           # the conversation with one
    src/core/Lsp_answers.cpp   # what it is asked, and what its answers say
    src/core/Lsp_offers.cpp    # what it says could be written next
    src/core/Completion.cpp    # when to offer that, what fits, and what taking it writes
    src/core/Dap.cpp           # the conversation with gdb
    src/core/DapLook.cpp       # what the variables are worth: DapLook.py, which gdb runs
    src/core/DebugPlan.cpp     # the breakpoints, and which program
    src/core/Git.cpp           # the branch, what changed since the last commit, and what it was
    src/core/FileInfo.cpp      # what there is to know about one file
    src/core/Project.cpp       # what the open folder is, its papers, and its build, selftest and install
    src/core/BuildLog.cpp      # what a build says, and the errors in it
    src/core/Terminal.cpp      # which shell, where, whose a key is, what runs in it
    src/core/Formatters.cpp    # which one for which language, and whether to believe it
    src/core/Contents.cpp      # replacing inside files; never one that changed since
    src/core/Choices.cpp       # all three of those behind one undo journal
    src/core/Workspace.cpp     # the open folder and the tree's rows
    src/core/QuickOpen.cpp     # part of a name -> the file you meant
    src/core/LineEdits.cpp     # comment, duplicate, "120:7"
    src/core/EditorConfig.cpp  # what a project's .editorconfig asks of a file
    src/core/Languages.cpp     # the ones chosen by hand
    src/core/ProjectFile.cpp   # name.naomi: a folder, its own settings, its tabs
    src/core/Session.cpp       # the folder and tabs, as you left them
    src/core/Markdown.cpp      # to HTML, and which line each piece came from
    src/core/Preview.cpp       # which files have one; what a link in it means
    src/core/About.cpp         # what it is built with, what it runs on, the text for a report
    src/core/Shortcuts.cpp     # one list: the keys, and the window that shows them
)
target_include_directories(naomi_core PUBLIC include)
target_include_directories(naomi_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_link_libraries(naomi_core PRIVATE PkgConfig::PCRE2 PkgConfig::MD4C)
# The script Naomi gives to gdb, as a C++ string.
file(READ src/core/DapLook.py NAOMI_DAPLOOK)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/made/DapLook.py.inc" CONTENT "R\"naomi(\${NAOMI_DAPLOOK})naomi\"\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/core/DapLook.py)
target_include_directories(naomi_core PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/made")

# ── Headless selftest ──────────────────────────────────────────────────────────
add_executable(naomi_selftest
    tests/selftest.cpp
    tests/test_textcodec.cpp
    tests/test_textfile.cpp
    tests/test_unsaved.cpp
    tests/test_app.cpp
    tests/test_about.cpp
    tests/test_palette.cpp
    tests/test_settings.cpp
    tests/test_projectfile.cpp
    tests/test_files.cpp
    tests/test_folder.cpp
    tests/test_search.cpp
    tests/test_replace.cpp
    tests/test_format.cpp
    tests/test_build.cpp
    tests/test_terminal.cpp
    tests/test_git.cpp
    tests/test_compare.cpp
    tests/test_help.cpp
    tests/test_names.cpp
    tests/test_offers.cpp
    tests/test_languages.cpp
    tests/test_debug.cpp
    tests/test_info.cpp
    tests/test_edit.cpp
    tests/test_preview.cpp
    tests/test_undo.cpp
    tests/Stones.cpp           # the undo journal's demo model
)
target_include_directories(naomi_selftest PRIVATE tests third_party)
target_link_libraries(naomi_selftest PRIVATE naomi_core)
target_compile_definitions(naomi_selftest PRIVATE NAOMI_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# ── Resources: the skin, the palettes, the icon ────────────────────────────
# Packed into the binary by glib-compile-resources. The generated file is C, so
# naomi_resources_get_resource() has C linkage, matching App.cpp's prototype.
find_program(GLIB_COMPILE_RESOURCES glib-compile-resources REQUIRED)
set(NAOMI_RESOURCES_C "${CMAKE_CURRENT_BINARY_DIR}/naomi-resources.c")
add_custom_command(
    OUTPUT  "${NAOMI_RESOURCES_C}"
    COMMAND "${GLIB_COMPILE_RESOURCES}" --target "${NAOMI_RESOURCES_C}"
            --generate-source --c-name naomi_resources naomi.gresource.xml
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    DEPENDS resources/naomi.gresource.xml
            resources/naomi.css
            resources/palettes/dusk.css
            resources/palettes/harbor.css
            resources/palettes/morning.css
            resources/palettes/midnight.css
            resources/palettes/forest.css
            resources/palettes/ember.css
            resources/palettes/graphite.css
            resources/palettes/ink.css
            resources/palettes/sky.css
            resources/palettes/sand.css
            resources/palettes/silver.css
            resources/preview/page.css
            resources/preview/page.js
            LICENSE
            data/io.github.scott8420.Naomi.svg
            resources/icons/scalable/apps/naomi-logo-symbolic.svg
    COMMENT "Packing the resources"
    VERBATIM)

# ── naomi -- the GTK app ───────────────────────────────────────────────────────
add_executable(naomi
    ${NAOMI_RESOURCES_C}
    src/main.cpp
    src/App.cpp
    src/Look.cpp
    src/Palettes.cpp           # wearing a palette, and watching its file
    # Shell is one class in several files, by category: the index is Shell.hpp.
    src/Shell.cpp
    src/Shell_zones.cpp
    src/Shell_bindings.cpp
    src/Shell_handlers.cpp
    src/Shell_files.cpp
    src/Shell_tabs.cpp
    src/Shell_folder.cpp
    src/Shell_project.cpp
    src/Shell_edit.cpp
    src/Shell_find.cpp
    src/Shell_build.cpp
    src/Shell_debug.cpp
    src/Shell_look.cpp
    src/Shell_terminal.cpp
    src/Shell_format.cpp
    src/Shell_git.cpp
    src/Shell_compare.cpp
    src/Shell_help.cpp
    src/Shell_names.cpp
    src/Shell_disk.cpp
    src/Shell_info.cpp
    src/Shell_preview.cpp
    src/Shell_helpers.cpp
    src/Tab.cpp
    src/NoticeBar.cpp          # what a tab has to say about its file
    src/DiskWatch.cpp          # something wrote to it
    src/GitWatch.cpp           # what git says, kept up to date
    src/FolderPane.cpp         # the tree; follows the disk
    src/FolderPane_menu.cpp    # its menu, and the box that asks for a name
    src/QuickOpenBox.cpp       # Ctrl+P
    src/FormatRun.cpp          # core/Formatters on a thread
    src/FindBar.cpp            # Ctrl+F, Ctrl+H
    src/SearchPane.cpp         # Ctrl+Shift+F: the folder, on a thread
    src/InfoPane.cpp           # Shift+F9: about the selected file
    src/ComparePane.cpp        # the last commit beside the text
    src/BuildPane.cpp          # Ctrl+Shift+B: the project's scripts, and their errors
    src/DebugPane.cpp          # F5: the program being debugged
    src/VarsPane.cpp           # in it: the watch list and the variables
    src/CallsPane.cpp          # in it: the call stack
    src/TerminalPane.cpp       # Ctrl+`: the only file that includes vte/; ProgramView is in it too
    src/Trash.cpp              # the desktop's Trash, for core/Files
    src/EditorPane.cpp         # the only file that includes gtksourceview/
    src/EditorPane_text.cpp    # its other half: scrolling, selecting, changing
    src/EditorPane_faults.cpp  # the errors in it, underlined
    src/EditorPane_names.cpp   # what there is to know of a name in it
    src/EditorPane_stops.cpp   # the breakpoints
    src/EditorPane_offers.cpp  # what could be written next: when, and taking it
    src/OfferBox.cpp           # the list of that
    src/LanguageHelp.cpp       # the servers the open files need
    src/GoBar.cpp              # Ctrl+G
    src/RenameBar.cpp          # F2
    src/LanguageBox.cpp        # Ctrl+Shift+L
    src/PreviewPane.cpp        # the only file that includes webkit/
    src/WelcomePage.cpp
    src/AboutWindow.cpp
    src/SettingsWindow.cpp
    src/ShortcutsDialog.cpp
    src/Registry.cpp
    src/Log.cpp
)
target_link_libraries(naomi PRIVATE naomi_core PkgConfig::GTKMM PkgConfig::GTKSOURCE PkgConfig::WEBKIT PkgConfig::VTE spdlog::spdlog)
target_compile_definitions(naomi PRIVATE NAOMI_VERSION="${PROJECT_VERSION}")

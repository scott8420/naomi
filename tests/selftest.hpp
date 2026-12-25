#pragma once
#include <string>

// The headless harness. One file per subject; selftest.cpp calls them in turn.
void check(const std::string& name, bool ok, const std::string& detail = "");
void skip(const std::string& name, const std::string& because);

void test_text_codec();   // test_textcodec.cpp   bytes <-> text
void test_text_file();    // test_textfile.cpp    reading and saving real files
void test_unsaved();      // test_unsaved.cpp     text kept through a crash; files changed underneath a tab
void test_app();          // test_app.cpp         FILE:LINE, titles, recents, shortcuts, the skin
void test_about();        // test_about.cpp       the versions, the text for a report, the licence
void test_palette();      // test_palette.cpp     the palette file, its scheme, the shelf
void test_settings();     // test_settings.cpp    settings.json
void test_project_file();   // test_projectfile.cpp  name.naomi, its settings over yours, its build command
void test_files();        // test_files.cpp       every choice behind undo; new, rename, duplicate, Trash
void test_folder();       // test_folder.cpp      the tree, quick open, the session
void test_search();        // test_search.cpp      what matches; the folder; what a replace would change
void test_replace();       // test_replace.cpp     replacing inside files, tabs included, and its undo
void test_format();        // test_format.cpp      running a program, small edits, each tool's answer
void test_build();         // test_build.cpp       a project's scripts, live output, errors to places, edited since
void test_terminal();      // test_terminal.cpp    whose a key is, where the shell starts, what runs in it
void test_git();           // test_git.cpp         the branch, the marks, the last commit's text; a repository that bites
void test_compare();       // test_compare.cpp     two texts side by side; what is Plunk's
void test_help();
void test_languages();     // test_languages.cpp   Go, shell and Python, with their real servers
void test_names();          // test_help.cpp        language servers: slow, wedged, crashed, and the real clangd
void test_offers();         // test_offers.cpp      what could be written next: when, which, and what taking it writes
int  fake_server(const std::string& mode);   // and what it talks to: this program again
void test_debug();         // test_debug.cpp       breakpoints, the program, and a real gdb
int  fake_gdb(const std::string& mode);
void test_info();          // test_info.cpp        what the info panel says of a file
void test_edit();          // test_edit.cpp        comment, duplicate, .editorconfig, languages by hand
void test_preview();       // test_preview.cpp     Markdown to HTML and its lines, links, what a page asks for
void test_undo();         // test_undo.cpp        the journal, on the seed's demo model

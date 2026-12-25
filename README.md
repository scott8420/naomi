# Naomi

A code editor for GNOME, in our own skin: dark, colourful, and restyled with
one CSS file.

- Opens a file, a folder or a whole project workspace.
- Colours your code, and formats it with each language's own standard tool.
- Shows Markdown and HTML beside the text.
- One palette file colours the window, the code and the preview. Save it and
  the app repaints.

**Status:** it opens files and a folder, colours them, saves them safely, finds
and replaces, goes to definitions and renames in C, C++, Go, Python and shell scripts, formats, builds, debugs, has a terminal, marks what changed in git, wears a palette, shows Markdown, HTML and SVG beside the text,
and keeps what you haven't saved through a crash.

## The folder

`naomi FOLDER` or `Ctrl+Shift+O` opens one; `F9` hides it. Right click for new,
rename, duplicate and Trash; `Ctrl+Z` in the tree undoes them. `Ctrl+P` goes to a
file by part of its name (`main.cpp:120` goes to the line). `Ctrl+Shift+T`
reopens a closed tab. Next time, the folder and the tabs are as you left them.

A `NAME-project` folder with `NAME` in it is shown as a project: the code first,
then `docs`, `scripts` and `backups`. If it has a `HANDOFF.md`, `RULES.md` or
`ARC.md`, each is a button above the tree (and in Menu > Project) that opens it
with its page beside the text. They are there too when only the repository inside
is open.

`Shift+F9` (or `Alt+Enter`, or Info in the tree's menu) pulls out a panel about the
selected file: its type, size, dates and permissions, its encoding, line endings and
counts, a picture's size, and the last commit that touched it.

## Projects

A project is a file, `NAME.naomi`: a folder, the settings that are this project's own, and the
tabs you left open. Menu > Project, or the welcome page:

| | |
|---|---|
| New Project (`Ctrl+Shift+N`) | asks for the folder it starts in, then where to keep the file |
| Open Project (`Ctrl+Alt+O`) | brings its folder, settings and tabs, in place of what is open. So does a double click on the file, or `naomi NAME.naomi` |
| Save Project | writes the tabs too. With only a folder open, it makes that a project |
| Close Project | asks about unsaved text, shuts its tabs, empties the tree, and your own settings are back |

While one is open, what you change in Settings (or the palette in the menu) is for that project
alone, and is saved at once. It keeps only what differs from your own settings. Its tabs are saved
when it is closed or Naomi quits, too. Settings also has a **build command** for it, in place of
`build.sh`: one program and what it is given, such as `make -j4`. No shell reads it.

The file is JSON. Paths in it start from where it is, so the folder can be moved with it. Click
the open project's file in the tree to see it as text; saving it there uses it at once.

## Editing

`Ctrl+/` comments the lines or takes it off, `Shift+Alt+Down` duplicates them,
`Alt+Up` and `Alt+Down` move them, `Ctrl+G` goes to a line (`120` or `120:7`).
Lines too long for the window go on below, at its edge; the file stays as it is.
`Alt+Z`, or Menu > View > Wrap Long Lines, switches that off and on.
`Ctrl++`, `Ctrl+-` and `Ctrl+0`, or `Ctrl` and the wheel, zoom.

If a file's name doesn't say what it is, `Ctrl+Shift+L` (or a click on the
language in the status line) does, and Naomi remembers it for that file.

A project's `.editorconfig` is obeyed: indenting while you type; on save, spaces
at line ends and the last newline, if it asks for them; line endings and encoding
for new files only. Without one: as the file does it already, else 4 spaces, or what Settings says.

## Finding

`Ctrl+F` finds in the file and `Ctrl+H` replaces; `F3` goes to the next.
`Ctrl+Shift+F` searches the folder and `Ctrl+Shift+H` replaces in it: each line
shows what it would become, a tick says whether it will, and Menu > Edit > Undo
puts it all back. The three switches are capitals matter, whole words, and regular
expression (`\1` is the first group). A file that changed since the search is
left alone.

## Formatting

`Ctrl+Shift+I` (or `Shift+Alt+F`) formats the file with its language's own
tool, as one step `Ctrl+Z` takes back. The caret stays by its text.

| | |
|---|---|
| C, C++ | `clang-format` |
| Python | `black` |
| Shell | `shfmt` |
| CMake | `cmake-format` |
| JSON | `jq` |
| XML, SVG | `xmllint` |
| the rest | spaces at line ends, the last newline (built in) |

Without the tool, Naomi says what to install. The project's own settings win
(`.clang-format`, `pyproject.toml`, `.editorconfig`); without any, it keeps the
file's indentation. If the tool fails, the text is untouched and you see why.

Menu > Edit > Format on Save has a switch for each. All are off but C and C++, which
only happens in a project with a `.clang-format`. A save always saves, formatted
or not.

## Errors while you type

They are underlined, with a dot beside the line. Rest the mouse on one to read it; `Ctrl+F8`
goes to the next. Each language has a program that knows it. All are optional, each works
without the others, and Naomi says so if one isn't there:

| | | Fedora |
|---|---|---|
| C, C++ | `clangd` | `sudo dnf install clang-tools-extra` |
| Go | `gopls`, `go` | `sudo dnf install gopls golang` |
| Shell | `bash-language-server`, `shellcheck` | `sudo dnf install nodejs-bash-language-server ShellCheck` |
| Python | `pylsp`, `pyflakes` | `sudo dnf install python3-lsp-server python3-pyflakes` |

If one crashes or hangs, Naomi starts it again and your typing goes on. Settings has a switch
for them all.

clangd must know how the project is built: a `compile_commands.json` beside the code or in its
`build/`. CMake writes one if `CMakeLists.txt` has this below `project()`:

    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

Without one, a file that needs only the standard headers is still checked; for any other
the status line says "Not checked".

## Getting around

| | |
|---|---|
| rest the mouse on a name, or `Ctrl+F1` | what it is, and its comment |
| `F12`, or `Ctrl` and a click | go to its definition; from there, to its declaration |
| `Alt+Left`, `Alt+Right` | back to where you were, and forward |
| `Shift+F12` | everywhere it is used |
| `F2` | rename it everywhere |

A rename changes all the files or none, and Menu > Edit > Undo Rename takes it back in all of
them (`Ctrl+Z` in the text only in that one). Then the panel lists where the old word still
stands, in comments and macros for instance.

The same programs know this. To know a whole C++ project `clangd` reads all of it once, which can take a
minute or more, and keeps what it learned in `.cache/clangd/` in the project. Naomi keeps that
out of git without touching your `.gitignore`. It can be deleted at any time.

## Suggestions

A list of what could come next opens after three letters of a name, after `.`, `->` and `::`,
in an `#include`, and after a `$` in a shell script. Type on and it narrows; it never gets in the way of `Enter`.

| | |
|---|---|
| `Tab` | take the first, or the one you marked |
| `Down`, `Up`, then `Enter` | mark one and take it |
| `Esc` | not for this word |
| `Ctrl+Space` | ask for it anywhere |

A name whose header is missing brings its `#include` along, in Go its import, and the list says so first. `Ctrl+Z`
takes back both. Settings has a switch; `Ctrl+Space` works without it.

## Building

`Ctrl+Shift+B` saves the project's files and runs its `build.sh`; the panel also
has Selftest and Install (with a switch for `--release`), and Stop. The output
comes as it is written. Errors and warnings become a list: click one, or press
`F8` for the next, and you are at the line, even if you have edited since. A line
of the output that names a file can be clicked too. `Ctrl+Shift+M` shows or hides
the panel.

Naomi runs the scripts of the folder you opened, or of `NAME` inside a
`NAME-project`. A project can have a build command of its own (Settings). They have no terminal, so one that asks for a password fails: run
that one in the terminal.

## Debugging

`F5` runs your program in `gdb` (`sudo dnf install gdb`), in a panel below the text with a terminal
of its own. The first time it asks which program: type it as in a terminal, with what it is
given, or pick one that is built. It is remembered for that folder.

| | |
|---|---|
| `Ctrl+F9`, or a click left of the line numbers | stop at this line, or not any more |
| `F5` | start; go on |
| `F6` | pause |
| `F10`, `F11`, `Shift+F11` | to the next line; into the function; out of it |
| `Shift+F5` | end the program |

The line it stands at is marked. If that is deep in a library, Naomi shows where your code called
it, and the mark is grey. The breakpoints move with their lines and are there again next time. A ring is one in a
place the program has no code for.

Beside the program's terminal, while it stands still:

- **The variables** of the function, with what is in them: click one to open it, or `Right` and `Left`. What has changed
  since the last stop is coloured. One whose line isn't reached yet says so. The type is in the tooltip.
- **The watch list** above them: type an expression and `Enter`, or right-click a name in the text and take Watch.
  `Delete` or the x takes one away. It is remembered for the folder. A watch only looks: it can't change the program or call its functions.
- **The call stack.** Click a call to see its line and its variables.

It works for what a compiler made with `-g`: C, C++, Go, Rust and the like. A `build.sh` that uses CMake's
Debug does that.

## The terminal

``Ctrl+` `` opens your own shell below the text, in the project's folder; pressed there,
it hides it again, and what runs goes on. While you are in it, `Ctrl` and a letter,
`Alt` and the F keys are the shell's, not Naomi's. `Ctrl+Shift+C` and
`Ctrl+Shift+V` copy and paste. It wears the palette, the code's font and the zoom. If
the shell is somewhere else, the Project Folder button brings it back. Quitting while
something runs in it asks first.

## Git

What changed since the last commit is marked: in the tree with **M** (changed), **N**
(new) or **!** (in conflict), and a dot on the folders above; beside the lines with
green (new), blue (changed) and a red tick where some were taken out. The branch is
in the status line. Right click a changed file, or Menu > Project >
Compare with Last Commit, to see both side by side in the tab: the last commit on the left, your text on the
right, saved or not. `Alt+Down` and `Alt+Up` go from change to change, `Enter` goes to
that line in the text, `Esc` goes back. JSON goes to Plunk instead, which compares it as
a tree, if Plunk is installed and both are sound JSON. Naomi only looks: it never commits.

## The preview

`Ctrl+Shift+V` shows the page beside the text for Markdown, HTML and SVG. It
follows your typing, the two scroll together, and it wears the palette (HTML
keeps its own colours). A link to another file opens it in a tab, a web link goes
to the browser.

Scripts and the web are off. If a page asks for them, a bar says so and turns
them on for that file, until you close it. Markdown gets pictures from the web
that way, never scripts.

## When things go wrong

If Naomi or the computer stops, what you hadn't saved is offered back next time.
If something else changes an open file (a `git pull`), the tab reloads and
`Ctrl+Z` has the old text; if you had unsaved text there, a bar asks which to
keep.

## Settings

`Ctrl+,` has the palette, the font, how to indent, marking errors while you type, and what is formatted on save. They are kept
in `~/.config/naomi/settings.json`; those of an open project in its file.

## About

The logo at the left of the header, `F1`, or Menu > About Naomi: the version, where the
code and the reports live, the libraries and their licenses, and a Copy button with all
the versions, for a report.

## Palettes

Menu > View > Palette, or Settings:

| Dark | | Light | |
|---|---|---|---|
| Dusk | purple and pink | Morning | lilac and rose |
| Harbor | teal | Sky | blue |
| Midnight | blue | Sand | warm paper |
| Forest | green | Silver | gray |
| Ember | red and orange | | |
| Graphite | gray | | |
| Ink | black | | |

`Ctrl+Alt+P` edits the one you are wearing (a copy, if it is one of those). Yours are the `.css` files in
`~/.config/naomi/palettes`. Save one, from any editor, and Naomi repaints; if it
has a mistake the last good look stays and the status line names the line.

## Build

    ./build.sh            # says what to install if something is missing
    ./build/naomi FILE    # or FILE:LINE, or a folder
    ./install.sh --release
    ./install.sh --release --default    # and open text and code with Naomi

`./build/naomi_selftest` checks the core without a display. `NAOMI_LOG=info
naomi FILE` says what it is doing.

Built on the Cairn starter with gtkmm 4, GtkSourceView 5, WebKitGTK 6, VTE, md4c and C++23. MIT license.

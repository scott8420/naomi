# Naomi

A code editor for GNOME, in our own skin: dark, colourful, and restyled with
one CSS file.

- Opens a file, a folder or a whole project workspace.
- Colours your code, and formats it with each language's own standard tool.
- Shows Markdown and HTML beside the text.
- One palette file colours the window, the code and the preview. Save it and
  the app repaints.

**Status:** it opens files and a folder, colours them, saves them safely, and
wears a palette. Formatting and preview are on their way.

## The folder

`naomi FOLDER` or `Ctrl+Shift+O` opens one; `F9` hides it. Right click for new,
rename, duplicate and Trash; `Ctrl+Z` in the tree undoes them. `Ctrl+P` goes to a
file by part of its name (`main.cpp:120` goes to the line). `Ctrl+Shift+T`
reopens a closed tab. Next time, the folder and the tabs are as you left them.

## Palettes

Menu > Palette has Dusk, Harbor and Morning. `Ctrl+Alt+P` edits the one you are
wearing (a copy, if it is one of those three). Yours are the `.css` files in
`~/.config/naomi/palettes`. Save one, from any editor, and Naomi repaints; if it
has a mistake the last good look stays and the status line names the line.

## Build

    ./build.sh            # says what to install if something is missing
    ./build/naomi FILE    # or FILE:LINE, or a folder
    ./install.sh --release

`./build/naomi_selftest` checks the core without a display. `NAOMI_LOG=info
naomi FILE` says what it is doing.

Built on the Cairn starter with gtkmm 4, GtkSourceView 5 and C++23. MIT license.

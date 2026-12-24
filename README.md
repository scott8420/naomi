# Naomi

A code editor for GNOME, in our own skin: dark, colourful, and restyled with
one CSS file.

- Opens a file, a folder or a whole project workspace.
- Colours your code, and formats it with each language's own standard tool.
- Shows Markdown and HTML beside the text.
- One palette file colours the window, the code and the preview. Save it and
  the app repaints.

**Status:** first light. It opens a file, colours it, and saves it safely. The
rest of the list above is on its way.

## Build

    ./build.sh            # says what to install if something is missing
    ./build/naomi FILE    # or FILE:LINE
    ./install.sh --release

`./build/naomi_selftest` checks the core without a display. `NAOMI_LOG=info
naomi FILE` says what it is doing.

Built on the Cairn starter with gtkmm 4, GtkSourceView 5 and C++23. MIT license.

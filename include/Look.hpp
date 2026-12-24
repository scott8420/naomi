#pragma once
#include "core/Palette.hpp"

#include <optional>
#include <string>

// Look -- what the window wears: resources/naomi.css (the shapes) under a
// palette (the colours). The code's side is EditorPane::wear.
namespace naomi::look {

// Once, before the first window exists.
void install();

// If GTK finds a mistake in the palette's CSS,
// nothing on screen changes and the first one comes back. Also asks GTK for its
// light or dark variant, whatever the desktop prefers.
struct Source {
    std::string resource;   // a shipped palette...
    std::string file;       // ...or one of yours
};
std::optional<core::Trouble> wear(const core::Palette& p, const Source& css);

// The code's font, "JetBrains Mono 12" as Pango writes it; over the palette
// file. "" leaves it to naomi.css. `zoom` is in hundredths of its size.
void font(const std::string& name, int zoom = 100);

}  // namespace naomi::look

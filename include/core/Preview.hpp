#pragma once
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// core/Preview -- which files have a preview, what a link in one means, and
// whether a page asks for something it isn't given.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

enum class PreviewKind { None, Markdown, Html, Svg };
PreviewKind preview_kind(const std::string& path);   // by the end of the name

// Scripts and the network are off (REQUIREMENTS R6.2). Does this text want
// them? Only to say so, and to offer the switch: what holds them back is in
// PreviewPane.cpp and does not ask this.
bool wants_more(PreviewKind kind, const std::string& text);

// What a link clicked in the preview of `here` leads to.
struct Link {
    enum class Kind { Nothing, Here, File, Web };
    Kind        kind = Kind::Nothing;
    std::string path;      // File: absolute, and it may not exist
    std::string anchor;    // Here, File: "a-heading", or ""
    int         line = 0;  // File: from "#L20", as GitHub writes it
    std::string uri;       // Web, and Nothing: as it was given
};
Link resolve_link(const std::string& uri, const std::string& here);

// Where a side is scrolled to, in terms the other side has too.
struct ScrollPlace {
    double line = 1;   // at the top, 2.5 being halfway down line 2; 0 = the page can't say
    double tail = 0;   // how far into the last screenful, 0 to 1: both reach their end together
    double part = 0;   // how far down in all, 0 to 1
};

std::string file_uri(const std::string& path);       // "/a b.md" -> "file:///a%20b.md"

}  // namespace naomi::core

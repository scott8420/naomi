#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Markdown -- Markdown to HTML, the way GitHub reads it: tables, task
// lists, struck-out text, bare web addresses. md4c does the reading; the HTML
// is written here, because md4c's own writer can't say which line a paragraph
// came from (the preview scrolls with the text) and gives headings no id (a
// link to #a-heading needs one). src/core/Markdown.cpp alone includes md4c.h.
//
// HTML inside the Markdown is passed on as it is: keeping it harmless is the
// preview's job (src/PreviewPane.cpp).
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// Marks a piece whose line is known. Not the line itself: a line added at the
// top must leave the HTML below it as it was, so that only what changed is redrawn.
inline constexpr const char* kLineMark = "data-naomi-line";

struct Page {
    std::string      html;     // what goes inside <body>
    std::vector<int> lines;    // for each marked piece in turn: its line, 1-based; 0 = not known
    int              total = 1;   // how many lines the text has
};

Page markdown_page(const std::string& text);

// GitHub's name for a heading: "Files to upload" -> "files-to-upload".
std::string heading_id(const std::string& heading);

// For text between tags and inside "quotes".
std::string escape_html(const std::string& text);

}  // namespace naomi::core

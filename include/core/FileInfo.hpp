#pragma once
#include "core/EditorConfig.hpp"
#include "core/TextFile.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/FileInfo -- what there is to know about one file or folder: what the disk
// says of it, what its text is like, how big its picture is. It only reads.
//
//   file_info()   all of it, as the headed rows InfoPane shows. It reads the
//                 file: call it from a thread.
//
// An open file's text comes from its tab, so the counts follow the typing. The
// size and the dates are always the disk's, and `note` says so when they differ.
// What git knows is added by the Shell (Shell_info.cpp).
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct InfoRow {
    std::string name, value;
    bool operator==(const InfoRow&) const = default;
};
struct InfoSection {
    std::string title;
    std::vector<InfoRow> rows;
    bool operator==(const InfoSection&) const = default;
};
struct Info {
    std::string name;                  // "" = there is nothing to tell about
    std::string note;                  // a sentence under it, or ""
    std::vector<InfoSection> sections;
    bool operator==(const Info&) const = default;
};

struct OpenDoc {                       // what a tab knows
    std::string text;
    Format      format;
    Indent      indent;
    std::string language;              // "C++"
    bool        dirty = false;
};
struct InfoAsk {
    std::string path;                                  // "" = never saved
    std::string shown_folder;                          // the folder as it should read: "~/src"
    std::shared_ptr<const OpenDoc> open;               // null: not open, read the disk
    // Name and first bytes -> "C++ source code" and "text/x-c++src". The desktop knows, core doesn't.
    std::function<std::pair<std::string, std::string>(const std::string& name, const std::string& head)> type;
    Indent usual = {};                                 // for a file that doesn't show how it is indented
};
Info file_info(const InfoAsk& ask);

// ── The pure halves (tested on their own) ──────────────────────────────────
struct TextFacts {
    std::size_t lines = 1;             // as the editor numbers them: "a\n" has two
    std::size_t words = 0, characters = 0;
    std::size_t longest = 0;           // in characters
    std::size_t lf = 0, crlf = 0, cr = 0;
    bool        final_newline = false;
};
TextFacts text_facts(const std::string& text);         // UTF-8

struct Picture { std::string format; std::uint64_t width = 0, height = 0; };
// PNG, JPEG, GIF, WebP or BMP, from its first bytes. Nothing if it is none of those, or cut short.
std::optional<Picture> picture_facts(const std::string& head);

std::string size_words(std::uint64_t bytes);           // "12.3 kB (12,345 bytes)"
std::string with_commas(std::uint64_t n);              // "12,345"
std::string mode_words(unsigned mode);                 // "rwxr-xr-x (755)"
std::string time_words(std::int64_t seconds);          // here, as the desktop's language writes it

}  // namespace naomi::core

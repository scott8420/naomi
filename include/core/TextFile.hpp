#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// core/TextFile -- the one place a user's file is read or written.
//
// The promise: what you didn't change goes back byte for byte, and a save that
// fails leaves the file on disk exactly as it was.
//
//   read()   bytes -> UTF-8 text for the editor, plus a Format (encoding, BOM,
//            line endings) and a Stamp (what was on disk).
//   write()  text + Format -> bytes, written to a temporary file beside the
//            original and swapped in. Mode bits, owner, extended attributes and
//            symlinks survive. With a Stamp it first checks that the file on
//            disk is still the one that was read.
//
// Nothing here is GTK or GLib: tests/test_textfile.cpp exercises all of it.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// Windows1252 is the fallback for bytes that are not UTF-8. Every byte maps to
// one character and back (the five holes map to C1 controls, as browsers do),
// so even a wrong guess goes back to disk unharmed.
enum class Encoding { Utf8, Utf16LE, Utf16BE, Windows1252 };

// CrLf and Cr files are shown with plain \n and converted back on save.
// A Mixed file is shown exactly as it is, each line keeping its own ending.
enum class Eol { Lf, CrLf, Cr, Mixed };

struct Format {
    Encoding encoding = Encoding::Utf8;
    bool     bom      = false;
    Eol      eol      = Eol::Lf;
};

const char* encoding_name(Encoding e);   // "UTF-8"
const char* eol_name(Eol e);             // "LF"

// What was on disk. The contents, not the time: a `touch`, or a git checkout
// that puts the same bytes back, is not a change.
struct Stamp {
    bool          exists = false;
    std::uint64_t size   = 0;
    std::uint64_t hash   = 0;
    bool operator==(const Stamp&) const = default;
};

Stamp stamp_of(const std::string& bytes);

struct TextFile {
    std::string text;     // always valid UTF-8, no NUL
    Format      format;
    Stamp       stamp;
};

inline constexpr std::size_t kMaxFileBytes = 64u * 1024 * 1024;

// False with a sentence in `why`: missing, a folder, a device, unreadable,
// binary, or past kMaxFileBytes.
bool read_text_file(const std::string& path, TextFile& out, std::string& why);

enum class Save {
    Ok,
    ChangedOnDisk,    // not what `expected` says -- nothing was written
    CannotEncode,     // a character the file's encoding has no byte for -- nothing was written
    Failed,           // `why` says what went wrong
};

// `expected` null: don't check (the user has said to write regardless).
// On Ok, `now` is the stamp of what was just written.
Save write_text_file(const std::string& path, const std::string& text, const Format& format,
                     const Stamp* expected, Stamp& now, std::string& why);

// Naomi's own files (core/Unsaved): bytes in, bytes out, no checks. Written whole
// and swapped in, on the disk for real, and readable by you alone (0600).
bool read_bytes(const std::string& path, std::string& bytes, std::size_t most, std::string& why);
bool replace_private_file(const std::string& path, const std::string& bytes, std::string& why);

// ── The pure halves (tested on their own) ──────────────────────────────────
bool valid_utf8(const std::string& s);
bool decode(const std::string& bytes, std::string& text, Format& format, std::string& why);
bool encode(const std::string& text, const Format& format, std::string& bytes, std::string& why);

// The real file behind any symlinks, including a link whose target is missing.
// "" when the links go round in a circle.
std::string follow_links(const std::string& path);

// Lines this long make GTK's text view crawl; such a file is shown plain.
inline constexpr std::size_t kLongLine = 20000;
std::size_t longest_line(const std::string& text);

// Does this file indent with tabs? (More lines start with a tab than a space.)
bool indents_with_tabs(const std::string& text);

}  // namespace naomi::core

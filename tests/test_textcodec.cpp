#include "core/TextFile.hpp"
#include "selftest.hpp"

#include <string>

using namespace naomi::core;
using namespace std::string_literals;

namespace {

std::string all_bytes_from(int first) {
    std::string s;
    for (int i = first; i < 256; ++i) s += static_cast<char>(i);
    return s;
}

// Reads as `enc` / `eol` / `bom`, and unedited text goes back byte for byte.
void same_bytes(const std::string& what, const std::string& bytes, Encoding enc, bool bom, Eol eol) {
    std::string text, back, why;
    Format f;
    const bool read = decode(bytes, text, f, why);
    check(what + ": read as " + encoding_name(enc) + (bom ? " + BOM, " : ", ") + eol_name(eol),
          read && f.encoding == enc && f.bom == bom && f.eol == eol && valid_utf8(text), why);
    check(what + ": byte for byte", read && encode(text, f, back, why) && back == bytes, why);
}

}  // namespace

void test_text_codec() {
    check("utf8: ascii + accents + emoji", valid_utf8("plain caf\u00e9 \U0001F600"));
    check("utf8: a lone continuation byte is refused", !valid_utf8("a\x80" "b"));
    check("utf8: an overlong NUL is refused", !valid_utf8("\xC0\x80"));
    check("utf8: a surrogate is refused", !valid_utf8("\xED\xA0\x80"));
    check("utf8: a cut-off sequence is refused", !valid_utf8("ok\xE2\x82"));

    const auto U8 = Encoding::Utf8;
    same_bytes("empty", "", U8, false, Eol::Lf);
    same_bytes("plain", "one\ntwo\n", U8, false, Eol::Lf);
    same_bytes("no final newline", "one\ntwo", U8, false, Eol::Lf);
    same_bytes("many final newlines", "one\n\n\n", U8, false, Eol::Lf);
    same_bytes("trailing blanks", "one  \n\t\n", U8, false, Eol::Lf);
    same_bytes("dos", "one\r\ntwo\r\n", U8, false, Eol::CrLf);
    same_bytes("dos, no final newline", "one\r\ntwo", U8, false, Eol::CrLf);
    same_bytes("old mac", "one\rtwo\r", U8, false, Eol::Cr);
    same_bytes("mixed", "one\r\ntwo\nthree\rfour\r\r\n", U8, false, Eol::Mixed);
    same_bytes("bom", "\xEF\xBB\xBFhi\n", U8, true, Eol::Lf);
    same_bytes("bom alone", "\xEF\xBB\xBF", U8, true, Eol::Lf);
    same_bytes("two boms", "\xEF\xBB\xBF\xEF\xBB\xBFhi", U8, true, Eol::Lf);
    same_bytes("bom + dos", "\xEF\xBB\xBFhi\r\nyou\r\n", U8, true, Eol::CrLf);
    same_bytes("line separators", "a\u2028b\u2029c\u0085d\n", U8, false, Eol::Lf);
    same_bytes("utf-16 le, dos, emoji", "\xFF\xFEh\0\r\0\n\0\x3D\xD8\x00\xDE"s, Encoding::Utf16LE, true, Eol::CrLf);
    same_bytes("utf-16 be", "\xFE\xFF\0h\0\n"s, Encoding::Utf16BE, true, Eol::Lf);
    same_bytes("windows-1252", "caf\xE9 \x93quoted\x94 \x80 5\r\n", Encoding::Windows1252, false, Eol::CrLf);
    same_bytes("every byte but NUL", all_bytes_from(1), Encoding::Windows1252, false, Eol::Mixed);
    same_bytes("bom, then not utf-8", "\xEF\xBB\xBF\xE9", Encoding::Windows1252, false, Eol::Lf);

    std::string text, bytes, why;
    Format f;
    check("windows-1252: shown as the right letters",
          decode("\x93" "caf\xE9\x94", text, f, why) && text == "\u201Ccaf\u00e9\u201D", text);
    check("dos: the editor sees plain newlines", decode("a\r\nb", text, f, why) && text == "a\nb");
    check("dos: a pasted mix is written as CRLF",
          encode("a\nb\r\nc\rd", {U8, false, Eol::CrLf}, bytes, why) && bytes == "a\r\nb\r\nc\r\nd");
    check("lf: a pasted CRLF is written as LF",
          encode("a\nb\r\nc", {U8, false, Eol::Lf}, bytes, why) && bytes == "a\nb\nc");

    bytes = "untouched";
    check("windows-1252: a character it lacks is refused, and named",
          !encode("ok \u2192", {Encoding::Windows1252, false, Eol::Lf}, bytes, why) &&
              bytes == "untouched" && why.find("\u2192") != std::string::npos, why);
    check("binary: a NUL is refused", !decode("ELF\0\1"s, text, f, why) && !why.empty(), why);
    check("binary: half a utf-16 unit is refused", !decode("\xFF\xFEh"s, text, f, why));
    check("binary: a lone surrogate is refused", !decode("\xFF\xFE\x3D\xD8"s, text, f, why));

    check("longest line", longest_line("ab\nabcd\nabc") == 4 && longest_line("") == 0);
    check("tabs: a Makefile", indents_with_tabs("all:\n\tcc a.c\n\tld a.o\n"));
    check("tabs: spaces win", !indents_with_tabs("a\n    b\n    c\n\td\n"));
    check("tabs: nothing indented", !indents_with_tabs("a\nb\n"));
    check("tabs: a comment block's single space doesn't count",
          indents_with_tabs("/*\n * a\n * b\n */\nf() {\n\tx;\n}\n"));
}

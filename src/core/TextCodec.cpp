#include "core/TextFile.hpp"

#include <algorithm>
#include <array>
#include <cstdio>

// TextCodec.cpp -- the pure half of core/TextFile: bytes <-> text. No files.

namespace naomi::core {

namespace {

// Windows-1252's 0x80..0x9F. The five undefined bytes map to themselves.
constexpr std::array<char32_t, 32> k1252 = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};

void put_utf8(std::string& out, char32_t c) {
    const auto b = [&](char32_t v) { out += static_cast<char>(static_cast<unsigned char>(v)); };
    if (c < 0x80)         { b(c); }
    else if (c < 0x800)   { b(0xC0 | (c >> 6)); b(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { b(0xE0 | (c >> 12)); b(0x80 | ((c >> 6) & 0x3F)); b(0x80 | (c & 0x3F)); }
    else { b(0xF0 | (c >> 18)); b(0x80 | ((c >> 12) & 0x3F)); b(0x80 | ((c >> 6) & 0x3F)); b(0x80 | (c & 0x3F)); }
}

// The next character of text already known to be valid UTF-8.
char32_t next_utf8(const std::string& s, std::size_t& i) {
    const auto at = [&](std::size_t k) { return static_cast<char32_t>(static_cast<unsigned char>(s[k])); };
    const char32_t c = at(i);
    if (c < 0x80) { i += 1; return c; }
    if (c < 0xE0) { const char32_t r = ((c & 0x1F) << 6) | (at(i + 1) & 0x3F); i += 2; return r; }
    if (c < 0xF0) {
        const char32_t r = ((c & 0x0F) << 12) | ((at(i + 1) & 0x3F) << 6) | (at(i + 2) & 0x3F);
        i += 3; return r;
    }
    const char32_t r = ((c & 0x07) << 18) | ((at(i + 1) & 0x3F) << 12) |
                       ((at(i + 2) & 0x3F) << 6) | (at(i + 3) & 0x3F);
    i += 4;
    return r;
}

bool from_utf16(const std::string& b, std::size_t i, bool le, std::string& out) {
    if ((b.size() - i) % 2 != 0) return false;
    const auto unit = [&](std::size_t k) {
        const auto x = static_cast<unsigned char>(b[k]), y = static_cast<unsigned char>(b[k + 1]);
        return static_cast<char32_t>(le ? (y << 8 | x) : (x << 8 | y));
    };
    for (; i < b.size(); i += 2) {
        char32_t c = unit(i);
        if (c >= 0xDC00 && c <= 0xDFFF) return false;
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (i + 4 > b.size()) return false;
            const char32_t lo = unit(i + 2);
            if (lo < 0xDC00 || lo > 0xDFFF) return false;
            c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
            i += 2;
        }
        put_utf8(out, c);
    }
    return true;
}

void put_utf16(std::string& out, char32_t c, bool le) {
    const auto unit = [&](char32_t u) {
        const char hi = static_cast<char>(u >> 8), lo = static_cast<char>(u & 0xFF);
        out += le ? lo : hi;
        out += le ? hi : lo;
    };
    if (c < 0x10000) { unit(c); return; }
    c -= 0x10000;
    unit(0xD800 + (c >> 10));
    unit(0xDC00 + (c & 0x3FF));
}

Eol find_eol(const std::string& t) {
    std::size_t lf = 0, crlf = 0, cr = 0;
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '\n') ++lf;
        else if (t[i] == '\r') {
            if (i + 1 < t.size() && t[i + 1] == '\n') { ++crlf; ++i; }
            else ++cr;
        }
    }
    const int kinds = (lf != 0) + (crlf != 0) + (cr != 0);
    if (kinds > 1) return Eol::Mixed;
    return crlf ? Eol::CrLf : cr ? Eol::Cr : Eol::Lf;
}

// Every line ending -> `to`.
std::string with_eol(const std::string& t, const char* to) {
    std::string out;
    out.reserve(t.size() + t.size() / 32);
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '\r') {
            if (i + 1 < t.size() && t[i + 1] == '\n') ++i;
            out += to;
        } else if (t[i] == '\n') out += to;
        else out += t[i];
    }
    return out;
}

}  // namespace

const char* encoding_name(Encoding e) {
    switch (e) {
        case Encoding::Utf8:        return "UTF-8";
        case Encoding::Utf16LE:     return "UTF-16 LE";
        case Encoding::Utf16BE:     return "UTF-16 BE";
        case Encoding::Windows1252: return "Windows-1252";
    }
    return "?";
}

const char* eol_name(Eol e) {
    switch (e) {
        case Eol::Lf:    return "LF";
        case Eol::CrLf:  return "CRLF";
        case Eol::Cr:    return "CR";
        case Eol::Mixed: return "mixed line endings";
    }
    return "?";
}

bool valid_utf8(const std::string& s) {
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    const std::size_t n = s.size();
    std::size_t i = 0;
    while (i < n) {
        const unsigned char c = p[i];
        std::size_t len;
        unsigned int cp;
        if (c < 0x80)              { ++i; continue; }
        else if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
        else return false;
        if (i + len > n) return false;
        for (std::size_t k = 1; k < len; ++k) {
            if ((p[i + k] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (p[i + k] & 0x3F);
        }
        // Overlong forms, surrogates and past U+10FFFF are not UTF-8.
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000)) return false;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += len;
    }
    return true;
}

bool decode(const std::string& bytes, std::string& text, Format& format, std::string& why) {
    Format f;
    std::string t;
    const auto starts = [&](const char* sig, std::size_t n) { return bytes.compare(0, n, sig, n) == 0; };
    const char* const binary = "This looks like a binary file, not text.";

    if (starts("\xFF\xFE", 2) || starts("\xFE\xFF", 2)) {
        const bool le = bytes[0] == '\xFF';
        f.encoding = le ? Encoding::Utf16LE : Encoding::Utf16BE;
        f.bom = true;
        if (!from_utf16(bytes, 2, le, t)) { why = binary; return false; }
    } else if (starts("\xEF\xBB\xBF", 3) && valid_utf8(bytes)) {
        f.bom = true;
        t = bytes.substr(3);
    } else if (valid_utf8(bytes)) {
        t = bytes;
    } else {
        f.encoding = Encoding::Windows1252;
        for (const char ch : bytes) {
            const auto b = static_cast<unsigned char>(ch);
            put_utf8(t, b >= 0x80 && b < 0xA0 ? k1252[b - 0x80u] : char32_t{b});
        }
    }
    if (t.find('\0') != std::string::npos) { why = binary; return false; }

    f.eol = find_eol(t);
    if (f.eol == Eol::CrLf || f.eol == Eol::Cr) t = with_eol(t, "\n");
    text = std::move(t);
    format = f;
    return true;
}

bool encode(const std::string& text, const Format& f, std::string& bytes, std::string& why) {
    if (!valid_utf8(text)) { why = "The text is not valid Unicode."; return false; }
    // A \r in an LF, CRLF or CR file can only have been pasted in.
    const std::string t = f.eol == Eol::Mixed ? text
                        : with_eol(text, f.eol == Eol::CrLf ? "\r\n" : f.eol == Eol::Cr ? "\r" : "\n");
    std::string out;
    switch (f.encoding) {
        case Encoding::Utf8:
            if (f.bom) out = "\xEF\xBB\xBF";
            out += t;
            break;
        case Encoding::Utf16LE:
        case Encoding::Utf16BE: {
            const bool le = f.encoding == Encoding::Utf16LE;
            if (f.bom) put_utf16(out, 0xFEFF, le);
            for (std::size_t i = 0; i < t.size();) put_utf16(out, next_utf8(t, i), le);
            break;
        }
        case Encoding::Windows1252:
            for (std::size_t i = 0; i < t.size();) {
                const std::size_t from = i;
                const char32_t c = next_utf8(t, i);
                const auto hit = std::find(k1252.begin(), k1252.end(), c);
                if (hit != k1252.end()) out += static_cast<char>(0x80 + (hit - k1252.begin()));
                else if (c < 0x80 || (c >= 0xA0 && c <= 0xFF)) out += static_cast<char>(c);
                else {
                    why = "This file is in Windows-1252, which has no \u201C" + t.substr(from, i - from) + "\u201D.";
                    return false;
                }
            }
            break;
    }
    bytes = std::move(out);
    return true;
}

std::size_t longest_line(const std::string& text) {
    std::size_t best = 0, run = 0;
    for (const char c : text) {
        if (c == '\n' || c == '\r') run = 0;
        else best = std::max(best, ++run);
    }
    return best;
}

bool indents_with_tabs(const std::string& text) {
    std::size_t tabs = 0, spaces = 0;
    bool start = true;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (start && text[i] == '\t') ++tabs;
        // Two spaces or more: a single one is a comment block's " * ".
        else if (start && text[i] == ' ' && i + 1 < text.size() && text[i + 1] == ' ') ++spaces;
        start = text[i] == '\n' || text[i] == '\r';
    }
    return tabs > spaces;
}

}  // namespace naomi::core

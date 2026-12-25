#include "core/EditorConfig.hpp"

#include "core/Formatters.hpp"   // tidy

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <map>
#include <sstream>
#include <string_view>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::string trimmed(std::string_view s) {
    const auto a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string_view::npos ? "" : std::string(s.substr(a, b - a + 1));
}

std::optional<long long> whole_number(std::string_view s) {
    if (s.starts_with('+')) s.remove_prefix(1);
    long long n = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), n);
    return s.empty() || r.ec != std::errc{} || r.ptr != s.data() + s.size() ? std::nullopt : std::optional(n);
}

// ── Globs ──────────────────────────────────────────────────────────────────
//   *  anything but /     **  anything      ?  one character but /
//   [ab] [!a-z]           {one,two}         {3..12}         \x is x itself

constexpr std::size_t kMostGlobs = 1000;   // what one with braces may turn into

// Where the bracket at `open` closes, braces inside it and all, or npos.
std::size_t closing(const std::string& g, std::size_t open) {
    int depth = 0;
    for (std::size_t i = open; i < g.size(); ++i) {
        if (g[i] == '\\') { ++i; continue; }
        if (g[i] == '{') ++depth;
        if (g[i] == '}' && --depth == 0) return i;
    }
    return std::string::npos;
}

struct Piece {
    enum class Kind { Letter, One, Star, StarStar, Folders, Set, Range } kind = Kind::Letter;
    char32_t letter = 0;
    bool     not_these = false;                          // of Set
    std::vector<std::pair<char32_t, char32_t>> these{};  // of Set
    long long low = 0, high = 0;                         // of Range
};
using Pieces = std::vector<Piece>;

char32_t next_letter(const std::string& s, std::size_t& i) {
    const auto c = static_cast<unsigned char>(s[i++]);
    if (c < 0xC0) return c;
    char32_t out = c & (c < 0xE0 ? 0x1F : c < 0xF0 ? 0x0F : 0x07);
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) out = out << 6 | (static_cast<unsigned char>(s[i++]) & 0x3F);
    return out;
}

bool read_set(const std::string& g, std::size_t& i, Piece& out) {   // at '['
    std::size_t at = i + 1;
    out = {.kind = Piece::Kind::Set};
    if (at < g.size() && (g[at] == '!' || g[at] == '^')) { out.not_these = true; ++at; }
    for (bool first = true; at < g.size() && (g[at] != ']' || first); first = false) {
        if (g[at] == '/') return false;   // then the bracket is only a bracket
        if (g[at] == '\\' && at + 1 < g.size()) ++at;
        const char32_t a = next_letter(g, at);
        char32_t b = a;
        if (at + 1 < g.size() && g[at] == '-' && g[at + 1] != ']') {
            ++at;
            if (g[at] == '\\' && at + 1 < g.size()) ++at;
            b = next_letter(g, at);
        }
        out.these.emplace_back(a, b);
    }
    if (at >= g.size()) return false;
    i = at + 1;
    return true;
}

// Everything `g` can mean from `i` on, added to each way there is so far.
void read_glob(const std::string& g, std::vector<Pieces>& ways) {
    using Kind = Piece::Kind;
    const auto add = [&](const Piece& p) { for (auto& w : ways) w.push_back(p); };
    for (std::size_t i = 0; i < g.size();) {
        const char c = g[i];
        if (c == '\\' && i + 1 < g.size()) { ++i; add({.letter = next_letter(g, i)}); continue; }
        if (g.compare(i, 4, "/**/") == 0) { add({.kind = Kind::Folders}); i += 4; continue; }
        if (c == '*') {
            const bool two = i + 1 < g.size() && g[i + 1] == '*';
            while (i < g.size() && g[i] == '*') ++i;
            add({.kind = two ? Kind::StarStar : Kind::Star});
            continue;
        }
        if (c == '?') { add({.kind = Kind::One}); ++i; continue; }
        if (Piece set; c == '[' && read_set(g, i, set)) { add(set); continue; }
        if (const auto end = c == '{' ? closing(g, i) : std::string::npos; end != std::string::npos) {
            const std::string in = g.substr(i + 1, end - i - 1);
            std::vector<std::string> parts(1);
            int depth = 0;
            for (std::size_t k = 0; k < in.size(); ++k) {
                if (in[k] == ',' && depth == 0) { parts.emplace_back(); continue; }
                depth += in[k] == '{' ? 1 : in[k] == '}' ? -1 : 0;
                parts.back() += in[k];
                if (in[k] == '\\' && k + 1 < in.size()) parts.back() += in[++k];
            }
            if (parts.size() > 1) {
                std::vector<Pieces> all;
                for (const auto& part : parts) {
                    auto some = ways;
                    read_glob(part, some);
                    if (all.size() + some.size() > kMostGlobs) break;
                    all.insert(all.end(), some.begin(), some.end());
                }
                ways = std::move(all);
                i = end + 1;
                continue;
            }
            if (const auto dots = in.find(".."); dots != std::string::npos) {
                const auto a = whole_number(in.substr(0, dots)), b = whole_number(in.substr(dots + 2));
                if (a && b) {
                    add({.kind = Kind::Range, .low = std::min(*a, *b), .high = std::max(*a, *b)});
                    i = end + 1;
                    continue;
                }
            }
            // {one}: the braces are braces, and what is in them still means what it means.
            add({.letter = U'{'});
            read_glob(in, ways);
            add({.letter = U'}'});
            i = end + 1;
            continue;
        }
        add({.letter = next_letter(g, i)});
    }
}

// Remembers what didn't match, so no pattern is slow however many stars it has.
struct Matcher {
    const Pieces& p;
    std::u32string s;
    std::vector<bool> no;

    Matcher(const Pieces& pieces, const std::string& path) : p(pieces) {
        for (std::size_t i = 0; i < path.size();) s += next_letter(path, i);
        no.resize((p.size() + 1) * (s.size() + 1));
    }
    bool from(std::size_t i, std::size_t j) {
        if (i == p.size()) return j == s.size();
        const std::size_t seen = i * (s.size() + 1) + j;
        if (no[seen]) return false;
        if (here(i, j)) return true;
        no[seen] = true;
        return false;
    }
    bool here(std::size_t i, std::size_t j) {
        using Kind = Piece::Kind;
        const Piece& x = p[i];
        const bool any = j < s.size();
        switch (x.kind) {
            case Kind::Letter: return any && s[j] == x.letter && from(i + 1, j + 1);
            case Kind::One:    return any && s[j] != U'/' && from(i + 1, j + 1);
            case Kind::Set: {
                if (!any || s[j] == U'/') return false;
                const bool in = std::any_of(x.these.begin(), x.these.end(), [&](const auto& r) { return s[j] >= r.first && s[j] <= r.second; });
                return in != x.not_these && from(i + 1, j + 1);
            }
            case Kind::Star:
            case Kind::StarStar:
                return from(i + 1, j) || (any && (x.kind == Kind::StarStar || s[j] != U'/') && from(i, j + 1));
            case Kind::Folders: {   // "/**/": one slash, or two with anything between
                if (!any || s[j] != U'/') return false;
                for (std::size_t k = j; k < s.size(); ++k) if (s[k] == U'/' && from(i + 1, k + 1)) return true;
                return false;
            }
            case Kind::Range: {
                std::string digits;
                for (std::size_t k = j; k < s.size() && digits.size() < 19; ++k) {
                    const bool sign = k == j && (s[k] == U'-' || s[k] == U'+');
                    if (!sign && (s[k] < U'0' || s[k] > U'9')) break;
                    digits += static_cast<char>(s[k]);
                    const auto n = whole_number(digits);
                    if (n && *n >= x.low && *n <= x.high && from(i + 1, k + 1)) return true;
                }
                return false;
            }
        }
        return false;
    }
};

}  // namespace

bool glob_matches(const std::string& glob, const std::string& path) {
    if (glob.empty() || glob.size() > 4096 || path.size() > 4096) return false;
    // Without a slash it is about the name, however deep.
    const std::string whole = glob.find('/') == std::string::npos ? "/**/" + glob : (glob.starts_with('/') ? "" : "/") + glob;
    std::vector<Pieces> ways(1);
    read_glob(whole, ways);
    return std::any_of(ways.begin(), ways.end(), [&](const Pieces& w) { return Matcher(w, "/" + path).from(0, 0); });
}

// ── The file ───────────────────────────────────────────────────────────────

ConfigFile parse_editorconfig(const std::string& text) {
    ConfigFile out;
    std::istringstream in(text);
    for (std::string raw; std::getline(in, raw);) {
        const std::string line = trimmed(raw);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line[0] == '[') {
            const auto end = line.rfind(']');
            if (end != std::string::npos && end > 1) { out.sections.push_back({line.substr(1, end - 1), {}}); continue; }
        }
        const auto eq = line.find_first_of("=:");
        if (eq == std::string::npos) continue;
        std::string value = line.substr(eq + 1);
        for (std::size_t i = 1; i < value.size(); ++i)   // " # a word about it": older files have them
            if ((value[i] == '#' || value[i] == ';') && (value[i - 1] == ' ' || value[i - 1] == '\t')) { value.resize(i); break; }
        const std::string key = lower(trimmed(line.substr(0, eq)));
        value = lower(trimmed(value));
        if (!out.sections.empty()) out.sections.back().pairs.emplace_back(key, value);
        else if (key == "root") out.root = value == "true";
    }
    return out;
}

EditorRules editor_rules(const std::string& path) {
    EditorRules r;
    if (!path.starts_with('/')) return r;
    std::vector<std::pair<fs::path, ConfigFile>> found;   // the nearest first
    std::error_code ec;
    for (fs::path at = fs::path(path).parent_path();; at = at.parent_path()) {
        const auto file = (at / ".editorconfig").string();
        TextFile raw;
        std::string why;
        if (const auto size = fs::file_size(file, ec); !ec && size < (1u << 20) && read_text_file(file, raw, why)) {
            found.emplace_back(at, parse_editorconfig(raw.text));
            if (found.back().second.root) break;
        }
        if (!at.has_relative_path()) break;
    }

    std::map<std::string, std::string> say;
    for (auto it = found.rbegin(); it != found.rend(); ++it) {
        const std::string rest = fs::path(path).lexically_relative(it->first).string();
        for (const auto& s : it->second.sections)
            if (glob_matches(s.glob, rest)) for (const auto& [key, value] : s.pairs) say[key] = value;
    }
    const auto size = [&](const char* key) -> std::optional<int> {
        const auto n = whole_number(say[key]);
        return n && *n >= 1 && *n <= 32 ? std::optional(static_cast<int>(*n)) : std::nullopt;
    };
    if (say["indent_style"] == "tab") r.tabs = true;
    if (say["indent_style"] == "space") r.tabs = false;
    r.tab_width = size("tab_width");
    r.indent = size("indent_size");
    if (!r.indent && (say["indent_size"] == "tab" || r.tabs == true)) r.indent = r.tab_width;
    if (!r.tab_width) r.tab_width = r.indent;
    r.trim = say["trim_trailing_whitespace"] == "true";
    r.final_newline = say["insert_final_newline"] == "true";
    const std::string eol = say["end_of_line"], set = say["charset"];
    if (eol == "lf") r.eol = Eol::Lf;
    if (eol == "crlf") r.eol = Eol::CrLf;
    if (eol == "cr") r.eol = Eol::Cr;
    if (set == "utf-8" || set == "utf-8-bom") r.encoding = Encoding::Utf8;
    if (set == "latin1") r.encoding = Encoding::Windows1252;
    if (set == "utf-16le") r.encoding = Encoding::Utf16LE;
    if (set == "utf-16be") r.encoding = Encoding::Utf16BE;
    r.bom = set == "utf-8-bom" || set.starts_with("utf-16");
    return r;
}

// ── What it comes to ───────────────────────────────────────────────────────

Indent indent_for(const EditorRules& rules, bool must_tab, bool has_tabs, const Indent& usual, int spaces) {
    if (spaces != 2 && spaces != 3 && spaces != 4 && spaces != 8) spaces = 0;   // lined up under something, more likely
    Indent i;
    i.tabs = must_tab || rules.tabs.value_or(has_tabs || (usual.tabs && spaces == 0));
    i.tab_width = rules.tab_width.value_or(usual.tab_width);
    i.width = rules.indent.value_or(i.tabs ? i.tab_width : spaces > 0 ? spaces : usual.width);
    if (must_tab) i.width = i.tab_width;   // a tab for each step, never half of one in spaces
    return i;
}

Indent usual_indent(const std::optional<std::string>& chosen) {
    if (chosen == "tab") return {true, 4, 4};
    if (chosen && chosen->size() == 1 && chosen->front() >= '1' && chosen->front() <= '8') return {false, chosen->front() - '0', 4};
    return {};
}

std::string indent_name(const Indent& i) {
    return i.tabs ? "Tabs" : std::to_string(i.width) + (i.width == 1 ? " space" : " spaces");
}

std::string as_rules_say(const std::string& text, const EditorRules& rules, bool markdown, bool spaces_matter) {
    if (spaces_matter) return text;
    std::string out = rules.trim ? trim_ends(text, markdown) : text;
    if (rules.final_newline && !out.empty() && out.back() != '\n' && out.back() != '\r') out += '\n';
    return out;
}

Format new_file_format(const EditorRules& rules) {
    Format f;
    f.eol = rules.eol.value_or(f.eol);
    f.encoding = rules.encoding.value_or(f.encoding);
    f.bom = rules.bom;
    return f;
}

}  // namespace naomi::core

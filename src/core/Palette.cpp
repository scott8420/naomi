#include "core/Palette.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <string_view>

namespace naomi::core {

namespace {

constexpr std::string_view kDefine = "@define-color";

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; }

std::string trimmed(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n\f");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n\f") - a + 1);
}

bool plain_colour(const std::string& s) {
    return s.size() == 7 && s[0] == '#' &&
           std::all_of(s.begin() + 1, s.end(), [](unsigned char c) { return std::isxdigit(c); });
}

int line_at(const std::string& s, std::size_t at) {
    return 1 + static_cast<int>(std::count(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
}

// Comments and the insides of strings become spaces, so nothing in them is
// taken for CSS. Newlines stay: the line numbers still count.
std::optional<Trouble> blank_out(const std::string& css, std::string& out) {
    out = css;
    for (std::size_t i = 0; i < css.size(); ++i) {
        std::size_t from = i, to = i;
        if (css.compare(i, 2, "/*") == 0) {
            const auto end = css.find("*/", i + 2);
            if (end == std::string::npos) return Trouble{line_at(css, i), "a comment starts here and never ends."};
            to = end + 2;
        } else if (css[i] == '"' || css[i] == '\'') {
            from = to = i + 1;
            while (to < css.size() && css[to] != css[i] && css[to] != '\n') to += css[to] == '\\' ? 2 : 1;
            to = std::min(to, css.size());
        } else {
            continue;
        }
        for (std::size_t k = from; k < to; ++k)
            if (out[k] != '\n') out[k] = ' ';
        i = std::max(to, i + 1) - (css[i] == '/' ? 1 : 0);
    }
    return std::nullopt;
}

std::size_t distance(const std::string& a, const std::string& b) {
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        std::size_t corner = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const std::size_t up = row[j];
            row[j] = std::min({up + 1, row[j - 1] + 1, corner + (a[i - 1] == b[j - 1] ? 0 : 1)});
            corner = up;
        }
    }
    return row[b.size()];
}

// The name this one was probably meant to be, or "".
std::string meant(const std::string& name) {
    std::string best;
    std::size_t least = name.size() < 6 ? 2 : 3;   // one slip in a short name, two in a long one
    for (const auto& n : palette_names())
        if (const auto d = distance(name, n); d < least) { least = d; best = n; }
    return best;
}

std::array<double, 3> rgb(const std::string& hex) {
    std::array<double, 3> c{};
    for (std::size_t i = 0; i < 3; ++i) c[i] = std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16) / 255.0;
    return c;
}

double luminance(const std::string& hex) {
    auto c = rgb(hex);
    for (auto& v : c) v = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
}

std::string half_way(const std::string& a, const std::string& b) {
    const auto x = rgb(a), y = rgb(b);
    char out[8];
    std::snprintf(out, sizeof out, "#%02x%02x%02x", static_cast<int>((x[0] + y[0]) * 127.5),
                  static_cast<int>((x[1] + y[1]) * 127.5), static_cast<int>((x[2] + y[2]) * 127.5));
    return out;
}

}  // namespace

const std::vector<std::string>& palette_names() {
    static const std::vector<std::string> names = {
        // the window
        "ground", "ground_mid", "ground_end", "ground_text", "accent",
        "button", "button_end", "button_text", "menu",
        // the code
        "code_ground", "code_line", "code_text", "code_dim", "code_selection", "code_selection_text",
        "code_keyword", "code_type", "code_string", "code_number", "code_name", "code_comment",
        "code_good", "code_bad",
    };
    return names;
}

bool Palette::light() const { return luminance(at("ground")) > luminance(at("ground_text")); }

std::string palette_title(const std::string& css) {
    constexpr std::string_view mark = "Naomi palette:";
    const auto at = css.find(mark);
    if (at == std::string::npos) return "";
    const auto from = at + mark.size();
    return trimmed(css.substr(from, std::min(css.find('\n', from), css.find("*/", from)) - from));
}

std::optional<Trouble> parse_palette(const std::string& css, const Palette* base, Palette& out) {
    std::string clean;
    if (auto t = blank_out(css, clean)) return t;

    Palette p;
    if (base) p.colours = base->colours;
    p.title = palette_title(css);

    const auto& known = palette_names();
    std::set<std::string> used;                          // every @name the file mentions
    std::vector<std::pair<std::string, int>> own;        // names that aren't ours
    int depth = 0;
    for (std::size_t i = 0; i < clean.size(); ++i) {
        if (clean[i] == '{') ++depth;
        if (clean[i] == '}') --depth;
        if (clean[i] != '@') continue;

        std::size_t end = i + 1;
        while (end < clean.size() && name_char(clean[end])) ++end;
        if (depth > 0 || clean.compare(i, end - i, kDefine) != 0) {
            used.insert(clean.substr(i + 1, end - i - 1));
            i = end - 1;
            continue;
        }

        const int line = line_at(clean, i);
        const auto stop = std::min(clean.find_first_of(";{}", end), clean.find(kDefine, end));
        const auto a = std::min(clean.find_first_not_of(" \t\r\n\f", end), clean.size());
        auto b = a;
        while (b < clean.size() && name_char(clean[b])) ++b;
        const std::string name = clean.substr(a, b - a);
        if (name.empty() || a >= stop) return Trouble{line, "@define-color needs a name and a colour."};
        if (stop == std::string::npos || clean[stop] != ';')
            return Trouble{line, "“" + name + "” has no semicolon at the end."};

        std::string value = trimmed(clean.substr(b, stop - b));
        if (std::find(known.begin(), known.end(), name) != known.end()) {
            if (!plain_colour(value))
                return Trouble{line, "“" + name + "” needs a colour like #3a1d6e" +
                                         (value.empty() ? "." : ", not “" + value + "”.")};
            std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return std::tolower(c); });
            p.colours[name] = value;
        } else {
            own.emplace_back(name, line);
        }
        i = b - 1;   // on through the value: it may mention another @name
    }

    // Your own names are fine, and so are the theme's. One that nothing uses
    // and that is nearly ours is a slip, which GTK would never mention.
    for (const auto& [name, line] : own) {
        if (used.count(name)) continue;
        const std::string near = meant(name);
        if (!near.empty() || name.starts_with("code_"))
            return Trouble{line, "Naomi has no colour called “" + name + "”" +
                                     (near.empty() ? "." : ". Did you mean “" + near + "”?")};
    }
    out = std::move(p);
    return std::nullopt;
}

std::string palette_defines(const Palette& p) {
    std::string out;
    for (const auto& [name, value] : p.colours) out += std::string(kDefine) + " " + name + " " + value + ";\n";
    return out;
}

std::string palette_page(const Palette& p) {
    std::string out = std::string(":root { color-scheme: ") + (p.light() ? "light" : "dark") + ";";
    for (const auto& [name, value] : p.colours) {
        std::string there = name;
        std::replace(there.begin(), there.end(), '_', '-');
        out += " --" + there + ": " + value + ";";
    }
    return out + " }\n";
}

std::string palette_scheme(const Palette& p, const std::string& id) {
    struct Style { const char *style, *fore, *back, *more; };
    static constexpr Style styles[] = {
        {"text",                "code_text",           "code_ground",    ""},
        {"cursor",              "code_keyword",        "",               ""},
        {"selection",           "code_selection_text", "code_selection", ""},
        {"current-line",        "",                    "code_line",      ""},
        {"line-numbers",        "code_dim",            "code_ground",    ""},
        {"current-line-number", "code_text",           "code_line",      ""},
        {"bracket-match",       "code_selection_text", "code_selection", "bold='true'"},
        {"bracket-mismatch",    "code_ground",         "code_bad",       ""},
        {"search-match",        "code_ground",         "code_string",    ""},
        {"def:comment",              "code_comment", "", "italic='true'"},
        {"def:shebang",              "code_comment", "", "bold='true'"},
        {"def:doc-comment-element",  "code_name",    "", ""},
        {"def:keyword",              "code_keyword", "", "bold='true'"},
        {"def:statement",            "code_keyword", "", "bold='true'"},
        {"def:preprocessor",         "code_keyword", "", ""},
        {"def:type",                 "code_type",    "", ""},
        {"def:function",             "code_name",    "", ""},
        {"def:identifier",           "code_name",    "", ""},
        {"def:constant",             "code_number",  "", ""},
        {"def:boolean",              "code_number",  "", ""},
        {"def:number",               "code_number",  "", ""},
        {"def:string",               "code_string",  "", ""},
        {"def:special-char",         "code_number",  "", ""},
        {"def:heading",              "code_keyword", "", "bold='true'"},
        {"def:emphasis",             "",             "", "italic='true'"},
        {"def:strong-emphasis",      "",             "", "bold='true'"},
        {"def:inline-code",          "code_string",  "", ""},
        {"def:preformatted-section", "code_string",  "", ""},
        {"def:list-marker",          "code_type",    "", "bold='true'"},
        {"def:link-text",            "code_type",    "", ""},
        {"def:link-destination",     "code_comment", "", "underline='low'"},
        {"def:net-address",          "code_type",    "", "underline='low'"},
        {"def:underlined",           "",             "", "underline='low'"},
        {"def:insertion",            "code_good",    "", ""},
        {"def:deletion",             "code_bad",     "", ""},
        {"def:warning",              "code_string",  "", ""},
        {"def:error",                "code_bad",     "", "underline='error'"},
        {"def:note",                 "code_ground",  "code_string", "bold='true'"},
    };
    std::string out = "<?xml version='1.0' encoding='UTF-8'?>\n<style-scheme id='" + id +
                      "' name='Naomi' version='1.0'>\n  <metadata><property name='variant'>" +
                      (p.light() ? "light" : "dark") + "</property></metadata>\n";
    for (const auto& s : styles) {
        out += std::string("  <style name='") + s.style + "'";
        if (*s.fore) out += " foreground='" + p.at(s.fore) + "'";
        if (*s.back) out += " background='" + p.at(s.back) + "'";
        if (*s.more) out += std::string(" ") + s.more;
        out += "/>\n";
    }
    return out + "</style-scheme>\n";
}

double contrast(const std::string& a, const std::string& b) {
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

std::vector<std::string> palette_hard_to_read(const Palette& p) {
    std::vector<std::string> out;
    const auto want = [&](const std::string& text, const std::string& on, const std::string& colour, double least) {
        const double c = contrast(p.at(text), colour);
        if (c >= least) return;
        char ratio[64];
        std::snprintf(ratio, sizeof ratio, "%.1f:1, and %.1f:1 is wanted", std::floor(c * 10) / 10, least);
        out.push_back("“" + text + "” is hard to read on “" + on + "” (" + ratio + ")");
    };
    for (const char* g : {"ground", "ground_mid", "ground_end", "menu"}) want("ground_text", g, p.at(g), 4.5);
    // naomi.css lays the accent over the ground at half strength.
    want("ground_text", "accent", half_way(p.at("accent"), p.at("ground")), 4.5);
    for (const char* b : {"button", "button_end"}) want("button_text", b, p.at(b), 4.5);
    want("code_selection_text", "code_selection", p.at("code_selection"), 4.5);
    for (const char* t : {"code_text", "code_keyword", "code_type", "code_string", "code_number", "code_name",
                          "code_good", "code_bad", "code_comment", "code_dim"}) {
        const std::string text = t;
        const double least = text == "code_comment" || text == "code_dim" ? 3.0 : 4.5;
        want(text, "code_ground", p.at("code_ground"), least);
        want(text, "code_line", p.at("code_line"), least);
    }
    return out;
}

}  // namespace naomi::core

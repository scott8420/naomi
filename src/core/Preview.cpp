#include "core/Preview.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <string_view>

namespace naomi::core {

namespace {

char low(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
bool letter(char c) { return low(c) >= 'a' && low(c) <= 'z'; }

std::string lowered(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), low);
    return s;
}

int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = low(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

std::string unescaped(std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
            out += static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2]));
            i += 2;
        } else out += s[i];
    }
    return out;
}

// Is there a web address at `at`, quotes and spaces aside?
bool web_at(std::string_view t, std::size_t at) {
    while (at < t.size() && (space(t[at]) || t[at] == '"' || t[at] == '\'')) ++at;
    const auto rest = t.substr(at, 8);
    return rest.starts_with("//") || rest.starts_with("http://") || rest.starts_with("https://");
}

// name = "value", inside a tag: where the value starts, or npos.
std::size_t value_of(std::string_view tag, std::string_view name) {
    for (auto i = tag.find(name); i != std::string_view::npos; i = tag.find(name, i + 1)) {
        if (i > 0 && !space(tag[i - 1]) && tag[i - 1] != '"' && tag[i - 1] != '\'') continue;
        auto j = i + name.size();
        while (j < tag.size() && space(tag[j])) ++j;
        if (j < tag.size() && tag[j] == '=') return j + 1;
    }
    return std::string_view::npos;
}

// onclick="..." and the like.
bool has_handler(std::string_view tag) {
    for (auto i = tag.find("on"); i != std::string_view::npos; i = tag.find("on", i + 1)) {
        if (i == 0 || (!space(tag[i - 1]) && tag[i - 1] != '"' && tag[i - 1] != '\'')) continue;
        auto j = i + 2;
        while (j < tag.size() && letter(tag[j])) ++j;
        if (j == i + 2) continue;
        while (j < tag.size() && space(tag[j])) ++j;
        if (j < tag.size() && tag[j] == '=') return true;
    }
    return false;
}

}  // namespace

PreviewKind preview_kind(const std::string& path) {
    const auto ext = lowered(std::filesystem::path(path).extension().string());
    const auto is = [&](std::initializer_list<const char*> all) { return std::find(all.begin(), all.end(), ext) != all.end(); };
    if (is({".md", ".markdown", ".mdown", ".mkdn", ".mkd"})) return PreviewKind::Markdown;
    if (is({".html", ".htm", ".xhtml"})) return PreviewKind::Html;
    if (is({".svg"})) return PreviewKind::Svg;
    return PreviewKind::None;
}

bool wants_more(PreviewKind kind, const std::string& text) {
    if (kind == PreviewKind::None) return false;
    const std::string low_text = lowered(text);
    const std::string_view t(low_text);

    if (kind == PreviewKind::Markdown) {   // ![](https://...), and [name]: https://... may be a picture's too
        for (auto i = t.find("!["); i != std::string_view::npos; i = t.find("![", i + 2)) {
            const auto shut = t.find("](", i);
            if (shut != std::string_view::npos && t.substr(i, shut - i).find('\n') == std::string_view::npos) {
                auto at = shut + 2;
                if (at < t.size() && t[at] == '<') ++at;
                if (web_at(t, at)) return true;
            }
        }
    }
    for (auto i = t.find('<'); i != std::string_view::npos; i = t.find('<', i + 1)) {
        if (i + 1 >= t.size() || !letter(t[i + 1])) continue;
        const auto tag = t.substr(i, std::min(t.find('>', i), t.size()) - i);
        // Markdown never runs a script, switch or no switch.
        if (kind != PreviewKind::Markdown && (tag.starts_with("<script") || has_handler(tag))) return true;
        for (const char* name : {"src", "srcset", "poster", "data"})
            if (const auto v = value_of(tag, name); v != std::string_view::npos && web_at(tag, v)) return true;
        const bool link = tag.starts_with("<link") || tag.starts_with("<image") || tag.starts_with("<use") || tag.starts_with("<feimage");
        if (link)
            for (const char* name : {"href", "xlink:href"})
                if (const auto v = value_of(tag, name); v != std::string_view::npos && web_at(tag, v)) return true;
    }
    if (kind == PreviewKind::Markdown) return false;   // url( and @import are words there
    for (const std::string_view word : {"url(", "@import"})
        for (auto i = t.find(word); i != std::string_view::npos; i = t.find(word, i + 1))
            if (web_at(t, i + word.size())) return true;
    return false;
}

std::string file_uri(const std::string& path) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out = "file://";
    for (const char c : path) {
        const auto u = static_cast<unsigned char>(c);
        if (letter(c) || (c >= '0' && c <= '9') || std::string_view("-_.~/").find(c) != std::string_view::npos) out += c;
        else { out += '%'; out += digits[u >> 4]; out += digits[u & 15]; }
    }
    return out;
}

Link resolve_link(const std::string& uri, const std::string& here) {
    Link l;
    l.uri = uri;
    const std::string small = lowered(uri.substr(0, 16));
    for (const char* web : {"http://", "https://", "mailto:"})
        if (small.starts_with(web)) { l.kind = Link::Kind::Web; return l; }
    if (!small.starts_with("file://")) return l;

    std::string_view rest(uri);
    rest.remove_prefix(7);
    if (!rest.starts_with('/')) {   // file://localhost/... is this machine; any other is not
        if (!lowered(std::string(rest.substr(0, 10))).starts_with("localhost/")) return l;
        rest.remove_prefix(9);
    }
    if (const auto hash = rest.find('#'); hash != std::string_view::npos) {
        l.anchor = unescaped(rest.substr(hash + 1));
        rest = rest.substr(0, hash);
    }
    rest = rest.substr(0, rest.find('?'));
    const std::string path = unescaped(rest);
    if (path.find('\0') != std::string::npos) return l;
    l.path = std::filesystem::path(path).lexically_normal().string();
    l.kind = l.path == std::filesystem::path(here).lexically_normal().string() ? Link::Kind::Here : Link::Kind::File;
    if (l.anchor.size() > 1 && l.anchor.size() < 9 && l.anchor[0] == 'L' && l.anchor.find_first_not_of("0123456789", 1) == std::string::npos)
        l.line = std::atoi(l.anchor.c_str() + 1);
    return l;
}

}  // namespace naomi::core

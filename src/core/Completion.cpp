#include "core/Completion.hpp"

#include <algorithm>

namespace naomi::core {

namespace {
constexpr int kFew = 3;      // letters of a name before it is a moment to offer something; as in Kate

bool digit(char c) { return c >= '0' && c <= '9'; }
bool lower(char c) { return c >= 'a' && c <= 'z'; }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
char low(char c) { return upper(c) ? static_cast<char>(c - 'A' + 'a') : c; }
bool in_name(char c) { return c == '_' || digit(c) || lower(c) || upper(c) || static_cast<unsigned char>(c) >= 0x80; }
int letters(std::string_view s) {
    return static_cast<int>(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}
std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    return s;
}
bool take(std::string_view& s, std::string_view lead) {
    if (!s.starts_with(lead)) return false;
    s.remove_prefix(lead.size());
    return true;
}

// Inside an #include's quotes: what is written of the path, all of it.
std::optional<std::string_view> path_in_include(std::string_view line) {
    line = trimmed(line);
    if (!take(line, "#")) return std::nullopt;
    line = trimmed(line);
    if (!take(line, "include") && !take(line, "import")) return std::nullopt;
    line = trimmed(line);
    if (line.empty() || (line[0] != '<' && line[0] != '"')) return std::nullopt;
    const char shut = line[0] == '<' ? '>' : '"';
    line.remove_prefix(1);
    if (line.find(shut) != line.npos) return std::nullopt;
    return line;
}

bool starts_part(std::string_view name, std::size_t i) {
    if (i == 0) return true;
    const char a = name[i - 1], b = name[i];
    return a == '_' || a == ':' || a == '-' || (upper(b) && !upper(a)) || (upper(b) && i + 1 < name.size() && lower(name[i + 1])) || (digit(b) && !digit(a));
}

// Each letter goes on from the last or starts another part, from the first one on; or
// all of it is one piece, from the start of any part.
bool by_parts(std::string_view name, std::string_view typed) {
    std::vector<bool> last(name.size()), next(name.size());   // could the letters so far end here?
    for (std::size_t t = 0; t < typed.size(); ++t) {
        bool before = false, any = false;                     // somewhere to the left
        for (std::size_t i = 0; i < name.size(); ++i) {
            next[i] = low(name[i]) == low(typed[t]) && (t == 0 ? i == 0 : (i > 0 && last[i - 1]) || (before && starts_part(name, i)));
            any = any || next[i];
            before = before || last[i];
        }
        last.swap(next);
        if (any) continue;
        for (std::size_t i = 1; i + typed.size() <= name.size(); ++i)
            if (starts_part(name, i) && std::equal(typed.begin(), typed.end(), name.begin() + static_cast<std::ptrdiff_t>(i), [](char a, char b) { return low(a) == low(b); })) return true;
        return false;
    }
    return true;
}
}  // namespace

std::optional<Wanted> wanted_at(std::string_view before, const std::vector<std::string>& leads, std::string_view more) {
    if (const auto path = path_in_include(before)) return Wanted{letters(path->substr(path->rfind('/') + 1)), true};

    std::size_t from = before.size();
    while (from > 0 && (in_name(before[from - 1]) || more.find(before[from - 1]) != more.npos)) --from;
    const auto word = before.substr(from), rest = before.substr(0, from);
    // Nor an option, "--all": to know those, a shell's server runs the command it is for.
    if (!word.empty() && (digit(word[0]) || !in_name(word[0]))) return std::nullopt;
    Wanted w{letters(word), letters(word) >= kFew};
    for (const auto& lead : leads) {
        if (lead.empty() || !rest.ends_with(lead)) continue;
        if (lead == ".") {   // 1. and 0x1.f and ...
            std::size_t number = from - 1;
            while (number > 0 && (in_name(before[number - 1]) || before[number - 1] == '.')) --number;
            const auto what = before.substr(number, from - 1 - number);
            if (!what.empty() && (digit(what.front()) || what.back() == '.')) return std::nullopt;
        }
        if (lead[0] == '$' && !after_dollar(before)) continue;
        w.now = true;
    }
    return w;
}

bool after_dollar(std::string_view before) {
    while (!before.empty() && in_name(before.back())) before.remove_suffix(1);
    if (before.ends_with('{')) before.remove_suffix(1);
    if (!before.ends_with('$')) return false;
    before.remove_suffix(1);
    char in = 0;                             // the quotes it is in: '$x' is only itself, and so is \$x
    bool as_is = false;
    for (const char c : before) {
        if (as_is) { as_is = false; continue; }
        if (c == '\\' && in != '\'') as_is = true;
        else if (in == 0 && (c == '"' || c == '\'')) in = c;
        else if (c == in) in = 0;
    }
    return in != '\'' && !as_is;
}

int fits(std::string_view name, std::string_view typed) {
    if (name.starts_with(typed)) return 0;
    if (name.size() >= typed.size() && std::equal(typed.begin(), typed.end(), name.begin(), [](char a, char b) { return low(a) == low(b); })) return 1;
    return by_parts(name, typed) ? 2 : -1;
}

std::vector<int> sift(const std::vector<Offer>& all, std::string_view typed) {
    const bool capitals = std::any_of(typed.begin(), typed.end(), upper);   // or they may not be meant
    std::vector<std::pair<int, int>> found;
    bool news = false;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const int how = fits(all[i].name, typed);
        if (how < 0) continue;
        found.emplace_back(how == 1 && !capitals ? 0 : how, static_cast<int>(i));
        news = news || all[i].put != typed;
    }
    std::vector<int> out;
    if (!news) return out;
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& f : found) out.push_back(f.second);
    return out;
}

Taken taken(const Offer& o, std::string_view before, std::string_view after) {
    Taken t{o.put, letters(o.put), 0, false};
    if (o.kind == OfferKind::File) {   // the quote may be there already
        if (!o.put.empty() && !after.empty() && (o.put.back() == '"' || o.put.back() == '>') && after[0] == o.put.back()) t.over = 1;
        return t;
    }
    // In the middle of a word whose end is what is being written: "pus|_back".
    std::size_t tail = 0;
    while (tail < after.size() && in_name(after[tail])) ++tail;
    if (tail > 0 && std::string_view(o.put).ends_with(after.substr(0, tail))) t.over = letters(after.substr(0, tail));
    after.remove_prefix(t.over > 0 ? tail : 0);

    // A function is called, unless it is only named: &Shell::on_new, using std::sort.
    if (o.kind != OfferKind::Function || !o.more.starts_with('(') || (!after.empty() && (after[0] == '(' || in_name(after[0])))) return t;
    if (trimmed(before).starts_with("using ") || trimmed(before).starts_with("#")) return t;
    if (trimmed(before).starts_with("from ") || trimmed(before).starts_with("import ")) return t;   // Python's
    auto lead = before;
    while (!lead.empty() && (in_name(lead.back()) || lead.back() == ':')) lead.remove_suffix(1);
    if (lead.ends_with('&') && !lead.ends_with("&&")) return t;
    const bool takes = !o.more.starts_with("()") || o.others > 0;
    t.put += "()";
    t.caret += takes ? 1 : 2;
    t.closes = takes;
    return t;
}

}  // namespace naomi::core

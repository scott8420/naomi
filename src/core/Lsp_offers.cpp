#include "LspJson.hpp"

#include <algorithm>
#include <utility>

// Lsp_offers.cpp -- what a language server says could be written next, read into
// core/Completion's Offers. One that would do anything but write in the word's place,
// and perhaps add an #include or an import above it, isn't offered.

namespace naomi::core {

namespace {
constexpr std::size_t kMostWords = 400;      // of a comment: it is read while typing

OfferKind kind_of(long long k) {   // LSP's CompletionItemKind
    switch (k) {
        case 2: case 3: case 4:                    return OfferKind::Function;
        case 7: case 8: case 13: case 22: case 25: return OfferKind::Type;
        case 6:                                    return OfferKind::Variable;
        case 5: case 10:                           return OfferKind::Member;
        case 12: case 20: case 21:                 return OfferKind::Value;
        case 14: case 15:                          return OfferKind::Word;
        case 9:                                    return OfferKind::Space;
        case 17: case 19:                          return OfferKind::File;
        default:                                   return OfferKind::Other;
    }
}

// Its first lines, without the marks of the tool that makes books of them.
std::string comment(const json& j) {
    std::string all = j.is_string() ? j.get<std::string>() : words(j, "value"), out;
    int lines = 0;
    for (std::size_t at = 0; at < all.size() && lines < 3;) {
        const auto end = std::min(all.find('\n', at), all.size());
        std::string line = all.substr(at, end - at);
        at = end + 1;
        for (const std::string mark : {"@brief ", "\\brief "}) if (line.starts_with(mark)) line.erase(0, mark.size());
        if (line.empty()) { if (lines > 0) break; continue; }
        if (lines == 0 && (line.starts_with("From <") || line.starts_with("From \""))) continue;   // clangd's; `adds` says it if it matters
        if (line[0] == '@' || line[0] == '\\') break;
        out += (out.empty() ? "" : "\n") + line;
        ++lines;
    }
    if (out.size() <= kMostWords) return out;
    std::size_t n = kMostWords;
    while (n > 0 && !starts_char(out[n])) --n;
    return out.substr(0, n) + "…";
}

bool one_line(const std::string& s) { return s.find_first_of("\n\r") == s.npos; }

// `line` as an entry of a Go file's imports: "" if it is none, "-" if it is part of the
// form alone, or empty; else what it imports: `f "fmt"`.
std::string go_import(std::string line) {
    const auto trim = [&] {
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
        line.erase(0, std::min(line.find_first_not_of(" \t"), line.size()));
    };
    trim();
    if (line.empty() || line == "(" || line == ")" || line == "import (" || line == "import(") return "-";
    if (line.starts_with("import ")) line.erase(0, 7);
    trim();
    const auto open = line.find('"'), shut = open == line.npos ? line.npos : line.find('"', open + 1);
    if (shut == line.npos || shut == open + 1) return "";
    const auto after = line.substr(shut + 1), name = line.substr(0, open);
    if (const auto more = after.find_first_not_of(" \t"); more != after.npos && !std::string_view(after).substr(more).starts_with("//")) return "";
    if (name.find_first_of("(){};=,:/") != name.npos) return "";
    return line.substr(0, shut + 1);
}

// What is changed besides. Only an #include on a line of its own above the word, or one
// more import where Go has them: gopls writes that as bits of letters here and there, so
// what counts is what the lines become.
bool read_extra(const json& extra, const Ruler& ruler, const std::string& text, int from, Offer& o) {
    if (extra.is_null() || (extra.is_array() && extra.empty())) return true;
    if (!extra.is_array()) return false;
    struct Bit { Ruler::Spot a, b; std::string put; };
    std::vector<Bit> bits;
    for (const auto& e : extra) {
        bits.push_back({ruler.spot(part(part(e, "range"), "start")), ruler.spot(part(part(e, "range"), "end")), words(e, "newText")});
        const auto& x = bits.back();
        if (!part(e, "range").is_object() || x.b.at < x.a.at || x.b.at > from) return false;
        if (bits.size() > 1 && x.a.at < bits[bits.size() - 2].b.at) return false;
    }
    if (const auto& x = bits.front(); x.put.starts_with("#include ") || x.put.starts_with("#import ")) {
        o.adds = x.put;
        o.adds_at = x.a.at;
        o.adds_what = o.adds.substr(0, o.adds.size() - 1);
        return bits.size() == 1 && x.a.at == x.b.at && x.a.at == ruler.begin(x.a.line) && o.adds.ends_with('\n') && one_line(o.adds_what);
    }

    // The lines they are in, before and after.
    const auto start = [&](const Ruler::Spot& s) { const auto nl = s.byte == 0 ? text.npos : text.rfind('\n', s.byte - 1); return nl == text.npos ? 0 : nl + 1; };
    const auto end = std::min(text.find('\n', bits.back().b.byte), text.size());
    std::size_t at = start(bits.front().a);
    int chars = ruler.begin(bits.front().a.line);
    const std::string old = text.substr(at, end - at);
    std::string now;
    for (const auto& x : bits) {
        now += text.substr(at, x.a.byte - at) + x.put;
        at = x.b.byte;
    }
    now += text.substr(at, end - at);
    const auto lines = [](const std::string& s) {
        std::vector<std::string> out;
        for (std::size_t i = 0; i <= s.size();) { const auto nl = std::min(s.find('\n', i), s.size()); out.push_back(s.substr(i, nl - i)); i = nl + 1; }
        return out;
    };
    auto was = lines(old), is = lines(now);
    const auto letters = [](const std::string& s) { return static_cast<int>(std::count_if(s.begin(), s.end(), starts_char)); };
    while (!was.empty() && !is.empty() && was.front() == is.front()) { chars += letters(was.front()) + 1; was.erase(was.begin()); is.erase(is.begin()); }
    while (!was.empty() && !is.empty() && was.back() == is.back()) { was.pop_back(); is.pop_back(); }
    if (end == text.size()) return false;    // a last line without an end: no imports there, with a word below them
    std::vector<std::string> had, has;
    for (const auto& l : was) { const auto i = go_import(l); if (i.empty()) return false; if (i != "-") had.push_back(i); o.adds_over += letters(l) + 1; }
    for (const auto& l : is) { const auto i = go_import(l); if (i.empty()) return false; if (i != "-") has.push_back(i); o.adds += l + "\n"; }
    if (chars + o.adds_over > from) return false;   // the word's own line
    for (const auto& i : had) {
        const auto there = std::find(has.begin(), has.end(), i);
        if (there == has.end()) return false;
        has.erase(there);
    }
    o.adds_at = chars;
    if (has.size() == 1) o.adds_what = "import " + has.front();
    return has.size() == 1;
}

// gopls has what a function takes in its type: "func(a int) error".
void split_func(Offer& o) {
    if (o.kind != OfferKind::Function || !o.more.empty() || !o.type.starts_with("func(")) return;
    int deep = 0;
    for (std::size_t i = 4; i < o.type.size(); ++i) {
        if (o.type[i] == '(') ++deep;
        if (o.type[i] != ')' || --deep > 0) continue;
        o.more = o.type.substr(4, i - 3);
        o.type.erase(0, std::min(o.type.find_first_not_of(' ', i + 1), o.type.size()));
        return;
    }
}
}  // namespace

std::vector<Offer> read_offers(const json& result, const Lsp::Question& q, const std::string& text, Units units) {
    const auto& items = result.is_array() ? result : part(result, "items");
    std::vector<Offer> out;
    if (!items.is_array()) return out;
    const Ruler ruler(text, units);
    std::vector<std::pair<std::string, Offer>> all;
    // Asked for the members of something it doesn't know, clangd says whatever there is
    // elsewhere: b.std::wifstream. A member needs no more than its name.
    const auto before = ruler.byte_before(q.from);
    const bool member = before == '.' || before == '>', inside = member || before == ':';
    const bool dollar = before == '$' || (before == '{' && ruler.byte_before(q.from - 1) == '$');   // a shell's: a variable, and no program
    for (const auto& i : items) {
        Offer o;
        const auto kind = number(i, "kind", 0);
        const auto& tags = part(i, "tags");
        o.old = (part(i, "deprecated").is_boolean() && part(i, "deprecated").get<bool>()) || (tags.is_array() && std::find(tags.begin(), tags.end(), json(1)) != tags.end());
        if (kind == 1 && o.old) continue;   // clangd's, before it has read the headers: any word there is in the file
        if (number(i, "insertTextFormat", 1) != 1) continue;
        std::string label = words(i, "label");
        if (label.empty()) continue;
        o.kind = kind_of(kind);
        if (dollar && (o.kind == OfferKind::Function || o.kind == OfferKind::Word)) continue;
        o.put = words(i, "insertText");
        if (o.put.empty()) o.put = label;
        if (const auto& edit = part(i, "textEdit"); edit.is_object()) {
            const auto& range = part(edit, "range").is_object() ? part(edit, "range") : part(edit, "insert");
            if (ruler.spot(part(range, "start")).at != q.from || ruler.spot(part(range, "end")).at != q.at) continue;
            o.put = words(edit, "newText");
        }
        if (o.put.empty() || !one_line(o.put) || !read_extra(part(i, "additionalTextEdits"), ruler, text, q.from, o)) continue;
        if ((inside && o.put.find("::") != o.put.npos) || (member && o.adds.starts_with('#'))) continue;
        o.name = words(i, "filterText");
        if (o.name.empty()) o.name = o.put;
        for (const std::string mark : {" ", "•"}) if (label.starts_with(mark)) label.erase(0, mark.size());   // clangd's: • adds an #include
        const bool split = label.starts_with(o.put);
        o.shown = split ? o.put : label;
        if (split) o.more = label.substr(o.put.size());
        if (o.kind == OfferKind::File && (o.shown.ends_with('"') || o.shown.ends_with('>'))) o.shown.pop_back();
        o.type = words(i, "detail");
        split_func(o);
        o.words = comment(part(i, "documentation"));
        for (auto* s : {&o.shown, &o.more, &o.type}) std::replace(s->begin(), s->end(), '\n', ' ');
        auto order = words(i, "sortText");
        all.emplace_back(order.empty() ? label : std::move(order), std::move(o));
    }
    std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [order, o] : all) {
        const auto same = std::find_if(out.begin(), out.end(), [&o = o](const Offer& x) { return x.put == o.put && x.kind == o.kind && x.adds == o.adds; });
        if (same == out.end()) out.push_back(std::move(o));
        else if (same->more != o.more) ++same->others;
    }
    return out;
}

}  // namespace naomi::core

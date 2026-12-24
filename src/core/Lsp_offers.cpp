#include "LspJson.hpp"

#include <algorithm>
#include <utility>

// Lsp_offers.cpp -- what a language server says could be written next, read into
// core/Completion's Offers. One that would do anything but write in the word's place,
// and perhaps add an #include above it, isn't offered.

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

// What is changed besides. Only an #include, on a line of its own above the word.
bool read_extra(const json& extra, const Ruler& ruler, int from, Offer& o) {
    if (!extra.is_array() || extra.empty()) return true;
    if (extra.size() != 1) return false;
    const auto a = ruler.spot(part(part(extra[0], "range"), "start")), b = ruler.spot(part(part(extra[0], "range"), "end"));
    o.adds = words(extra[0], "newText");
    o.adds_at = a.at;
    return a.at == b.at && a.at <= from && a.at == ruler.begin(a.line) && (o.adds.starts_with("#include ") || o.adds.starts_with("#import ")) &&
           o.adds.ends_with('\n') && one_line(o.adds.substr(0, o.adds.size() - 1));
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
        o.put = words(i, "insertText");
        if (o.put.empty()) o.put = label;
        if (const auto& edit = part(i, "textEdit"); edit.is_object()) {
            const auto& range = part(edit, "range").is_object() ? part(edit, "range") : part(edit, "insert");
            if (ruler.spot(part(range, "start")).at != q.from || ruler.spot(part(range, "end")).at != q.at) continue;
            o.put = words(edit, "newText");
        }
        if (o.put.empty() || !one_line(o.put) || !read_extra(part(i, "additionalTextEdits"), ruler, q.from, o)) continue;
        if ((inside && o.put.find("::") != o.put.npos) || (member && !o.adds.empty())) continue;
        o.name = words(i, "filterText");
        if (o.name.empty()) o.name = o.put;
        for (const std::string mark : {" ", "•"}) if (label.starts_with(mark)) label.erase(0, mark.size());   // clangd's: • adds an #include
        const bool split = label.starts_with(o.put);
        o.shown = split ? o.put : label;
        if (split) o.more = label.substr(o.put.size());
        if (o.kind == OfferKind::File && (o.shown.ends_with('"') || o.shown.ends_with('>'))) o.shown.pop_back();
        o.type = words(i, "detail");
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

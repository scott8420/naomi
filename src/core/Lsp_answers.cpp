#include "LspJson.hpp"
#include "core/Preview.hpp"   // file_uri
#include "core/Workspace.hpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>

// Lsp_answers.cpp -- what a language server is asked, and what its answers say. The
// places come back as core/Search's FileHits, so the panel can list them and
// core/Contents can write them.

namespace fs = std::filesystem;

namespace naomi::core {

namespace {
constexpr std::size_t kMostWords = 2000;     // of a hover: a tooltip can't scroll

// "Cannot rename symbol: there is no symbol at the given location": the last part says it.
std::string reason(const json& error) {
    std::string s = words(error, "message");
    for (const std::string lead : {"Cannot rename symbol: ", "invalid name: "})
        if (s.starts_with(lead)) s.erase(0, lead.size());
    if (s.empty()) return "It gave no answer";
    if (s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

// Asked for plain words, some servers send Markdown all the same. A line of it at a
// time: what it says stays, and the marks around it go, but not inside a fence.
std::string unmarked(const std::string& s) {
    std::string out;
    bool code = false;
    for (std::size_t at = 0; at < s.size();) {
        const auto end = std::min(s.find('\n', at), s.size());
        std::string line = s.substr(at, end - at);
        at = end + 1;
        if (line.starts_with("```")) { code = !code; continue; }
        for (const std::string mark : {"**", "`", "*"})
            for (auto a = line.find(mark); !code && a != line.npos; a = line.find(mark, a)) {
                const auto b = line.find(mark, a + mark.size());
                if (b == line.npos) break;
                line.erase(b, mark.size()).erase(a, mark.size());
                a = b - mark.size();
            }
        out += line + "\n";
    }
    return out;
}

std::string hover_words(const json& contents) {
    if (contents.is_string()) return contents.get<std::string>();
    if (contents.is_object()) return words(contents, "kind") == "markdown" ? unmarked(words(contents, "value")) : words(contents, "value");
    std::string out;
    if (contents.is_array())
        for (const auto& c : contents)
            if (const auto one = hover_words(c); !one.empty()) out += (out.empty() ? "" : "\n\n") + one;
    return out;
}

std::string cut_short(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    if (s.size() <= kMostWords) return s;
    std::size_t n = kMostWords;
    while (n > 0 && !starts_char(s[n])) --n;
    return s.substr(0, n) + "…";
}

// Places, before anybody has looked at the files they are in.
struct Range {
    const json* range = nullptr;
    std::string put;                         // of a rename: what goes there
};
using Ranges = std::map<std::string, std::vector<Range>, decltype(&name_before)>;

void add_place(const json& p, Ranges& out) {
    const bool link = p.is_object() && p.contains("targetUri");
    const auto path = path_in(words(p, link ? "targetUri" : "uri"));
    const auto& range = part(p, link ? "targetSelectionRange" : "range");
    if (!path.empty() && range.is_object()) out[path].push_back({&range, {}});
}

struct Texts {
    const TextOf& given;
    TextFile      file;
    const std::string* of(const std::string& path) {
        if (const auto* t = given ? given(path) : nullptr) return t;
        std::string why;
        return read_text_file(path, file, why) ? &file.text : nullptr;
    }
};

bool in_word(char c) {
    const auto u = static_cast<unsigned char>(c);
    return u == '_' || u >= 0x80 || (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z');
}
// `word` at `at` in `text`, and no part of a longer one.
bool whole_word(const std::string& text, std::size_t at, const std::string& word) {
    const auto end = at + word.size();
    return text.compare(at, word.size(), word) == 0 && (at == 0 || !in_word(text[at - 1])) && (end >= text.size() || !in_word(text[end]));
}

std::vector<Match> spans(const std::string& text, Units units, const std::vector<Range>& ranges) {
    const Ruler ruler(text, units);
    std::vector<Match> all;
    for (const auto& r : ranges) {
        const auto a = ruler.spot(part(*r.range, "start")).byte, b = ruler.spot(part(*r.range, "end")).byte;
        all.push_back({a, std::max(a, b), {}});
    }
    return all;
}

// Some give all of a function for where it is defined: only its name is meant.
void name_only(const std::string& text, const std::string& name, std::vector<Match>& all) {
    for (auto& m : all) {
        const auto end = std::min(text.find('\n', m.begin), text.size());
        m.end = std::min(m.end, end);
        for (auto at = name.empty() ? text.npos : text.find(name, m.begin); at < m.end; at = text.find(name, at + 1))
            if (whole_word(text, at, name)) { m.begin = at; m.end = at + name.size(); break; }
    }
}

// Some send all of a file anew for a rename. Where in `old` do the words stand that make
// it `fresh`? Nothing: it isn't only `was` that has become `now`.
std::optional<std::vector<std::size_t>> renamed_in(const std::string& old, std::string fresh, const std::string& was, const std::string& now) {
    std::erase(fresh, '\r');                  // as Naomi has every text
    std::vector<std::size_t> out;
    std::size_t i = 0, k = 0;
    while (i < old.size()) {
        if (whole_word(old, i, was) && whole_word(fresh, k, now)) {
            out.push_back(i);
            i += was.size();
            k += now.size();
        } else if (k < fresh.size() && old[i] == fresh[k]) { ++i; ++k; }
        else return std::nullopt;
    }
    return k == fresh.size() ? std::optional(out) : std::nullopt;
}

// Each file's places, in order; the same one twice is one. False: two overlap.
bool lay_out(const std::string& text, std::vector<Match> all, FileHits& out) {
    std::sort(all.begin(), all.end(), [](const Match& a, const Match& b) { return std::pair(a.begin, a.end) < std::pair(b.begin, b.end); });
    all.erase(std::unique(all.begin(), all.end(), [](const Match& a, const Match& b) { return a.begin == b.begin && a.end == b.end; }), all.end());
    for (std::size_t i = 1; i < all.size(); ++i) if (all[i].begin < all[i - 1].end) return false;
    out.text = stamp_of(text);
    out.hits = describe(text, std::move(all));
    return true;
}

std::string shown_as(const std::string& path, const std::string& folder) {
    return !folder.empty() && path != folder && is_inside(path, folder) ? path.substr(folder.ends_with('/') ? folder.size() : folder.size() + 1) : path;
}

void read_places(const json& result, Units units, const std::string& folder, const TextOf& text_of, const std::string& name, Lsp::Answer& out) {
    Ranges places(&name_before);
    if (result.is_array()) for (const auto& p : result) add_place(p, places);
    else add_place(result, places);
    Texts texts{text_of, {}};
    for (const auto& [path, ranges] : places) {
        FileHits f;
        f.path = path;
        f.shown = shown_as(path, folder);
        const auto* text = texts.of(path);
        auto all = text ? spans(*text, units, ranges) : std::vector<Match>{};
        if (text) name_only(*text, name, all);
        // Overlapping ones are no trouble to look at: the first of them will do.
        if (!text || (!lay_out(*text, all, f) && !lay_out(*text, {all.front()}, f))) out.unread += static_cast<int>(ranges.size());
        else out.files.push_back(std::move(f));
    }
    out.ok = true;
}

// Nothing is taken on trust here: these places get written to. Every one must have the
// old name in it, whole, in the text as Naomi has it.
void read_rename(const json& result, const Lsp::Question& q, Units units, const std::string& folder, const TextOf& text_of, Lsp::Answer& out) {
    Ranges places(&name_before);
    const auto refuse = [&](const std::string& why) { out.files.clear(); out.words = why; };
    const auto take = [&](const std::string& uri, const json& edits) {
        const auto path = path_in(uri);
        if (path.empty() || !edits.is_array()) return false;
        for (const auto& e : edits) {
            if (!part(e, "range").is_object()) return false;
            places[path].push_back({&part(e, "range"), words(e, "newText")});
        }
        return true;
    };
    bool plain = true;
    const auto& changes = part(result, "changes");
    const auto& documents = part(result, "documentChanges");
    if (documents.is_array()) for (const auto& d : documents) plain = plain && !d.contains("kind") && take(words(part(d, "textDocument"), "uri"), part(d, "edits"));
    else if (changes.is_object()) for (const auto& [uri, edits] : changes.items()) plain = plain && take(uri, edits);
    if (!plain) { refuse("It would change more than the name"); return; }
    if (q.was.empty() || q.now.empty() || places.empty()) { refuse("It found nothing to change"); return; }

    const std::string stale = " isn't as it was when it was read: save it, and try again";
    Texts texts{text_of, {}};
    for (const auto& [path, ranges] : places) {
        const std::string name = "“" + fs::path(path).filename().string() + "”";
        FileHits f;
        f.path = path;
        f.shown = shown_as(path, folder);
        const auto* text = texts.of(path);
        if (!text) { refuse(name + " can't be read"); return; }
        const auto all = spans(*text, units, ranges);
        std::vector<Match> only;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (ranges[i].put == q.now) { only.push_back(all[i]); continue; }
            const auto old = text->substr(all[i].begin, all[i].end - all[i].begin);
            const auto at = renamed_in(old, ranges[i].put, q.was, q.now);
            // A long one is about the whole file, which is another than it read.
            if (!at) { refuse(old.find('\n') == old.npos ? "It would change more than the name" : name + stale); return; }
            for (const auto a : *at) only.push_back({all[i].begin + a, all[i].begin + a + q.was.size(), {}});
        }
        if (only.empty()) continue;
        const bool good = lay_out(*text, std::move(only), f) &&
                          std::all_of(f.hits.begin(), f.hits.end(), [&](const Hit& h) { return h.was == q.was && whole_word(*text, h.at, q.was); });
        if (!good) { refuse(name + stale); return; }
        out.files.push_back(std::move(f));
    }
    if (out.files.empty()) { refuse("It found nothing to change"); return; }
    out.ok = true;
}
}  // namespace

const char* method_of(Lsp::Wish w) {
    switch (w) {
        case Lsp::Wish::Hover:      return "textDocument/hover";
        case Lsp::Wish::Definition: return "textDocument/definition";
        case Lsp::Wish::Uses:       return "textDocument/references";
        case Lsp::Wish::Name:       return "textDocument/prepareRename";
        case Lsp::Wish::Rename:     return "textDocument/rename";
        case Lsp::Wish::Offers:     return "textDocument/completion";
    }
    return "";
}

json word_at(int at, const std::string& text, Units units) {
    const Ruler ruler(text, units);
    const auto here = ruler.spot(ruler.position(at)).byte;
    auto from = here, to = here;
    while (from > 0 && in_word(text[from - 1])) --from;
    while (to < text.size() && in_word(text[to])) ++to;
    if (from == to || (text[from] >= '0' && text[from] <= '9')) return {{"result", nullptr}};
    const auto letters = [&](std::size_t a, std::size_t b) { return static_cast<int>(std::count_if(text.begin() + static_cast<std::ptrdiff_t>(a), text.begin() + static_cast<std::ptrdiff_t>(b), starts_char)); };
    return {{"result", {{"start", ruler.position(at - letters(from, here))}, {"end", ruler.position(at + letters(here, to))}}}};
}

json question(const Lsp::Question& q, const std::string& text, Units units) {
    json p = {{"textDocument", {{"uri", file_uri(q.path)}}}, {"position", Ruler(text, units).position(q.at)}};
    if (q.wish == Lsp::Wish::Uses) p["context"] = {{"includeDeclaration", true}};
    if (q.wish == Lsp::Wish::Rename) p["newName"] = q.now;
    return p;
}

void read_answer(const json& message, const Lsp::Question& q, Units units, const std::string& folder, const TextOf& text_of, Lsp::Answer& out) {
    out.wish = q.wish;
    out.path = q.path;
    if (!message.is_object() || !message.contains("result")) { out.words = reason(part(message, "error")); return; }
    const auto& result = message["result"];
    const auto about = [&](const json& range) {
        const auto* text = text_of ? text_of(q.path) : nullptr;
        if (!text || !range.is_object()) return false;
        const Ruler ruler(*text, units);
        out.from = ruler.spot(part(range, "start")).at;
        out.to = std::max(out.from, ruler.spot(part(range, "end")).at);
        return true;
    };
    switch (q.wish) {
        case Lsp::Wish::Hover:
            out.words = cut_short(hover_words(part(result, "contents")));
            if (!about(part(result, "range"))) out.from = out.to = q.at;
            out.ok = true;
            return;
        case Lsp::Wish::Name:   // the range, or that and a name for it
            out.ok = about(result.contains("range") ? part(result, "range") : result) && out.from < out.to;
            if (!out.ok) out.words = "There is no name here";
            return;
        case Lsp::Wish::Rename: read_rename(result, q, units, folder, text_of, out); return;
        case Lsp::Wish::Offers:
            out.from = q.from;
            out.to = q.at;
            if (const auto* text = text_of ? text_of(q.path) : nullptr) out.offers = read_offers(result, q, *text, units);
            out.ok = true;
            return;
        case Lsp::Wish::Definition: case Lsp::Wish::Uses: {
            std::string name;
            if (const auto* text = text_of ? text_of(q.path) : nullptr)
                if (const auto all = part(word_at(q.at, *text, units), "result"); all.is_object()) {
                    const Ruler ruler(*text, units);
                    const auto a = ruler.spot(part(all, "start")).byte;
                    name = text->substr(a, ruler.spot(part(all, "end")).byte - a);
                }
            read_places(result, units, folder, text_of, name, out);
            return;
        }
    }
}

Lsp::Answer answer_in(const std::string& message, const Lsp::Question& q, Units units, const std::string& folder, const TextOf& text_of) {
    Lsp::Answer out;
    read_answer(json::parse(message, nullptr, false), q, units, folder, text_of, out);
    return out;
}

std::string server_place(const std::string& text, int at, Units units) {
    const auto p = Ruler(text, units).position(at);
    return std::to_string(number(p, "line", -1)) + ":" + std::to_string(number(p, "character", -1));
}

}  // namespace naomi::core

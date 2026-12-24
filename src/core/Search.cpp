#include "core/Search.hpp"

#include "core/Workspace.hpp"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <algorithm>
#include <filesystem>
#include <utility>

#include <fnmatch.h>

namespace fs = std::filesystem;

namespace naomi::core {

// ── The expression ─────────────────────────────────────────────────────────

struct Finder::Code {
    pcre2_code* code = nullptr;
    uint32_t    groups = 0;
    ~Code() { pcre2_code_free(code); }
};

Finder::~Finder() = default;

namespace {

// In the pattern itself, so GtkSourceView's compile gets them too: any line
// ending, Unicode's idea of a letter, no empty matches, and a limit that stops
// (a+)+$ from running all day.
constexpr const char* kStart = "(*ANYCRLF)(*UCP)(*NOTEMPTY)(*LIMIT_MATCH=2000000)";

// The ends of a word -- but "(x" may follow anything, because ( is no letter.
constexpr const char* kWordStart = "(?:\\b(?=\\w)|(?=\\W))";
constexpr const char* kWordEnd   = "(?:(?<=\\w)\\b|(?<=\\W))";

std::string escaped(const std::string& s) {
    std::string out;
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        const bool plain = u >= 0x80 || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (!plain) out += '\\';
        out += c;
    }
    return out;
}

pcre2_code* compile(const std::string& pattern, bool cases, int& error, std::size_t& at) {
    const uint32_t options = PCRE2_UTF | PCRE2_MULTILINE | PCRE2_NEVER_BACKSLASH_C | (cases ? 0u : PCRE2_CASELESS);
    return pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern.data()), pattern.size(), options, &error, &at, nullptr);
}

std::string message(int error) {
    PCRE2_UCHAR buf[256];
    pcre2_get_error_message(error, buf, sizeof buf);
    return reinterpret_cast<const char*>(buf);
}

bool starts_char(char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }

}  // namespace

std::shared_ptr<const Finder> Finder::make(const Query& q, std::string& why) {
    why.clear();
    if (q.what.empty()) return nullptr;
    if (!valid_utf8(q.what)) { why = "That is not valid Unicode."; return nullptr; }

    const std::string start = kStart;
    const std::string body = q.regex ? q.what : escaped(q.what);
    int error = 0;
    std::size_t at = 0;
    pcre2_code* code = compile(start + body, q.cases, error, at);   // as typed first, so a mistake is where they made it
    std::string pattern = start + body;
    if (code && q.word) {
        pcre2_code_free(code);
        pattern = start + kWordStart + "(?:" + body + ")" + kWordEnd;
        code = compile(pattern, q.cases, error, at);
    }
    if (!code) {
        why = "Not a regular expression yet: " + message(error);
        return nullptr;
    }
    std::shared_ptr<Finder> f(new Finder);
    f->m_query = q;
    f->m_pattern = std::move(pattern);
    f->m_code = std::make_unique<Code>();
    f->m_code->code = code;
    pcre2_pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &f->m_code->groups);
    pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);   // only faster; without it the same matches
    return f;
}

bool Finder::find(const std::string& text, std::vector<Match>& out, std::string& why, const Stop& stop, std::size_t max) const {
    const std::unique_ptr<pcre2_match_data, decltype(&pcre2_match_data_free)> data(
        pcre2_match_data_create_from_pattern(m_code->code, nullptr), &pcre2_match_data_free);
    const auto* subject = reinterpret_cast<PCRE2_SPTR>(text.data());
    uint32_t options = 0;   // the text is checked once, on the first go
    std::size_t from = 0, last = 0;
    while (from <= text.size() && out.size() < max) {
        if (stop && stop()) return true;
        int n = pcre2_match(m_code->code, subject, text.size(), from, options, data.get(), nullptr);
        if (n == PCRE2_ERROR_JIT_STACKLIMIT)
            n = pcre2_match(m_code->code, subject, text.size(), from, options | PCRE2_NO_JIT, data.get(), nullptr);
        if (n == PCRE2_ERROR_NOMATCH) return true;
        if (n < 0) {
            why = n == PCRE2_ERROR_MATCHLIMIT || n == PCRE2_ERROR_DEPTHLIMIT || n == PCRE2_ERROR_HEAPLIMIT
                      ? "That regular expression takes too long here."
                      : "The search stopped: " + message(n) + ".";
            return false;
        }
        options = PCRE2_NO_UTF_CHECK;
        const auto* v = pcre2_get_ovector_pointer(data.get());
        const std::size_t b = v[0], e = v[1];
        if (e <= b || b < last) {   // \K can make these: step over
            from = std::max({from, last, e}) + 1;
            while (from < text.size() && !starts_char(text[from])) ++from;
            continue;
        }
        Match m{b, e, {}};
        if (m_query.regex)
            for (uint32_t g = 1; g <= m_code->groups; ++g)
                m.groups.push_back(g < static_cast<uint32_t>(n) && v[2 * g] != PCRE2_UNSET && v[2 * g] <= v[2 * g + 1]
                                       ? text.substr(v[2 * g], v[2 * g + 1] - v[2 * g]) : "");
        out.push_back(std::move(m));
        from = last = e;
    }
    return true;
}

// ── Replacing ──────────────────────────────────────────────────────────────

std::string Finder::replacement_trouble(const std::string& with) const {
    if (!m_query.regex) return {};
    for (std::size_t i = 0; i + 1 < with.size(); ++i) {
        if (with[i] != '\\') continue;
        const char c = with[++i];
        if (c >= '0' && c <= '9' && static_cast<uint32_t>(c - '0') > m_code->groups)
            return std::string("There is no group ") + c + " in what you are looking for";
    }
    return {};
}

std::string Finder::replacement(const std::string& was, const std::vector<std::string>& groups, const std::string& with) const {
    if (!m_query.regex) return with;
    std::string out;
    for (std::size_t i = 0; i < with.size(); ++i) {
        if (with[i] != '\\' || i + 1 == with.size()) { out += with[i]; continue; }
        const char c = with[++i];
        if (c == '0') out += was;
        else if (c >= '1' && c <= '9') { if (const auto g = static_cast<std::size_t>(c - '1'); g < groups.size()) out += groups[g]; }
        else if (c == 'n') out += '\n';
        else if (c == 't') out += '\t';
        else if (c == '\\') out += '\\';
        else { out += '\\'; out += c; }   // means nothing special: as typed
    }
    return out;
}

bool Finder::plan(const std::string& text, const std::string& with, std::vector<Edit>& out, std::string& why) const {
    out.clear();
    why = replacement_trouble(with);
    if (!why.empty()) return false;
    std::vector<Match> all;
    if (!find(text, all, why)) return false;   // half a Replace All is worse than none
    for (const auto& m : all) {
        Edit e{m.begin, text.substr(m.begin, m.end - m.begin), {}};
        e.now = replacement(e.was, m.groups, with);
        if (e.now != e.was) out.push_back(std::move(e));
    }
    return true;
}

bool apply_edits(const std::string& text, const std::vector<Edit>& edits, std::string& out) {
    std::string made;
    made.reserve(text.size());
    std::size_t done = 0;
    for (const auto& e : edits) {
        if (e.at < done || e.at > text.size() || text.compare(e.at, e.was.size(), e.was) != 0) return false;
        made.append(text, done, e.at - done);
        made += e.now;
        done = e.at + e.was.size();
    }
    made.append(text, done);
    out = std::move(made);
    return true;
}

std::vector<Edit> reverse_edits(const std::vector<Edit>& edits) {
    std::vector<Edit> back;
    std::size_t grown = 0, shrunk = 0;
    for (const auto& e : edits) {
        back.push_back({e.at + grown - shrunk, e.now, e.was});
        grown += e.now.size();
        shrunk += e.was.size();
    }
    return back;
}

// ── The folder ─────────────────────────────────────────────────────────────

namespace {

constexpr std::size_t kBefore = 60, kAfter = 240;   // bytes of the line kept round a match

int characters(const std::string& s, std::size_t from, std::size_t to) {
    return static_cast<int>(std::count_if(s.begin() + static_cast<std::ptrdiff_t>(from),
                                          s.begin() + static_cast<std::ptrdiff_t>(to), starts_char));
}

}  // namespace

std::vector<Hit> describe(const std::string& text, std::vector<Match>&& matches) {
    std::vector<Hit> out;
    std::size_t line_at = 0, seen = 0, counted = 0;   // counted: `column` characters into the line
    int line = 1, column = 1;
    for (auto& m : matches) {
        for (std::size_t nl; (nl = text.find('\n', seen)) != std::string::npos && nl < m.begin;) {
            ++line;
            seen = line_at = counted = nl + 1;
            column = 1;
        }
        column += characters(text, counted, m.begin);
        counted = m.begin;

        Hit h;
        h.at = m.begin;
        h.was = text.substr(m.begin, m.end - m.begin);
        h.groups = std::move(m.groups);
        h.line = line;
        h.column = column;
        h.length = characters(text, m.begin, m.end);

        std::size_t b = text.find_first_not_of(" \t", line_at);   // the indent says nothing here
        b = std::min(b, m.begin);
        const bool cut = m.begin - b > kBefore;
        if (cut) for (b = m.begin - kBefore; !starts_char(text[b]);) ++b;
        h.before = (cut ? "…" : "") + text.substr(b, m.begin - b);
        std::size_t e = std::min(text.find_first_of("\r\n", m.end), text.size());
        const bool long_tail = e - m.end > kAfter;
        if (long_tail) for (e = m.end + kAfter; !starts_char(text[e]);) --e;
        h.after = text.substr(m.end, e - m.end) + (long_tail ? "…" : "");
        out.push_back(std::move(h));
    }
    return out;
}

namespace {

std::string trimmed(const std::string& s) {
    const auto a = s.find_first_not_of(" \t");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

// One name of a filter against "src/core/Search.cpp".
bool fits(std::string glob, const std::string& path) {
    const auto like = [](const std::string& g, const std::string& s) { return ::fnmatch(g.c_str(), s.c_str(), FNM_CASEFOLD) == 0; };
    while (glob.starts_with("./")) glob.erase(0, 2);
    while (glob.size() > 1 && glob.ends_with('/')) glob.pop_back();
    if (glob.find('/') != std::string::npos) return like(glob, path) || like(glob + "/*", path);
    for (const auto& part : fs::path(path)) if (like(glob, part.string())) return true;
    return false;
}

}  // namespace

bool in_filter(const std::string& filter, const std::string& path) {
    bool asked = false, in = false;
    for (std::size_t at = 0; at <= filter.size();) {
        const auto comma = std::min(filter.find(',', at), filter.size());
        std::string one = trimmed(filter.substr(at, comma - at));
        at = comma + 1;
        if (one.empty()) continue;
        if (one.front() == '!') {
            one = trimmed(one.substr(1));
            if (!one.empty() && fits(one, path)) return false;
            continue;
        }
        asked = true;
        in = in || fits(one, path);
    }
    return in || !asked;
}

SearchTally search_folder(const SearchJob& job, const std::function<void(FileHits&&)>& found,
                          const std::function<void(const SearchTally&)>& progress, const Stop& stop) {
    SearchTally tally;
    auto files = all_files(job.root, job.show_all, tally.too_many_files, stop);
    std::sort(files.begin(), files.end(), name_before);
    std::size_t hits = 0;
    for (const auto& name : files) {
        if (stop && stop()) break;
        if (!in_filter(job.only, name)) continue;
        const std::string path = (fs::path(job.root) / name).string();
        std::error_code ec;
        if (fs::is_symlink(fs::symlink_status(path, ec))) continue;

        FileHits f;
        f.path = path;
        f.shown = name;
        TextFile file;
        const auto tab = job.unsaved.find(path);
        f.unsaved = tab != job.unsaved.end();
        std::string why;
        if (f.unsaved) file.text = tab->second;
        else if (!read_text_file(path, file, why)) { ++tally.skipped; continue; }

        std::vector<Match> matches;
        if (!job.finder->find(file.text, matches, why, stop, job.max - hits + 1)) {
            matches.clear();   // half a file is not a result, and must never be replaced in
            if (tally.why.empty()) tally.why = name + ": " + why;
        }
        if (stop && stop()) break;
        const bool full = matches.size() > job.max - hits;
        if (full) matches.pop_back();
        if (!matches.empty()) {
            hits += matches.size();
            f.text = stamp_of(file.text);
            f.hits = describe(file.text, std::move(matches));
            found(std::move(f));
        }
        ++tally.files;
        if (full) { tally.too_many_hits = true; break; }
        if (progress) progress(tally);
    }
    return tally;
}

std::vector<Edit> plan_file(const FileHits& f, const Finder& finder, const std::string& with) {
    std::vector<Edit> out;
    for (const auto& h : f.hits) {
        if (!h.on) continue;
        auto now = finder.replacement(h.was, h.groups, with);
        if (now != h.was) out.push_back({h.at, h.was, std::move(now)});
    }
    return out;
}

}  // namespace naomi::core

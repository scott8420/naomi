#include "core/BuildLog.hpp"

#include "core/Diff.hpp"

#include <algorithm>
#include <filesystem>
#include <utility>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

constexpr std::size_t kLongest = 4000;          // bytes of a line worth showing: GTK is slow at more
constexpr std::size_t kKept = 1024 * 1024;      // of a line that never ends
constexpr std::size_t kMost = 5000;             // problems

bool digit(char c) { return c >= '0' && c <= '9'; }

std::string clean(const std::string& raw) {
    std::string out;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == '\r') {                                     // a progress bar starts over; a line's end is just that
            if (raw.find_first_not_of('\r', i) != std::string::npos) out.clear();
        } else if (c == '\b') {
            if (!out.empty()) out.pop_back();
        } else if (c == '\x1b' && i + 1 < raw.size()) {
            const char kind = raw[++i];
            if (kind == '[') { while (++i < raw.size() && !(raw[i] >= 0x40 && raw[i] <= 0x7e)) {} }
            else if (kind == ']') {                          // a title or a link, up to BEL or ESC backslash
                while (++i < raw.size() && raw[i] != '\a' && raw[i] != '\x1b') {}
                if (i < raw.size() && raw[i] == '\x1b') ++i;
            }
        } else if (static_cast<unsigned char>(c) >= 0x20 || c == '\t') out += c;
    }
    if (out.size() > kLongest) {
        std::size_t cut = kLongest;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out = out.substr(0, cut) + "…";
    }
    return out;
}

// A number at `at`, which moves past it. 0 if there is none, or it is absurd.
int number(const std::string& s, std::size_t& at) {
    long n = 0;
    const auto from = at;
    while (at < s.size() && digit(s[at])) { if (n < 100'000'000) n = n * 10 + (s[at] - '0'); ++at; }
    return at == from || n >= 100'000'000 ? 0 : static_cast<int>(n);
}

struct Named {               // FILE:LINE or FILE:LINE:COLUMN, and where the rest of the line starts
    std::string file;
    int line = 0, column = 0;
    std::size_t rest = 0;
};

// The next one from `from` on; the name begins at `start`.
std::optional<Named> next_named(const std::string& s, std::size_t start, std::size_t from) {
    for (auto colon = s.find(':', from); colon != std::string::npos; colon = s.find(':', colon + 1)) {
        std::size_t at = colon + 1;
        const int line = number(s, at);
        if (line == 0 || colon <= start) continue;
        Named n{s.substr(start, colon - start), line, 0, at};
        if (at < s.size() && s[at] == ':') {
            std::size_t more = at + 1;
            if (const int column = number(s, more); column > 0) { n.column = column; n.rest = more; }
        }
        return n;
    }
    return std::nullopt;
}

// "error: " and its like at `at`, which moves past it.
std::optional<Severity> severity(const std::string& s, std::size_t& at) {
    static const std::vector<std::pair<std::string_view, Severity>> kinds = {
        {"error: ", Severity::Error},           {"fatal error: ", Severity::Error}, {"internal compiler error: ", Severity::Error},
        {"sorry, unimplemented: ", Severity::Error}, {"runtime error: ", Severity::Error},
        {"warning: ", Severity::Warning},       {"note: ", Severity::Note}};
    for (const auto& [word, kind] : kinds)
        if (std::string_view(s).substr(std::min(at, s.size())).starts_with(word)) { at += word.size(); return kind; }
    return std::nullopt;
}

std::string trimmed(const std::string& s) {
    const auto a = s.find_first_not_of(" \t");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

}  // namespace

BuildLog::BuildLog(std::string folder) : m_folder(std::move(folder)) {}

std::size_t BuildLog::count(Severity s) const {
    return static_cast<std::size_t>(std::count_if(m_problems.begin(), m_problems.end(), [s](const auto& p) { return p.severity == s; }));
}

std::vector<std::string> BuildLog::feed(std::string_view bytes) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at < bytes.size();) {
        const auto nl = bytes.find('\n', at);
        const auto end = nl == std::string_view::npos ? bytes.size() : nl;
        if (m_part.size() < kKept) m_part.append(bytes.substr(at, std::min(end - at, kKept)));
        at = end + 1;
        if (nl == std::string_view::npos) break;
        out.push_back(clean(std::exchange(m_part, {})));
        read(out.back());
        ++m_count;
    }
    return out;
}

std::vector<std::string> BuildLog::finish() {
    auto out = m_part.empty() ? std::vector<std::string>{} : feed("\n");
    m_filling = false;
    return out;
}

// ── What a line says ───────────────────────────────────────────────────────

void BuildLog::add(Severity s, Place p, std::string message) {
    m_filling = false;
    if (s == Severity::Note && m_repeat) return;
    const std::string key = std::to_string(static_cast<int>(s)) + p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.column) + ":" + message;
    // A note is said again under each error it explains; an error with no words yet is CMake's.
    const bool again = s != Severity::Note && !message.empty() && !m_seen.insert(key).second;
    if (s != Severity::Note) m_repeat = again || m_problems.size() >= kMost;
    if (m_repeat || m_problems.size() >= kMost) return;
    m_problems.push_back({s, std::move(p), std::move(message), m_count});
}

std::string BuildLog::find(const std::string& name) const {
    if (name.empty() || name.front() == '<') return {};       // <built-in>, <stdin>
    const std::string key = (m_in.empty() ? "" : m_in.back()) + '\n' + name;
    if (const auto it = m_found.find(key); it != m_found.end()) return it->second;
    std::vector<fs::path> places;
    if (name.front() == '/') places.emplace_back(name);
    else {
        for (auto it = m_in.rbegin(); it != m_in.rend(); ++it) places.push_back(fs::path(*it) / name);
        places.push_back(fs::path(m_folder) / name);
        places.push_back(fs::path(m_folder) / "build" / name);          // ninja names files from there
        places.push_back(fs::path(m_folder) / "build-release" / name);
        for (const auto& b : m_been) places.push_back(fs::path(b) / name);
    }
    std::string got;
    for (const auto& given : places) {
        std::error_code ec;
        const auto p = given.lexically_normal();
        if (!p.is_absolute() || !fs::is_regular_file(p, ec)) continue;
        const auto real = fs::canonical(p, ec);
        got = ec ? p.string() : real.string();
        break;
    }
    return m_found[key] = got;
}

void BuildLog::folders(const std::string& s) {
    const auto entering = s.find(": Entering directory "), leaving = s.find(": Leaving directory ");
    if (entering != std::string::npos) {
        const auto from = s.find_first_of("'`", entering);
        const auto to = s.find_last_of("'");
        if (from == std::string::npos || to <= from) return;
        const auto path = (fs::path(m_folder) / s.substr(from + 1, to - from - 1)).string();   // whole already, mostly
        m_in.push_back(path);
        m_been.insert(path);
    } else if (leaving != std::string::npos && !m_in.empty()) m_in.pop_back();
}

void BuildLog::read(const std::string& line) {
    // CMake: "CMake Error at CMakeLists.txt:12 (find_package):", its words indented below.
    if (m_filling) {
        auto& words = m_problems.back().message;
        if (line.starts_with("  ")) { words += (words.empty() ? "" : " ") + trimmed(line); return; }
        if (line.empty() && words.empty()) return;
        m_filling = false;
    }
    if (line.empty()) return;

    if (line.front() == '[') {   // "[ 45%] Building", "[12/80] Linking"
        const auto shut = line.find(']');
        if (shut != std::string::npos && shut < 16) {
            const auto what = trimmed(line.substr(1, shut - 1));
            const bool counts = !what.empty() && digit(what.front()) && what.find_first_not_of("0123456789/%") == std::string::npos;
            if (counts && what.find_first_of("/%") != std::string::npos) m_progress = what;
        }
    }
    if (line.find("directory ") != std::string::npos) folders(line);

    if (line.starts_with("CMake ")) {
        const auto error = line.find("Error"), warning = line.find("Warning");
        if (std::min(error, warning) > 18) return;           // "CMake Deprecation Warning" is the longest
        const auto kind = error < warning ? Severity::Error : Severity::Warning;
        const auto at = line.find(" at ");
        if (const auto n = at == std::string::npos ? std::nullopt : next_named(line, at + 4, at + 4)) {
            const auto had = m_problems.size();
            add(kind, {find(n->file), n->line, 0}, "");
            m_filling = m_problems.size() > had;
        } else if (const auto colon = line.find(": "); colon != std::string::npos) add(kind, {}, line.substr(colon + 2));
        return;
    }

    // The linker: "/usr/bin/ld: main.cpp:12: undefined reference to `gone()'", and
    // with "(.text+0x1f)" where the line would be, or behind it.
    std::size_t start = 0;
    bool linker = false;
    if (const auto colon = line.find(": "); colon != std::string::npos) {
        const auto name = fs::path(line.substr(0, colon)).filename().string();
        linker = name == "ld" || name.starts_with("ld.") || name.ends_with("-ld") || name == "mold";
        if (linker) start = colon + 2;
    }
    const auto what = [&](const char* phrase) { return line.find(phrase, start); };
    const auto phrase = std::min({what("undefined reference to "), what("multiple definition of "), what("undefined symbol: ")});
    if (phrase != std::string::npos && phrase >= 2 && line.compare(phrase - 2, 2, ": ") == 0 && phrase > start + 2) {
        const auto n = next_named(line, start, start);
        const auto section = line.find(":(", start);
        std::string file = n && n->rest < phrase ? n->file : line.substr(start, std::min(section, phrase - 2) - start);
        add(Severity::Error, {find(file), n && n->rest < phrase ? n->line : 0, 0}, line.substr(phrase));
        return;
    }
    if (linker) {
        std::size_t at = start;
        if (line.compare(start, 12, "cannot find ") == 0) add(Severity::Error, {}, line.substr(start));
        else if (const auto kind = severity(line, at)) add(*kind, {}, line.substr(at));
        return;
    }

    // GCC, Clang, and most others: FILE:LINE:COLUMN: error: ...
    for (std::size_t from = 0;;) {
        const auto n = next_named(line, 0, from);
        if (!n) break;
        std::size_t at = n->rest;
        if (line.compare(at, 2, ": ") == 0) {
            at += 2;
            if (const auto kind = severity(line, at)) {
                add(*kind, {find(n->file), n->line, n->column}, line.substr(at));
                return;
            }
        }
        from = n->rest;
    }

    // An assert: "naomi: /x/Undo.cpp:12: void f(): Assertion `ok' failed."
    if (const auto claim = line.find(": Assertion `"); claim != std::string::npos && line.ends_with("' failed."))
        if (const auto name = line.find(": "); name != std::string::npos && name < claim)
            if (const auto n = next_named(line, name + 2, name + 2); n && n->rest <= claim) {
                add(Severity::Error, {find(n->file), n->line, 0}, line.substr(claim + 2));
                return;
            }

    // A shell script: "./build.sh: line 12: foo: command not found". Only of a file that is there.
    if (const auto word = line.find(": line "); word != std::string::npos) {
        std::size_t at = word + 7;
        if (const int l = number(line, at); l > 0 && line.compare(at, 2, ": ") == 0)
            if (const auto file = find(line.substr(0, word)); !file.empty()) {
                const auto text = line.substr(at + 2);
                add(text.starts_with("warning: ") ? Severity::Warning : Severity::Error, {file, l, 0}, text);
                return;
            }
    }

    // With no file: "c++: fatal error: Killed signal terminated program cc1plus".
    std::size_t at = 0;
    if (const auto colon = line.find(": "); colon != std::string::npos && line.find_first_of(" \t") > colon && line.substr(0, colon) != "error" &&
                                            line.substr(0, colon) != "warning" && line.substr(0, colon) != "note") at = colon + 2;
    if (const auto kind = severity(line, at); kind && *kind != Severity::Note) {
        const auto text = line.substr(at);
        if (text.starts_with("ld returned ")) return;        // the linker has said why
        add(*kind, {}, text);
        return;
    }

    // A selftest's.
    const auto word = line.find_first_not_of(" \t");
    if (line.compare(word, 5, "FAIL ") == 0 || line.compare(word, 5, "FAIL:") == 0) add(Severity::Error, {}, trimmed(line.substr(word + 5)));
}

std::optional<Place> BuildLog::place_in(const std::string& line) const {
    // The name begins at the start, or after a space or a quote: the first that is there.
    for (std::size_t from = 0;;) {
        const auto n = next_named(line, 0, from);
        if (!n) break;
        std::size_t start = 0;
        for (;;) {
            if (const auto path = find(n->file.substr(start)); !path.empty()) return Place{path, n->line, n->column};
            start = n->file.find_first_of(" \t\"'`(=", start);
            if (start == std::string::npos) break;
            ++start;
        }
        from = n->rest;
    }
    if (const auto word = line.find(": line "); word != std::string::npos) {
        std::size_t at = word + 7;
        const int l = number(line, at);
        if (const auto path = find(line.substr(0, word)); l > 0 && !path.empty()) return Place{path, l, 0};
    }
    return std::nullopt;
}

// ── How it went ────────────────────────────────────────────────────────────

std::string verdict(const std::string& title, const Ran& r, const BuildLog& log, std::chrono::milliseconds took) {
    const auto counted = [](std::size_t n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); };
    const auto errors = log.count(Severity::Error), warnings = log.count(Severity::Warning);
    std::string tally;
    if (errors) tally = counted(errors, "error");
    if (warnings) tally += (tally.empty() ? "" : ", ") + counted(warnings, "warning");

    const auto s = took.count() / 1000;
    const std::string time = s < 1 ? "" : s < 60 ? " in " + std::to_string(s) + " s" : " in " + std::to_string(s / 60) + " min " + std::to_string(s % 60) + " s";
    std::string out;
    switch (r.end) {
        case Ran::End::NotStarted: return title + " could not start: " + r.why;
        case Ran::End::Stopped:    out = title + " was stopped"; break;
        case Ran::End::Exited:
            out = title + (r.code == 0 ? " succeeded" : " failed") + time;
            if (r.code != 0 && errors == 0) out += ": it ended with code " + std::to_string(r.code) + ", and its output says why";
            break;
        default: out = title + " failed" + time + ": " + r.why;
    }
    return tally.empty() ? out : out + "   ·   " + tally;
}

std::pair<int, int> place_now(const std::string& was, const std::string& now, const Place& p) {
    // To a byte of `was`: the line, then across it.
    std::size_t at = 0;
    for (int l = 1; l < p.line; ++l) {
        const auto nl = was.find('\n', at);
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    const auto next = [](const std::string& s, std::size_t i) {
        do ++i; while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80);
        return i;
    };
    if (p.column > 0) {
        for (int c = 1; at < was.size() && was[at] != '\n';) {
            const int wide = was[at] == '\t' ? 8 - (c - 1) % 8 : 1;
            if (c + wide > p.column) break;
            c += wide;
            at = next(was, at);
        }
    } else {   // its first word: what is written above the line then stays above it
        const auto word = was.find_first_not_of(" \t", at);
        if (word != std::string::npos && was[word] != '\n') at = word;
    }
    if (was != now) at = place_after(was, edits_between(was, now), at);
    at = std::min(at, now.size());
    const auto begin = at == 0 ? 0 : now.rfind('\n', at - 1) + 1;   // npos + 1 is 0
    const int line = 1 + static_cast<int>(std::count(now.begin(), now.begin() + static_cast<std::ptrdiff_t>(begin), '\n'));
    int column = 1;
    for (std::size_t i = begin; i < at; i = next(now, i)) ++column;
    return {line, column};
}

}  // namespace naomi::core

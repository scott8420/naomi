#include "core/Formatters.hpp"

#include "core/Diff.hpp"
#include "core/EditorConfig.hpp"
#include "core/TextFile.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <sstream>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

// The nearest folder at or above the file that has one of these. `project`: only
// as far up as the repository goes, and never the home folder's own.
bool settings_above(const std::string& path, std::initializer_list<const char*> names, bool project) {
    if (path.empty()) return false;
    const char* home = std::getenv("HOME");
    std::error_code ec;
    for (fs::path at = fs::path(path).parent_path();; at = at.parent_path()) {
        if (project && home && at == fs::path(home)) return false;
        for (const char* n : names) if (fs::exists(at / n, ec)) return true;
        if (project && fs::exists(at / ".git", ec)) return false;
        if (!at.has_relative_path()) return false;   // "/", or nothing left
    }
}

bool has_style(const std::string& path, bool project) {
    return settings_above(path, {".clang-format", "_clang-format"}, project);
}

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// <?xml ... ?>, if the text starts with one: its length, or 0.
std::size_t declaration(const std::string& xml) {
    if (!xml.starts_with("<?xml") || xml.size() < 6 || !std::string_view(" \t\r\n").contains(xml[5])) return 0;
    const auto end = xml.find("?>");
    return end == std::string::npos ? 0 : end + 2;
}

std::string trimmed(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

void replace_all(std::string& s, const std::string& what, const std::string& with) {
    if (what.empty()) return;
    for (std::size_t at = 0; (at = s.find(what, at)) != std::string::npos; at += with.size()) s.replace(at, what.size(), with);
}

// What the tool said, fit to read: no colours, the file by its name, not pages of it.
std::string complaint(const FormatJob& job, const Ran& r) {
    std::string said = trimmed(r.err).empty() ? trimmed(r.out) : trimmed(r.err);
    std::string plain;
    for (std::size_t i = 0; i < said.size(); ++i) {
        if (said[i] == '\x1b' && i + 1 < said.size() && said[i + 1] == '[') {
            while (i < said.size() && !((said[i] >= 'A' && said[i] <= 'Z') || (said[i] >= 'a' && said[i] <= 'z'))) ++i;
            continue;
        }
        if (said[i] != '\r' && said[i] != '\0') plain += said[i];
    }
    if (!job.path.empty()) replace_all(plain, job.path, fs::path(job.path).filename().string());
    std::istringstream in(plain);
    std::string out, line;
    for (int n = 0; std::getline(in, line); ++n) {
        if (line.starts_with("-:")) line = "line " + line.substr(2);   // xmllint's name for its stdin
        if (n == 12 || out.size() > 1500) { out += "\n…"; break; }
        if (line.size() > 300) {
            std::size_t cut = 300;
            while (cut > 0 && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80) --cut;
            line = line.substr(0, cut) + "…";
        }
        out += (n ? "\n" : "") + line;
    }
    if (!valid_utf8(out)) out.clear();
    return out.empty() ? job.with->tool + " gave up, and didn't say why (exit code " + std::to_string(r.code) + ")." : out;
}

}  // namespace

const std::vector<Formatter>& formatters() {
    static const std::vector<Formatter> k = {
        {"cpp", "C and C++", {"c", "cpp", "chdr", "cpphdr", "objc"}, "clang-format",
         "sudo dnf install clang-tools-extra", "sudo apt install clang-format", "sudo pacman -S clang", true},
        {"python", "Python", {"python", "python3"}, "black",
         "sudo dnf install black", "sudo apt install black", "sudo pacman -S python-black"},
        {"sh", "Shell scripts", {"sh"}, "shfmt",   // not in Fedora
         "sudo dnf install golang && go install mvdan.cc/sh/v3/cmd/shfmt@latest", "sudo apt install shfmt", "sudo pacman -S shfmt"},
        {"cmake", "CMake", {"cmake"}, "cmake-format",
         "sudo dnf install cmakelang", "sudo apt install cmake-format", "pipx install cmakelang"},
        {"json", "JSON", {"json"}, "jq", "sudo dnf install jq", "sudo apt install jq", "sudo pacman -S jq"},
        {"xml", "XML and SVG", {"xml"}, "xmllint",
         "sudo dnf install libxml2", "sudo apt install libxml2-utils", "sudo pacman -S libxml2"},
        {"other", "Everything Else (Line Ends Only)", {}, "", "", "", ""},
    };
    return k;
}

const Formatter* formatter_for(const std::string& language, const std::string& path) {
    const std::string name = lower(fs::path(path).filename().string());
    const std::string ext = fs::path(name).extension().string();
    if (language == "diff" || language == "csv" || ext == ".csv" || ext == ".tsv" || ext == ".tab" || ext == ".patch" || ext == ".diff") return nullptr;
    const auto& all = formatters();
    const Formatter* other = &all.back();
    // One value to a line; a space between two words; not sh.
    if (ext == ".jsonl" || ext == ".ndjson" || ext == ".xhtml" || ext == ".zsh" || name.starts_with(".zsh")) return other;
    for (const auto& f : all)
        if (std::find(f.languages.begin(), f.languages.end(), language) != f.languages.end()) return &f;
    return other;
}

std::string install_line(const Formatter& f, const std::string& os_release) {
    std::string ids = " ";
    std::istringstream in(os_release);
    for (std::string line; std::getline(in, line);)
        if (line.starts_with("ID=") || line.starts_with("ID_LIKE=")) {
            line = line.substr(line.find('=') + 1);
            std::erase_if(line, [](char c) { return c == '"' || c == '\'' || c == '\r'; });
            ids += line + " ";
        }
    const auto is = [&](const char* id) { return ids.find(std::string(" ") + id + " ") != std::string::npos; };
    if (is("fedora") || is("rhel")) return f.fedora;
    if (is("debian") || is("ubuntu")) return f.debian;
    if (is("arch")) return f.arch;
    return {};
}

// ── On save ────────────────────────────────────────────────────────────────

std::string on_save_key(const Formatter& f) { return "format_on_save." + f.id; }

bool on_save_switch(const Formatter& f, const std::optional<std::string>& chosen) {
    return chosen == "yes" || (chosen != "no" && f.on_save);
}

bool formats_on_save(const Formatter& f, const std::optional<std::string>& chosen, const std::string& path) {
    return on_save_switch(f, chosen) && (f.id != "cpp" || has_style(path, true));
}

// ── The command ────────────────────────────────────────────────────────────

Command format_command(const FormatJob& job, const std::string& program) {
    Command c;
    c.args = {program};
    c.input = job.text;
    c.timeout = job.timeout;
    std::error_code ec;
    if (const auto folder = fs::path(job.path).parent_path(); fs::is_directory(folder, ec)) c.folder = folder.string();   // where it looks for settings
    const auto add = [&](std::initializer_list<std::string> more) { c.args.insert(c.args.end(), more); };
    // What typing does (the project's .editorconfig), or else what the file does.
    const auto rules = editor_rules(job.path);
    const auto indent = rules.tabs == true ? std::optional(0)
                      : rules.indent && (rules.tabs || indent_of(job.text) != 0) ? std::optional(std::min(*rules.indent, 8)) : indent_of(job.text);
    const std::string& id = job.with->id;

    if (id == "cpp") {
        const std::string name = !job.path.empty() ? job.path : job.language == "c" ? "untitled.c" : job.language == "objc" ? "untitled.m" : "untitled.cpp";
        add({"--assume-filename=" + name});
        if (has_style(job.path, false)) add({"--style=file"});
        else {
            const std::string n = std::to_string(!indent ? 4 : *indent == 0 ? rules.tab_width.value_or(4) : *indent);
            add({"--style={BasedOnStyle: LLVM, IndentWidth: " + n + ", TabWidth: " + n + ", AccessModifierOffset: -" + n +
                 ", UseTab: " + (indent == 0 ? "ForIndentation" : "Never") + "}"});
        }
    } else if (id == "python") {
        add({"--quiet"});
        if (!job.path.empty()) add({"--stdin-filename", job.path});
        add({"-"});
    } else if (id == "sh") {
        // Any flag about style makes shfmt ignore .editorconfig.
        if (!settings_above(job.path, {".editorconfig"}, false)) add({"-i", std::to_string(indent.value_or(4))});
        if (!job.path.empty()) add({"-filename", job.path});
        add({"-"});
    } else if (id == "cmake") {
        if (indent.value_or(0) > 0 && !settings_above(job.path, {".cmake-format", ".cmake-format.yaml", ".cmake-format.json", ".cmake-format.py",
                                                                 "cmake-format.yaml", "cmake-format.json", "cmake-format.py"}, false))
            add({"--tab-size", std::to_string(*indent)});
        add({"-"});
    } else if (id == "json") {
        if (indent == 0) add({"--tab"});
        else add({"--indent", std::to_string(std::min(indent.value_or(2), 7))});   // 7 is its most
        add({"."});
    } else if (id == "xml") {
        // The text is UTF-8 here whatever the first line says the file is, so
        // xmllint doesn't get to see that line. Its newlines stay, for the
        // line numbers in what it complains about.
        const auto n = declaration(c.input);
        const auto lines = std::count(c.input.begin(), c.input.begin() + static_cast<std::ptrdiff_t>(n), '\n');
        c.input = std::string(static_cast<std::size_t>(lines), '\n') + c.input.substr(n);
        c.env.emplace_back("XMLLINT_INDENT", indent == 0 ? "\t" : std::string(static_cast<std::size_t>(indent.value_or(2)), ' '));
        add({"--nonet", "--encode", "UTF-8", "--format", "-"});
    }
    return c;
}

Formatted format(const FormatJob& job, const std::function<bool()>& stop) {
    using End = Formatted::End;
    std::string now;
    if (job.with->tool.empty()) now = tidy(job.text, job.language == "markdown");
    else {
        if (trimmed(job.text).empty()) return {End::Same, "", {}};
        const std::string& tool = job.with->tool;
        const std::string program = find_program(tool);
        if (program.empty()) return {End::Missing, tool + " is not installed.", {}};
        Ran r = run(format_command(job, program), stop);
        if (r.end == Ran::End::Stopped) return {End::Stopped, "", {}};
        if (r.end != Ran::End::Exited) return {End::Failed, r.why, {}};
        if (r.code != 0) return {End::Failed, complaint(job, r), {}};
        now = std::move(r.out);
        if (job.with->id == "xml") {
            now.erase(0, declaration(now));
            now.erase(0, now.find_first_not_of("\r\n"));
            if (const auto n = declaration(job.text)) now = job.text.substr(0, n) + "\n" + now;
        }
        // The line endings are the file's, not the tool's.
        if (!job.mixed) replace_all(now, "\r\n", "\n");
        if (trimmed(now).empty())
            return {End::Failed, tool + " gave back nothing at all. Its settings may say to leave this file out.", {}};
        if (now.find('\0') != std::string::npos || !valid_utf8(now))
            return {End::Failed, tool + " gave back something that is not text.", {}};
        if (job.with->id == "json" && !same_json(job.text, now))
            return {End::Failed, "jq would change more than the spacing: a name that is there twice, or a number it can't hold.", {}};
    }
    if (now == job.text) return {End::Same, "", {}};
    if (stop && stop()) return {End::Stopped, "", {}};
    return {End::Changed, "", edits_between(job.text, now)};
}

// ── The pure halves ────────────────────────────────────────────────────────

std::string trim_ends(const std::string& text, bool markdown) {
    std::string out;
    out.reserve(text.size() + 1);
    for (std::size_t at = 0; at < text.size();) {
        const auto nl = text.find('\n', at);
        std::size_t end = nl == std::string::npos ? text.size() : nl;
        const std::size_t next = nl == std::string::npos ? end : nl + 1;
        if (end > at && text[end - 1] == '\r') --end;
        std::size_t keep = end;
        while (keep > at && (text[keep - 1] == ' ' || text[keep - 1] == '\t')) --keep;
        if (markdown && keep > at && end - keep >= 2 && text.compare(end - 2, 2, "  ") == 0) keep = end;
        out.append(text, at, keep - at);
        out.append(text, end, next - end);
        at = next;
    }
    return out;
}

std::string tidy(const std::string& text, bool markdown) {
    std::string out = trim_ends(text, markdown);
    if (!out.empty() && out.back() != '\n' && out.back() != '\r') out += '\n';
    return out;
}

std::optional<int> indent_of(const std::string& text) {
    if (indents_with_tabs(text)) return 0;
    std::array<int, 9> steps{};   // how often a line is this much further in than the one before
    int before = 0;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        const auto first = line.find_first_not_of(' ');
        if (first == std::string::npos || line[first] == '\r' || line[first] == '\t' || line[first] == '*') continue;   // a comment's stars
        const int here = static_cast<int>(std::min<std::size_t>(first, 1000));
        if (here - before >= 2 && here - before <= 8) ++steps[static_cast<std::size_t>(here - before)];
        before = here;
    }
    const auto most = std::max_element(steps.begin(), steps.end());
    return *most == 0 ? std::nullopt : std::optional(static_cast<int>(most - steps.begin()));
}

namespace {

// 1.50e1 and 15 are one number; 0.1 and 0.10000000000000001 are two.
std::string plain_number(const std::string& s) {
    std::string digits;
    std::size_t i = 0;
    const bool minus = s[0] == '-';
    if (s[0] == '-' || s[0] == '+') ++i;
    long long power = 0;
    bool point = false;
    for (; i < s.size() && s[i] != 'e' && s[i] != 'E'; ++i) {
        if (s[i] == '.' && !point) { point = true; continue; }
        if (s[i] < '0' || s[i] > '9') return s;
        digits += s[i];
        power -= point;
    }
    if (i < s.size()) {
        const std::string e = s.substr(i + 1);
        if (e.empty() || e.size() > 12 || e.find_first_not_of("0123456789", e[0] == '-' || e[0] == '+') != std::string::npos) return s;
        power += std::strtoll(e.c_str(), nullptr, 10);
    }
    digits.erase(0, digits.find_first_not_of('0'));
    while (!digits.empty() && digits.back() == '0') { digits.pop_back(); ++power; }
    if (digits.empty()) return minus ? "-0" : "0";
    return (minus ? "-" : "") + digits + "e" + std::to_string(power);
}

// One piece of JSON at a time: a mark, a string with its escapes undone, a number.
bool next_piece(const std::string& s, std::size_t& at, std::string& out) {
    out.clear();
    at = std::min(s.find_first_not_of(" \t\r\n", at), s.size());
    if (at == s.size()) return false;
    const auto number = [](char c) { return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E'; };
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    if (s[at] == '-' || (s[at] >= '0' && s[at] <= '9')) {
        while (at < s.size() && number(s[at])) out += s[at++];
        out = plain_number(out);
        return true;
    }
    if (letter(s[at])) {
        while (at < s.size() && letter(s[at])) out += s[at++];
        return true;
    }
    if (s[at] != '"') { out = s[at++]; return true; }
    const auto utf8 = [&](unsigned c) {
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
        else if (c < 0x10000) { out += static_cast<char>(0xE0 | c >> 12); out += static_cast<char>(0x80 | (c >> 6 & 63)); out += static_cast<char>(0x80 | (c & 63)); }
        else { out += static_cast<char>(0xF0 | c >> 18); out += static_cast<char>(0x80 | (c >> 12 & 63)); out += static_cast<char>(0x80 | (c >> 6 & 63)); out += static_cast<char>(0x80 | (c & 63)); }
    };
    const auto hex = [&](std::size_t from) -> long {
        if (from + 4 > s.size() || s.find_first_not_of("0123456789abcdefABCDEF", from) < from + 4) return -1;
        return std::strtol(s.substr(from, 4).c_str(), nullptr, 16);
    };
    out = "\"";
    for (++at; at < s.size() && s[at] != '"'; ++at) {
        if (s[at] != '\\' || at + 1 >= s.size()) { out += s[at]; continue; }
        const char c = s[++at];
        if (c == 'u') {
            long u = hex(at + 1);
            if (u < 0) { out += "\\u"; continue; }
            at += 4;
            if (u >= 0xD800 && u < 0xDC00 && s.compare(at + 1, 2, "\\u") == 0)
                if (const long low = hex(at + 3); low >= 0xDC00 && low < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00); at += 6; }
            utf8(static_cast<unsigned>(u));
        } else out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : c;
    }
    at = std::min(at + 1, s.size());
    return true;
}

}  // namespace

bool same_json(const std::string& a, const std::string& b) {
    std::size_t i = 0, j = 0;
    std::string x, y;
    for (;;) {
        const bool more = next_piece(a, i, x);
        if (more != next_piece(b, j, y) || x != y) return false;
        if (!more) return true;
    }
}

}  // namespace naomi::core

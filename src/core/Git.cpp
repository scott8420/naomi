#include "core/Git.hpp"

#include "core/Proc.hpp"
#include "core/TextFile.hpp"
#include "core/Workspace.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string_view>
#include <utility>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

using Settings = std::vector<std::pair<std::string, std::string>>;

Command git(const std::string& top, std::vector<std::string> args, const Settings& settings = {}) {
    Command c;
    c.args = {"git", "-c", "core.fsmonitor=false", "-c", "core.hooksPath=/dev/null", "--literal-pathspecs"};
    c.args.insert(c.args.end(), args.begin(), args.end());
    c.folder = top;
    c.max_output = kMaxFileBytes + 1024;
    c.env = {{"GIT_OPTIONAL_LOCKS", "0"}, {"GIT_TERMINAL_PROMPT", "0"}, {"GIT_NO_LAZY_FETCH", "1"},
             {"GIT_CEILING_DIRECTORIES", fs::path(top).parent_path().string()}};   // a broken .git is not the one above
    // As variables: a name may have a = in it, which -c would cut in two.
    c.env.emplace_back("GIT_CONFIG_COUNT", std::to_string(settings.size()));
    for (std::size_t i = 0; i < settings.size(); ++i) {
        c.env.emplace_back("GIT_CONFIG_KEY_" + std::to_string(i), settings[i].first);
        c.env.emplace_back("GIT_CONFIG_VALUE_" + std::to_string(i), settings[i].second);
    }
    // Naomi may be git's own editor, and then these speak of that repository.
    c.without = {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_PREFIX", "GIT_COMMON_DIR", "GIT_OBJECT_DIRECTORY",
                 "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_NAMESPACE", "GIT_CONFIG_PARAMETERS", "GIT_EXTERNAL_DIFF"};
    return c;
}

std::vector<std::string> pieces(const std::string& s, char at) {
    std::vector<std::string> out;
    for (std::size_t from = 0; from < s.size();) {
        const auto to = std::min(s.find(at, from), s.size());
        out.push_back(s.substr(from, to - from));
        from = to + 1;
    }
    return out;
}

// The programs named as filters, switched off: those of the repository's own
// config, or every one. Yours (git-lfs) are yours. False if git can't say.
bool filters_off(const std::string& top, bool all, Settings& out, const std::function<bool()>& stop) {
    const auto r = run(git(top, {"config", "--includes", "--show-scope", "-z", "--name-only", "--get-regexp",
                                 "^filter\\..*\\.(clean|smudge|process|required)$"}), stop);
    if (r.end != Ran::End::Exited || r.code > 1) return false;   // 1: there are none
    const auto words = pieces(r.out, '\0');   // scope, name, scope, name
    for (std::size_t i = 0; i + 1 < words.size(); i += 2)
        if (all || words[i] == "local" || words[i] == "worktree")
            out.emplace_back(words[i + 1], words[i + 1].ends_with(".required") ? "false" : "");
    return true;
}

std::string first_line(std::string s) {
    for (const std::string_view word : {"fatal: ", "error: "}) if (s.starts_with(word)) s.erase(0, word.size());
    return s.substr(0, s.find('\n'));
}

}  // namespace

std::string git_top(const std::string& path) {
    if (path.empty()) return {};
    std::error_code ec;
    for (fs::path f(path);; f = f.parent_path()) {
        if (fs::exists(f / ".git", ec)) return f.string();
        if (!f.has_relative_path()) return {};
    }
}

std::string git_folder(const std::string& top) {
    const fs::path dot = fs::path(top) / ".git";
    std::error_code ec;
    if (fs::is_directory(dot, ec)) return dot.string();
    std::string text, why;
    if (!read_bytes(dot.string(), text, 4096, why) || !text.starts_with("gitdir: ")) return {};
    text = text.substr(8, text.find_first_of("\r\n") - 8);
    return (fs::path(top) / text).lexically_normal().string();   // it may be a whole path, and then it wins
}

GitState git_state(const std::string& top, const std::function<bool()>& stop) {
    GitState s;
    s.top = top;
    Settings off;
    if (filters_off(top, false, off, stop)) {
        const auto r = run(git(top, {"status", "--porcelain=v2", "--branch", "-z", "--untracked-files=normal",
                                     "--ignore-submodules=dirty"}, off), stop);
        if (r.ok()) return parse_git_status(top, r.out);
        s.why = r.end == Ran::End::Exited ? first_line(r.err) : r.why;
    }
    if (s.why.empty()) s.why = "git could not read its settings here.";
    return s;
}

GitState parse_git_status(const std::string& top, const std::string& out) {
    GitState s;
    s.top = top;
    const std::string base = top == "/" ? "/" : top + "/";
    const auto after = [](const std::string& line, int words) {   // what comes after so many
        std::size_t at = 0;
        while (words-- > 0) {
            at = line.find(' ', at);
            if (at == std::string::npos) return std::string();
            ++at;
        }
        return line.substr(at);
    };
    const auto lines = pieces(out, '\0');
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto& l = lines[i];
        if (l.size() < 3) continue;
        std::string name;
        GitFile f;
        if (l.starts_with("# branch.oid ")) { if (l.substr(13) != "(initial)") s.head = l.substr(13); continue; }
        if (l.starts_with("# branch.head ")) { if (l.substr(14) != "(detached)") s.branch = l.substr(14); continue; }
        if (l.starts_with("# branch.ab ")) {
            std::istringstream in(l.substr(12));
            in >> s.ahead >> s.behind;   // "+1 -2"
            s.behind = -s.behind;
            continue;
        }
        if (l[0] == '?') {
            name = l.substr(2);
            if (name.ends_with('/')) name.pop_back();
            else if (hidden_entry(fs::path(name).filename().string(), false, true)) continue;   // our own, half written
            // Taken out of git, but not off the disk
            f.mark = s.files.contains(base + name) ? GitMark::Changed : GitMark::New;
        } else if (l[0] == 'u') {
            name = after(l, 10);
            f.mark = GitMark::Conflict;
        } else if ((l[0] == '1' || l[0] == '2') && l.size() > 4) {
            const char x = l[2], y = l[3];   // in the index, and on the disk
            name = after(l, l[0] == '1' ? 8 : 9);
            f.mark = y == 'D' || (x == 'D' && y == '.') ? GitMark::Gone : x == 'A' || x == 'C' ? GitMark::New : GitMark::Changed;
            if (x == 'A' && y == 'D') name.clear();   // came and went between two commits
            if (l[0] == '2' && i + 1 < lines.size()) {
                f.was = lines[++i];
                if (x == 'C' || y == 'C') f.was.clear();
                else if (!f.was.empty()) s.files.try_emplace(base + f.was, GitFile{GitMark::Gone});
            }
        }
        if (name.empty()) continue;
        s.files[base + name] = f;
    }
    for (const auto& [path, _] : s.files)
        for (auto up = fs::path(path).parent_path().string(); is_inside(up, top) && s.touched.insert(up).second && up != top;)
            up = fs::path(up).parent_path().string();
    return s;
}

GitMark GitState::mark(const std::string& path) const {
    if (const auto it = files.find(path); it != files.end()) return it->second.mark;
    if (touched.contains(path)) return GitMark::Inside;
    for (fs::path up = fs::path(path).parent_path(); up != top && is_inside(up.string(), top); up = up.parent_path())
        if (const auto it = files.find(up.string()); it != files.end()) return it->second.mark == GitMark::New ? GitMark::New : GitMark::None;
    return GitMark::None;
}

std::string GitState::branch_name() const { return !branch.empty() ? branch : head.empty() ? "" : "at " + head.substr(0, 7); }

std::string GitState::summary() const {
    std::map<GitMark, int> n;
    for (const auto& [_, f] : files) ++n[f.mark];
    std::string out;
    for (const auto& [mark, word] : {std::pair(GitMark::Conflict, "in conflict"), {GitMark::Changed, "changed"}, {GitMark::New, "new"}, {GitMark::Gone, "deleted"}})
        if (n[mark]) out += (out.empty() ? "" : ", ") + std::to_string(n[mark]) + " " + word;
    if (head.empty()) return out.empty() ? "No commits yet" : "No commits yet: " + out;
    return out.empty() ? "Nothing changed since the last commit" : out + " since the last commit";
}

std::string GitState::name_then(const std::string& path) const {
    if (head.empty() || path == top || !is_inside(path, top)) return {};
    const auto it = files.find(path);
    if (it != files.end() && !it->second.was.empty()) return it->second.was;
    if (mark(path) == GitMark::New) return {};
    return path.substr(top == "/" ? 1 : top.size() + 1);
}

std::optional<std::string> last_version(const std::string& top, const std::string& name, const std::function<bool()>& stop) {
    Settings off;
    if (name.empty() || !filters_off(top, true, off, stop)) return std::nullopt;
    auto r = run(git(top, {"cat-file", "--filters", "HEAD:" + name}, off), stop);
    if (!r.ok() || r.out.starts_with("version https://git-lfs.github.com/")) return std::nullopt;
    return std::move(r.out);
}

std::optional<Commit> last_commit(const std::string& top, const std::string& name, const std::function<bool()>& stop) {
    // showSignature would start the gpg.program a repository names
    const auto r = run(git(top, {"-c", "log.showSignature=false", "log", "-1", "--no-show-signature", "--no-color", "--no-ext-diff",
                                 "--no-textconv", "--encoding=UTF-8", "--format=%h%x00%an%x00%at%x00%s", "HEAD", "--", name.empty() ? "." : name}), stop);
    if (!r.ok()) return std::nullopt;
    const auto words = pieces(r.out.substr(0, r.out.find('\n')), '\0');
    if (words.size() < 3) return std::nullopt;   // no such commit; a subject may be empty
    return Commit{words[0], words[1], words.size() > 3 ? words[3] : "", std::strtoll(words[2].c_str(), nullptr, 10)};
}

std::vector<std::string> compare_command(const std::string& program, const std::string& was, const std::string& now) {
    return {program, was, now};   // the old one on the left, as in diff
}

}  // namespace naomi::core

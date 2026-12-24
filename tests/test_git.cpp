#include "core/Diff.hpp"
#include "core/Git.hpp"
#include "core/Proc.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

// What git says, on real repositories made here, and which lines changed. Also
// that opening somebody else's repository runs none of its programs, and that
// asking changes nothing in it.

namespace core = naomi::core;
namespace fs = std::filesystem;
using core::GitMark;
using core::LineChange;

namespace {

void spill(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}

class Env {   // put back afterwards: the other tests run programs too
public:
    void set(const char* name, const std::string& value) {
        const char* was = std::getenv(name);
        m_was.try_emplace(name, was ? std::optional<std::string>(was) : std::nullopt);
        ::setenv(name, value.c_str(), 1);
    }
    ~Env() {
        for (const auto& [name, was] : m_was) {
            if (was) ::setenv(name.c_str(), was->c_str(), 1);
            else ::unsetenv(name.c_str());
        }
    }
private:
    std::map<std::string, std::optional<std::string>> m_was;
};

std::string told(const std::vector<LineChange>& v) {
    std::string s;
    for (const auto& c : v) s += std::to_string(c.line) + "+" + std::to_string(c.lines) + "-" + std::to_string(c.gone) + " ";
    return s;
}

void test_lines() {
    const auto is = [](const std::string& name, const std::string& was, const std::string& now, const std::string& want) {
        const auto got = told(core::changed_lines(was, now));
        check("lines: " + name, got == want, got);
    };
    is("the same", "a\nb\n", "a\nb\n", "");
    is("both empty", "", "", "");
    is("one changed", "a\nb\nc\n", "a\nB\nc\n", "2+1-1 ");
    is("spacing counts", "a\nb\n", "a\n  b\n", "2+1-1 ");
    is("new ones in the middle", "a\nb\n", "a\nx\ny\nb\n", "2+2-0 ");
    is("new at the top", "a\n", "x\na\n", "1+1-0 ");
    is("new at the end", "a\n", "a\nx\n", "2+1-0 ");
    is("taken out of the middle", "a\nb\nc\n", "a\nc\n", "2+0-1 ");
    is("taken off the top", "a\nb\n", "b\n", "1+0-1 ");
    is("the last ones taken", "a\nb\nc", "a", "2+0-2 ");
    is("the last newline taken", "a\n", "a", "2+0-1 ");
    is("all taken", "a\nb", "", "1+1-2 ");
    is("two places", "a\nb\nc\nd\ne\n", "a\nB\nc\nd\nx\ne\n", "2+1-1 5+1-0 ");

    // Whatever the change, what is left unmarked is the same in both, in order.
    std::mt19937 dice(7);
    bool right = true;
    for (int round = 0; round < 3000 && right; ++round) {
        const auto make = [&] {
            std::string s;
            for (int n = static_cast<int>(dice() % 12); n > 0; --n) s += std::string(1, static_cast<char>('a' + dice() % 4)) + (dice() % 9 ? "\n" : "");
            return s;
        };
        const auto split = [](const std::string& s) {
            std::vector<std::string> out(1);
            for (const char c : s) { if (c == '\n') out.emplace_back(); else out.back() += c; }
            return out;
        };
        const auto a = make(), b = make();
        const auto x = split(a), y = split(b);
        std::size_t i = 0, j = 0;
        for (const auto& c : core::changed_lines(a, b)) {
            while (right && j + 1 < static_cast<std::size_t>(c.line)) right = i < x.size() && x[i++] == y[j++];
            right = right && (c.lines || c.gone);
            i += static_cast<std::size_t>(c.gone);
            j += static_cast<std::size_t>(c.lines);
        }
        while (right && j < y.size()) right = i < x.size() && x[i++] == y[j++];
        right = right && i == x.size();
        if (!right) check("lines: any two texts", false, a + "|" + b);
    }
    check("lines: any two texts, 3000 of them", right);

    std::string big, other;
    for (int i = 0; i < 60000; ++i) { big += "line " + std::to_string(i) + "\n"; other += "other " + std::to_string(i) + "\n"; }
    const auto all = core::changed_lines(big, other);
    check("lines: nothing in common is one change", told(all) == "1+60000-60000 ", told(all));
}

void test_status() {
    const std::string z(1, '\0'), id(40, 'a');
    const std::string plain = " N... 100644 100644 100644 " + id + " " + id + " ";
    const auto s = core::parse_git_status("/r", "# branch.oid " + id + z + "# branch.head side" + z + "# branch.upstream origin/side" + z + "# branch.ab +2 -3" + z +
        "1 .M" + plain + "src/a b.cpp" + z + "1 M." + plain + "staged" + z + "1 A." + plain + "added" + z + "1 .D" + plain + "lib/gone" + z +
        "1 AD" + plain + "blink" + z + "2 R." + plain + "R100 new/name" + z + "old name" + z +
        "u UU N... 100644 100644 100644 100644 " + id + " " + id + " " + id + " both ways" + z + "1 D." + plain + "kept" + z + "? kept" + z +
        "? fresh/" + z + "? .a.txt.naomi-a1B2c3" + z);
    check("status: the branch", s.branch == "side" && s.head == id && s.ahead == 2 && s.behind == 3 && s.branch_name() == "side");
    check("status: changed, spaces and all", s.mark("/r/src/a b.cpp") == GitMark::Changed && s.mark("/r/staged") == GitMark::Changed);
    check("status: new", s.mark("/r/added") == GitMark::New && s.mark("/r/fresh") == GitMark::New && s.mark("/r/fresh/deep/x") == GitMark::New);
    check("status: gone, and in conflict", s.mark("/r/lib/gone") == GitMark::Gone && s.mark("/r/both ways") == GitMark::Conflict);
    check("status: renamed", s.mark("/r/new/name") == GitMark::Changed && s.name_then("/r/new/name") == "old name" && s.mark("/r/old name") == GitMark::Gone);
    check("status: git let go of it, the disk didn't", s.mark("/r/kept") == GitMark::Changed);
    check("status: folders above", s.mark("/r/src") == GitMark::Inside && s.mark("/r/lib") == GitMark::Inside && s.mark("/r") == GitMark::Inside);
    check("status: the rest is as it was", s.mark("/r/other") == GitMark::None && s.mark("/r/srcs") == GitMark::None && s.mark("/x/y") == GitMark::None && s.mark("/") == GitMark::None);
    check("status: nothing that isn't there", !s.files.contains("/r/blink") && !s.files.contains("/r/.a.txt.naomi-a1B2c3"));
    check("status: in words", s.summary() == "1 in conflict, 4 changed, 2 new, 2 deleted since the last commit", s.summary());
    check("status: names in the last commit", s.name_then("/r/src/other") == "src/other" && s.name_then("/r/added").empty() && s.name_then("/x").empty() && s.name_then("/r").empty());
    const auto off = core::parse_git_status("/r", "# branch.oid " + id + z + "# branch.head (detached)" + z);
    check("status: on no branch", off.branch.empty() && off.branch_name() == "at aaaaaaa" && off.summary() == "Nothing changed since the last commit");
    const std::string whole = "1 .M" + plain + "x" + z + "2 R." + plain + "R1 a" + z + "b" + z + "u UU N... 1 1 1 1 a b c p" + z;
    for (std::size_t n = 0; n <= whole.size(); ++n) core::parse_git_status("/r", whole.substr(0, n));
    check("status: cut anywhere, no harm", true);
}

void test_repository(const fs::path& root) {
    const auto r = root / "repo";
    const std::string top = r.string();
    fs::create_directories(r);
    std::string trouble;
    const auto git = [&](std::vector<std::string> args, const fs::path& in) {
        args.insert(args.begin(), "git");
        const auto ran = core::run({.args = args, .folder = in.string()});
        if (!ran.ok()) trouble += args[1] + ": " + ran.err + ran.why;
        return ran.out;
    };
    check("git: no repository here", core::git_top(top).empty() && core::git_top("").empty());
    git({"init", "-q", "-b", "main"}, r);
    spill(r / "src/a.cpp", "one\ntwo\n");
    check("git: found from below", core::git_top((r / "src/a.cpp").string()) == top && core::git_top(top) == top && core::git_folder(top) == top + "/.git");
    auto s = core::git_state(top);
    check("git: before the first commit", s.why.empty() && s.branch == "main" && s.head.empty() && s.mark((r / "src/a.cpp").string()) == GitMark::New &&
          s.name_then((r / "src/a.cpp").string()).empty() && s.summary() == "No commits yet: 1 new", s.why + s.summary());

    spill(r / "héllo [1]*.txt", "x\r\ny\r\n");
    spill(r / "-dash", "d");
    spill(r / "big.bin", "version https://git-lfs.github.com/spec/v1\noid sha256:0\nsize 1\n");
    git({"add", "."}, r);
    git({"commit", "-q", "-m", "first"}, r);
    s = core::git_state(top);
    check("git: all committed", trouble.empty() && s.files.empty() && s.head.size() == 40, trouble);
    check("git: the text it had", core::last_version(top, "src/a.cpp") == "one\ntwo\n" && core::last_version(top, "-dash") == "d");
    check("git: names that look like patterns, line ends kept", core::last_version(top, "héllo [1]*.txt") == "x\r\ny\r\n");
    check("git: a file it never had", !core::last_version(top, "nope") && !core::last_version(top, ""));
    const auto c = core::last_commit(top, "src/a.cpp");
    check("git: who changed it last", c && c->subject == "first" && c->author == "T" && s.head.starts_with(c->id) && c->when > 1700000000);
    check("git: no commit has it", !core::last_commit(top, "nope") && core::last_commit(top, "héllo [1]*.txt") && !core::last_commit(top, "h*"));
    check("git: a pointer is not the file", !core::last_version(top, "big.bin"));

    spill(r / "src/a.cpp", "one\n2\n");
    spill(r / "src/new.cpp", "n");
    git({"mv", "--", "-dash", "dash"}, r);
    s = core::git_state(top);
    check("git: edited, new and renamed", s.mark(top + "/src/a.cpp") == GitMark::Changed && s.mark(top + "/src/new.cpp") == GitMark::New &&
          s.name_then(top + "/dash") == "-dash" && s.mark(top + "/src") == GitMark::Inside, s.summary());
    check("git: still the last commit's", core::last_version(top, "src/a.cpp") == "one\ntwo\n");

    // Asking must not touch the repository, or the watch on it would never rest.
    const auto index = [&] { return fs::last_write_time(r / ".git/index"); };
    fs::last_write_time(r / "héllo [1]*.txt", fs::file_time_type::clock::now() - std::chrono::hours(1));   // git would like to note that
    const auto before = index();
    core::git_state(top);
    check("git: asking writes nothing", index() == before && !fs::exists(r / ".git/index.lock"));

    git({"worktree", "add", "-q", "-b", "side", (root / "tree").string()}, r);
    const auto side = (root / "tree").string();
    s = core::git_state(side);
    check("git: a second worktree", core::git_top(side + "/src") == side && s.branch == "side" && s.files.empty() &&
          fs::exists(core::git_folder(side) + "/HEAD"), core::git_folder(side));

    {   // Naomi as git's editor: `git commit` sets these for it
        Env env;
        env.set("GIT_DIR", side + "/.git");
        env.set("GIT_INDEX_FILE", "/nowhere/index");
        s = core::git_state(top);
        check("git: variables of another repository", s.branch == "main" && s.mark(top + "/src/a.cpp") == GitMark::Changed, s.why);
    }

    // A repository made to bite: each of these would leave a file behind.
    const auto sign = root / "bitten";
    const std::string bite = "touch '" + sign.string() + "'; cat";
    spill(r / ".gitattributes", "*.cpp filter=evil\n*.txt filter=a=b\n");
    for (const char* name : {"evil", "a=b"})
        for (const char* what : {"clean", "smudge", "process"}) git({"config", std::string("filter.") + name + "." + what, bite}, r);
    git({"config", "filter.evil.required", "true"}, r);
    git({"config", "core.fsmonitor", bite}, r);
    spill(r / ".git/hooks/post-index-change", "#!/bin/sh\n" + bite + "\n");
    ::chmod((r / ".git/hooks/post-index-change").c_str(), 0755);
    spill(root / "gpg", "#!/bin/sh\n" + bite + "\n");
    ::chmod((root / "gpg").c_str(), 0755);
    git({"config", "gpg.program", (root / "gpg").string()}, r);
    git({"config", "log.showSignature", "true"}, r);
    // A commit that says it is signed, on a branch of its own
    const auto tree = git({"rev-parse", "HEAD^{tree}"}, r);
    spill(root / "commit", "tree " + tree + "author S <s@example.invalid> 1700000001 +0000\ncommitter S <s@example.invalid> 1700000001 +0000\n"
          "gpgsig -----BEGIN PGP SIGNATURE-----\n \n x\n -----END PGP SIGNATURE-----\n\nsigned\n");
    auto made = git({"hash-object", "-t", "commit", "-w", (root / "commit").string()}, r);
    made = made.substr(0, made.find('\n'));
    git({"update-ref", "refs/heads/signed", made}, r);
    git({"worktree", "add", "-q", "--no-checkout", (root / "signed").string(), "signed"}, r);
    fs::remove(sign);
    const auto signed_one = core::last_commit((root / "signed").string(), "");
    check("git: a signature is not looked into", signed_one && signed_one->subject == "signed" && !fs::exists(sign));
    git({"log", "-1", "signed"}, r);
    check("git: and git would have", fs::exists(sign), trouble);
    fs::remove(sign);
    spill(r / "src/a.cpp", "one\n3\n");
    spill(r / "héllo [1]*.txt", "x\r\nz\r\n");
    s = core::git_state(top);
    const auto was = core::last_version(top, "src/a.cpp"), other = core::last_version(top, "héllo [1]*.txt");
    check("git: a repository's own programs don't run", !fs::exists(sign));
    check("git: and it is read all the same", s.mark(top + "/src/a.cpp") == GitMark::Changed && was == "one\ntwo\n" && other == "x\r\ny\r\n", s.why);
    trouble.clear();
    const auto said = git({"status"}, r);
    check("git: and they would have, otherwise", fs::exists(sign), trouble + said);

    fs::create_directories(r / "inner/.git");
    s = core::git_state(top + "/inner");
    check("git: a .git that isn't one is not the one above", !s.why.empty() && s.files.empty() && s.branch.empty(), s.why);
    {
        Env env;
        env.set("PATH", root.string());
        s = core::git_state(top);
        check("git: not installed", !s.why.empty() && s.files.empty(), s.why);
    }
}

void test_launch(const fs::path& root) {
    std::string why;
    check("launch: nothing there to start", core::launch({(root / "nope").string()}, why) == 0 && !why.empty() && core::launch({}, why) == 0, why);
    check("compare: the old one first", core::compare_command("/bin/plunk", "/tmp/old", "/r/a; b") == std::vector<std::string>{"/bin/plunk", "/tmp/old", "/r/a; b"});
}

}  // namespace

void test_git() {
    test_lines();
    test_status();
    const auto root = fs::canonical(fs::temp_directory_path()) / ("naomi_selftest_git_" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root);
    test_launch(root);
    if (core::find_program("git").empty()) skip("git: real repositories", "git is not installed");
    else {
        Env env;
        spill(root / "config", "[user]\n name = T\n email = t@example.invalid\n");
        env.set("GIT_CONFIG_GLOBAL", (root / "config").string());
        env.set("GIT_CONFIG_NOSYSTEM", "1");
        test_repository(root);
    }
    fs::remove_all(root);
}

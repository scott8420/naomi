#pragma once
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Git -- what git says about a folder: the branch, which files changed since
// the last commit, and what a file was then. It only asks; nothing here commits,
// stages or writes into a repository.
//
// A repository can come from anywhere, and its own .git/config may name programs
// for git to run. Opening a folder must not run them, so they are switched off.
//
// Everything that runs git waits for it: call it from a thread.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

enum class GitMark { None, Changed, New, Conflict, Gone, Inside };   // Inside: a folder with some of those in it

struct GitFile {
    GitMark     mark = GitMark::None;
    std::string was{};                       // its name in the last commit, from the top, if another
};

struct GitState {
    std::string top;                         // the repository's folder
    std::string branch;                      // "main"; "" if none is checked out
    std::string head;                        // the last commit's id; "" before the first one
    int         ahead = 0, behind = 0;       // of the branch it follows, as last fetched
    std::map<std::string, GitFile> files;    // whole paths. A folder git knows nothing in is one entry
    std::set<std::string>          touched;  // the folders above those
    std::string why;                         // a sentence, if git wouldn't say; the rest is empty then

    GitMark     mark(const std::string& path) const;
    std::string branch_name() const;         // "main", or "at 1a2b3c4"
    std::string summary() const;             // "3 changed, 1 new", or "Nothing changed since the last commit"
    // What to ask last_version for; "" if the last commit doesn't have it.
    std::string name_then(const std::string& path) const;
};

// The folder with the .git that `path` is in, itself included; "" = none.
std::string git_top(const std::string& path);
// Where that keeps HEAD and the index: .git, or what a .git file points to.
std::string git_folder(const std::string& top);

GitState git_state(const std::string& top, const std::function<bool()>& stop = {});
GitState parse_git_status(const std::string& top, const std::string& out);   // of --porcelain=v2 --branch -z

// The file as it was in the last commit, as git would put it on the disk. Nothing
// if it isn't there, or if git keeps only a pointer to it (LFS).
std::optional<std::string> last_version(const std::string& top, const std::string& name, const std::function<bool()>& stop = {});

// The last commit that touched a file or folder; "" is the whole repository.
// Nothing if none did: it is new, or ignored.
struct Commit { std::string id, author, subject; long long when = 0; };
std::optional<Commit> last_commit(const std::string& top, const std::string& name, const std::function<bool()>& stop = {});

// ── Comparing is another program's work ────────────────────────────────────
inline constexpr const char* kComparer = "plunk";
std::vector<std::string> compare_command(const std::string& program, const std::string& was, const std::string& now);

}  // namespace naomi::core

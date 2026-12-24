#pragma once
#include "core/Proc.hpp"

#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/BuildLog -- what a build says, line by line, and the errors in it.
//
// Reads GCC and Clang, the linker, CMake, shell scripts, a failed assert and a
// selftest's FAIL. Feed it the output as it comes, cut anywhere.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

enum class Severity { Error, Warning, Note };

struct Place {
    std::string path;        // whole, and there; "" if the line names no file of ours to find
    int         line = 0;    // 1-based; 0: the file as a whole
    int         column = 0;  // as GCC counts: what it takes on the screen, a tab going on to the next 8. 0: none
    bool operator==(const Place&) const = default;
};

struct Problem {
    Severity    severity = Severity::Error;
    Place       place;
    std::string message;
    std::size_t at = 0;      // which line of the output, from 0
};

class BuildLog {
public:
    explicit BuildLog(std::string folder = {});          // where it runs: relative names start there

    // The lines finished by this, as they can be shown: no colour codes, no progress
    // bar's earlier states, none endless. Bytes that aren't UTF-8 are left in.
    std::vector<std::string> feed(std::string_view bytes);
    std::vector<std::string> finish();                   // and the last one, if it has no end

    // Each once, however many files the header was in. A note belongs to what is above it.
    const std::vector<Problem>& problems() const { return m_problems; }
    std::size_t settled() const { return m_problems.size() - (m_filling ? 1 : 0); }   // the last may still get its words
    std::size_t count(Severity s) const;
    const std::string& progress() const { return m_progress; }   // "45%" or "12/80", when the build tool says

    std::optional<Place> place_in(const std::string& line) const;   // the file and line named anywhere in it

private:
    void read(const std::string& line);
    void add(Severity s, Place p, std::string message);
    std::string find(const std::string& name) const;     // the whole path of a file it named, or ""
    void folders(const std::string& line);               // make goes from one to another

    std::string              m_folder;
    std::vector<std::string> m_in;                       // where make is, innermost last
    std::set<std::string>    m_been;
    std::string              m_part;                     // a line not finished yet
    std::size_t              m_count = 0;
    std::vector<Problem>     m_problems;
    std::set<std::string>    m_seen;
    bool                     m_repeat = false;           // the last one was there already: so are its notes
    bool                     m_filling = false;          // CMake's message comes on the lines below
    std::string              m_progress;
    mutable std::map<std::string, std::string> m_found;
};

// One line about how it went: "Build failed in 12 s   ·   3 errors, 1 warning".
std::string verdict(const std::string& title, const Ran& r, const BuildLog& log, std::chrono::milliseconds took);

// Where a place in `was`, the text that was built, is in `now`: {line, column}, in
// characters. The text may have been edited since, line by line down the list.
std::pair<int, int> place_now(const std::string& was, const std::string& now, const Place& p);

}  // namespace naomi::core

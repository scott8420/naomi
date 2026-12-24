#pragma once
#include "core/Completion.hpp"
#include "core/Search.hpp"     // FileHits
#include "core/Servers.hpp"
#include "core/Talk.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Lsp -- one language server, running: it is told which files are open and what
// is in them, and says what is wrong with them. And it is asked: what is this, where
// is it defined, where is it used, what would change if it had another name, and what
// could be written next.
//
// Nothing here waits. A text is put down, and goes over when the server has taken
// what was before it; a newer one put down meanwhile takes its place, so however
// slow the server, one text of each file is all that is ever kept for it. All the
// JSON is made and read on the server's thread.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

class Lsp {
public:
    struct Found {
        std::string        path;
        int                version = 0;      // of the text it is about
        std::vector<Fault> faults;           // in the text's order
    };
    enum class Wish { Hover, Definition, Uses, Name, Rename, Offers };   // Name: can it be renamed, and what is it called?
    struct Question {
        Wish        wish = Wish::Hover;
        std::string path;                    // one that is shown, and
        int         at = 0;                  // where in it: characters from its start
        std::string was, now;                // of Rename
        int         from = 0;                // of Offers: where the word starts that `at` is in
    };
    struct Answer {
        int         id = 0;                  // ask()'s
        Wish        wish = Wish::Hover;
        std::string path;
        int         version = 0;             // of the text it was asked about
        bool        ok = false;              // it was answered. There may be nothing in it all the same
        std::string words;                   // of Hover; or why it isn't ok
        int         from = 0, to = 0;        // Hover, Name: what it is about
        std::vector<FileHits> files;         // the places, by file, in the order of their names
        int         unread = 0;              // places in files that can't be read
        std::vector<Offer> offers;           // the best first
    };
    // How far it has read the whole project. Until it has, uses are missing.
    struct Index { bool begun = false, done = false; int percent = 0; };

    struct Ended {
        Talk::End   how = Talk::End::Gone;
        std::string why;
    };

    // `news` is called from the thread: something may be there to take.
    // `patience`: a server that owes an answer this long is stopped.
    Lsp(Command c, std::string folder, std::function<void()> news, std::chrono::milliseconds patience = std::chrono::seconds(20));
    ~Lsp();

    // Opens it, or says what is in it now. Versions go up. `command`: how to compile
    // it, if the server couldn't know (clangd only).
    void show(const std::string& path, const std::string& language, int version, std::string text, std::vector<std::string> command = {});
    void hide(const std::string& path);      // it is closed: no more about it
    void look_again();                       // files on the disk may have changed: headers, say
    void written(std::vector<Change> files);         // and these have (Server::told)

    // About the text last shown. A newer question takes the place of an older one like
    // it, which is then never answered. Gives its id.
    int ask(Question q);

    std::vector<Found>   found();            // since last asked; the latest of each file
    std::vector<Answer>  answers();          // since last asked
    Index                index() const;
    std::optional<Ended> ended() const;      // then it is of no more use

private:
    struct Inside;
    std::unique_ptr<Inside> m;
};

// ── the pure parts (tested on their own) ───────────────────────────────────
std::string path_in(const std::string& uri);                 // back from core/Preview's file_uri; "" if it is no file here
std::string lsp_language(const std::string& language, const std::string& path);   // LSP's name for GtkSourceView's id
enum class Units { Utf8, Utf16, Utf32 };                     // what the server counts a line in
// The "diagnostics" of a message, as JSON, about `text`. Nothing wrong with any part
// of it can throw or point outside the text.
std::vector<Fault> faults_in(const std::string& diagnostics, const std::string& text, Units units);

// The text of a file the server was given; null: it went by the disk.
using TextOf = std::function<const std::string*(const std::string& path)>;
// A whole message that answers `q`, as JSON, taken apart. Of Rename: ok only if every
// single edit turns exactly `was` into `now`, and nothing else is asked for.
Lsp::Answer answer_in(const std::string& message, const Lsp::Question& q, Units units, const std::string& folder, const TextOf& text_of);
// Where `at` is, as the server would say it: "line:character", both from 0.
std::string server_place(const std::string& text, int at, Units units);

}  // namespace naomi::core

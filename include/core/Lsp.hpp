#pragma once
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
// is in them, and says what is wrong with them.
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

    std::vector<Found>   found();            // since last asked; the latest of each file
    std::optional<Ended> ended() const;      // then it is of no more use

private:
    struct Inside;
    std::unique_ptr<Inside> m;
};

// ── the pure parts (tested on their own) ───────────────────────────────────
std::string file_uri(const std::string& path);
std::string path_in(const std::string& uri);                 // "" if it is no file here
std::string lsp_language(const std::string& language, const std::string& path);   // LSP's name for GtkSourceView's id
enum class Units { Utf8, Utf16, Utf32 };                     // what the server counts a line in
// The "diagnostics" of a message, as JSON, about `text`. Nothing wrong with any part
// of it can throw or point outside the text.
std::vector<Fault> faults_in(const std::string& diagnostics, const std::string& text, Units units);

}  // namespace naomi::core

#pragma once
#include "OnThread.hpp"
#include "core/Lsp.hpp"
#include "core/Servers.hpp"

#include <glibmm/dispatcher.h>
#include <sigc++/connection.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// LanguageHelp -- keeps the language servers that the open files need: starts one
// when the first such file is looked at, tells it what is typed, starts it again if
// it falls over. The Shell says which files; what comes of it is in of().
//
// Typing never waits for any of this: the texts go over from core/Lsp's thread.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class LanguageHelp {
public:
    struct File {
        std::string path, language;          // GtkSourceView's id
        bool too_much = false;               // very long lines, say: it is left out
    };
    enum class State {
        Checking,       // nothing has been said about it yet
        Checked,        // faults are what is wrong with it
        Unknown,        // nobody knows how it is built, so what is wrong can't be told
        Missing,        // the server isn't installed
        Stopped,        // it kept falling over
        TooMuch,
    };
    struct Report {
        const core::Server*      server = nullptr;
        State                    state = State::Checking;
        std::vector<core::Fault> faults;     // of Checked
        std::string              flags;      // the file that says how it is built, or "": a guess
        std::string              why;        // of Stopped
    };

    LanguageHelp();
    ~LanguageHelp();

    // These files, and no others; nothing about any other is kept. A language no
    // server knows is fine: there is no report on it.
    void follow(const std::vector<File>& files, const std::string& folder);
    void changed(const std::string& path);   // typed in: it goes over in a moment
    void look_again();                       // something was saved, built or checked out
    void try_again();                        // asked to, after it was given up
    const Report* of(const std::string& path) const;   // null: not followed, or no server for it

    // Asks its server about the text as it is now; on_answer comes later, unless
    // another question like it does. False: there is no server running for that file.
    bool ask(core::Lsp::Question q);
    // What needs all of the project to have been read, and read as it is on the disk now:
    // `ready` once it has. Until then `waiting`, twice a second. One at a time: a newer
    // one takes its place, and so does {}.
    struct Whole {
        std::string path;
        std::function<void()> ready;
        std::function<void(int percent)> waiting;
    };
    void whole(Whole w);

    // ok is false too if the text has changed since, or the server has stopped.
    std::function<void(const core::Lsp::Answer&)> on_answer;
    std::function<std::string(const std::string& path)> text_of;     // as it is now
    // There is something new in of(path). With `faults`, they are about the text as it
    // is at this moment.
    // It is told in the middle of things: paint, and call nothing here but of().
    std::function<void(const std::string& path, bool faults)> on_news;
    std::function<void(const core::Server&)> on_missing;            // once for each
    std::function<void(const std::string&)> on_say;

private:
    struct Running {
        std::unique_ptr<core::Lsp> lsp;      // null: not needed, or waiting to be started again
        core::Falls                falls;
        sigc::connection           again;
        std::string                why;      // it was given up, and that is why
        bool                       fell = false;       // to be said once it runs again
        std::filesystem::file_time_type began;         // what was written after that, it may not know
    };
    struct Doc {
        std::string language;
        Report      report;
        int         version = 0;             // of the text the server was last given; 0: none yet
        std::size_t size = 0;
        bool        due = false;             // it has been typed in since
        bool        left_out = false;        // File's too_much
    };

    void start(const core::Server& s);
    void restart(const core::Server& s);
    void hand_over(core::Lsp::Answer a);
    void unanswered(const core::Server& s);              // it won't answer any more
    void look_whole();
    bool read_whole() const;                             // m_whole's project
    void give(const std::string& path, Doc& doc);        // its text, to its server
    void give_due();
    void tell(const std::string& path, bool faults = false);
    void arrived();
    void fell(const core::Server& s, const core::Lsp::Ended& e);

    std::map<std::string, Running> m_running;            // by the server's id
    std::map<std::string, Doc>     m_docs;
    std::string                    m_folder;
    int                            m_version = 0;
    std::set<std::string>          m_missing;            // servers it has been said of
    sigc::connection               m_soon;
    std::map<core::Lsp::Wish, std::pair<int, std::string>> m_asked;   // the answers to come: id and path
    Whole                          m_whole;
    bool                           m_whole_looked = false;            // at what was written since
    int                            m_whole_ticks = 0;                 // half seconds
    sigc::connection               m_whole_tick;
    OnThread<bool>                 m_written;
    Glib::Dispatcher               m_news;
};

}  // namespace naomi

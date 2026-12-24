#pragma once
#include "core/TextFile.hpp"

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Unsaved -- text you haven't saved, kept where a crash or a power cut
// can't reach it: ~/.local/state/naomi/unsaved/. It never touches your own files.
//
//   unsaved/run-x7Kq2B/lock        held (flock) for as long as that Naomi lives
//   unsaved/run-x7Kq2B/1.unsaved   one tab: a line of JSON, then the text as it is
//
// A run whose lock can be taken is over. Whatever it left was never saved and
// never let go, so it is offered back. Two Naomis (two logins) never see each
// other's. Nothing is deleted here but what forget() names, and empty runs.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Unsaved {
    std::string  file;                // where it is kept
    std::string  path;                // whose text it is; "" = Untitled
    Format       format;
    Stamp        stamp;               // what was on the disk when it was opened
    int          line = 1, column = 1;
    std::string  text;
    std::int64_t when = 0;            // seconds since 1970; read only
};

bool keep_unsaved(const Unsaved& u, std::string& why);
// False: it can't be read, or isn't text. It stays where it is.
bool read_unsaved(const std::string& file, Unsaved& u, std::string& why);
void forget_unsaved(const std::string& file);

// Is there still something to bring back? Not if the disk has that very text
// by now, or if it is an Untitled with nothing in it.
bool worth_offering(const Unsaved& u);

// "“main.cpp” in /home/s/x", or for an Untitled its first words.
std::string describe(const Unsaved& u);

// ── The folder ─────────────────────────────────────────────────────────────
class UnsavedRooms {
public:
    explicit UnsavedRooms(std::string root) : m_root(std::move(root)) {}
    ~UnsavedRooms() { close(); }
    UnsavedRooms(const UnsavedRooms&) = delete;
    UnsavedRooms& operator=(const UnsavedRooms&) = delete;

    // What runs that are over left behind, oldest first. They are ours from now
    // on: their locks are held until close(). `unreadable` stay on the disk.
    std::vector<Unsaved> left_behind(std::vector<std::string>& unreadable);

    // A name for one more. Makes this run's folder the first time. "" with `why`.
    std::string new_file(std::string& why);

    void close();   // lets go of the locks, and takes away the runs with nothing in them

private:
    struct Room { std::string dir; int lock = -1; };
    static int  take(const std::string& dir);   // its lock, or -1 while somebody has it
    static void leave(Room& r);

    std::string       m_root;
    std::vector<Room> m_old;
    Room              m_mine;
    int               m_next = 1;
};

// ── The thread ─────────────────────────────────────────────────────────────
// Typing never waits for a disk. For each file the last word wins, so a forget()
// after a keep() leaves nothing, whatever the thread was doing.
class Keeper {
public:
    // `news` comes from the thread: why the last one could not be kept, or ""
    // when it goes well again.
    explicit Keeper(std::function<void(const std::string& why)> news);
    ~Keeper();

    void keep(Unsaved u);
    void forget(const std::string& file);
    void finish();    // waits until all of it is on the disk

private:
    void run(std::stop_token enough);

    std::function<void(const std::string&)>       m_news;
    std::mutex                                    m_lock;      // guards the two below
    std::map<std::string, std::optional<Unsaved>> m_waiting;   // by file; nothing = forget it
    bool                                          m_busy = false;
    std::condition_variable_any                   m_more, m_idle;
    std::jthread                                  m_thread;    // last: stopped and joined first
};

}  // namespace naomi::core

#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Files -- new, rename, duplicate and Trash, as a store behind the undo
// journal (core/Choices). The record is WHERE A FILE IS: a path, or nothing
// while it is in the Trash. So one put() does every verb and its undo.
//
// The promise: nothing is ever written over and nothing is ever deleted. A
// place that is taken is refused; what an undo takes away goes to the Trash.
// A put() that can't be done changes nothing and leaves a sentence in trouble().
//
// Each verb gets a record of its own (undo runs newest first, so the paths are
// right again by the time an older step needs them).
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// The desktop's Trash. `where` is the file inside it, "" if it can't be told.
using ToTrash = std::function<bool(const std::string& path, std::string& where, std::string& why)>;

class Files {
public:
    using Id    = std::string;     // "file/12"
    using Value = std::string;     // its path

    explicit Files(ToTrash to_trash) : m_to_trash(std::move(to_trash)) {}

    // ── the journal's contract ──────────────────────────────────────────────
    std::optional<std::string> get(const Id& id) const;
    void put(const Id& id, const std::optional<std::string>& v);

    void set_door(std::function<bool()> open) { m_door = std::move(open); }
    int  strays() const { return m_strays; }
    // After each change: ("", new) made or put back, (old, new) moved, (old, "") trashed.
    void set_on_change(std::function<void(const std::string& from, const std::string& to)> f) { m_changed = std::move(f); }

    // ── records, before a verb runs ─────────────────────────────────────────
    Id here(const std::string& path);              // a file or folder that is there
    Id new_file();                                 // made, empty, when it is first put()
    Id new_folder();
    Id copy_of(const std::string& path);

    std::string trouble();                         // what went wrong since last asked; "" is nothing

    static bool is_id(const std::string& id) { return id.starts_with("file/"); }

private:
    enum class Make { Nothing, File, Folder, Copy };
    struct Record {
        std::string at;            // "" = not on the disk
        std::string binned;        // where it is in the Trash
        bool        in_trash = false;
        Make        make = Make::Nothing;
        std::string source;        // for Copy
    };
    Id add(Record r);

    ToTrash                     m_to_trash;
    std::map<Id, Record>        m_records;
    int                         m_next = 1;
    int                         m_strays = 0;
    std::string                 m_trouble;
    std::function<bool()>       m_door;
    std::function<void(const std::string&, const std::string&)> m_changed;
};

// Why `name` can't be used in `folder`, or "". `now` is what it is called
// already: that one is fine.
std::string name_trouble(const std::string& folder, const std::string& name, const std::string& now = "");

// "main (copy).cpp", then "main (copy 2).cpp"
std::string copy_name(const std::string& path);

// ── The disk (tested on their own) ─────────────────────────────────────────
bool move_file(const std::string& from, const std::string& to, std::string& why);          // never over anything
bool copy_file_whole(const std::string& from, const std::string& to, std::string& why);    // the same
// Which of the things in `folders` (each a Trash's "files") is this very file?
std::string find_in_trash(const std::vector<std::string>& folders, std::uint64_t device, std::uint64_t inode);
// Out of the Trash, and its .trashinfo gone.
bool take_from_trash(const std::string& binned, const std::string& to, std::string& why);

}  // namespace naomi::core

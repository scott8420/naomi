#pragma once
#include "core/Palette.hpp"
#include "core/PaletteShelf.hpp"

#include <giomm/filemonitor.h>

#include <functional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// Palettes -- wearing a palette and watching its file. Save the file, from any
// program, and it is worn again.
//
// A palette with a mistake is still the chosen one: the last good look stays,
// on_trouble says which line, and mending the file is enough. If there is no
// good look yet (Naomi just started) the default palette stands in.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class Palettes {
public:
    explicit Palettes(std::string dir);   // yours: ~/.config/naomi/palettes
    ~Palettes();
    Palettes(const Palettes&) = delete;
    Palettes& operator=(const Palettes&) = delete;

    void start();                         // makes the folder and watches it
    void wear(const std::string& id);

    std::vector<core::ShelfItem> mine() const;
    const std::string& worn() const { return m_id; }       // the chosen one, good or bad
    std::string file_of(const std::string& id) const;      // "" for a shipped one
    // A copy of a shipped one among yours; its id, or "" with `why`.
    std::string copy(const std::string& id, std::string& why) const;

    std::function<void(const core::Palette&)> on_worn;     // the window is painted: now the code
    std::function<void(const std::string&)> on_trouble;    // a sentence; "" when all is well
    std::function<void()> on_shelf;                        // a file of yours came, went or changed

private:
    bool try_to_wear(const std::string& id, std::string& why);
    void watch_target();
    void changed(const std::string& name);

    std::string m_dir, m_id;
    bool        m_dressed = false;        // some palette has been worn
    bool        m_reload = false;         // the worn file is among what changed
    Glib::RefPtr<Gio::FileMonitor> m_folder, m_target;
    sigc::connection m_soon;
};

}  // namespace naomi

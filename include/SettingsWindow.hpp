#pragma once
#include "core/Formatters.hpp"
#include "core/PaletteShelf.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/dropdown.h>
#include <gtkmm/fontdialogbutton.h>
#include <gtkmm/stringlist.h>
#include <gtkmm/window.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// SettingsWindow -- what settings.json holds, as switches. It decides nothing:
// each change goes to the Shell, through the undo journal like the same choice
// in the menu, and paint() shows what came of it. No OK button: it is done, and
// Ctrl+Z here takes it back.
//
// Built once and hidden on close, like AboutWindow.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class SettingsWindow : public Gtk::Window {
public:
    struct State {
        std::vector<core::ShelfItem> palettes;
        std::string                  palette;    // its id
        std::optional<std::string>   font;
        bool                         wrap = true;
        bool                         show_all = false;
        bool                         check_typing = true;
        bool                         offer_typing = true;
        std::optional<std::string>   indent;
        std::string                  project;    // its name: these are its settings; "" = they are yours
        std::string                  file;       // where they are kept
        std::string                  build;      // the project's build command
        std::vector<bool>            on_save;    // as core::formatters()
    };

    explicit SettingsWindow(Gtk::Window& parent);
    ~SettingsWindow() override;
    void paint(const State& s);

    std::function<void(const std::string& id)>                palette_chosen;
    std::function<void(const std::optional<std::string>&)>    font_chosen;
    std::function<void(bool)>                                 wrap_chosen;
    std::function<void(bool)>                                 show_all_chosen;
    std::function<void(bool)>                                 check_typing_chosen;
    std::function<void(bool)>                                 offer_typing_chosen;
    std::function<void(const std::optional<std::string>&)>    indent_chosen;
    std::function<void(const std::string& line)>              build_chosen;
    std::function<void(const core::Formatter&, bool)>         on_save_chosen;
    std::function<void(bool redo)>                            undo_asked;

private:
    Gtk::Box& card(const std::string& title, Gtk::Box& page);
    void row(Gtk::Box& card, const std::string& title, const std::string& below, Gtk::Widget& control);

    Gtk::Box                      m_page{Gtk::Orientation::VERTICAL, 6};
    Glib::RefPtr<Gtk::StringList> m_names;
    widgets::Named<Gtk::DropDown> m_palette;
    widgets::Button               m_font_back;
    std::unique_ptr<Gtk::FontDialogButton> m_font;
    widgets::Switch               m_wrap;
    widgets::Switch               m_show_all;
    widgets::Switch               m_check_typing;
    widgets::Switch               m_offer_typing;
    widgets::Named<Gtk::DropDown> m_indent;
    std::vector<std::unique_ptr<widgets::Switch>> m_on_save;
    Gtk::Label                    m_whose, m_where;
    Gtk::Box                      m_project{Gtk::Orientation::VERTICAL, 6};   // only while one is open
    widgets::Entry                m_build;

    std::vector<core::ShelfItem>  m_shelf;
    bool                          m_painting = false;   // the controls are being set, not used
};

}  // namespace naomi

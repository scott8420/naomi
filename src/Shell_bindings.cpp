#include "Shell.hpp"

#include <giomm/simpleactiongroup.h>
#include <glibmm/main.h>
#include <glibmm/variant.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/popover.h>

// Shell_bindings.cpp -- BINDINGS. What is wired to what; no behaviour here.
// The keys themselves are in core/Shortcuts, set by App::on_startup.

namespace naomi {

void Shell::bind_actions() {  // bindings
    add_action("new",       sigc::mem_fun(*this, &Shell::on_new));
    add_action("open",      sigc::mem_fun(*this, &Shell::on_open));
    add_action("save",      sigc::mem_fun(*this, &Shell::on_save));
    add_action("save-as",   sigc::mem_fun(*this, &Shell::on_save_as));
    add_action("close",     sigc::mem_fun(*this, &Shell::on_close));
    add_action("shortcuts", sigc::mem_fun(*this, &Shell::on_shortcuts));
    add_action("about",     sigc::mem_fun(*this, &Shell::on_about));
    add_action("quit",      [this] { close(); });
    m_act_undo = add_action("undo", [this] { m_editor.undo(); });
    m_act_redo = add_action("redo", [this] { m_editor.redo(); });

    // One action opens every recent; each menu row carries its path.
    auto group = Gio::SimpleActionGroup::create();
    group->add_action_with_parameter("open", Glib::Variant<Glib::ustring>::variant_type(),
        [this](const Glib::VariantBase& v) {
            on_recent_open(Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(v).get());
        });
    m_recents_clear = group->add_action("clear", sigc::mem_fun(*this, &Shell::on_recent_clear));
    insert_action_group("recents", group);
}

void Shell::bind_editor() {  // bindings
    // The buffer's own flag IS the dirty flag, so undoing back to the saved
    // text makes the file clean again.
    m_editor.on_modified = [this] {
        m_doc.dirty = m_doc.open && m_editor.modified();
        if (m_doc.dirty && m_said == "Saved") { m_said.clear(); update_status(); }   // not any more
        update_title();
    };
    m_editor.on_caret      = [this] { update_status(); };
    m_editor.on_undo_state = [this] { update_undo(); };

    m_welcome.on_new    = [this] { on_new(); };
    m_welcome.on_open   = [this] { on_open(); };
    m_welcome.on_recent = [this](const std::string& p) { on_recent_open(p); };
}

void Shell::bind_palettes() {  // bindings
    m_act_palette = Gio::SimpleAction::create_radio_string("palette", "");
    m_act_palette->signal_activate().connect([this](const Glib::VariantBase& v) {
        on_palette(Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(v).get());
    });
    add_action(m_act_palette);
    add_action("edit-palette", sigc::mem_fun(*this, &Shell::on_edit_palette));
    m_act_undo_choice = add_action("undo-choice", [this] { on_undo_choice(false); });
    m_act_redo_choice = add_action("redo-choice", [this] { on_undo_choice(true); });

    // Choosing, undoing and redoing all end here: wear it, then remember it.
    m_settings.set_door([this] { return m_choices.open(); });
    m_settings.set_on_change([this](const std::string&) {
        m_palettes.wear(chosen_palette());
        std::string why;
        if (!m_settings.save(settings_file(), why)) say("Your choice could not be saved: " + why);
    });
    m_choices.set_on_change([this] { paint_palettes(); });

    m_palettes.on_worn = [this](const core::Palette& p) {
        const bool painted = m_editor.wear(p);
        const auto hard = core::palette_hard_to_read(p);
        if (!painted) say("The code's colours could not be written to ~/.cache/naomi");
        else if (hard.size() == 1) say(hard.front());
        else if (hard.size() > 1) say(hard.front() + ", and " + std::to_string(hard.size() - 1) + " more");
    };
    m_palettes.on_trouble = [this](const std::string& what) {
        m_trouble = what;
        if (!what.empty()) m_said.clear();   // "Saved" is old news
        update_status();
    };
    m_palettes.on_shelf = [this] { paint_palettes(); };

    // Not an accelerator, which would take Ctrl+Z from every text box. The
    // window hears only what nothing else took (docs/seed/undo.md).
    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::BUBBLE);
    keys->signal_key_pressed().connect([this](guint key, guint, Gdk::ModifierType state) {
        const auto held = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK | Gdk::ModifierType::ALT_MASK);
        const auto ctrl = Gdk::ModifierType::CONTROL_MASK;
        const auto both = ctrl | Gdk::ModifierType::SHIFT_MASK;
        key = gdk_keyval_to_lower(key);
        const bool undo = key == GDK_KEY_z && held == ctrl;
        const bool redo = (key == GDK_KEY_z && held == both) || (key == GDK_KEY_y && held == ctrl);
        if ((!undo && !redo) || focus_is_text()) return false;
        on_undo_choice(redo);
        return true;
    }, false);
    add_controller(keys);

    // A menu that closes from inside a submenu leaves the keyboard on a row
    // that is gone, and then no key works at all (seen with GTK 4.14).
    if (auto* menu = m_menu_button.get_popover())
        menu->signal_closed().connect([this] {
            Glib::signal_idle().connect_once([this] {
                auto* w = get_focus();
                if (w && w->get_mapped()) return;
                if (m_doc.open) m_editor.focus_text();
                else m_welcome.focus_first();
            });
        });
}

}  // namespace naomi

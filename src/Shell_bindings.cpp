#include "Shell.hpp"

#include <giomm/simpleactiongroup.h>
#include <glibmm/variant.h>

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

}  // namespace naomi

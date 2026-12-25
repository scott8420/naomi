#include "Shell.hpp"
#include "core/OpenTarget.hpp"

#include <gdkmm/clipboard.h>
#include <giomm/simpleactiongroup.h>
#include <glibmm/main.h>
#include <glibmm/variant.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/popover.h>

#include <csignal>
#include <filesystem>

#include <glib-unix.h>

// Shell_bindings.cpp -- BINDINGS. What is wired to what; no behaviour here.
// The keys themselves are in core/Shortcuts, set by App::on_startup.

namespace naomi {

void Shell::bind_actions() {  // bindings
    add_action("new",       sigc::mem_fun(*this, &Shell::on_new));
    add_action("open",      sigc::mem_fun(*this, &Shell::on_open));
    add_action("save",      sigc::mem_fun(*this, &Shell::on_save));
    add_action("save-as",   sigc::mem_fun(*this, &Shell::on_save_as));
    add_action("close",     [this] { if (m_tab) on_close_tab(m_tab); });
    m_act_reopen = add_action("reopen", sigc::mem_fun(*this, &Shell::on_reopen));
    m_act_reopen->set_enabled(false);
    add_action("next-tab",  [this] { on_step_tab(1); });
    add_action("prev-tab",  [this] { on_step_tab(-1); });
    add_action("shortcuts", sigc::mem_fun(*this, &Shell::on_shortcuts));
    add_action("settings",  sigc::mem_fun(*this, &Shell::on_settings));
    add_action("about",     sigc::mem_fun(*this, &Shell::on_about));
    add_action("quit",      [this] { close(); });
    m_act_undo = add_action("undo", [this] { if (m_tab) m_tab->pane.undo(); });
    m_act_redo = add_action("redo", [this] { if (m_tab) m_tab->pane.redo(); });

    // One action opens every recent; each menu row carries its path.
    auto group = Gio::SimpleActionGroup::create();
    group->add_action_with_parameter("open", Glib::Variant<Glib::ustring>::variant_type(),
        [this](const Glib::VariantBase& v) {
            on_recent_open(Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(v).get());
        });
    m_recents_clear = group->add_action("clear", sigc::mem_fun(*this, &Shell::on_recent_clear));
    insert_action_group("recents", group);
}

void Shell::bind_tab(const TabPtr& tab) {  // bindings
    // Raw: the callbacks live in the tab, and must not keep it alive.
    Tab* t = tab.get();
    // The buffer's own flag IS the dirty flag, so undoing back to the saved
    // text makes the file clean again.
    t->pane.on_modified = [this, t] {
        t->doc.dirty = t->pane.modified() || t->parted;
        t->dot.set_visible(t->doc.dirty);
        t->keep_due = true;
        keep_soon();
        if (t != m_tab.get()) return;
        if (t->doc.dirty && m_said.starts_with("Saved")) { m_said.clear(); update_status(); }   // not any more
        update_title();
        info_soon();
    };
    t->pane.wrap(wraps());
    t->pane.on_caret      = [this, t] { if (t == m_tab.get()) update_status(); };
    t->pane.on_undo_state = [this, t] { if (t == m_tab.get()) update_undo(); };
    t->pane.on_text   = [this, t] {
        t->keep_due = true;
        keep_soon();
        if (t == m_tab.get()) { m_preview.text_changed(); mark_lines_soon(); }
        settle_stops(*t);
        m_help.changed(t->doc.path);
        if (t == m_tab.get()) names_changed();
        if (m_info.out() && (t == m_tab.get() || t->doc.path == m_info_path)) info_soon();
    };
    t->watch.on_news = [this, weak = std::weak_ptr(tab)] { if (const auto alive = weak.lock()) check_disk(alive); };
    t->pane.on_scroll = [this, t] {
        // GTK goes on measuring a long file after a scroll, and moves it a little each
        // time: not a reason to take the page out of the reader's hands.
        if (t != m_tab.get() || !m_preview.get_visible() ||
            std::chrono::steady_clock::now() - m_preview_led < std::chrono::milliseconds(300)) return;
        m_preview.scroll_to(t->pane.place());
    };
    t->pane.on_stop       = [this, t](int line) { if (t == m_tab.get()) on_breakpoint(line); };
    t->pane.on_hover      = [this, t](int at) { on_hover_wanted(*t, at); };
    // From the idle loop: it may open a tab, in the middle of a click in this one.
    t->pane.on_follow     = [this] { Glib::signal_idle().connect_once([this] { on_definition(); }); };
    t->pane.on_offer      = [this, t](int at, int from) { return on_offers_wanted(*t, at, from); };
    t->pane.on_no_offers  = [this] { say("Nothing to suggest here"); };
    t->pane.on_added      = [this](const std::string& line) { say("Added " + line); };
    t->pane.on_zoom       = [this](int by) { on_zoom(by); };
    t->pane.on_found      = [this, t] { if (t == m_tab.get()) count_found(); };
    // From the idle loop: closing destroys the button that was clicked.
    t->on_shut = [this, weak = std::weak_ptr(tab)] {
        Glib::signal_idle().connect_once([this, weak] { if (const auto alive = weak.lock()) on_close_tab(alive); });
    };
}

void Shell::bind_strip() {  // bindings
    m_strip.signal_switch_page().connect([this](Gtk::Widget*, guint n) { on_shown(n); });
    m_strip.signal_page_reordered().connect([this](Gtk::Widget* page, guint to) {
        const auto tab = tab_of(page);
        if (!tab) return;
        std::erase(m_tabs, tab);
        m_tabs.insert(m_tabs.begin() + static_cast<std::ptrdiff_t>(to), tab);
        session_changed();
    });

    m_welcome.on_new    = [this] { on_new(); };
    m_welcome.on_open   = [this] { on_open(); };
    m_welcome.on_open_folder = [this] { on_open_folder(); };
    m_welcome.on_new_project  = [this] { on_new_project(); };
    m_welcome.on_open_project = [this] { on_open_project(); };
    m_welcome.on_recent = [this](const std::string& p) { on_recent_open(p); };
}

void Shell::bind_folder() {  // bindings
    add_action("open-folder",  sigc::mem_fun(*this, &Shell::on_open_folder));
    add_action("close-folder", sigc::mem_fun(*this, &Shell::on_close_folder));
    add_action("new-project",  sigc::mem_fun(*this, &Shell::on_new_project));
    add_action("open-project", sigc::mem_fun(*this, &Shell::on_open_project));
    m_act_save_project  = add_action("save-project",  sigc::mem_fun(*this, &Shell::on_save_project));
    m_act_close_project = add_action("close-project", sigc::mem_fun(*this, &Shell::on_close_project));
    add_action("focus-tree",   sigc::mem_fun(*this, &Shell::on_focus_tree));
    add_action("quick-open",   [this] { once_menu_shut([this] { on_quick_open(); }); });
    for (const auto& p : core::papers()) add_action("paper-" + p.id, [this, &p] { on_paper(p); });
    m_act_tree = add_action_bool("show-tree", [this] {
        bool on = false;
        m_act_tree->get_state(on);
        show_tree(!on);
    }, false);
    m_act_show_all = add_action_bool("show-all", [this] { core::choices::show_all(m_choices, m_desk, !show_all()); }, false);

    m_tree.on_say  = [this](const std::string& what) { say(what); };
    m_tree.on_open = [this](const std::string& path) {
        // A project brings another tree: not in the middle of a click in this one.
        if (core::is_project_file(path)) Glib::signal_idle().connect_once([this, path] { open_target({core::tidy_path(path), 0, 0}); });
        else open_target({core::tidy_path(path), 0, 0});
    };
    m_tree.on_new  = [this](const std::string& in, const std::string& name, bool folder) {
        const std::string path = (std::filesystem::path(in) / name).string();
        const bool kept = folder ? core::choices::new_folder(m_choices, m_desk, path)
                                 : core::choices::new_file(m_choices, m_desk, path);
        after_file_verb(kept);
        if (!kept) return;
        m_tree.select(path);
        if (folder) m_tree.focus_list();
        else open_target({core::tidy_path(path), 0, 0});
    };
    m_tree.on_rename = [this](const std::string& path, const std::string& name) {
        after_file_verb(core::choices::rename(m_choices, m_desk, path,
                                              (std::filesystem::path(path).parent_path() / name).string()));
        m_tree.focus_list();
    };
    m_tree.on_duplicate = [this](const std::string& path) {
        const std::string to = core::copy_name(path);
        const bool kept = core::choices::duplicate(m_choices, m_desk, path, to);
        after_file_verb(kept);
        if (kept) m_tree.select(to);
        m_tree.focus_list();
    };
    m_tree.on_trash = [this](const std::string& path) {
        const bool kept = core::choices::trash(m_choices, m_desk, path);
        after_file_verb(kept);
        if (kept) say("Moved to the Trash. Ctrl+Z here puts it back");
    };
    m_tree.on_copy_path = [this](const std::string& path) {
        get_clipboard()->set_text(path);
        say("Copied " + path);
    };

    m_quick.on_open = [this](const std::string& path, int line, int column) {
        leave();
        open_target({core::tidy_path(path), line, column});
    };
    m_quick.on_closed = [this] { focus_text(); };
}

void Shell::bind_edit() {  // bindings
    add_action("comment",        sigc::mem_fun(*this, &Shell::on_comment));
    add_action("duplicate-down", [this] { on_duplicate(true); });
    add_action("duplicate-up",   [this] { on_duplicate(false); });
    add_action("go-to-line",     sigc::mem_fun(*this, &Shell::on_go_to_line));
    add_action("language",       [this] { once_menu_shut([this] { on_language(); }); });
    m_act_wrap = add_action_bool("wrap", [this] { on_wrap(); }, true);
    add_action("zoom-in",        [this] { on_zoom(1); });
    add_action("zoom-out",       [this] { on_zoom(-1); });
    add_action("zoom-reset",     [this] { on_zoom(0); });

    m_go.on_go = [this](int line, int column) {
        if (m_tab && line > m_tab->pane.lines()) say("The last line is " + std::to_string(m_tab->pane.lines()));
        leave();
        if (m_tab) m_tab->pane.go_to(line, column);
        close_go();
    };
    m_go.on_closed = [this] { close_go(); };
    m_language_box.on_choose = [this](const std::optional<std::string>& id, const std::string& title) { on_language_chosen(id, title); };
    m_language_box.on_closed = [this] { focus_text(); };
}

void Shell::bind_find() {  // bindings
    add_action("find",           [this] { on_find(false); });
    add_action("replace",        [this] { on_find(true); });
    add_action("find-next",      [this] { on_find_step(1); });
    add_action("find-prev",      [this] { on_find_step(-1); });
    add_action("search",         [this] { on_search(false); });
    add_action("search-replace", [this] { on_search(true); });
    add_action("next-result",    [this] { m_search.step(1); });
    add_action("prev-result",    [this] { m_search.step(-1); });

    m_find.on_query   = [this] { mark_tab(true); };
    m_find.on_step    = [this](int by) { on_find_step(by); };
    m_find.on_replace = [this](bool all) { on_replace(all); };
    m_find.on_closed  = [this] { close_find(); };

    m_search.on_start   = [this] { return search_place(); };
    m_search.on_go      = [this](const std::string& p, int l, int c, int n) { leave(); on_search_go(p, l, c, n); };
    m_search.on_replace = [this](const std::string& what, const std::string& with, const std::vector<core::FileHits>& files,
                                 const core::Finder& finder) { on_replace_in_folder(what, with, files, finder); };
    m_search.on_closed  = [this] { close_search(); };

    // Esc in the text shuts the bar, whichever it is, as in Kate. Only what the text didn't want.
    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect([this](guint key, guint, Gdk::ModifierType) {
        if (key != GDK_KEY_Escape || !(m_find.get_visible() || m_go.get_visible() || m_rename.get_visible())) return false;
        if (m_rename.get_visible()) close_rename(); else if (m_go.get_visible()) close_go(); else close_find();
        return true;
    }, false);
    m_text_side.add_controller(keys);
}

void Shell::bind_build() {  // bindings
    using Kind = BuildPane::Kind;
    add_action("build",        [this] { on_job(Kind::Build); });
    add_action("selftest",     [this] { on_job(Kind::Selftest); });
    add_action("install",      [this] { on_job(Kind::Install); });
    add_action("build-stop",   [this] { m_build.halt(); });
    add_action("next-problem", [this] { m_build.step(1); });
    add_action("prev-problem", [this] { m_build.step(-1); });
    add_action("show-build",   sigc::mem_fun(*this, &Shell::on_show_build));

    m_build.on_job    = [this](Kind k) { on_job(k); };
    m_build.on_go     = [this](const core::Problem& p) { on_problem(p); };
    m_build.on_ended  = [this](const std::string& verdict) { on_built(verdict); };
    m_build.on_say    = [this](const std::string& what) { say(what); };
    m_build.on_closed = [this] { close_build(); };
}

void Shell::bind_debug() {  // bindings
    using Step = core::Dap::Step;
    add_action("debug",       sigc::mem_fun(*this, &Shell::on_debug));
    add_action("debug-pause", sigc::mem_fun(*this, &Shell::on_debug_pause));
    add_action("debug-stop",  sigc::mem_fun(*this, &Shell::on_debug_stop));
    add_action("debug-over",  [this] { on_step(Step::Over); });
    add_action("debug-into",  [this] { on_step(Step::In); });
    add_action("debug-out",   [this] { on_step(Step::Out); });
    add_action("show-debug",  [this] { once_menu_shut([this] { on_show_debug(); }); });
    add_action("breakpoint",  [this] { if (in_the_text()) on_breakpoint(m_tab->pane.line()); });
    add_action("no-breakpoints", [this] {
        if (m_plan.stops().empty()) say("There are no breakpoints");
        else core::choices::no_breakpoints(m_choices, m_desk);
    });
    add_action("watch",       [this] { once_menu_shut([this] { on_watch_here(); }); });
    m_debug_news.connect([this] { on_debug_news(); });

    m_debug_pane.on_press = [this](DebugPane::Press p) {
        using Press = DebugPane::Press;
        switch (p) {
            case Press::Start: if (m_dap || m_dialogs > 0) on_debug(); else start_debug(m_debug_pane.line()); return;
            case Press::Pause: on_debug_pause(); return;
            case Press::Over:  on_step(Step::Over); return;
            case Press::Into:  on_step(Step::In); return;
            case Press::Out:   on_step(Step::Out); return;
            case Press::Stop:  on_debug_stop(); return;
        }
    };
    m_debug_pane.built     = [this] { return core::built_programs(debug_folder()); };
    m_debug_pane.on_closed = [this] { close_debug(); };
    m_debug_pane.calls.on_pick   = [this](int at) { on_call(at); };
    m_debug_pane.vars.on_watch   = [this](const std::string& what) { on_watch(what); };
    m_debug_pane.vars.on_unwatch = [this](const std::string& what) { core::choices::unwatch(m_choices, m_desk, m_debug.folder, what); };
    m_debug_pane.vars.on_open    = [this](const std::string& path, bool open) { on_open_var(path, open); };
    m_debug_pane.vars.on_more    = [this](const std::string& path) { on_more_vars(path); };
    paint_debug();
}

void Shell::bind_terminal() {  // bindings
    add_action("terminal", sigc::mem_fun(*this, &Shell::on_terminal));
    m_terminal_button.signal_clicked().connect([this] { if (m_terminal.get_visible()) close_terminal(); else on_terminal(); });
    m_terminal.on_say    = [this](const std::string& what) { say(what); };
    m_terminal.on_closed = [this] { close_terminal(); };
    m_terminal.on_zoom   = [this](int by) { on_zoom(by); };

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this, k = keys.get()](guint key, guint, Gdk::ModifierType state) {
        return key_for_terminal(*k, key, state);
    }, false);
    add_controller(keys);
}

void Shell::bind_git() {  // bindings
    add_action("compare", [this] { on_compare(m_tab ? m_tab->doc.path : ""); });
    m_git.on_news      = [this] { on_git_news(); };
    m_git.on_trouble   = [this](const std::string& why) { say("Changes are not marked, because git says: " + why); };
    m_tree.git_look    = [this](const std::string& path) { return git_look(path); };
    m_tree.on_folders  = [this] { follow_git(); };
    m_tree.on_written  = [this] { m_git.soon(); info_soon(); };
    m_tree.on_compare  = [this](const std::string& path) { on_compare(core::tidy_path(path)); };
    // What happened in a folder that is shut, or on a disk that doesn't say.
    property_is_active().signal_changed().connect([this] { if (property_is_active()) m_git.soon(); });
}

void Shell::bind_help() {  // bindings
    add_action("next-fault", [this] { on_step_fault(1); });
    add_action("prev-fault", [this] { on_step_fault(-1); });
    m_act_check = add_action_bool("check-typing", [this] { core::choices::check_typing(m_choices, m_desk, !checks_typing()); }, true);
    m_status_help.signal_clicked().connect([this] { on_help_asked(); });
    m_help.text_of    = [this](const std::string& path) { const auto t = tab_of(path); return t ? t->pane.text() : std::string(); };
    m_help.on_news    = [this](const std::string& path, bool faults) { on_help_news(path, faults); };
    m_help.on_missing = [this](const core::Server& s) { help_missing(s); };
    m_help.on_unable  = [this](const core::Server& s) { help_unable(s); };
    m_help.on_say     = [this](const std::string& what) { say(what); };
    // A git pull or a build in some terminal changes what a file includes.
    property_is_active().signal_changed().connect([this] { if (property_is_active()) m_help.look_again(); });
}

void Shell::bind_names() {  // bindings
    add_action("definition",  sigc::mem_fun(*this, &Shell::on_definition));
    add_action("uses",        sigc::mem_fun(*this, &Shell::on_uses));
    add_action("explain",     [this] { once_menu_shut([this] { on_explain(); }); });
    add_action("complete",    [this] { once_menu_shut([this] { on_complete(); }); });
    add_action("rename-name", [this] { once_menu_shut([this] { on_rename_name(); }); });
    add_action("go-back",     [this] { on_trail(false); });
    add_action("go-forward",  [this] { on_trail(true); });
    m_help.on_answer   = [this](const core::Lsp::Answer& a) { on_answer(a); };
    m_rename.on_rename = [this](const std::string& now) { on_rename_to(now); };
    m_rename.on_closed = [this] { close_rename(); };

    // Not an accelerator, which would take F2 from the tree.
    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect([this](guint key, guint, Gdk::ModifierType state) {
        const auto held = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK | Gdk::ModifierType::ALT_MASK);
        if (key != GDK_KEY_F2 || held != Gdk::ModifierType{}) return false;
        on_rename_name();
        return true;
    }, false);
    m_text_side.add_controller(keys);
}

void Shell::bind_info() {  // bindings
    m_act_info = add_action_bool("show-info", [this] { show_info(!m_info.out()); }, false);
    m_info.on_closed   = [this] { show_info(false); };
    m_tree.on_selected = [this](const std::string& path) { on_selected(path); };
    m_tree.on_info     = [this](const std::string& path) { on_selected(path); show_info(true); };
    property_focus_widget().signal_changed().connect([this] {   // back in the text, or in the tree again
        auto* w = get_focus();
        if (!w) return;
        if (w->is_ancestor(m_tree)) on_selected(m_tree.selected());
        else if (m_tab && w->is_ancestor(m_tab->page)) on_selected("");
    });
    property_is_active().signal_changed().connect([this] { if (property_is_active()) info_soon(); });
}

void Shell::bind_format() {  // bindings
    add_action("format", sigc::mem_fun(*this, &Shell::on_format));
    for (const auto& f : core::formatters())
        m_act_format.emplace_back(&f, add_action_bool("format-on-save-" + f.id, [this, &f] { on_format_on_save(f, !core::on_save_switch(f, m_settings.get(core::on_save_key(f)))); }, false));
}

void Shell::bind_preview() {  // bindings
    m_act_preview     = add_action_bool("show-preview", sigc::mem_fun(*this, &Shell::on_preview), false);
    m_act_preview_web = add_action_bool("preview-web", sigc::mem_fun(*this, &Shell::on_preview_web), false);
    m_preview.on_text   = [this] { return m_tab ? m_tab->pane.text() : std::string(); };
    m_preview.on_link   = [this](const std::string& uri) { on_preview_link(uri); };
    m_preview.on_web    = [this](bool) { on_preview_web(); };
    m_preview.on_scroll = [this](const core::ScrollPlace& p) {
        if (!m_tab) return;
        m_preview_led = std::chrono::steady_clock::now();
        m_tab->pane.scroll_to(p);
    };
    // Its share of the width, once there is a width.
    m_pair.property_max_position().signal_changed().connect([this] {
        if (m_share_set || !m_preview.get_visible() || m_pair.get_width() <= 0) return;
        m_share_set = true;
        Glib::signal_idle().connect_once([this] { m_pair.set_position(m_pair.get_width() * m_window.preview_share / 100); });
    });
}

void Shell::bind_choices() {  // bindings
    m_act_undo_choice = add_action("undo-choice", [this] { on_undo_choice(false); });
    m_act_redo_choice = add_action("redo-choice", [this] { on_undo_choice(true); });
    const auto door = [this] { return m_choices.open(); };
    m_settings.set_door(door);
    m_files.set_door(door);
    m_contents.set_door(door);
    m_languages.set_door(door);
    m_plan.set_door(door);
    m_plan.set_on_change([this](const std::string& id, const std::string& path) { on_plan_changed(id, path); });
    m_languages.set_on_change([this](const std::string& file) { language_changed(file); });
    m_contents.set_on_change([this] {   // its results are for what was there before
        const bool names = m_search.get_visible() && m_search.showing();
        m_search.clear();
        if (names) m_search.say("The files have changed since: Shift+F12 on a name looks again");
    });
    m_contents.set_open_texts([this](const std::string& path) { return open_text(path); });
    m_files.set_on_change([this](const std::string& from, const std::string& to) { on_file_moved(from, to); });
    m_choices.set_on_change([this] { paint_choices(); });

    // Choosing, undoing and redoing all end there.
    m_settings.set_on_change([this](const std::string& id) { on_setting(id); });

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
        if (m_tab && get_focus() && get_focus()->is_ancestor(m_preview)) {   // reading beside the text: the text's
            if (redo) m_tab->pane.redo(); else m_tab->pane.undo();
            return true;
        }
        on_undo_choice(redo);
        return true;
    }, false);
    add_controller(keys);

    // A menu that closes from inside a submenu leaves the keyboard on a row
    // that is gone, and then no key works at all (seen with GTK 4.14). From the
    // top level it can leave it on the button, where typing goes nowhere too.
    if (auto* menu = m_menu_button.get_popover())
        menu->signal_closed().connect([this] {
            Glib::signal_idle().connect_once([this] {
                auto* w = get_focus();
                if (w && w->get_mapped() && w != &m_menu_button && !w->is_ancestor(m_menu_button)) return;
                focus_text();
            });
        });
}

// The menu shuts after its action and takes the keyboard along, and a box that
// shuts when the keyboard leaves it would be gone before it was seen.
void Shell::once_menu_shut(std::function<void()> then) {  // bindings
    auto* w = get_focus();   // the menu is hidden by now, with the keyboard still on its row
    if (w && !w->get_mapped()) Glib::signal_idle().connect_once(std::move(then));
    else then();
}

void Shell::bind_disk() {  // bindings
    // Some disks don't say when they are written to (a network's), so look again too.
    property_is_active().signal_changed().connect([this] { if (property_is_active()) check_disks(); });
    m_kept_news.connect([this] {   // from the thread
        std::string why;
        {
            const std::lock_guard hold(m_kept_lock);
            why = m_kept_why;
        }
        not_kept(why);
    });
    for (const int sig : {SIGTERM, SIGINT, SIGHUP})
        g_unix_signal_add(sig, [](gpointer self) -> gboolean {
            auto* shell = static_cast<Shell*>(self);
            shell->on_told_to_stop();
            if (auto app = shell->get_application()) app->quit();
            return G_SOURCE_REMOVE;
        }, this);
}

void Shell::bind_palettes() {  // bindings
    m_act_palette = Gio::SimpleAction::create_radio_string("palette", "");
    m_act_palette->signal_activate().connect([this](const Glib::VariantBase& v) {
        on_palette(Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(v).get());
    });
    add_action(m_act_palette);
    add_action("edit-palette", sigc::mem_fun(*this, &Shell::on_edit_palette));

    m_palettes.on_worn = [this](const core::Palette& p) {
        const bool painted = EditorPane::mix(p);
        for (const auto& t : m_tabs) t->wear();
        m_preview.wear(p);
        m_build.wear(p);
        m_debug_pane.program.wear(p);
        m_terminal.wear(p);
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
    m_palettes.on_shelf = [this] { paint_palettes(); paint_settings(); };
}

}  // namespace naomi

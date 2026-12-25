#include "TerminalPane.hpp"
#include "Log.hpp"
#include "ProgramView.hpp"
#include "core/About.hpp"
#include "core/Terminal.hpp"

#include <giomm/menu.h>
#include <giomm/simpleactiongroup.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollerscroll.h>
#include <pangomm/fontdescription.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vte/vte.h>

namespace naomi {

namespace {
constexpr int kScrollback = 10000;                           // lines
constexpr std::chrono::milliseconds kAtOnce{1000};           // a shell that ends sooner had something to say

GdkRGBA colour(const std::string& hex) {
    GdkRGBA c{};
    gdk_rgba_parse(&c, hex.c_str());
    return c;
}

std::string with_tilde(const std::string& path) {
    const std::string home = Glib::get_home_dir();
    if (path == home) return "~";
    return path.starts_with(home + "/") ? "~" + path.substr(home.size()) : path;
}

// ── What the two views have in common ──────────────────────────────────────

VteTerminal* new_view(Gtk::ScrolledWindow& in, const char* name) {
    auto* view = VTE_TERMINAL(vte_terminal_new());
    gtk_widget_set_name(GTK_WIDGET(view), name);
    vte_terminal_set_scrollback_lines(view, kScrollback);
    vte_terminal_set_scroll_on_output(view, FALSE);
    vte_terminal_set_scroll_on_keystroke(view, TRUE);
    vte_terminal_set_mouse_autohide(view, TRUE);
    gtk_scrolled_window_set_policy(in.gobj(), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(in.gobj(), GTK_WIDGET(view));
    return view;
}

void menu_for(Gtk::Widget& in, VteTerminal* view) {
    auto group = Gio::SimpleActionGroup::create();
    auto can_copy = group->add_action("copy", [view] { vte_terminal_copy_clipboard_format(view, VTE_FORMAT_TEXT); });
    group->add_action("paste", [view] { vte_terminal_paste_clipboard(view); });
    group->add_action("select-all", [view] { vte_terminal_select_all(view); });
    in.insert_action_group("terminal", group);
    can_copy->set_enabled(false);
    g_signal_connect_object(view, "selection-changed", G_CALLBACK(+[](VteTerminal* v, gpointer action) {
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), vte_terminal_get_has_selection(v));
    }), can_copy->gobj(), GConnectFlags(0));

    auto menu = Gio::Menu::create();
    menu->append("Copy", "terminal.copy");
    menu->append("Paste", "terminal.paste");
    menu->append("Select All", "terminal.select-all");
    vte_terminal_set_context_menu_model(view, G_MENU_MODEL(menu->gobj()));
}

void send_to(VteTerminal* view, Gtk::EventControllerKey& from) {
    // GTK 4.24 deprecates this for a call that only text entries have. A terminal is not one, and VTE
    // offers nothing else that takes a key press, so this one warning is turned off, here only.
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    gtk_event_controller_key_forward(from.gobj(), GTK_WIDGET(view));
    G_GNUC_END_IGNORE_DEPRECATIONS
}

void copy_from(VteTerminal* view) {
    if (vte_terminal_get_has_selection(view)) vte_terminal_copy_clipboard_format(view, VTE_FORMAT_TEXT);
}

void wear_view(VteTerminal* view, const core::Palette& p) {
    const auto text = colour(p.at("code_text")), ground = colour(p.at("code_ground"));
    std::vector<GdkRGBA> sixteen;
    for (const auto& c : core::terminal_colours(p)) sixteen.push_back(colour(c));
    vte_terminal_set_colors(view, &text, &ground, sixteen.data(), sixteen.size());
    const auto caret = colour(p.at("code_keyword")), picked = colour(p.at("code_selection")), on_it = colour(p.at("code_selection_text"));
    vte_terminal_set_color_cursor(view, &caret);
    vte_terminal_set_color_cursor_foreground(view, &ground);
    vte_terminal_set_color_highlight(view, &picked);
    vte_terminal_set_color_highlight_foreground(view, &on_it);
}

void font_view(VteTerminal* view, const std::string& name, int zoom) {
    Pango::FontDescription d(name.empty() ? "Monospace" : name);
    if (d.get_size() <= 0) d.set_size(11 * PANGO_SCALE);   // 11: naomi.css
    vte_terminal_set_font(view, d.gobj());
    vte_terminal_set_font_scale(view, zoom / 100.0);
}
}  // namespace

TerminalPane::TerminalPane(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 6),
      m_row("shell.terminal.row", Gtk::Orientation::HORIZONTAL, 6),
      m_note("shell.terminal.note"),
      m_home_button("shell.terminal.home", "Project Folder"),
      m_shut("shell.terminal.shut"),
      m_scroll("shell.terminal.scroll") {
    add_css_class("terminal-pane");
    set_visible(false);
    set_size_request(-1, 150);

    m_note.set_hexpand(true);
    m_note.set_xalign(0.0f);
    m_note.set_margin_start(8);
    m_note.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    m_home_button.add_css_class("ghost");
    m_home_button.add_css_class("small");
    m_home_button.set_valign(Gtk::Align::CENTER);
    m_home_button.set_focus_on_click(false);
    m_shut.set_icon_name("window-close-symbolic");
    m_shut.set_tooltip_text("Hide (Ctrl+`). What runs goes on");
    m_shut.set_has_frame(false);
    m_shut.set_valign(Gtk::Align::CENTER);
    m_shut.add_css_class("tool");
    for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{&m_note, &m_home_button, &m_shut}) m_row.append(*w);
    widgets::Box::append(m_row);
    m_row.set_size_request(-1, 38);   // the same with and without the button
    build_view();
    menu_for(*this, m_view);
    m_scroll.set_vexpand(true);
    widgets::Box::append(m_scroll);

    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
    m_home_button.signal_clicked().connect([this] { go_home(); });
    signal_map().connect([this] {
        look();
        m_clock = Glib::signal_timeout().connect([this] { look(); return true; }, 500);
    });
    signal_unmap().connect([this] { m_clock.disconnect(); });
}

TerminalPane::~TerminalPane() {
    m_clock.disconnect();
    m_start->cancel();
    g_signal_handlers_disconnect_by_data(m_view, this);
}

void TerminalPane::build_view() {
    m_view = new_view(m_scroll, "shell.terminal.view");
    g_signal_connect(m_view, "child-exited", G_CALLBACK(+[](VteTerminal*, int status, gpointer self) {
        static_cast<TerminalPane*>(self)->ended(status);
    }), this);

    auto wheel = Gtk::EventControllerScroll::create();
    wheel->set_flags(Gtk::EventControllerScroll::Flags::VERTICAL);
    wheel->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    wheel->signal_scroll().connect([this, w = wheel.get()](double, double dy) {
        if ((w->get_current_event_state() & Gdk::ModifierType::CONTROL_MASK) != Gdk::ModifierType::CONTROL_MASK) return false;
        m_turned += w->get_unit() == Gdk::ScrollUnit::SURFACE ? dy / 40 : dy;   // a touchpad counts in pixels
        const int steps = static_cast<int>(m_turned);
        m_turned -= steps;
        if (steps != 0 && on_zoom) on_zoom(-steps);
        return true;
    }, false);
    m_scroll.add_controller(wheel);
}

// ── The shell ──────────────────────────────────────────────────────────────

void TerminalPane::open(const std::string& folder) {
    if (m_pid == 0 && !m_starting) start(folder);
    gtk_widget_grab_focus(GTK_WIDGET(m_view));
    look();
}

void TerminalPane::start(const std::string& folder) {
    if (m_stale) vte_terminal_reset(m_view, TRUE, TRUE);
    m_stale = false;
    m_starting = true;
    m_began = std::chrono::steady_clock::now();

    const char* wanted = g_getenv("SHELL");
    char* known = vte_get_user_shell();
    std::string shell = core::users_shell(wanted ? wanted : "", known ? known : "");
    g_free(known);
    std::vector<char*> args{shell.data(), nullptr};
    char** ours = g_get_environ();
    auto vars = core::terminal_env(ours);
    g_strfreev(ours);
    std::vector<char*> env;
    for (auto& v : vars) env.push_back(v.data());
    env.push_back(nullptr);
    if (auto lg = log::get(log::Area::Io)) lg->info("terminal: '{}' in '{}'", shell, folder);

    // VTE_PTY_NO_*: none. Without VTE_SPAWN_NO_PARENT_ENVV it would add ours back.
    vte_terminal_spawn_async(m_view, VTE_PTY_DEFAULT, folder.c_str(), args.data(), env.data(),
        static_cast<GSpawnFlags>(VTE_SPAWN_NO_PARENT_ENVV), nullptr, nullptr, nullptr, -1, m_start->gobj(),
        +[](VteTerminal* view, GPid pid, GError* error, gpointer self) {
            if (!view || (error && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))) return;   // we are gone
            auto* pane = static_cast<TerminalPane*>(self);
            pane->m_starting = false;
            if (error) {
                if (pane->on_say) pane->on_say(std::string("The shell could not be started: ") + error->message);
                return;
            }
            pane->m_pid = pid;
            pane->look();
        }, this);
}

void TerminalPane::ended(int status) {
    m_pid = 0;
    m_stale = true;
    const bool failed = !WIFEXITED(status) || WEXITSTATUS(status) != 0;
    if (failed && std::chrono::steady_clock::now() - m_began < kAtOnce) {   // leave what it said on the screen
        if (on_say) on_say("The shell ended at once" + (WIFEXITED(status) ? " (exit code " + std::to_string(WEXITSTATUS(status)) + ")" : ""));
        look();
        return;
    }
    if (get_visible()) { if (on_closed) on_closed(); }
    else if (on_say) on_say("The terminal's shell has ended");
}

std::string TerminalPane::running() const {
    auto* pty = m_pid > 0 ? vte_terminal_get_pty(m_view) : nullptr;
    return pty ? core::running_in(vte_pty_get_fd(pty), m_pid) : "";
}

void TerminalPane::set_home(const std::string& folder) {
    m_home = folder;
    m_home_button.set_tooltip_text(folder.empty() ? "" : "Go to " + with_tilde(folder));
    look();
}

void TerminalPane::go_home() {
    gtk_widget_grab_focus(GTK_WIDGET(m_view));
    if (m_pid == 0) return;
    if (const auto busy = running(); !busy.empty()) {
        if (on_say) on_say(busy + " is running in the terminal: end it first");
        return;
    }
    const auto line = core::cd_line(m_home);
    if (!line) {
        if (on_say) on_say("This folder's name can't be typed for you: it has a control character in it");
        return;
    }
    vte_terminal_feed_child(m_view, line->data(), static_cast<gssize>(line->size()));
}

void TerminalPane::look() {
    const std::string at = core::folder_of(m_pid), busy = running();
    std::string note = m_pid == 0 ? (m_stale ? "The shell has ended" : "") : at.empty() ? "" : with_tilde(at);
    if (!busy.empty()) note += (note.empty() ? "" : "   ·   ") + busy;
    char* made = g_utf8_make_valid(note.data(), static_cast<gssize>(note.size()));
    if (m_note.get_text() != made) m_note.set_text(made);
    g_free(made);
    m_home_button.set_visible(m_pid > 0 && !m_home.empty() && !at.empty() && at != m_home);
    m_home_button.set_sensitive(busy.empty());
}

// ── Keys and looks ─────────────────────────────────────────────────────────

bool TerminalPane::has_keyboard() const {
    return gtk_widget_has_focus(GTK_WIDGET(m_view));
}

void TerminalPane::send_key(Gtk::EventControllerKey& from) { send_to(m_view, from); }
void TerminalPane::copy() { copy_from(m_view); }
void TerminalPane::paste() { vte_terminal_paste_clipboard(m_view); }

void TerminalPane::wear(const core::Palette& p) { wear_view(m_view, p); }
void TerminalPane::font(const std::string& name, int zoom) { font_view(m_view, name, zoom); }

std::string TerminalPane::library_version() {
    return core::version_text(vte_get_major_version(), vte_get_minor_version(), vte_get_micro_version());
}

// ── The terminal of a program being debugged ───────────────────────────────

ProgramView::ProgramView(std::string_view name) : widgets::ScrolledWindow(name), m_view(new_view(*this, "shell.debug.view")) {
    menu_for(*this, m_view);
}

ProgramView::~ProgramView() { end(); }

std::string ProgramView::begin(std::string& why) {
    end();
    GError* error = nullptr;
    VtePty* pty = vte_pty_new_sync(VTE_PTY_DEFAULT, nullptr, &error);
    if (!pty) {
        why = error->message;
        g_error_free(error);
        return "";
    }
    char name[128];
    if (::ptsname_r(vte_pty_get_fd(pty), name, sizeof name) == 0) m_end = ::open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (m_end < 0) {
        why = g_strerror(errno);
        g_object_unref(pty);
        return "";
    }
    vte_terminal_set_pty(m_view, nullptr);   // the last one may still have had something to say
    vte_terminal_reset(m_view, TRUE, TRUE);
    vte_terminal_feed(m_view, "\033[H\033[2J\033[3J", -1);   // a reset leaves the text
    vte_terminal_set_pty(m_view, pty);       // and its size with it
    vte_terminal_set_input_enabled(m_view, TRUE);
    g_object_unref(pty);
    return name;
}

void ProgramView::end() {
    if (m_end < 0) return;
    ::close(m_end);   // VTE reads what is left, and is then done with it
    m_end = -1;
    vte_terminal_set_input_enabled(m_view, FALSE);
}

bool ProgramView::has_keyboard() const { return gtk_widget_has_focus(GTK_WIDGET(m_view)); }
void ProgramView::send_key(Gtk::EventControllerKey& from) { send_to(m_view, from); }
void ProgramView::copy() { copy_from(m_view); }
void ProgramView::paste() { vte_terminal_paste_clipboard(m_view); }
void ProgramView::wear(const core::Palette& p) { wear_view(m_view, p); }
void ProgramView::font(const std::string& name, int zoom) { font_view(m_view, name, zoom); }

}  // namespace naomi

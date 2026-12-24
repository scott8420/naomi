#include "BuildPane.hpp"

#include <glibmm/main.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollerscroll.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/listitem.h>
#include <gtkmm/signallistitemfactory.h>

#include <algorithm>
#include <filesystem>
#include <utility>

namespace fs = std::filesystem;

namespace naomi {

namespace {
constexpr int kMostLines = 20000;                   // of output kept
constexpr std::size_t kMostWaiting = 200'000;       // bytes heard and not shown: then the script waits, and the window doesn't

// Bytes from a program, for a widget that takes only UTF-8.
Glib::ustring text_of(const std::string& s) {
    char* made = g_utf8_make_valid(s.data(), static_cast<gssize>(s.size()));
    Glib::ustring out(made);
    g_free(made);
    return out;
}
const char* word_for(core::Severity s) { return s == core::Severity::Error ? "error" : s == core::Severity::Warning ? "warning" : "note"; }
}  // namespace

class BuildPane::Item : public Glib::Object {
public:
    static Glib::RefPtr<Item> create(const core::Problem& p) { return Glib::make_refptr_for_instance(new Item(p)); }
    core::Problem problem;
private:
    explicit Item(const core::Problem& p) : problem(p) {}
};

struct BuildPane::Line {
    Gtk::Box   box{Gtk::Orientation::HORIZONTAL, 10};
    Gtk::Label kind, message, where;
    Glib::RefPtr<Item> item;
};

BuildPane::BuildPane(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 6),
      m_row("shell.build.row", Gtk::Orientation::HORIZONTAL, 6),
      m_build("shell.build.build", "Build"),
      m_selftest("shell.build.selftest", "Selftest"),
      m_install("shell.build.install", "Install"),
      m_stop("shell.build.stop", "Stop"),
      m_shut("shell.build.shut"),
      m_release("shell.build.release", "Release"),
      m_problems_on("shell.build.problems_on", "Problems"),
      m_output_on("shell.build.output_on", "Output"),
      m_note("shell.build.note"),
      m_pages("shell.build.pages"),
      m_problems_scroll("shell.build.problems"),
      m_output_scroll("shell.build.output_scroll"),
      m_output("shell.build.output") {
    add_css_class("build-pane");
    set_visible(false);
    set_size_request(-1, 150);

    for (auto* b : {&m_build, &m_selftest, &m_install, &m_stop}) {
        b->add_css_class("ghost");
        b->add_css_class("small");
        b->set_valign(Gtk::Align::CENTER);
        b->set_focus_on_click(false);
    }
    for (auto* b : {&m_release, &m_problems_on, &m_output_on}) {
        b->add_css_class("switch");
        b->set_has_frame(false);
        b->set_valign(Gtk::Align::CENTER);
        b->set_focus_on_click(false);
    }
    m_release.set_tooltip_text("Install the optimised build (--release)");
    m_stop.set_tooltip_text("Stop it, and what it started");
    m_shut.set_icon_name("window-close-symbolic");
    m_shut.set_tooltip_text("Close (Esc)");
    m_shut.set_has_frame(false);
    m_shut.set_valign(Gtk::Align::CENTER);
    m_shut.add_css_class("tool");
    m_note.set_hexpand(true);
    m_note.set_xalign(0.0f);
    m_note.set_margin_start(8);
    m_note.set_ellipsize(Pango::EllipsizeMode::END);
    for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{&m_build, &m_selftest, &m_install, &m_release, &m_stop, &m_note, &m_problems_on, &m_output_on, &m_shut})
        m_row.append(*w);
    widgets::Box::append(m_row);
    build_list();
    build_output();
    m_pages.set_vexpand(true);
    m_pages.add(m_problems_scroll, "problems");
    m_pages.add(m_output_scroll, "output");
    widgets::Box::append(m_pages);

    m_build.signal_clicked().connect([this] { if (on_job) on_job(Kind::Build); });
    m_selftest.signal_clicked().connect([this] { if (on_job) on_job(Kind::Selftest); });
    m_install.signal_clicked().connect([this] { if (on_job) on_job(Kind::Install); });
    m_stop.signal_clicked().connect([this] { halt(); });
    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
    const auto turn = [this](bool output) { if (!m_painting) { m_chosen = true; show_output(output); } };
    m_problems_on.signal_toggled().connect([turn] { turn(false); });
    m_output_on.signal_toggled().connect([turn] { turn(true); });

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType) {
        if (k != GDK_KEY_Escape) return false;
        if (on_closed) on_closed();
        return true;
    }, false);
    add_controller(keys);

    m_news.connect([this] { arrived(); });
    set_project({});
    show_output(true);
}

BuildPane::~BuildPane() {
    m_clock.disconnect();
    m_list.set_factory({});
}

// ── The two pages ──────────────────────────────────────────────────────────

void BuildPane::build_list() {
    m_items = Gio::ListStore<Item>::create();
    m_selection = Gtk::SingleSelection::create(m_items);
    m_selection->set_autoselect(false);
    m_selection->set_can_unselect(true);

    auto factory = Gtk::SignalListItemFactory::create();
    factory->signal_setup().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* line = new Line;
        line->kind.set_width_chars(8);
        line->kind.set_xalign(0.0f);
        line->message.set_hexpand(true);
        line->message.set_xalign(0.0f);
        line->message.set_ellipsize(Pango::EllipsizeMode::END);
        line->message.set_single_line_mode(true);
        line->where.add_css_class("where");
        for (auto* l : {&line->kind, &line->message, &line->where}) line->box.append(*l);
        auto click = Gtk::GestureClick::create();
        click->set_button(GDK_BUTTON_PRIMARY);
        click->signal_released().connect([this, line](int n, double, double) {
            if (n != 1 || !line->item) return;   // a double click is one press
            const auto [found, at] = m_items->find(line->item);
            if (found) press(at);
        });
        line->box.add_controller(click);
        li->set_child(line->box);
        m_lines[&line->box] = line;
    });
    factory->signal_bind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it == m_lines.end()) return;
        it->second->item = std::dynamic_pointer_cast<Item>(li->get_item());
        paint(*it->second);
    });
    factory->signal_unbind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it != m_lines.end()) it->second->item.reset();
    });
    factory->signal_teardown().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it == m_lines.end()) return;
        auto* line = it->second;
        m_lines.erase(it);
        li->unset_child();
        delete line;
    });
    m_list.set_name("shell.build.list");
    m_list.set_model(m_selection);
    m_list.set_factory(factory);
    m_list.signal_activate().connect([this](guint at) { press(at); });   // Enter; a click is above
    m_problems_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_problems_scroll.set_child(m_list);
}

void BuildPane::paint(Line& line) {
    const auto& p = line.item->problem;
    const bool note = p.severity == core::Severity::Note;
    line.kind.set_text(word_for(p.severity));
    line.kind.set_css_classes({"kind", word_for(p.severity)});
    line.box.set_margin_start(note ? 18 : 0);
    line.message.set_css_classes(note ? std::vector<Glib::ustring>{"dim"} : std::vector<Glib::ustring>{});
    const auto message = text_of(p.message);
    line.message.set_text(message);
    const auto file = text_of(p.place.path);
    line.box.set_tooltip_text(message + (file.empty() ? "" : "\n" + file + ":" + std::to_string(p.place.line)));
    line.where.set_text(file.empty() ? "" : text_of(fs::path(p.place.path).filename().string()) + (p.place.line > 0 ? ":" + std::to_string(p.place.line) : ""));
}

void BuildPane::build_output() {
    m_output.set_editable(false);
    m_output.set_cursor_visible(false);
    m_output.set_monospace(true);
    m_output.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
    m_output.set_left_margin(10);
    m_output.set_right_margin(10);
    m_output.set_top_margin(6);
    m_output.set_bottom_margin(6);
    m_output.add_css_class("code");   // the code's font, and its zoom
    m_output.add_css_class("output");
    auto buffer = m_output.get_buffer();
    buffer->set_enable_undo(false);
    m_error_tag   = buffer->create_tag();
    m_warning_tag = buffer->create_tag();
    m_note_tag    = buffer->create_tag();
    m_said_tag    = buffer->create_tag();
    m_said_tag->property_weight() = 700;
    m_end = buffer->create_mark(buffer->end(), false);
    auto click = Gtk::GestureClick::create();
    click->set_button(GDK_BUTTON_PRIMARY);
    click->signal_released().connect([this](int n, double x, double y) { if (n == 1) click_output(x, y); });
    m_output.add_controller(click);
    m_output_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_output_scroll.set_child(m_output);

    // GTK measures long text bit by bit, so the end moves for a while after a line
    // is added or the page first seen: follow it, until they go up to read.
    const auto bar = m_output_scroll.get_vadjustment();
    bar->property_upper().signal_changed().connect([this, bar] { if (m_to_end) bar->set_value(bar->get_upper() - bar->get_page_size()); });
    auto wheel = Gtk::EventControllerScroll::create();
    wheel->set_flags(Gtk::EventControllerScroll::Flags::VERTICAL);
    wheel->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    wheel->signal_scroll().connect([this](double, double dy) { if (dy < 0) m_to_end = false; return false; }, false);
    m_output_scroll.add_controller(wheel);
    auto press = Gtk::GestureClick::create();   // the scrollbar, or selecting
    press->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    press->signal_pressed().connect([this](int, double, double) { m_to_end = false; });
    m_output_scroll.add_controller(press);
    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType) {
        if (k == GDK_KEY_Up || k == GDK_KEY_Page_Up || k == GDK_KEY_Home) m_to_end = false;
        return false;
    }, false);
    m_output_scroll.add_controller(keys);
}

void BuildPane::wear(const core::Palette& p) {
    m_error_tag->property_foreground()   = p.at("code_bad");
    m_warning_tag->property_foreground() = p.at("code_string");
    m_note_tag->property_foreground()    = p.at("code_type");
    m_said_tag->property_foreground()    = p.at("code_comment");
}

// A line that names a file and a line goes there, whatever else it says.
void BuildPane::click_output(double x, double y) {
    auto buffer = m_output.get_buffer();
    Gtk::TextIter a, b;
    if (buffer->get_selection_bounds(a, b)) return;   // they were selecting
    int bx = 0, by = 0;
    m_output.window_to_buffer_coords(Gtk::TextWindowType::WIDGET, static_cast<int>(x), static_cast<int>(y), bx, by);
    Gtk::TextIter at;
    if (!m_output.get_iter_at_location(at, bx, by)) return;   // right of the text, or below it
    auto end = at;
    at.set_line_offset(0);
    if (!end.ends_line()) end.forward_to_line_end();
    const auto place = m_log.place_in(buffer->get_text(at, end));
    if (place && on_go) on_go({core::Severity::Note, *place, "", 0});
}

void BuildPane::show_output(bool on) {
    m_painting = true;
    m_output_on.set_active(on);
    m_problems_on.set_active(!on);
    m_painting = false;
    m_pages.set_visible_child(on ? "output" : "problems");
}

void BuildPane::focus_first() {
    for (auto* b : {&m_build, &m_selftest, &m_install}) if (b->get_visible() && b->get_sensitive()) { b->grab_focus(); return; }
    m_shut.grab_focus();
}

// ── Going to an error ──────────────────────────────────────────────────────

void BuildPane::press(guint at) {
    if (at >= m_items->get_n_items()) return;
    gtk_list_view_scroll_to(m_list.gobj(), at, GTK_LIST_SCROLL_SELECT, nullptr);
    const auto p = m_items->get_item(at)->problem;   // a copy: a new run may empty the list
    if (!p.place.path.empty()) { if (on_go) on_go(p); return; }
    // It names no file: show where it was said.
    const auto line = static_cast<std::ptrdiff_t>(p.at) + 1 - static_cast<std::ptrdiff_t>(m_dropped);   // 1: the command's own
    if (line < 1) { if (on_say) on_say("That part of the output isn't kept"); return; }
    m_chosen = true;
    m_to_end = false;
    show_output(true);
    auto buffer = m_output.get_buffer();
    auto from = buffer->get_iter_at_line(static_cast<int>(line));
    auto to = from;
    if (!to.ends_line()) to.forward_to_line_end();
    buffer->select_range(from, to);
    auto mark = buffer->create_mark(from);
    m_output.scroll_to(mark, 0.0, 0.0, 0.3);
    buffer->delete_mark(mark);
}

void BuildPane::step(int by) {
    const int n = static_cast<int>(m_items->get_n_items());
    const auto now = m_selection->get_selected();
    int at = now < static_cast<guint>(n) ? static_cast<int>(now) : by > 0 ? -1 : n;
    for (int i = 0; i < n; ++i) {
        at = (at + by + n) % n;
        const auto& p = m_items->get_item(static_cast<guint>(at))->problem;
        if (p.severity != core::Severity::Note && !p.place.path.empty()) { press(static_cast<guint>(at)); return; }
    }
    if (on_say) on_say(m_running ? "No errors so far" : m_title.empty() ? "Nothing has been built yet (Ctrl+Shift+B)" : "No errors to go to");
}

// ── Running ────────────────────────────────────────────────────────────────

void BuildPane::set_project(const core::Project& p) {
    const auto button = [](Gtk::Button& b, const std::optional<core::Job>& j) {
        b.set_visible(j.has_value());
        if (j) b.set_tooltip_text(j->missing.empty() ? "Run " + j->shown : j->missing);
    };
    button(m_build, p.build);
    button(m_selftest, p.selftest);
    button(m_install, p.install);
    m_release.set_visible(p.install && p.has_release);
    note();
}

void BuildPane::run(const core::Job& job, const std::string& folder) {
    if (m_running) return;
    m_items->remove_all();
    m_output.get_buffer()->set_text("");
    m_dropped = 0;
    m_log = core::BuildLog(folder);
    m_title = job.title;
    m_verdict.clear();
    m_running = true;
    m_stopping = m_chosen = false;
    m_began = std::chrono::steady_clock::now();
    m_to_end = true;
    show_output(true);
    append({"$ " + job.shown});
    m_output.get_buffer()->apply_tag(m_said_tag, m_output.get_buffer()->begin(), m_output.get_buffer()->end());
    m_clock = Glib::signal_timeout().connect_seconds([this] { note(); return true; }, 1);
    note();

    core::Command c{job.args, folder};
    c.timeout = std::chrono::milliseconds(0);
    c.grace = std::chrono::milliseconds(3000);
    // Errors in the words BuildLog knows; Python's output as it is written.
    // And a new build folder of CMake's says how each file is built: clangd needs that.
    c.env = {{"LANGUAGE", "en"}, {"PYTHONUNBUFFERED", "1"}, {"CMAKE_EXPORT_COMPILE_COMMANDS", "ON"}};
    m_thread = std::jthread([this, c = std::move(c)](std::stop_token enough) mutable {
        auto last = std::chrono::steady_clock::time_point{};
        const auto tell = [&](bool now) {   // with the lock held
            const auto t = std::chrono::steady_clock::now();
            if (m_told || (!now && t - last < std::chrono::milliseconds(100))) return;
            last = t;
            m_told = true;
            m_news.emit();
        };
        c.on_output = [&](std::string_view bytes) {
            std::unique_lock hold(m_lock);
            m_heard += bytes;
            tell(false);
            while (m_heard.size() > kMostWaiting && !enough.stop_requested()) {
                m_room.wait_for(hold, enough, std::chrono::milliseconds(20), [this] { return m_heard.size() <= kMostWaiting; });
                if (!m_heard.empty()) tell(false);
            }
        };
        auto r = core::run(c, [&] {   // asked often: what came just after the last word goes over now
            const std::lock_guard hold(m_lock);
            if (!m_heard.empty()) tell(false);
            return enough.stop_requested();
        });
        const std::lock_guard hold(m_lock);
        m_ran = std::move(r);
        m_told = false;                     // the last word is never left out
        tell(true);
    });
}

void BuildPane::halt() {
    if (!m_running || m_stopping) return;
    m_stopping = true;
    m_thread.request_stop();
    note();
}

void BuildPane::arrived() {
    std::string heard;
    std::optional<core::Ran> ran;
    {
        const std::lock_guard hold(m_lock);
        m_told = false;
        heard = std::exchange(m_heard, {});
        ran = std::exchange(m_ran, std::nullopt);
    }
    m_room.notify_all();
    if (!m_running) return;
    append(m_log.feed(heard));
    if (ran) append(m_log.finish());
    list_new();
    if (ran) ended(*ran);
    else note();
}

void BuildPane::append(const std::vector<std::string>& lines) {
    if (lines.empty()) return;
    auto buffer = m_output.get_buffer();
    const auto bar = m_output_scroll.get_vadjustment();
    if (m_output.get_mapped() && bar->get_value() + bar->get_page_size() >= bar->get_upper() - 2) m_to_end = true;   // back down again
    std::string text;
    for (const auto& l : lines) text += l + "\n";
    buffer->insert(buffer->end(), text_of(text));
    if (const int extra = buffer->get_line_count() - 1 - kMostLines; extra > 0) {
        buffer->erase(buffer->begin(), buffer->get_iter_at_line(extra));
        m_dropped += static_cast<std::size_t>(extra);
    }
}

void BuildPane::list_new() {
    const auto& all = m_log.problems();
    std::vector<Glib::RefPtr<Item>> rows;
    auto buffer = m_output.get_buffer();
    for (std::size_t i = m_items->get_n_items(); i < m_log.settled(); ++i) {
        rows.push_back(Item::create(all[i]));
        const auto line = static_cast<std::ptrdiff_t>(all[i].at) + 1 - static_cast<std::ptrdiff_t>(m_dropped);
        if (line < 0) continue;
        auto from = buffer->get_iter_at_line(static_cast<int>(line));
        auto to = from;
        if (!to.ends_line()) to.forward_to_line_end();
        const auto s = all[i].severity;
        buffer->apply_tag(s == core::Severity::Error ? m_error_tag : s == core::Severity::Warning ? m_warning_tag : m_note_tag, from, to);
    }
    if (!rows.empty()) m_items->splice(m_items->get_n_items(), 0, rows);
}

void BuildPane::ended(const core::Ran& r) {
    m_running = m_stopping = false;
    m_clock.disconnect();
    if (m_thread.joinable()) m_thread.join();   // it has said its last word
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - m_began);
    m_verdict = core::verdict(m_title, r, m_log, took);
    append({m_verdict});
    auto buffer = m_output.get_buffer();
    auto from = buffer->get_iter_at_line(buffer->get_line_count() - 2);
    buffer->apply_tag(m_said_tag, from, buffer->end());
    if (!m_chosen && m_items->get_n_items() > 0) show_output(false);
    note();
    if (on_ended) on_ended(m_verdict);
}

void BuildPane::note() {
    for (auto* b : {&m_build, &m_selftest, &m_install}) b->set_sensitive(!m_running);
    m_stop.set_visible(m_running);
    m_stop.set_sensitive(!m_stopping);
    const auto n = m_log.count(core::Severity::Error) + m_log.count(core::Severity::Warning);
    m_problems_on.set_label(n == 0 ? "Problems" : "Problems " + std::to_string(n));
    std::string text = m_verdict;
    if (m_running) {
        const auto s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - m_began).count();
        text = m_stopping ? "Stopping…" : m_title + " is running   ·   " + (s < 60 ? "" : std::to_string(s / 60) + " min ") + std::to_string(s % 60) + " s";
        if (!m_stopping && !m_log.progress().empty()) text += "   ·   " + m_log.progress();
    }
    if (m_dropped > 0 && !m_running) text += "   ·   Only the last " + std::to_string(kMostLines) + " lines are kept";
    m_note.set_text(text_of(text));
    m_note.set_tooltip_text(text_of(text));
}

}  // namespace naomi

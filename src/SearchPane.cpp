#include "SearchPane.hpp"

#include "Names.hpp"
#include "core/Workspace.hpp"

#include <gtkmm/checkbutton.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/listitem.h>
#include <gtkmm/root.h>
#include <gtkmm/signallistitemfactory.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iterator>
#include <utility>

namespace fs = std::filesystem;

namespace naomi {

namespace {

std::string counted(std::size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// On one line, whatever is in it, and never too long to lay out.
std::string one_line(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '\n') out += "↵";
        else if (c == '\t') out += ' ';
        else if (c != '\r') out += c;
        if (out.size() > 400 && (static_cast<unsigned char>(c) & 0x80) == 0) { out += "…"; break; }
    }
    return out;
}

}  // namespace

class SearchPane::Item : public Glib::Object {
public:
    static Glib::RefPtr<Item> create(const File& f, int hit) { return Glib::make_refptr_for_instance(new Item(f, hit)); }
    File file;
    int  hit;       // -1: the file's own row
private:
    Item(const File& f, int h) : file(f), hit(h) {}
};

struct SearchPane::Line {
    Gtk::Box         box{Gtk::Orientation::HORIZONTAL, 0};
    Gtk::Image       arrow;
    Gtk::CheckButton tick;
    Gtk::Label       name, where, number, before, was, now, after;
    Glib::RefPtr<Item> item;
    bool             painting = false;
};

SearchPane::SearchPane(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 6),
      m_row("shell.search.row", Gtk::Orientation::HORIZONTAL, 6),
      m_with_row("shell.search.with_row", Gtk::Orientation::HORIZONTAL, 6),
      m_what("shell.search.what"),
      m_only("shell.search.only"),
      m_with("shell.search.with"),
      m_switches("shell.search"),
      m_mode("shell.search.mode", "Replace"),
      m_go("shell.search.go", "Find"),
      m_shut("shell.search.shut"),
      m_do("shell.search.do", "Replace"),
      m_note("shell.search.note"),
      m_scroller("shell.search.scroller") {
    add_css_class("search-pane");
    set_visible(false);
    set_size_request(-1, 150);

    m_what.set_placeholder_text("Find in the folder");
    m_what.set_hexpand(true);
    m_only.set_placeholder_text("All files");
    m_only.set_tooltip_text("Only these, for example: *.cpp, *.hpp, src, !third_party");
    m_only.set_width_chars(18);
    m_with.set_placeholder_text("Replace with");
    m_with.set_hexpand(true);
    m_mode.set_has_frame(false);
    m_mode.set_focus_on_click(false);
    m_mode.set_valign(Gtk::Align::CENTER);
    m_mode.set_tooltip_text("Show what each line would become (Ctrl+Shift+H)");
    m_mode.add_css_class("switch");
    m_go.set_tooltip_text("Search, or stop searching (Enter)");
    for (auto* b : {&m_go, &m_do}) {
        b->add_css_class("ghost");
        b->add_css_class("small");
        b->set_valign(Gtk::Align::CENTER);
    }
    m_go.set_focus_on_click(false);
    m_shut.set_icon_name("window-close-symbolic");
    m_shut.set_tooltip_text("Close (Esc)");
    m_shut.set_has_frame(false);
    m_shut.set_valign(Gtk::Align::CENTER);
    m_shut.add_css_class("tool");
    m_row.append(m_what);
    m_switches.add_to(m_row);
    m_row.append(m_only);
    m_row.append(m_mode);
    m_row.append(m_go);
    m_row.append(m_shut);
    append(m_row);
    m_with_row.append(m_with);
    m_with_row.append(m_do);
    m_with_row.set_visible(false);
    append(m_with_row);
    m_note.set_xalign(0.0f);
    m_note.set_ellipsize(Pango::EllipsizeMode::END);
    m_note.add_css_class("dim");
    append(m_note);
    build_list();

    m_what.signal_activate().connect([this] { start(); });
    m_only.signal_activate().connect([this] { start(); });
    m_switches.on_change([this] { if (m_finder || m_running) start(); });
    m_go.signal_clicked().connect([this] { if (m_running) halt(); else start(); });
    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
    m_mode.signal_toggled().connect([this] {
        m_with_row.set_visible(m_mode.get_active());
        repaint();
        note();
    });
    m_with.signal_changed().connect([this] { repaint(); note(); });
    m_do.signal_clicked().connect([this] { go_replace(); });

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType s) {
        if (k == GDK_KEY_Escape) {
            if (on_closed) on_closed();
            return true;
        }
        auto* root = get_root();
        auto* focus = root ? root->get_focus() : nullptr;
        if (!focus || !focus->is_ancestor(m_what)) return false;
        const bool down = k == GDK_KEY_Down || k == GDK_KEY_KP_Down;   // to the results
        if (down && m_items->get_n_items() > 0) {
            const auto at = m_selection->get_selected();
            select(at < m_items->get_n_items() ? at : 0, true);
            return true;
        }
        if (k != GDK_KEY_Tab || (s & Gdk::ModifierType::SHIFT_MASK) != Gdk::ModifierType{} || !replacing()) return false;
        m_with.grab_focus();
        return true;
    }, false);
    add_controller(keys);

    m_news.connect([this] { arrived(); });
    note();
}

SearchPane::~SearchPane() { m_list.set_factory({}); }

// ── The list ───────────────────────────────────────────────────────────────

void SearchPane::build_list() {
    m_items = Gio::ListStore<Item>::create();
    m_selection = Gtk::SingleSelection::create(m_items);
    m_selection->set_autoselect(false);
    m_selection->set_can_unselect(true);

    auto factory = Gtk::SignalListItemFactory::create();
    factory->signal_setup().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* line = new Line;
        line->arrow.set_pixel_size(12);
        line->arrow.set_margin_end(6);
        line->tick.set_margin_end(8);
        line->tick.set_focusable(false);   // Space does it
        line->name.add_css_class("file");
        line->where.add_css_class("dim");
        line->where.set_margin_start(10);
        line->where.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
        line->number.add_css_class("number");
        line->number.set_xalign(1.0f);
        line->number.set_width_chars(5);
        line->number.set_margin_end(12);
        line->was.add_css_class("was");
        line->now.add_css_class("now");
        for (auto* l : {&line->before, &line->was, &line->now, &line->after}) {
            l->add_css_class("code");
            l->set_single_line_mode(true);
        }
        line->after.set_ellipsize(Pango::EllipsizeMode::END);
        line->after.set_hexpand(true);
        line->after.set_xalign(0.0f);
        for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{&line->arrow, &line->tick, &line->name, &line->where, &line->number,
                                                                  &line->before, &line->was, &line->now, &line->after})
            line->box.append(*w);

        line->tick.signal_toggled().connect([this, line] {
            if (!line->painting && line->item) tick(line->item, line->tick.get_active());
        });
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

    m_list.set_name("shell.search.list");
    m_list.set_model(m_selection);
    m_list.set_factory(factory);
    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType s) { return key(k, s); }, false);
    m_list.add_controller(keys);

    m_scroller.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroller.set_vexpand(true);
    m_scroller.set_child(m_list);
    append(m_scroller);
}

void SearchPane::paint(Line& line) {
    const auto& f = *line.item->file;
    const bool head = line.item->hit < 0;
    line.painting = true;
    line.arrow.set_visible(head);
    line.name.set_visible(head);
    line.where.set_visible(head);
    line.where.set_hexpand(head);
    line.where.set_xalign(0.0f);
    for (auto* l : {&line.number, &line.before, &line.was, &line.after}) l->set_visible(!head);
    line.now.set_visible(!head && replacing());
    line.tick.set_visible(replacing());
    if (head) {
        const fs::path p(f.shown);
        const auto on = std::count_if(f.hits.begin(), f.hits.end(), [](const auto& h) { return h.on; });
        line.arrow.set_from_icon_name(m_folded.contains(&f) ? "pan-end-symbolic" : "pan-down-symbolic");
        line.name.set_text(shown(p.filename().string()));
        const auto folder = p.parent_path().string();
        line.where.set_text((folder.empty() ? "" : shown(folder) + "   ") + std::to_string(f.hits.size()) + (f.unsaved ? "   not saved yet" : ""));
        line.tick.set_active(on > 0);
        line.tick.set_inconsistent(on > 0 && on < static_cast<std::ptrdiff_t>(f.hits.size()));
        line.box.set_margin_start(0);
    } else {
        const auto& h = f.hits[static_cast<std::size_t>(line.item->hit)];
        line.number.set_text(std::to_string(h.line));
        line.before.set_text(one_line(h.before));
        line.was.set_text(one_line(h.was));
        line.after.set_text(one_line(h.after));
        const bool change = replacing() && h.on;
        if (change) line.was.add_css_class("goes");
        else line.was.remove_css_class("goes");
        line.now.set_text(change && m_finder ? one_line(m_finder->replacement(h.was, h.groups, m_with.get_text())) : "");
        line.now.set_visible(change);
        line.tick.set_active(h.on);
        line.tick.set_inconsistent(false);
        line.box.set_margin_start(18);
    }
    line.painting = false;
}

void SearchPane::repaint() {
    for (const auto& [_, line] : m_lines) if (line->item) paint(*line);
}

void SearchPane::add_rows(const File& file, std::vector<Glib::RefPtr<Item>>& out) const {
    out.push_back(Item::create(file, -1));
    for (std::size_t i = 0; i < file->hits.size(); ++i) out.push_back(Item::create(file, static_cast<int>(i)));
}

void SearchPane::fold(guint at, bool shut) {
    const auto item = m_items->get_item(at);
    const auto* f = item->file.get();
    if (item->hit >= 0 || m_folded.contains(f) == shut) return;
    std::vector<Glib::RefPtr<Item>> rows;
    if (shut) m_folded.insert(f);
    else {
        m_folded.erase(f);
        add_rows(item->file, rows);
        rows.erase(rows.begin());
    }
    m_items->splice(at + 1, shut ? static_cast<guint>(f->hits.size()) : 0, rows);
    repaint();
}

void SearchPane::tick(const Glib::RefPtr<Item>& item, bool on) {
    if (item->hit >= 0) item->file->hits[static_cast<std::size_t>(item->hit)].on = on;
    else for (auto& h : item->file->hits) h.on = on;
    repaint();
    note();
}

void SearchPane::select(guint at, bool focus) {
    if (at >= m_items->get_n_items()) return;
    gtk_list_view_scroll_to(m_list.gobj(), at,
                            static_cast<GtkListScrollFlags>(GTK_LIST_SCROLL_SELECT | (focus ? GTK_LIST_SCROLL_FOCUS : 0)), nullptr);
    if (focus) m_list.grab_focus();
}

void SearchPane::press(guint at) {
    const auto item = m_items->get_item(at);
    if (item->hit < 0) { fold(at, !m_folded.contains(item->file.get())); return; }
    select(at, false);
    const auto& h = item->file->hits[static_cast<std::size_t>(item->hit)];
    if (on_go) on_go(item->file->path, h.line, h.column, h.length);
}

void SearchPane::step(int by) {
    const int n = static_cast<int>(m_items->get_n_items());
    if (n == 0) return;
    const auto now = m_selection->get_selected();
    int at = now < static_cast<guint>(n) ? static_cast<int>(now) : by > 0 ? -1 : n;
    for (int i = 0; i < n; ++i) {
        at = (at + by + n) % n;
        if (m_items->get_item(static_cast<guint>(at))->hit >= 0) { press(static_cast<guint>(at)); return; }
    }
}

bool SearchPane::key(guint k, Gdk::ModifierType state) {
    const auto held = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK | Gdk::ModifierType::ALT_MASK);
    const auto at = m_selection->get_selected();
    if (held != Gdk::ModifierType{} || at >= m_items->get_n_items()) return false;
    const auto item = m_items->get_item(at);
    switch (k) {
        case GDK_KEY_Return: case GDK_KEY_KP_Enter: press(at); return true;
        case GDK_KEY_space: {
            if (!replacing()) { press(at); return true; }
            const auto& hits = item->file->hits;
            tick(item, item->hit >= 0 ? !hits[static_cast<std::size_t>(item->hit)].on
                                      : std::none_of(hits.begin(), hits.end(), [](const auto& h) { return h.on; }));
            return true;
        }
        case GDK_KEY_Right: fold(at, false); return true;
        case GDK_KEY_Left: {
            if (item->hit < 0) fold(at, true);
            else select(at - static_cast<guint>(item->hit) - 1, true);
            return true;
        }
        default: return false;
    }
}

// ── Searching ──────────────────────────────────────────────────────────────

void SearchPane::open(bool replace, const std::string& selected) {
    set_visible(true);
    if (replace) m_mode.set_active(true);
    if (!selected.empty()) m_what.set_text(selected);
    m_what.grab_focus();
}

void SearchPane::clear() {
    m_thread.request_stop();
    ++m_run;
    m_running = m_stopped = false;
    m_items->remove_all();
    m_files.clear();
    m_folded.clear();
    m_finder.reset();
    m_given = false;
    m_hits = 0;
    m_tally = {};
    m_said.clear();
    note();
}

void SearchPane::start() {
    clear();
    core::Query q;
    q.what = m_what.get_text();
    m_switches.read(q);
    std::string why;
    m_finder = core::Finder::make(q, why);
    if (!m_finder || !on_start) { m_said = why; note(); return; }

    const Place place = on_start();
    core::SearchJob job{place.root, place.show_all, m_only.get_text(), m_finder, place.unsaved};
    m_running = true;
    const int run = m_run;
    m_thread = std::jthread([this, run, job = std::move(job)](std::stop_token enough) {   // the last one stops first
        const auto tell = [&](std::vector<core::FileHits>&& more, const core::SearchTally* tally, bool end) {
            {
                const std::lock_guard hold(m_lock);
                if (m_found_run != run) { m_found.clear(); m_found_tally = {}; m_found_run = run; }
                std::move(more.begin(), more.end(), std::back_inserter(m_found));
                if (tally) m_found_tally = *tally;
                m_found_end = end;
                if (m_told) return;
                m_told = true;
            }
            m_news.emit();
        };
        // What has come in goes over ten times a second, not once a file.
        std::vector<core::FileHits> batch;
        auto last = std::chrono::steady_clock::now();
        const auto tally = core::search_folder(job, [&](core::FileHits&& f) { batch.push_back(std::move(f)); },
            [&](const core::SearchTally& t) {
                const auto now = std::chrono::steady_clock::now();
                if (now - last < std::chrono::milliseconds(100)) return;
                last = now;
                tell(std::exchange(batch, {}), &t, false);
            }, [&] { return enough.stop_requested(); });
        tell(std::move(batch), &tally, true);
    });
    note();
}

void SearchPane::show(const std::string& what, std::vector<core::FileHits> files, const std::string& note) {
    clear();
    m_given = true;
    m_what.set_text(what);   // Enter looks for the word itself
    m_mode.set_active(false);
    std::vector<Glib::RefPtr<Item>> rows;
    for (auto& f : files) {
        auto file = std::make_shared<core::FileHits>(std::move(f));
        m_hits += file->hits.size();
        add_rows(file, rows);
        m_files.push_back(std::move(file));
    }
    if (!rows.empty()) m_items->splice(0, 0, rows);
    say(note);
}

void SearchPane::say(const std::string& what) {
    m_said = what;
    note();
}

void SearchPane::halt() {
    m_thread.request_stop();   // what it has found by now still arrives
    m_stopped = true;
}

void SearchPane::arrived() {
    std::vector<core::FileHits> more;
    bool end = false;
    {
        const std::lock_guard hold(m_lock);
        m_told = false;
        if (m_found_run != m_run) { m_found.clear(); return; }
        more = std::exchange(m_found, {});
        m_tally = m_found_tally;
        end = m_found_end;
    }
    if (!m_running) return;
    std::vector<Glib::RefPtr<Item>> rows;
    for (auto& f : more) {
        auto file = std::make_shared<core::FileHits>(std::move(f));
        m_hits += file->hits.size();
        add_rows(file, rows);
        m_files.push_back(std::move(file));
    }
    if (!rows.empty()) m_items->splice(m_items->get_n_items(), 0, rows);
    if (end) m_running = false;
    note();
}

void SearchPane::note() {
    m_go.set_label(m_running ? "Stop" : "Find");
    std::string text = m_said;
    bool wrong = false;
    std::size_t on = 0, files = 0;
    for (const auto& f : m_files) {
        const auto n = static_cast<std::size_t>(std::count_if(f->hits.begin(), f->hits.end(), [](const auto& h) { return h.on; }));
        on += n;
        files += n > 0;
    }
    if (text.empty() && m_finder) {
        text = m_hits == 0 ? (m_running ? "" : "Not found") : counted(m_hits, "match", "matches") + " in " + counted(m_files.size(), "file", "files");
        if (m_running) text += (text.empty() ? "" : "   ·   ") + std::string("Searching… ") + counted(m_tally.files, "file", "files") + " read";
        else {
            if (m_stopped) text += "   ·   Stopped, so there may be more";
            if (m_tally.too_many_hits) text += "   ·   There are more, and they are not listed";
            if (m_tally.too_many_files) text += "   ·   This folder is very big: only its first " + std::to_string(core::kMaxFiles) + " files were searched";
            if (m_tally.skipped) text += "   ·   " + counted(m_tally.skipped, "file", "files") + " skipped: not text, too big or not readable";
        }
        if (!m_tally.why.empty()) text += "   ·   " + m_tally.why;
    }
    std::string trouble;
    if (replacing() && m_finder && m_hits > 0) trouble = m_finder->replacement_trouble(m_with.get_text());
    if (!trouble.empty()) { text = trouble; wrong = true; }
    if (!m_finder && !m_said.empty() && m_files.empty()) wrong = m_said.starts_with("Not a regular");
    m_note.set_text(text);
    m_note.set_tooltip_text(text);
    m_note.set_visible(!text.empty());
    if (wrong) m_note.add_css_class("trouble");
    else m_note.remove_css_class("trouble");
    m_do.set_label(on == 0 ? "Replace" : "Replace " + std::to_string(on) + " in " + counted(files, "File", "Files"));
    m_do.set_sensitive(m_finder && on > 0 && !m_running && trouble.empty());
}

void SearchPane::go_replace() {
    if (!m_finder || m_running || !on_replace) return;
    std::vector<core::FileHits> files;
    for (const auto& f : m_files) files.push_back(*f);
    const auto finder = m_finder;   // clear() lets go of it
    on_replace(finder->query().what, m_with.get_text(), files, *finder);
}

void SearchPane::replaced(const std::string& summary) {
    clear();
    m_said = summary;
    note();
}

}  // namespace naomi

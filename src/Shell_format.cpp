#include "Shell.hpp"
#include "Log.hpp"

#include <gdkmm/clipboard.h>
#include <glibmm/fileutils.h>

#include <filesystem>
#include <utility>

// Shell_format.cpp -- FORMATTING. One key, or on save. Which tool, what to ask
// it and whether to believe it is core/Formatters; here its answer goes into
// the text, and what went wrong is said.

namespace naomi {

namespace {
std::string first_line(const std::string& s) { return s.substr(0, s.find('\n')); }
}  // namespace

void Shell::on_format() {  // format: Ctrl+Shift+I
    if (!m_tab || m_tab->format_run.running()) return;
    const TabPtr tab = m_tab;
    const std::string path = tab->doc.path, language = tab->pane.language();
    const auto* f = core::formatter_for(tab->pane.language_id(), path);
    if (!f) { say("Left alone: spaces mean something in this kind of file"); return; }

    start_format(tab, *f, path, std::chrono::seconds(30), [this, tab, f, language](const core::Formatted& r, bool stale) {
        using End = core::Formatted::End;
        const bool ours = f->tool.empty();
        if (r.end == End::Missing) { show_missing(*f); return; }
        if (r.end == End::Failed) {
            m_said.clear();   // "Formatting..."
            update_status();
            show_error(f->tool + " could not format “" + core::doc_display_name(tab->doc) + "”", r.why + "\n\nThe text is as it was.");
        } else if (stale) say("Not formatted: the text changed meanwhile. Press again");
        else if (ours) say((r.end == End::Changed ? "Spaces at line ends tidied" : "Nothing to tidy") + std::string(". Naomi knows no formatter for ") + language);
        else say(r.end == End::Changed ? "Formatted with " + f->tool : "Already as " + f->tool + " would have it");
    });
}

void Shell::start_format(const TabPtr& tab, const core::Formatter& f, const std::string& path, std::chrono::milliseconds most,
                         std::function<void(const core::Formatted&, bool)> then) {  // format
    core::FormatJob job{&f, path, language_as(*tab, path), tab->pane.text(), tab->format.eol == core::Eol::Mixed, most};
    if (!f.tool.empty()) say("Formatting with " + f.tool + "…");
    tab->format_run.start(job, [tab, f = &f, then, was = job.text](const core::Formatted& r) {
        const bool stale = r.end == core::Formatted::End::Changed && tab->pane.text() != was;
        if (auto lg = log::get(log::Area::Io))
            lg->info("format '{}' ({}): {} edits{}{}", tab->doc.path, f->id, r.edits.size(), stale ? ", too late" : "", r.why.empty() ? "" : ": " + r.why);
        if (!stale) tab->pane.reshape(r.edits);
        then(r, stale);
    });
}

// Formats first if this kind of file is to be. Whatever comes of that, it saves.
void Shell::save_to(const TabPtr& tab, const std::string& path, Then then) {  // format
    const bool same = path == tab->doc.path;
    const auto* f = core::formatter_for(language_as(*tab, path), path);
    const auto other = same ? nullptr : tab_of(path);   // write_to will refuse
    if (tab->doc.path.empty()) tab->format = core::new_file_format(core::editor_rules(path));   // it never had one of its own
    if (!f || (other && other != tab) || !core::formats_on_save(*f, m_settings.get(core::on_save_key(*f)), path)) {
        tab->format_run.stop();
        if (!other || other == tab) tidy_for(tab, path);
        write_to(tab, path, then, false);
        return;
    }
    // Not long: somebody is waiting for their file to be safe.
    start_format(tab, *f, path, std::chrono::seconds(8), [this, tab, path, same, then, f](const core::Formatted& r, bool stale) {
        using End = core::Formatted::End;
        std::string said = "Saved";
        if (r.end == End::Missing) said += ", not formatted: " + f->tool + " is not installed";
        else if (r.end == End::Failed) said += ", not formatted: " + first_line(r.why);
        else if (stale) said += ", not formatted: the text changed meanwhile";
        else if (r.end == End::Changed) said += " and formatted";
        const std::string to = same ? tab->doc.path : path;
        tidy_for(tab, to);
        write_to(tab, to, then, false, said);   // it may have been renamed meanwhile
    });
}

void Shell::show_missing(const core::Formatter& f) {  // format: what it is, and the line that installs it
    m_said.clear();
    update_status();
    std::string os;
    try { os = Glib::file_get_contents("/etc/os-release"); } catch (const Glib::Error&) {}
    const std::string line = core::install_line(f, os);
    const std::string what = "Naomi formats " + f.title + " with it, and never installs anything itself.";
    offer_line(f.tool + " is not installed", what, line);
}

void Shell::offer_line(const std::string& heading, const std::string& what, const std::string& line, const std::string& lead) {  // format
    if (line.empty()) {
        show_error(heading, what + " Your system's package manager should have it.");
        return;
    }
    ask(heading, what + " " + lead + "\n\n" + line, {"Close", "Copy the Line"}, [this, line](int answer) {
        if (answer != 1) return;
        get_clipboard()->set_text(line);
        say(line.starts_with("sudo ") ? "Copied. Paste it in a terminal" : "Copied");
    });
}

void Shell::on_format_on_save(const core::Formatter& f, bool on) {  // format: its switch in the menu, or in the settings
    core::choices::format_on_save(m_choices, m_desk, f, on);
    if (on && !f.tool.empty() && core::find_program(f.tool).empty()) show_missing(f);
}

void Shell::paint_format() {  // format: the switches
    for (const auto& [f, action] : m_act_format) action->change_state(core::on_save_switch(*f, m_settings.get(core::on_save_key(*f))));
}

}  // namespace naomi

#include "LanguageHelp.hpp"
#include "Log.hpp"
#include "core/Proc.hpp"

#include <glibmm/main.h>

#include <algorithm>
#include <utility>

namespace naomi {

namespace {
constexpr std::size_t kTooMuch = 4u * 1024 * 1024;
}

LanguageHelp::LanguageHelp() {
    m_news.connect([this] { arrived(); });
}

LanguageHelp::~LanguageHelp() {
    m_soon.disconnect();
    for (auto& [id, r] : m_running) r.again.disconnect();
    m_running.clear();   // before the dispatcher their threads use
}

const LanguageHelp::Report* LanguageHelp::of(const std::string& path) const {
    const auto it = m_docs.find(path);
    return it == m_docs.end() ? nullptr : &it->second.report;
}

void LanguageHelp::follow(const std::vector<File>& files, const std::string& folder) {
    m_folder = folder;
    std::map<std::string, const File*> wanted;
    for (const auto& f : files) if (!f.path.empty() && core::server_for(f.language)) wanted[f.path] = &f;

    for (auto it = m_docs.begin(); it != m_docs.end();) {
        const auto w = wanted.find(it->first);
        if (w != wanted.end() && w->second->language == it->second.language && w->second->too_much == it->second.left_out) { ++it; continue; }
        auto& r = m_running[it->second.report.server->id];
        if (r.lsp) r.lsp->hide(it->first);
        it = m_docs.erase(it);
    }
    for (const auto& [path, f] : wanted) {
        if (m_docs.contains(path)) continue;
        auto& doc = m_docs[path];
        doc.language = f->language;
        doc.report.server = core::server_for(f->language);
        doc.report.flags = core::flags_file(path);
        doc.left_out = f->too_much;
        if (f->too_much) { doc.report.state = State::TooMuch; tell(path); continue; }
        start(*doc.report.server);
        give(path, doc);
    }
    // Nobody needs it: it goes, and gives its memory back.
    for (auto& [id, r] : m_running) {
        const bool needed = std::any_of(m_docs.begin(), m_docs.end(), [&](const auto& d) { return d.second.report.server->id == id; });
        if (!needed) { r.again.disconnect(); r.lsp.reset(); }
    }
}

void LanguageHelp::start(const core::Server& s) {
    auto& r = m_running[s.id];
    if (r.lsp || r.again.connected() || !r.why.empty()) return;
    const std::string program = core::find_program(s.program);
    if (program.empty()) {
        if (m_missing.insert(s.id).second && on_missing) on_missing(s);
        return;
    }
    core::Command c;
    c.args = {program};
    c.args.insert(c.args.end(), s.args.begin(), s.args.end());
    if (auto lg = log::get(log::Area::Io)) lg->info("{} starts", program);
    r.lsp = std::make_unique<core::Lsp>(std::move(c), m_folder, [this] { m_news.emit(); });
}

void LanguageHelp::give(const std::string& path, Doc& doc) {
    doc.due = false;
    if (doc.left_out) return;
    auto& r = m_running[doc.report.server->id];
    if (!r.lsp) {
        if (r.again.connected()) return;   // when it is back
        doc.report.state = r.why.empty() ? State::Missing : State::Stopped;
        doc.report.why = r.why;
        tell(path);
        return;
    }
    std::string text = text_of ? text_of(path) : "";
    doc.size = text.size();
    if (doc.size > kTooMuch) {
        r.lsp->hide(path);
        doc.report.state = State::TooMuch;
        doc.report.faults.clear();
        tell(path, true);
        return;
    }
    doc.version = ++m_version;
    r.lsp->show(path, doc.language, doc.version, std::move(text),
                doc.report.flags.empty() ? core::guessed_command(*doc.report.server, doc.language, path) : std::vector<std::string>{});
    if (doc.report.state != State::Checked && doc.report.state != State::Unknown) {
        doc.report.state = State::Checking;
        tell(path);
    }
}

void LanguageHelp::changed(const std::string& path) {
    const auto it = m_docs.find(path);
    if (it == m_docs.end()) return;
    it->second.due = true;
    if (m_soon.connected()) return;
    // Copying a big text takes a moment, so a big one goes less often.
    m_soon = Glib::signal_timeout().connect([this] { give_due(); return false; }, 150 + static_cast<unsigned>(it->second.size >> 12));
}

void LanguageHelp::give_due() {
    for (auto& [path, doc] : m_docs) if (doc.due) give(path, doc);
}

void LanguageHelp::look_again() {
    // Installed meanwhile, in a terminal?
    if (std::any_of(m_docs.begin(), m_docs.end(), [](const auto& d) {
            return d.second.report.state == State::Missing && !core::find_program(d.second.report.server->program).empty();
        })) try_again();
    // A build may have made the file that says how these are built, or taken it away.
    // The server remembers what it was told, so it starts afresh.
    std::set<const core::Server*> afresh;
    for (auto& [path, doc] : m_docs) {
        const auto now = core::flags_file(path);
        if (now.empty() != doc.report.flags.empty()) afresh.insert(doc.report.server);
        doc.report.flags = now;
    }
    for (const auto* s : afresh) {
        auto& r = m_running[s->id];
        if (r.lsp) { r.lsp.reset(); start(*s); }
        for (auto& [path, doc] : m_docs) if (doc.report.server == s) give(path, doc);
    }
    for (auto& [id, r] : m_running) if (r.lsp) r.lsp->look_again();
}

void LanguageHelp::try_again() {
    std::set<const core::Server*> all;
    for (auto& [path, doc] : m_docs) all.insert(doc.report.server);
    for (const auto* s : all) {
        auto& r = m_running[s->id];
        if (r.lsp || r.again.connected()) continue;
        r.why.clear();
        r.falls.forget();
        start(*s);
        for (auto& [path, doc] : m_docs) if (doc.report.server == s) give(path, doc);
    }
}

void LanguageHelp::tell(const std::string& path, bool faults) {
    if (on_news) on_news(path, faults);
}

void LanguageHelp::arrived() {
    for (auto& [id, r] : m_running) {
        if (!r.lsp) continue;
        for (auto& f : r.lsp->found()) {
            const auto it = m_docs.find(f.path);
            if (it == m_docs.end() || it->second.version != f.version) continue;
            auto& doc = it->second;
            if (std::exchange(r.fell, false) && on_say) on_say(doc.report.server->program + " stopped, so it was started again");
            const bool stale = doc.due;      // typed in since: the next ones will fit
            const bool unknown = doc.report.flags.empty() && core::guess_failed(f.faults);
            const State was = std::exchange(doc.report.state, unknown ? State::Unknown : State::Checked);
            if (stale && was == doc.report.state) continue;
            doc.report.faults = unknown ? std::vector<core::Fault>{} : std::move(f.faults);
            tell(f.path, !stale);
        }
    }
    std::vector<std::pair<const core::Server*, core::Lsp::Ended>> gone;
    for (auto& [id, r] : m_running)
        if (const auto e = r.lsp ? r.lsp->ended() : std::nullopt)
            for (const auto& s : core::servers()) if (s.id == id) gone.emplace_back(&s, *e);
    for (const auto& [s, e] : gone) fell(*s, e);
}

void LanguageHelp::fell(const core::Server& s, const core::Lsp::Ended& e) {
    auto& r = m_running[s.id];
    r.lsp.reset();
    if (auto lg = log::get(log::Area::Io)) lg->warn("{}", e.why);
    const auto wait = e.how == core::Talk::End::NotStarted ? std::nullopt : r.falls.fell(std::chrono::steady_clock::now());
    if (!wait) {
        r.fell = false;
        r.why = e.why;
        for (auto& [path, doc] : m_docs) {
            if (doc.report.server != &s) continue;
            doc.report.faults.clear();
            give(path, doc);
        }
        if (on_say) on_say(s.program + " keeps stopping, so errors aren't marked. A click on “Not checked” tries again");
        return;
    }
    r.fell = true;
    r.again = Glib::signal_timeout().connect([this, &s] {
        m_running[s.id].again.disconnect();   // or start() thinks it is still to come
        start(s);
        for (auto& [path, doc] : m_docs) if (doc.report.server == &s) give(path, doc);
        return false;
    }, static_cast<unsigned>(wait->count()));
}

}  // namespace naomi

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
    m_whole_tick.disconnect();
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
        if (doc.report.server->flags) doc.report.flags = core::flags_file(path);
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
    // Another folder was opened: clangd goes by the file, the others by where they began.
    for (const auto& s : core::servers())
        if (const auto r = m_running.find(s.id); !s.flags && r != m_running.end() && r->second.lsp && r->second.folder != m_folder) restart(s);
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
    r.began = std::filesystem::file_time_type::clock::now();
    r.lsp = std::make_unique<core::Lsp>(std::move(c), m_folder, [this] { m_news.emit(); });
    r.program = program;
    r.folder = m_folder;
    r.looked.reset();
    look(s);
}

// Is what it needs there, and what has been written since?
void LanguageHelp::look(const core::Server& s) {
    auto& r = m_running[s.id];
    if (!r.lsp || (s.needs.program.empty() && !s.told)) return;
    r.look = r.looking.running();
    if (r.look) return;
    r.looking.start([s, program = r.program, folder = s.told ? m_folder : ""](const auto& stop) {
        return Looked{core::has_needs(s, program, stop), core::files_written(folder, s.files, stop)};
    }, [this, &s](Looked now) { has_looked(s, std::move(now)); });
}

void LanguageHelp::has_looked(const core::Server& s, Looked now) {
    auto& r = m_running[s.id];
    if (std::exchange(r.look, false)) { look(s); return; }   // it was about a moment ago, or another folder
    if (!r.lsp) return;
    const auto was = std::exchange(r.looked, std::move(now));
    if (was && was->able != r.looked->able) { restart(s); return; }   // it looks only once itself
    if (was && s.told)
        if (auto news = core::changes(was->files, r.looked->files); !news.empty()) r.lsp->written(std::move(news));
    if (r.looked->able || was) return;
    for (auto& [path, doc] : m_docs) {
        if (doc.report.server != &s || doc.report.state != State::Checked) continue;
        doc.report.state = State::Unable;
        doc.report.faults.clear();
        tell(path, true);
    }
    if (m_unable.insert(s.id).second && on_unable) on_unable(s);
}

void LanguageHelp::restart(const core::Server& s) {
    auto& r = m_running[s.id];
    if (r.lsp) {
        r.lsp.reset();
        unanswered(s);
        start(s);
    }
    for (auto& [path, doc] : m_docs) if (doc.report.server == &s) give(path, doc);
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
    core::hide_from_git(core::index_folder(doc.report.flags));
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
    if (doc.report.state != State::Checked && doc.report.state != State::Unknown && doc.report.state != State::Unable) {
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
        if (!doc.report.server->flags) continue;
        const auto now = core::flags_file(path);
        if (now.empty() != doc.report.flags.empty()) afresh.insert(doc.report.server);
        doc.report.flags = now;
    }
    for (const auto* s : afresh) restart(*s);
    for (const auto& s : core::servers()) {
        const auto r = m_running.find(s.id);
        if (r == m_running.end() || !r->second.lsp) continue;
        r->second.lsp->look_again();
        look(s);
    }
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
    std::vector<core::Lsp::Answer> answers;
    for (auto& [id, r] : m_running) {
        if (!r.lsp) continue;
        for (auto& f : r.lsp->found()) {
            const auto it = m_docs.find(f.path);
            if (it == m_docs.end() || it->second.version != f.version) continue;
            auto& doc = it->second;
            if (std::exchange(r.fell, false) && on_say) on_say(doc.report.server->program + " stopped, so it was started again");
            const bool stale = doc.due;      // typed in since: the next ones will fit
            const bool unknown = doc.report.server->flags && doc.report.flags.empty() && core::guess_failed(f.faults);
            const bool unable = r.looked && !r.looked->able;
            const State was = std::exchange(doc.report.state, unknown ? State::Unknown : unable ? State::Unable : State::Checked);
            if (stale && was == doc.report.state) continue;
            doc.report.faults = unknown || unable ? std::vector<core::Fault>{} : std::move(f.faults);
            tell(f.path, !stale);
        }
        for (auto& a : r.lsp->answers()) answers.push_back(std::move(a));
    }
    std::vector<std::pair<const core::Server*, core::Lsp::Ended>> gone;
    for (auto& [id, r] : m_running)
        if (const auto e = r.lsp ? r.lsp->ended() : std::nullopt)
            for (const auto& s : core::servers()) if (s.id == id) gone.emplace_back(&s, *e);
    for (const auto& [s, e] : gone) fell(*s, e);
    // Last: what is done with an answer may open a tab, and come back here.
    for (auto& a : answers) hand_over(std::move(a));
    look_whole();
}

void LanguageHelp::fell(const core::Server& s, const core::Lsp::Ended& e) {
    auto& r = m_running[s.id];
    r.lsp.reset();
    if (auto lg = log::get(log::Area::Io)) lg->warn("{}", e.why);
    unanswered(s);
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

// ── Questions ──────────────────────────────────────────────────────────────

bool LanguageHelp::ask(core::Lsp::Question q) {
    const auto it = m_docs.find(q.path);
    if (it == m_docs.end()) return false;
    if (it->second.due) give(it->first, it->second);   // not the text of a moment ago
    auto& r = m_running[it->second.report.server->id];
    if (!r.lsp || it->second.version == 0 || it->second.report.state == State::TooMuch) return false;
    const auto wish = q.wish;
    const auto path = q.path;
    m_asked[wish] = {r.lsp->ask(std::move(q)), path};
    return true;
}

void LanguageHelp::hand_over(core::Lsp::Answer a) {
    const auto it = m_asked.find(a.wish);
    if (it == m_asked.end() || it->second.first != a.id) return;
    m_asked.erase(it);
    const auto doc = m_docs.find(a.path);
    // Names are offered while the text goes on changing: the pane knows if they still fit.
    if (doc == m_docs.end() || (a.wish != core::Lsp::Wish::Offers && (doc->second.due || doc->second.version != a.version))) {
        a.ok = false;
        a.files.clear();
        a.words = "The text has changed since";
    }
    if (on_answer) on_answer(a);
}

void LanguageHelp::unanswered(const core::Server& s) {
    for (const auto& [wish, asked] : std::exchange(m_asked, {})) {
        const auto doc = m_docs.find(asked.second);
        if (doc != m_docs.end() && doc->second.report.server != &s) { m_asked[wish] = asked; continue; }
        core::Lsp::Answer a;
        a.id = asked.first;
        a.wish = wish;
        a.path = asked.second;
        a.words = s.program + " stopped before it could answer";
        if (on_answer) on_answer(a);
    }
}

void LanguageHelp::whole(Whole w) {
    m_whole = std::move(w);
    m_whole_tick.disconnect();
    m_whole_looked = false;
    m_whole_ticks = 0;
    const auto it = m_docs.find(m_whole.path);
    if (!m_whole.ready || it == m_docs.end()) { look_whole(); return; }
    m_whole_tick = Glib::signal_timeout().connect([this] { ++m_whole_ticks; look_whole(); return static_cast<bool>(m_whole.ready); }, 500);
    const auto* server = it->second.report.server;
    const auto root = server->flags ? core::project_root(core::index_folder(it->second.report.flags).empty() ? "" : it->second.report.flags) : m_folder;
    if (root.empty() || !server->remembers) { m_whole_looked = true; look_whole(); return; }
    std::set<std::string> known;
    for (const auto& [path, doc] : m_docs) if (doc.version > 0) known.insert(path);
    m_written.start([root, files = server->files, when = m_running[server->id].began, known](const auto& stop) {
        return core::written_since(root, files, when, known, stop);
    }, [this, server, path = m_whole.path](bool written) {
        if (!m_whole.ready) return;
        if (m_whole.path != path) { whole(std::exchange(m_whole, {})); return; }   // it was busy with another's
        if (written) {
            m_whole_ticks = 0;
            if (auto lg = log::get(log::Area::Io)) lg->info("{} starts afresh: files it has read were written to", server->program);
            restart(*server);
        }
        m_whole_looked = true;
        look_whole();
    });
}

bool LanguageHelp::read_whole() const {
    const auto it = m_docs.find(m_whole.path);
    if (it == m_docs.end()) return true;                 // asking will say why not
    const auto r = m_running.find(it->second.report.server->id);
    if (r == m_running.end() || (!r->second.lsp && !r->second.again.connected())) return true;
    if (!m_whole_looked || !r->second.lsp) return false;
    if (core::index_folder(it->second.report.flags).empty()) return true;   // it won't read any more than it has
    const auto index = r->second.lsp->index();
    // One that has looked at the file and still not begun is not going to.
    return index.done || (!index.begun && it->second.report.state != State::Checking && m_whole_ticks >= 6);
}

void LanguageHelp::look_whole() {
    if (!m_whole.ready) { m_whole_tick.disconnect(); return; }
    if (read_whole()) {
        m_whole_tick.disconnect();
        const auto ready = std::exchange(m_whole, {}).ready;
        ready();
        return;
    }
    if (m_whole_ticks == 0 || !m_whole.waiting) return;
    const auto it = m_docs.find(m_whole.path);
    const auto& lsp = m_running[it->second.report.server->id].lsp;
    m_whole.waiting(lsp ? lsp->index().percent : 0);
}

}  // namespace naomi

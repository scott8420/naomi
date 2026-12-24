#include "core/Lsp.hpp"

#include "core/Rpc.hpp"
#include "json.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <utility>

#include <unistd.h>

using nlohmann::json;

namespace naomi::core {

namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t kMostFaults = 500;     // of one file: more than anybody reads

std::string dumped(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }

// Whatever is not there, or is something else than it should be, is `otherwise`.
std::string words(const json& j, const char* key) {
    const auto it = j.is_object() ? j.find(key) : j.end();
    return j.is_object() && it != j.end() && it->is_string() ? it->get<std::string>() : "";
}
long long number(const json& j, const char* key, long long otherwise) {
    const auto it = j.is_object() ? j.find(key) : j.end();
    return j.is_object() && it != j.end() && it->is_number_integer() ? it->get<long long>() : otherwise;
}
const json& part(const json& j, const char* key) {
    static const json nothing;
    if (!j.is_object()) return nothing;
    const auto it = j.find(key);
    return it == j.end() ? nothing : *it;
}

bool starts_char(char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }

// Places in a text, from what a server says to characters from its start.
class Ruler {
public:
    Ruler(const std::string& text, Units units) : m_text(text), m_units(units) {
        m_lines.push_back({0, 0});
        int chars = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (starts_char(text[i])) ++chars;
            if (text[i] == '\n') m_lines.push_back({i + 1, chars});
        }
        m_chars = chars;
    }
    int chars() const { return m_chars; }
    struct Spot { int at = 0, line = 0; };
    Spot spot(const json& position) const {
        const auto line = number(position, "line", 0), across = number(position, "character", 0);
        if (line < 0) return {0, 0};
        if (line >= static_cast<long long>(m_lines.size())) return {m_chars, static_cast<int>(m_lines.size()) - 1};
        const auto [byte, chars] = m_lines[static_cast<std::size_t>(line)];
        int at = chars;
        long long gone = 0;
        for (std::size_t i = byte; i < m_text.size() && m_text[i] != '\n' && gone < across; ++at) {
            const std::size_t start = i;
            do ++i; while (i < m_text.size() && !starts_char(m_text[i]));
            gone += m_units == Units::Utf32 ? 1 : m_units == Units::Utf8 ? static_cast<long long>(i - start) : i - start == 4 ? 2 : 1;
        }
        return {at, static_cast<int>(line)};
    }
    int begin(int line) const { return m_lines[static_cast<std::size_t>(line)].second; }
    int end(int line) const {   // before its line end
        return static_cast<std::size_t>(line) + 1 < m_lines.size() ? m_lines[static_cast<std::size_t>(line) + 1].second - 1 : m_chars;
    }

private:
    const std::string& m_text;
    Units              m_units;
    std::vector<std::pair<std::size_t, int>> m_lines;   // where each starts: its byte, its character
    int                m_chars = 0;
};

std::vector<Fault> read_faults(const json& all, const std::string& text, Units units) {
    std::vector<Fault> out;
    if (!all.is_array()) return out;
    const Ruler ruler(text, units);
    for (const auto& d : all) {
        Fault f;
        f.message = words(d, "message");
        while (!f.message.empty() && (f.message.back() == '\n' || f.message.back() == ' ')) f.message.pop_back();
        if (f.message.empty()) continue;
        const auto& code = part(d, "code");
        f.code = code.is_string() ? code.get<std::string>() : code.is_number_integer() ? std::to_string(code.get<long long>()) : "";
        const auto severity = number(d, "severity", 1);
        f.severity = severity <= 1 ? Severity::Error : severity == 2 ? Severity::Warning : Severity::Note;
        // "This header isn't used directly" is an opinion, and no compiler's.
        if (f.code == "unused-includes" || f.code == "missing-includes") f.severity = Severity::Note;
        const auto from = ruler.spot(part(part(d, "range"), "start"));
        f.from = from.at;
        f.to = std::max(f.from, ruler.spot(part(part(d, "range"), "end")).at);
        f.line = from.line + 1;
        if (f.from == f.to) {   // something is missing here: the character it is missing after, or before
            if (f.to < ruler.end(from.line)) ++f.to;
            else if (f.from > ruler.begin(from.line)) --f.from;
            else if (f.to < ruler.chars()) ++f.to;
            else if (f.from > 0) --f.from;
            else continue;      // of an empty text
        }
        out.push_back(std::move(f));
    }
    std::stable_sort(out.begin(), out.end(), [](const Fault& a, const Fault& b) { return a.from < b.from; });
    if (out.size() > kMostFaults) {   // the errors first
        std::stable_sort(out.begin(), out.end(), [](const Fault& a, const Fault& b) { return a.severity < b.severity; });
        out.resize(kMostFaults);
        std::stable_sort(out.begin(), out.end(), [](const Fault& a, const Fault& b) { return a.from < b.from; });
    }
    return out;
}
}  // namespace

// ── The pure parts ─────────────────────────────────────────────────────────

std::string file_uri(const std::string& path) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out = "file://";
    for (const char c : path) {
        const auto u = static_cast<unsigned char>(c);
        if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || std::string_view("/-._~").contains(c)) out += c;
        else { out += '%'; out += hex[u >> 4]; out += hex[u & 15]; }
    }
    return out;
}

std::string path_in(const std::string& uri) {
    constexpr std::string_view scheme = "file://";
    if (!uri.starts_with(scheme)) return {};
    const auto slash = uri.find('/', scheme.size());   // a host may come first: ours is none, or localhost
    if (slash == std::string::npos) return {};
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string out;
    for (std::size_t i = slash; i < uri.size(); ++i) {
        const int a = uri[i] == '%' && i + 2 < uri.size() ? digit(uri[i + 1]) : -1, b = a >= 0 ? digit(uri[i + 2]) : -1;
        if (b >= 0) { out += static_cast<char>(a * 16 + b); i += 2; }
        else out += uri[i];
    }
    return out;
}

std::string lsp_language(const std::string& language, const std::string& path) {
    if (language == "chdr") return path.ends_with(".h") ? "cpp" : "c";   // a .h may be either; clangd goes by its flags
    if (language == "cpphdr") return "cpp";
    if (language == "objc") return "objective-c";
    if (language == "sh") return "shellscript";
    if (language == "python3") return "python";
    return language;
}

std::vector<Fault> faults_in(const std::string& diagnostics, const std::string& text, Units units) {
    return read_faults(json::parse(diagnostics, nullptr, false), text, units);
}

// ── The conversation ───────────────────────────────────────────────────────

struct Lsp::Inside {
    struct Doc {
        std::string language;
        std::vector<std::string> command;
        int  version = 0;                                // the latest there is,
        std::shared_ptr<const std::string> due;          // and its text, until it has gone over
        int  sent_version = 0;
        std::shared_ptr<const std::string> sent;         // null: the server doesn't have it
    };

    std::string               folder;
    std::function<void()>     news;
    std::chrono::milliseconds patience;

    std::mutex                lock;                      // guards from here
    std::map<std::string, Doc> docs;
    std::set<std::string>     closing;                   // the server has them, and shouldn't
    bool                      again = false;
    std::map<std::string, Found> results;
    std::optional<Ended>      end;                       // to here

    // The thread's own
    Frames                    frames;
    bool                      begun = false, ready = false;
    Units                     units = Units::Utf16;      // what LSP says if nobody asks
    long long                 next_id = 1;
    std::map<long long, Clock::time_point> owed;         // answers, and since when
    std::string               replies;                   // to what it asked us

    std::unique_ptr<Talk>     talk;                      // last: gone first

    void say(std::string& out, const char* method, json params) {
        out += frame(dumped({{"jsonrpc", "2.0"}, {"method", method}, {"params", std::move(params)}}));
    }
    void ask(std::string& out, const char* method, json params) {
        owed[next_id] = Clock::now();
        out += frame(dumped({{"jsonrpc", "2.0"}, {"id", next_id++}, {"method", method}, {"params", std::move(params)}}));
    }
    std::string more();
    bool heard(std::string_view bytes);
    void read(const json& message);
    void published(const json& params);
};

std::string Lsp::Inside::more() {
    std::string out = std::exchange(replies, {});
    if (!begun) {
        begun = true;
        const json root = folder.empty() ? json() : json(file_uri(folder));
        const json units_known = {"utf-8", "utf-32", "utf-16"};
        ask(out, "initialize", {
            {"processId", ::getpid()},
            {"clientInfo", {{"name", "Naomi"}}},
            {"rootUri", root},
            {"workspaceFolders", folder.empty() ? json() : json::array({{{"uri", root}, {"name", folder.substr(folder.rfind('/') + 1)}}})},
            {"capabilities", {
                {"general", {{"positionEncodings", units_known}}},
                {"offsetEncoding", units_known},                          // clangd's name for it, from before LSP had one
                {"workspace", {{"configuration", true}, {"workspaceFolders", true}}},
                {"textDocument", {
                    {"synchronization", {{"didSave", true}}},
                    {"publishDiagnostics", {{"versionSupport", true}}},
                }},
            }},
        });
    }
    if (!ready) return out;

    struct Going { std::string path; Doc doc; bool fresh; };
    std::vector<Going> going;
    std::set<std::string> shut, look;
    {
        const std::lock_guard hold(lock);
        shut.swap(closing);
        if (std::exchange(again, false)) for (const auto& [path, d] : docs) if (d.sent && !d.due) look.insert(path);
        for (auto& [path, d] : docs) {
            if (!d.due) continue;
            going.push_back({path, d, d.sent == nullptr});
            d.sent = std::exchange(d.due, nullptr);
            d.sent_version = d.version;
        }
    }
    for (const auto& path : shut) say(out, "textDocument/didClose", {{"textDocument", {{"uri", file_uri(path)}}}});
    for (const auto& g : going) {
        const std::string uri = file_uri(g.path);
        if (g.fresh && !g.doc.command.empty())
            say(out, "workspace/didChangeConfiguration", {{"settings", {{"compilationDatabaseChanges",
                {{g.path, {{"workingDirectory", g.path.substr(0, g.path.rfind('/'))}, {"compilationCommand", g.doc.command}}}}}}}});
        if (g.fresh)
            say(out, "textDocument/didOpen", {{"textDocument", {{"uri", uri}, {"languageId", lsp_language(g.doc.language, g.path)},
                                                                {"version", g.doc.version}, {"text", *g.doc.due}}}});
        else
            say(out, "textDocument/didChange", {{"textDocument", {{"uri", uri}, {"version", g.doc.version}}},
                                                {"contentChanges", json::array({{{"text", *g.doc.due}}})}});
    }
    // As if it had been saved: a server then sees whether what it includes has changed.
    for (const auto& path : look) say(out, "textDocument/didSave", {{"textDocument", {{"uri", file_uri(path)}}}});
    // Is it still there? LSP has every server refuse a "$/" it doesn't know, at once,
    // however busy it is with the texts.
    if (!out.empty() && owed.empty()) ask(out, "$/naomi/there", json::object());
    return out;
}

bool Lsp::Inside::heard(std::string_view bytes) {
    frames.feed(bytes);
    while (const auto body = frames.next()) {
        const auto message = json::parse(*body, nullptr, false);
        if (message.is_object()) read(message);   // anything else is skipped: the next one may be fine
    }
    return !frames.broken();
}

void Lsp::Inside::read(const json& message) {
    const std::string method = words(message, "method");
    const bool has_id = message.contains("id") && !message["id"].is_null();
    if (method.empty()) {   // an answer
        if (!has_id || !message["id"].is_number_integer()) return;
        const auto id = message["id"].get<long long>();
        if (owed.erase(id) == 0 || id != 1) return;
        const auto& can = part(part(message, "result"), "capabilities");
        std::string counts = words(can, "positionEncoding");
        if (counts.empty()) counts = words(part(message, "result"), "offsetEncoding");
        units = counts == "utf-8" ? Units::Utf8 : counts == "utf-32" ? Units::Utf32 : Units::Utf16;
        say(replies, "initialized", json::object());
        ready = true;
    } else if (has_id) {    // it asks us something: it may wait for the answer
        json r = {{"jsonrpc", "2.0"}, {"id", message["id"]}};
        if (method == "workspace/configuration") {
            const auto& items = part(part(message, "params"), "items");
            r["result"] = json::array();
            for (std::size_t i = 0; items.is_array() && i < items.size(); ++i) r["result"].push_back(nullptr);
        } else if (method == "client/registerCapability" || method == "client/unregisterCapability" || method == "window/workDoneProgress/create")
            r["result"] = nullptr;
        else r["error"] = {{"code", -32601}, {"message", "Naomi doesn't do that"}};
        replies += frame(dumped(r));
    } else if (method == "textDocument/publishDiagnostics") published(part(message, "params"));
}

void Lsp::Inside::published(const json& params) {
    const std::string path = path_in(words(params, "uri"));
    std::shared_ptr<const std::string> text;
    int version = 0;
    {
        const std::lock_guard hold(lock);
        const auto it = docs.find(path);
        if (it == docs.end() || !it->second.sent) return;
        // About an older text: another is on its way. One that doesn't say is taken
        // to mean the last it was given.
        version = it->second.sent_version;
        if (number(params, "version", version) != version) return;
        text = it->second.sent;
    }
    Found f{path, version, read_faults(part(params, "diagnostics"), *text, units)};
    {
        const std::lock_guard hold(lock);
        if (!docs.contains(path)) return;
        results[path] = std::move(f);
    }
    news();
}

Lsp::Lsp(Command c, std::string folder, std::function<void()> news, std::chrono::milliseconds patience) : m(std::make_unique<Inside>()) {
    m->folder = std::move(folder);
    m->news = std::move(news);
    m->patience = patience;
    auto* in = m.get();
    Talk::Side side;
    side.heard = [in](std::string_view bytes) { return in->heard(bytes); };
    side.more = [in] { return in->more(); };
    side.patience = [in]() -> std::optional<std::chrono::milliseconds> {
        if (in->owed.empty()) return std::nullopt;
        auto since = Clock::time_point::max();
        for (const auto& [id, t] : in->owed) since = std::min(since, t);
        return std::chrono::duration_cast<std::chrono::milliseconds>(since + in->patience - Clock::now());
    };
    side.ended = [in](Talk::End how, const std::string& why) {
        {
            const std::lock_guard hold(in->lock);
            in->end = Ended{how, why};
        }
        in->news();
    };
    m->talk = std::make_unique<Talk>(std::move(c), std::move(side));
}

Lsp::~Lsp() = default;

void Lsp::show(const std::string& path, const std::string& language, int version, std::string text, std::vector<std::string> command) {
    {
        const std::lock_guard hold(m->lock);
        auto& d = m->docs[path];
        d.language = language;
        d.command = std::move(command);
        d.version = version;
        d.due = std::make_shared<const std::string>(std::move(text));
    }
    m->talk->wake();
}

void Lsp::hide(const std::string& path) {
    {
        const std::lock_guard hold(m->lock);
        const auto it = m->docs.find(path);
        if (it == m->docs.end()) return;
        if (it->second.sent) m->closing.insert(path);
        m->docs.erase(it);
        m->results.erase(path);
    }
    m->talk->wake();
}

void Lsp::look_again() {
    {
        const std::lock_guard hold(m->lock);
        m->again = true;
    }
    m->talk->wake();
}

std::vector<Lsp::Found> Lsp::found() {
    const std::lock_guard hold(m->lock);
    std::vector<Found> out;
    for (auto& [path, f] : m->results) out.push_back(std::move(f));
    m->results.clear();
    return out;
}

std::optional<Lsp::Ended> Lsp::ended() const {
    const std::lock_guard hold(m->lock);
    return m->end;
}

}  // namespace naomi::core

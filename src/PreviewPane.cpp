#include "PreviewPane.hpp"
#include "Log.hpp"
#include "core/About.hpp"
#include "core/Markdown.hpp"

#include <giomm/resource.h>
#include <glibmm/main.h>
#include <webkit/webkit.h>

#include <algorithm>
#include <sstream>
#include <utility>
#include <vector>

namespace naomi {

namespace {

constexpr const char* kWorld = "naomi";   // page.js, apart from the page's own scripts

// What a page may load while the web is off, and what Markdown may with it on.
constexpr const char* kOff =
    "default-src 'none'; img-src file: data:; media-src file: data:; font-src file: data:; "
    "style-src 'unsafe-inline' file:; base-uri file:; form-action 'none'";
constexpr const char* kPictures =
    "default-src 'none'; img-src * file: data:; media-src * file: data:; font-src * file: data:; "
    "style-src 'unsafe-inline' * file:; base-uri file:; form-action 'none'";

std::string resource(const char* name) {
    const auto bytes = Gio::Resource::lookup_data_global(std::string("/io/github/scott8420/Naomi/preview/") + name);
    gsize size = 0;
    const auto* data = static_cast<const char*>(bytes->get_data(size));
    return std::string(data, size);
}

// a, with `part` of b in it.
std::string mixed(const std::string& a, const std::string& b, double part) {
    std::string out = "#";
    for (int i = 1; i < 7; i += 2) {
        const int x = std::stoi(a.substr(static_cast<std::size_t>(i), 2), nullptr, 16);
        const int y = std::stoi(b.substr(static_cast<std::size_t>(i), 2), nullptr, 16);
        char two[3];
        g_snprintf(two, sizeof two, "%02x", static_cast<unsigned>(x + (y - x) * part) & 0xffu);
        out += two;
    }
    return out;
}

}  // namespace

struct PreviewPane::Web {
    WebKitWebView*            view = nullptr;
    WebKitUserContentManager* content = nullptr;
    WebKitNetworkSession*     session = nullptr;
    core::PreviewKind kind = core::PreviewKind::None;   // what the view was made for
    bool web = false;
    bool loading = false;   // a page of ours is on its way in: the only kind that may
    int  count = 0;         // which load this is; page.js signs with it

    // Runs in page.js's world: its functions are naomi.*
    void call(const char* body, GVariant* args = nullptr) const {
        if (!view) return;
        const std::string all = std::string(body) + "; return 0";   // nothing at all is an error to WebKit
        webkit_web_view_call_async_javascript_function(view, all.c_str(), -1, args, kWorld, nullptr, nullptr,
            +[](GObject* v, GAsyncResult* r, gpointer) {
                GError* e = nullptr;
                if (auto* value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(v), r, &e)) g_object_unref(value);
                if (!e) return;
                if (auto lg = log::get(log::Area::Shell)) lg->debug("preview: page.js: {}", e->message);
                g_error_free(e);
            }, nullptr);
    }
};

PreviewPane::PreviewPane(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL),
      m(std::make_unique<Web>()),
      m_bar(std::string(name) + ".bar", Gtk::Orientation::HORIZONTAL, 10),
      m_note(std::string(name) + ".note"),
      m_allow(std::string(name) + ".allow") {
    add_css_class("preview");
    m_bar.add_css_class("preview-bar");
    m_note.set_xalign(0.0f);
    m_note.set_hexpand(true);
    m_note.set_ellipsize(Pango::EllipsizeMode::END);
    m_allow.add_css_class("ghost");
    m_allow.add_css_class("small");
    m_allow.signal_clicked().connect([this] { if (on_web) on_web(!m_web); });
    m_bar.append(m_note);
    m_bar.append(m_allow);
    append(m_bar);
    m_bar.set_visible(false);
    set_visible(false);
}

PreviewPane::~PreviewPane() { drop(); }

// ── The view ───────────────────────────────────────────────────────────────

void PreviewPane::drop() {
    m_soon.disconnect();
    m_watch.disconnect();
    m_moving.disconnect();
    m_there = m_busy = m_again = false;
    if (!m->view) return;
    g_signal_handlers_disconnect_by_data(m->view, this);
    g_signal_handlers_disconnect_by_data(m->content, this);
    g_signal_handlers_disconnect_by_data(m->session, this);
    webkit_web_view_terminate_web_process(m->view);   // one that is stuck would go on by itself
    gtk_box_remove(gobj(), GTK_WIDGET(m->view));
    g_clear_object(&m->content);
    g_clear_object(&m->session);
    m->view = nullptr;
}

void PreviewPane::make() {
    drop();
    m->kind = m_kind;
    m->web = m_web;
    m->loading = false;
    const bool markdown = m_kind == core::PreviewKind::Markdown;

    m->session = webkit_network_session_new_ephemeral();
    if (!m_web) {
        // The third lock: whatever gets past the other two finds nobody at this door.
        auto* nowhere = webkit_network_proxy_settings_new("http://127.0.0.1:1", nullptr);
        webkit_network_session_set_proxy_settings(m->session, WEBKIT_NETWORK_PROXY_MODE_CUSTOM, nowhere);
        webkit_network_proxy_settings_free(nowhere);
    }
    g_signal_connect(m->session, "download-started",
                     G_CALLBACK(+[](WebKitNetworkSession*, WebKitDownload* d, gpointer) { webkit_download_cancel(d); }), this);

    m->content = webkit_user_content_manager_new();
    webkit_user_content_manager_register_script_message_handler(m->content, "naomi", kWorld);
    g_signal_connect(m->content, "script-message-received::naomi",
                     G_CALLBACK(+[](WebKitUserContentManager*, JSCValue* v, gpointer me) {
                         char* s = jsc_value_to_string(v);
                         const std::string words(s ? s : "");
                         g_free(s);
                         static_cast<PreviewPane*>(me)->heard(words);
                     }), this);

    auto* settings = webkit_settings_new();
    // The first lock. Markdown's never opens: GitHub runs none either.
    webkit_settings_set_enable_javascript_markup(settings, m_web && !markdown);
    webkit_settings_set_enable_page_cache(settings, FALSE);
    webkit_settings_set_enable_html5_database(settings, FALSE);

    const char* policy = !m_web ? kOff : markdown ? kPictures : nullptr;   // the second
    m->view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
                                           "network-session", m->session,
                                           "user-content-manager", m->content,
                                           "settings", settings,
                                           "default-content-security-policy", policy, nullptr));
    g_object_unref(settings);
    gtk_widget_set_name(GTK_WIDGET(m->view), "shell.preview.page");
    gtk_widget_set_hexpand(GTK_WIDGET(m->view), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(m->view), TRUE);

    g_signal_connect(m->view, "decide-policy", G_CALLBACK(+[](WebKitWebView*, WebKitPolicyDecision* d, WebKitPolicyDecisionType type, gpointer p) -> gboolean {
        auto* me = static_cast<PreviewPane*>(p);
        const auto here = [me](const char* uri) {
            return core::resolve_link(uri ? uri : "", me->m_path).kind == core::Link::Kind::Here;
        };
        if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
            auto* r = WEBKIT_RESPONSE_POLICY_DECISION(d);
            const bool ok = webkit_response_policy_decision_is_main_frame_main_resource(r)
                                ? me->m->loading && here(webkit_uri_request_get_uri(webkit_response_policy_decision_get_request(r)))
                                : webkit_response_policy_decision_is_mime_type_supported(r);
            if (ok) webkit_policy_decision_use(d); else webkit_policy_decision_ignore(d);
            return TRUE;
        }
        auto* action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(d));
        const char* uri = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
        const auto how = webkit_navigation_action_get_navigation_type(action);
        if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION && how == WEBKIT_NAVIGATION_TYPE_OTHER &&
            ((me->m->loading && here(uri)) || me->m->web)) {   // ours; or, with the web on, a frame inside it
            webkit_policy_decision_use(d);
            return TRUE;
        }
        webkit_policy_decision_ignore(d);
        if ((how == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED || type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) &&
            webkit_navigation_action_is_user_gesture(action) && uri) {
            // From the idle loop: the answer may take this view away.
            Glib::signal_idle().connect_once(sigc::track_obj([me, to = std::string(uri)] { if (me->on_link) me->on_link(to); }, *me));
        }
        return TRUE;
    }), this);
    g_signal_connect(m->view, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent e, gpointer p) {
        auto* me = static_cast<PreviewPane*>(p);
        if (auto lg = log::get(log::Area::Shell)) lg->debug("preview: load {} is at stage {}", me->m->count, static_cast<int>(e));
        if (e == WEBKIT_LOAD_COMMITTED) me->m->loading = false;
    }), this);
    g_signal_connect(m->view, "web-process-terminated", G_CALLBACK(+[](WebKitWebView*, WebKitWebProcessTerminationReason why, gpointer p) {
        auto* me = static_cast<PreviewPane*>(p);
        if (auto lg = log::get(log::Area::Shell)) lg->warn("preview of '{}' ended: reason {}", me->m_path, static_cast<int>(why));
        me->m_there = me->m_busy = false;
        me->m_watch.disconnect();
        me->m_trouble = why == WEBKIT_WEB_PROCESS_TERMINATED_BY_API ? "This page stopped answering. Edit it and it is tried again"
                                                                    : "This page crashed the preview. Edit it and it is tried again";
        me->paint_bar();
        if (me->m_again) Glib::signal_idle().connect_once(sigc::track_obj([me] { me->draw(); }, *me));   // there is newer text: try that
    }), this);
    const auto no = [](gpointer who, const char* signal, GCallback f, gpointer me) { g_signal_connect(who, signal, f, me); };
    no(m->view, "permission-request", G_CALLBACK(+[](WebKitWebView*, WebKitPermissionRequest* r, gpointer) -> gboolean {
        webkit_permission_request_deny(r);
        return TRUE;
    }), this);
    no(m->view, "enter-fullscreen", G_CALLBACK(+[](WebKitWebView*, gpointer) -> gboolean { return TRUE; }), this);
    no(m->view, "show-notification", G_CALLBACK(+[](WebKitWebView*, WebKitNotification*, gpointer) -> gboolean { return TRUE; }), this);
    // Copying is all its menu is for: the rest (Back, Download, Open in New Window) leads away.
    no(m->view, "context-menu", G_CALLBACK(+[](WebKitWebView*, WebKitContextMenu* menu, WebKitHitTestResult*, gpointer) -> gboolean {
        std::vector<WebKitContextMenuItem*> out;
        for (GList* l = webkit_context_menu_get_items(menu); l; l = l->next) {
            auto* item = WEBKIT_CONTEXT_MENU_ITEM(l->data);
            switch (webkit_context_menu_item_get_stock_action(item)) {
                case WEBKIT_CONTEXT_MENU_ACTION_COPY:
                case WEBKIT_CONTEXT_MENU_ACTION_SELECT_ALL:
                case WEBKIT_CONTEXT_MENU_ACTION_COPY_LINK_TO_CLIPBOARD:
                case WEBKIT_CONTEXT_MENU_ACTION_COPY_IMAGE_TO_CLIPBOARD:
                case WEBKIT_CONTEXT_MENU_ACTION_COPY_IMAGE_URL_TO_CLIPBOARD: break;
                default: out.push_back(item);
            }
        }
        for (auto* item : out) webkit_context_menu_remove(menu, item);
        return webkit_context_menu_get_n_items(menu) == 0;
    }), this);

    gtk_box_append(gobj(), GTK_WIDGET(m->view));
}

// ── Showing ────────────────────────────────────────────────────────────────

void PreviewPane::show(core::PreviewKind kind, const std::string& path, bool web) {
    const bool other = path != m_path || kind != m_kind || web != m_web;
    m_kind = kind;
    m_path = path;
    m_web = web;
    set_visible(true);
    if (!m->view || m->kind != kind || m->web != web) make();
    else if (other) {
        m_there = m_busy = m_again = false;
        m_watch.disconnect();
    }
    if (other) { m_trouble.clear(); m_cost = {}; }
    if (other) {
        GdkRGBA ground{1, 1, 1, 1};   // HTML that says nothing is on white, as in a browser
        if (kind != core::PreviewKind::Html) gdk_rgba_parse(&ground, m_ground.c_str());
        webkit_web_view_set_background_color(m->view, &ground);
    }
    m_soon.disconnect();
    draw();
}

void PreviewPane::shut() {
    drop();
    set_visible(false);
    m_path.clear();
    m_anchor.clear();
    m_kind = core::PreviewKind::None;
}

void PreviewPane::text_changed() {
    if (!get_visible()) return;
    using std::chrono::milliseconds;
    if (m_kind == core::PreviewKind::Markdown) {
        // While you type, not after: a wait that is running is left running.
        if (m_soon.connected()) return;
        m_soon = Glib::signal_timeout().connect([this] { draw(); return false; },
                                                static_cast<unsigned>(std::clamp(m_cost * 10, milliseconds(120), milliseconds(2000)).count()));
    } else {   // the whole page is loaded afresh: wait for a pause
        m_soon.disconnect();
        m_soon = Glib::signal_timeout().connect([this] { draw(); return false; }, 400);
    }
}

void PreviewPane::load(const std::string& body, const char* type) {
    webkit_user_content_manager_remove_all_scripts(m->content);
    const std::string script = "const GEN = " + std::to_string(++m->count) + ";\n" + resource("page.js");
    auto* user = webkit_user_script_new_for_world(script.c_str(), WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
                                                  WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END, kWorld, nullptr, nullptr);
    webkit_user_content_manager_add_script(m->content, user);
    webkit_user_script_unref(user);
    auto* bytes = g_bytes_new(body.data(), body.size());
    m->loading = true;
    webkit_web_view_load_bytes(m->view, bytes, type, "UTF-8", core::file_uri(m_path).c_str());
    g_bytes_unref(bytes);
}

void PreviewPane::draw() {
    if (!m->view || !on_text) return;
    if (m_busy) { m_again = true; return; }
    const auto began = std::chrono::steady_clock::now();
    m_busy = true;
    m_again = false;
    m_watch.disconnect();
    m_watch = Glib::signal_timeout().connect([this] { stuck(); return false; }, 5000);
    if (!m_trouble.empty()) { m_trouble.clear(); paint_bar(); }

    const bool markdown = m_kind == core::PreviewKind::Markdown;
    if (markdown && !m_there) {   // the text goes in once this is up
        load("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style id=\"palette\">" + m_names + "</style><style>" +
                 resource("page.css") + "</style></head><body><main></main></body></html>",
             "text/html");
        return;
    }
    const std::string text = on_text();
    m_wants = core::wants_more(m_kind, text);
    paint_bar();
    if (markdown) {
        const auto page = core::markdown_page(text);
        std::string lines;   // WebKit takes words and numbers here, no lists
        for (const int n : page.lines) lines += (lines.empty() ? "" : " ") + std::to_string(n);
        GVariantBuilder args;
        g_variant_builder_init(&args, G_VARIANT_TYPE_VARDICT);
        char* html = g_utf8_make_valid(page.html.c_str(), static_cast<gssize>(page.html.size()));
        g_variant_builder_add(&args, "{sv}", "html", g_variant_new_take_string(html));
        g_variant_builder_add(&args, "{sv}", "lines", g_variant_new_string(lines.c_str()));
        g_variant_builder_add(&args, "{sv}", "total", g_variant_new_int32(page.total));
        m->call("naomi.update(html, lines.split(' ').map(Number), total)", g_variant_builder_end(&args));
    } else {
        const bool xhtml = m_path.ends_with(".xhtml");
        load(text, m_kind == core::PreviewKind::Svg ? "image/svg+xml" : xhtml ? "application/xhtml+xml" : "text/html");
    }
    m_cost = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began);
}

void PreviewPane::drawn() {
    m_busy = false;
    m_watch.disconnect();
    if (!m_anchor.empty()) go_to_heading(std::exchange(m_anchor, {}));
    if (m_again) draw();
}

// "GEN word ...", from page.js.
void PreviewPane::heard(const std::string& message) {
    if (auto lg = log::get(log::Area::Shell)) lg->trace("preview: heard '{}'", message);
    std::istringstream in(message);
    in.imbue(std::locale::classic());
    int count = 0;
    std::string word;
    in >> count >> word;
    if (word == "alive") {   // slow, then, not stuck: newer text may go in
        m_watch.disconnect();
        m_busy = false;
        if (m_again) draw();
        return;
    }
    if (count != m->count) return;   // the page before this one
    if (word == "ready") {
        if (m_kind == core::PreviewKind::Markdown) {
            m_there = true;
            m_busy = false;
            send_place();
            draw();
            return;
        }
        if (m_kind == core::PreviewKind::Svg) {
            GVariantBuilder args;
            g_variant_builder_init(&args, G_VARIANT_TYPE_VARDICT);
            g_variant_builder_add(&args, "{sv}", "a", g_variant_new_string(m_checks[0].c_str()));
            g_variant_builder_add(&args, "{sv}", "b", g_variant_new_string(m_checks[1].c_str()));
            m->call("globalThis.naomi?.fit(a, b)", g_variant_builder_end(&args));
        } else send_place();
        drawn();
    } else if (word == "done") {
        drawn();
    } else if (word == "scroll") {
        core::ScrollPlace p;
        in >> p.line >> p.tail >> p.part;
        if (in.fail()) return;
        m_place = p;
        if (on_scroll) on_scroll(p);
    }
}

// Five seconds and no answer. A slow page may still come; one caught in a loop
// ("while (true)" half typed) never will, and would take no newer text either.
// WebKit's own word for it, is-web-process-responsive, says yes to such a page,
// so ask: only one that is stuck can't answer.
void PreviewPane::stuck() {
    if (!m->view) return;
    m->call("webkit.messageHandlers.naomi.postMessage('0 alive')");
    m_watch = Glib::signal_timeout().connect([this] {
        if (m->view) webkit_web_view_terminate_web_process(m->view);   // the rest is in make(): web-process-terminated
        return false;
    }, 1500);
}

// ── Places ─────────────────────────────────────────────────────────────────

void PreviewPane::scroll_to(const core::ScrollPlace& p) {
    m_place = p;
    if (!m->view || m_moving.connected()) return;
    m_moving = Glib::signal_timeout().connect([this] { send_place(); return false; }, 8);   // one for each frame will do
}

void PreviewPane::send_place() {
    if (m_kind == core::PreviewKind::Markdown && !m_there) return;
    GVariantBuilder args;
    g_variant_builder_init(&args, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&args, "{sv}", "line", g_variant_new_double(m_place.line));
    g_variant_builder_add(&args, "{sv}", "tail", g_variant_new_double(m_place.tail));
    g_variant_builder_add(&args, "{sv}", "part", g_variant_new_double(m_place.part));
    m->call("globalThis.naomi?.scroll(line, tail, part)", g_variant_builder_end(&args));
}

void PreviewPane::go_to_heading(const std::string& anchor) {
    if (m_busy) { m_anchor = anchor; return; }
    GVariantBuilder args;
    g_variant_builder_init(&args, G_VARIANT_TYPE_VARDICT);
    char* id = g_utf8_make_valid(anchor.c_str(), -1);
    g_variant_builder_add(&args, "{sv}", "id", g_variant_new_take_string(id));
    m->call("globalThis.naomi?.go(id)", g_variant_builder_end(&args));
}

// ── The look ───────────────────────────────────────────────────────────────

void PreviewPane::wear(const core::Palette& p) {
    m_names = core::palette_page(p);
    m_ground = p.at("code_ground");
    m_checks[0] = mixed(m_ground, p.at("code_text"), 0.42);   // between the two: dark and light drawings both show
    m_checks[1] = mixed(m_ground, p.at("code_text"), 0.50);
    if (!m->view || m_kind == core::PreviewKind::Html) return;
    GdkRGBA ground;
    gdk_rgba_parse(&ground, m_ground.c_str());
    webkit_web_view_set_background_color(m->view, &ground);
    if (m_kind == core::PreviewKind::Svg) { draw(); return; }
    GVariantBuilder args;
    g_variant_builder_init(&args, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&args, "{sv}", "css", g_variant_new_string(m_names.c_str()));
    m->call("globalThis.naomi?.paint(css)", g_variant_builder_end(&args));
}

void PreviewPane::paint_bar() {
    const std::string what = m_kind == core::PreviewKind::Markdown ? "Pictures from the web are " : "Scripts and the web are ";
    m_bar.set_visible(!m_trouble.empty() || m_wants || m_web);
    m_note.set_text(!m_trouble.empty() ? m_trouble : what + (m_web ? "on for this file" : "off"));
    m_note.set_tooltip_text(m_note.get_text());
    m_allow.set_label(m_web ? "Turn Off" : "Turn On");
    m_allow.set_visible(m_wants || m_web);
}

std::string PreviewPane::library_version() {
    return core::version_text(webkit_get_major_version(), webkit_get_minor_version(), webkit_get_micro_version());
}

}  // namespace naomi

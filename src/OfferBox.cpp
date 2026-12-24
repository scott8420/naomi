#include "OfferBox.hpp"

#include <gtkmm/eventcontrollerscroll.h>
#include <gtkmm/gestureclick.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace naomi {

namespace {
// A letter, and its colour in the skin: what the code has for such a name.
std::pair<const char*, const char*> badge(core::OfferKind k) {
    using K = core::OfferKind;
    switch (k) {
        case K::Function: return {"f", "function"};
        case K::Type:     return {"T", "type"};
        case K::Variable: return {"v", "variable"};
        case K::Member:   return {"m", "variable"};
        case K::Value:    return {"c", "value"};
        case K::Word:     return {"k", "keyword"};
        case K::Space:    return {"n", "type"};
        case K::File:     return {"#", "value"};
        case K::Other:    break;
    }
    return {"·", "variable"};
}
}  // namespace

struct OfferBox::Row : widgets::Box {
    widgets::Label kind{widgets::unregistered, "kind"}, name{widgets::unregistered, "name"}, more{widgets::unregistered, "more"}, type{widgets::unregistered, "type"};
    std::string badge_class;

    Row() : widgets::Box(widgets::unregistered, "row", Gtk::Orientation::HORIZONTAL, 0) {
        add_css_class("offer");
        kind.add_css_class("badge");
        kind.set_size_request(22, -1);
        name.add_css_class("name");
        name.set_ellipsize(Pango::EllipsizeMode::END);
        name.set_max_width_chars(44);
        more.add_css_class("dim");
        more.set_ellipsize(Pango::EllipsizeMode::END);
        more.set_hexpand(true);
        more.set_max_width_chars(1);   // it asks for no more room than there is, and is given what is left
        more.set_xalign(0.0f);
        type.add_css_class("dim");
        type.set_ellipsize(Pango::EllipsizeMode::END);
        type.set_max_width_chars(22);
        type.set_margin_start(12);
        for (auto* l : {&kind, &name, &more, &type}) append(*l);
    }
    void fill(const core::Offer& o) {
        const auto [letter, css] = badge(o.kind);
        if (badge_class != css) {
            if (!badge_class.empty()) kind.remove_css_class(badge_class);
            kind.add_css_class(badge_class = css);
        }
        kind.set_text(letter);
        name.set_text(o.shown);
        if (o.old) name.add_css_class("old"); else name.remove_css_class("old");
        more.set_text(o.more + (o.others > 0 ? "  +" + std::to_string(o.others) : ""));
        type.set_text(o.type);
    }
};

OfferBox::OfferBox(std::string_view name)
    : m_list(widgets::unregistered, "list", Gtk::Orientation::VERTICAL),
      m_words(widgets::unregistered, "words"),
      m_hint(widgets::unregistered, "hint") {
    set_name(std::string(name));
    registry::add(name, this);
    add_css_class("offers");
    set_autohide(false);
    set_has_arrow(false);
    set_position(Gtk::PositionType::BOTTOM);
    set_halign(Gtk::Align::START);
    set_focusable(false);
    set_can_focus(false);

    for (int i = 0; i < kRows; ++i) {
        auto& row = m_rows[static_cast<std::size_t>(i)];
        row = std::make_unique<Row>();
        m_list.append(*row);
        auto click = Gtk::GestureClick::create();
        click->signal_released().connect([this, i](int, double, double) { if (on_clicked) on_clicked(m_top + i); });
        row->add_controller(click);
    }
    auto wheel = Gtk::EventControllerScroll::create();
    wheel->set_flags(Gtk::EventControllerScroll::Flags::VERTICAL);
    wheel->signal_scroll().connect([this, w = wheel.get()](double, double dy) {
        m_turned += w->get_unit() == Gdk::ScrollUnit::SURFACE ? dy / 24 : dy * 3;
        const int by = static_cast<int>(m_turned);
        m_turned -= by;
        m_top += by;
        paint();
        return true;
    }, false);
    m_list.add_controller(wheel);

    m_words.add_css_class("words");
    m_words.set_xalign(0.0f);
    m_words.set_wrap(true);
    m_words.set_wrap_mode(Pango::WrapMode::WORD_CHAR);
    m_words.set_lines(5);
    m_words.set_ellipsize(Pango::EllipsizeMode::END);
    m_words.set_max_width_chars(10);   // as wide as the rows, no more
    m_hint.add_css_class("hint");
    m_hint.set_xalign(1.0f);
    m_all.set_size_request(560, -1);
    m_all.append(m_list);
    m_all.append(m_words);
    m_all.append(m_hint);
    set_child(m_all);
}

OfferBox::~OfferBox() { registry::remove(this); }

void OfferBox::show_offers(std::vector<const core::Offer*> offers, int marked, const Gdk::Rectangle& word) {
    m_offers = std::move(offers);
    m_top = 0;
    set_pointing_to(word);
    mark(marked);
    if (!get_visible()) popup();
}

void OfferBox::mark(int row) {
    m_marked = row;
    m_top = std::clamp(m_top, std::max(row, 0) - kRows + 1, std::max(row, 0));
    paint();
}

void OfferBox::paint() {
    const int n = static_cast<int>(m_offers.size());
    m_top = std::clamp(m_top, 0, std::max(0, n - kRows));
    for (int i = 0; i < kRows; ++i) {
        auto& row = *m_rows[static_cast<std::size_t>(i)];
        const int at = m_top + i;
        row.set_visible(at < n);
        if (at >= n) continue;
        row.fill(*m_offers[static_cast<std::size_t>(at)]);
        if (at == m_marked) row.add_css_class("marked"); else row.remove_css_class("marked");
        if (at == 0 && m_marked < 0) row.add_css_class("first"); else row.remove_css_class("first");
    }
    if (n == 0) return;
    const auto& o = *m_offers[static_cast<std::size_t>(std::max(m_marked, 0))];
    std::string words = o.shown.size() + o.more.size() + o.type.size() > 58 ? o.shown + o.more : "";   // it may be cut short in its row
    for (const auto& s : {o.words, o.adds.empty() ? "" : "Adds " + o.adds.substr(0, o.adds.size() - 1)})
        if (!s.empty()) words += (words.empty() ? "" : "\n") + s;
    m_words.set_text(words);
    m_words.set_visible(!words.empty());
    m_hint.set_text((m_marked < 0 ? "Tab takes the first" : "Tab or Enter takes it") +
                    (n > kRows ? "   ·   " + std::to_string(std::max(m_marked, 0) + 1) + " of " + std::to_string(n) : ""));
}

}  // namespace naomi

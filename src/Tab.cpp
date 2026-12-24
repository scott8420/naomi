#include "Tab.hpp"
#include "Names.hpp"

#include <gtkmm/gestureclick.h>

#include <algorithm>

namespace naomi {

namespace {
std::string numbered(const std::string& what) {
    static int n = 0;
    if (what.empty()) ++n;
    return "shell.tab." + std::to_string(n) + what;
}
int next_number() {
    static int n = 0;
    return ++n;
}
}  // namespace

Tab::Tab()
    : number(next_number()),
      page((numbered(""), numbered(".page")), Gtk::Orientation::VERTICAL),
      notice(numbered(".notice")),
      pane(numbered(".editor")),
      head(numbered(".head"), Gtk::Orientation::HORIZONTAL, 6),
      dot(numbered(".dot"), "●"),
      name(numbered(".name")),
      shut(numbered(".shut")) {
    page.append(notice);
    page.append(pane);
    dot.add_css_class("dot");
    dot.set_visible(false);
    name.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    name.set_max_width_chars(28);
    shut.set_icon_name("window-close-symbolic");
    shut.set_has_frame(false);
    shut.set_focusable(false);   // the keyboard stays in the text
    shut.set_valign(Gtk::Align::CENTER);
    shut.set_tooltip_text("Close (Ctrl+W)");
    shut.signal_clicked().connect([this] { if (on_shut) on_shut(); });
    head.append(dot);
    head.append(name);
    head.append(shut);

    auto middle = Gtk::GestureClick::create();
    middle->set_button(2);
    middle->signal_released().connect([this](int, double, double) { if (on_shut) on_shut(); });
    head.add_controller(middle);
}

bool Tab::blank() const {
    return !asleep && doc.path.empty() && !doc.dirty && !pane.can_undo() && !pane.can_redo();
}

void Tab::focus_text() {
    if (compare) compare->focus_text();
    else pane.focus_text();
}

void Tab::wear() {
    pane.wear();
    if (compare) compare->wear();
}

void Tab::paint(const std::string& title) {
    dot.set_visible(doc.dirty);
    const Glib::ustring text = shown(title);
    name.set_text(text);
    name.set_width_chars(std::min<int>(static_cast<int>(text.size()), 28));   // or the strip squeezes it to "S...p"
    head.set_tooltip_text(doc.path.empty() ? "Not saved yet" : shown(doc.path));
}

}  // namespace naomi

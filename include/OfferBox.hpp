#pragma once
#include "core/Completion.hpp"
#include "widgets/Widgets.hpp"

#include <gdkmm/rectangle.h>
#include <gtkmm/popover.h>

#include <array>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// OfferBox -- the list under the caret of what could be written next. It never has
// the keyboard: the text keeps it, and EditorPane_offers.cpp says which row is marked.
//
// The rows are always the same few, filled again, so it costs as much for a hundred
// offers as for eight.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class OfferBox : public Gtk::Popover {
public:
    static constexpr int kRows = 8;

    explicit OfferBox(std::string_view name);
    ~OfferBox() override;

    // `marked`: -1 for none; it is scrolled to. Below `word`, in the parent's places.
    void show_offers(std::vector<const core::Offer*> offers, int marked, const Gdk::Rectangle& word);
    void mark(int row);

    std::function<void(int)> on_clicked;           // that offer

private:
    struct Row;
    void paint();

    Gtk::Box       m_all{Gtk::Orientation::VERTICAL};
    widgets::Box   m_list;
    std::array<std::unique_ptr<Row>, kRows> m_rows;
    widgets::Label m_words, m_hint;
    std::vector<const core::Offer*> m_offers;      // the pane's
    int            m_marked = -1, m_top = 0;
    double         m_turned = 0;                   // the wheel, not yet a whole row
};

}  // namespace naomi

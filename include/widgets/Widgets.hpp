#pragma once
#include "widgets/Named.hpp"

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stack.h>

// The wrapper aliases. Widen on demand, not for symmetry (CANON). Each line is
// the whole cost of making a GTK widget name-mandatory in Naomi's app code.
namespace naomi::widgets {

using Box            = Named<Gtk::Box>;
using Button         = Named<Gtk::Button>;
using Image          = Named<Gtk::Image>;
using Label          = Named<Gtk::Label>;
using MenuButton     = Named<Gtk::MenuButton>;
using ScrolledWindow = Named<Gtk::ScrolledWindow>;
using Stack          = Named<Gtk::Stack>;

}  // namespace naomi::widgets

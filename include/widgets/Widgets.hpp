#pragma once
#include "widgets/Named.hpp"

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/entry.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/notebook.h>
#include <gtkmm/overlay.h>
#include <gtkmm/paned.h>
#include <gtkmm/revealer.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stack.h>
#include <gtkmm/switch.h>
#include <gtkmm/textview.h>
#include <gtkmm/togglebutton.h>

// The wrapper aliases. Widen on demand, not for symmetry (CANON). Each line is
// the whole cost of making a GTK widget name-mandatory in Naomi's app code.
namespace naomi::widgets {

using Box            = Named<Gtk::Box>;
using Button         = Named<Gtk::Button>;
using Entry          = Named<Gtk::Entry>;
using Image          = Named<Gtk::Image>;
using Label          = Named<Gtk::Label>;
using MenuButton     = Named<Gtk::MenuButton>;
using Notebook       = Named<Gtk::Notebook>;
using Overlay        = Named<Gtk::Overlay>;
using Paned          = Named<Gtk::Paned>;
using Revealer       = Named<Gtk::Revealer>;
using ScrolledWindow = Named<Gtk::ScrolledWindow>;
using Stack          = Named<Gtk::Stack>;
using Switch         = Named<Gtk::Switch>;
using TextView       = Named<Gtk::TextView>;
using ToggleButton   = Named<Gtk::ToggleButton>;

}  // namespace naomi::widgets

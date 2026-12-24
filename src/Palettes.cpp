#include "Palettes.hpp"
#include "Log.hpp"
#include "Look.hpp"
#include "core/TextFile.hpp"

#include <giomm/file.h>
#include <giomm/resource.h>
#include <glibmm/main.h>

#include <filesystem>
#include <utility>

namespace fs = std::filesystem;

namespace naomi {

namespace {

std::string resource_of(const std::string& id) { return "/io/github/scott8420/Naomi/palettes/" + id + ".css"; }

std::string shipped_css(const std::string& id) {
    const auto bytes = Gio::Resource::lookup_data_global(resource_of(id));
    gsize size = 0;
    const auto* data = static_cast<const char*>(bytes->get_data(size));
    return std::string(data, size);
}

const std::string& default_id() { return core::shipped_palettes().front().id; }

}  // namespace

Palettes::Palettes(std::string dir) : m_dir(std::move(dir)) {}

Palettes::~Palettes() { m_soon.disconnect(); }

void Palettes::start() {
    std::error_code ec;
    fs::create_directories(m_dir, ec);
    if (const auto real = fs::canonical(m_dir, ec); !ec) m_dir = real.string();
    try {
        // The folder, not the file: a program that saves by swapping a new file
        // in would leave a watch on the old one.
        m_folder = Gio::File::create_for_path(m_dir)->monitor_directory(Gio::FileMonitorFlags::WATCH_MOVES);
        m_folder->signal_changed().connect([this](const Glib::RefPtr<Gio::File>& a, const Glib::RefPtr<Gio::File>& b,
                                                  Gio::FileMonitor::Event) {
            if (a) changed(a->get_basename());
            if (b) changed(b->get_basename());
        });
    } catch (const Glib::Error& e) {
        if (auto lg = log::get(log::Area::App)) lg->warn("cannot watch '{}': {}", m_dir, e.what());
    }
}

// Yours may be a link to a file kept elsewhere (dotfiles). Watch that too.
void Palettes::watch_target() {
    m_target.reset();
    const std::string path = file_of(m_id);
    if (path.empty()) return;
    const std::string real = core::follow_links(path);
    if (real.empty() || real == path) return;
    try {
        m_target = Gio::File::create_for_path(real)->monitor_file(Gio::FileMonitorFlags::WATCH_MOVES);
        m_target->signal_changed().connect([this](const Glib::RefPtr<Gio::File>&, const Glib::RefPtr<Gio::File>&,
                                                  Gio::FileMonitor::Event) { changed(m_id); });
    } catch (const Glib::Error&) {}
}

// One save is several events. Wait for the last of them.
void Palettes::changed(const std::string& name) {
    m_reload = m_reload || name == m_id;
    m_soon.disconnect();
    m_soon = Glib::signal_timeout().connect([this] {
        if (std::exchange(m_reload, false)) wear(std::string(m_id));
        if (on_shelf) on_shelf();
        return false;
    }, 120);
}

void Palettes::wear(const std::string& id) {
    m_id = id;
    watch_target();
    std::string why;
    const bool ok = try_to_wear(id, why);
    if (auto lg = log::get(log::Area::App)) {
        if (ok) lg->info("palette '{}' worn", id);
        else lg->warn("palette '{}': {}", id, why);
    }
    if (!ok && !m_dressed) {
        std::string never;
        try_to_wear(default_id(), never);
        why += " Showing " + core::shipped_palettes().front().title + " for now.";
    }
    if (on_trouble) on_trouble(ok ? "" : why);
}

bool Palettes::try_to_wear(const std::string& id, std::string& why) {
    core::Palette base, p;
    core::parse_palette(shipped_css(default_id()), nullptr, base);

    look::Source source;
    core::TextFile file;
    if (core::is_shipped(id)) {
        source.resource = resource_of(id);
        file.text = shipped_css(id);
    } else {
        source.file = file_of(id);
        std::error_code ec;
        if (source.file.empty() || !fs::exists(source.file, ec)) {
            why = "The palette " + id + " is not there any more.";
            return false;
        }
        if (!core::read_text_file(source.file, file, why)) { why = id + ": " + why; return false; }
    }

    auto trouble = core::parse_palette(file.text, &base, p);
    if (!trouble) trouble = look::wear(p, source);
    if (trouble) {
        why = id + (trouble->line > 0 ? ", line " + std::to_string(trouble->line) : "") + ": " + trouble->what;
        return false;
    }
    m_dressed = true;
    if (on_worn) on_worn(p);
    return true;
}

std::vector<core::ShelfItem> Palettes::mine() const { return core::my_palettes(m_dir); }

std::string Palettes::file_of(const std::string& id) const {
    return core::is_shipped(id) ? "" : core::my_palette_file(m_dir, id);
}

std::string Palettes::copy(const std::string& id, std::string& why) const {
    for (const auto& p : core::shipped_palettes())
        if (p.id == id) return core::copy_palette(m_dir, p, shipped_css(id), why);
    why = "Only Naomi's own palettes are copied.";
    return "";
}

}  // namespace naomi

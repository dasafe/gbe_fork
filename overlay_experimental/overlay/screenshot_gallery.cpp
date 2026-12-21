#ifdef EMU_OVERLAY
#include "overlay/screenshot_gallery.h"
#include "common_helpers/atomic_file.hpp"
#include "json/json.hpp"
#include <algorithm>
#include <cmath>

namespace screenshots {

static Preferences read_preferences(const fs::path &file)
{
    Preferences result;
    if (!fs::exists(file)) return result;
    const auto text = atomic_file::read(file);
    try {
        if (!text) { result.valid = false; return result; }
        const auto json = nlohmann::json::parse(*text);
        result.newest = json.value("newest_first", false);
        result.favorites = json.value("favorites", std::set<std::string>{});
        if (json.contains("pins")) for (const auto &row : json.at("pins")) {
            PinState p;
            p.name = row.at("name").get<std::string>();
            const auto box = row.at("window").get<std::array<float, 4>>();
            p.x = box[0]; p.y = box[1]; p.w = box[2]; p.h = box[3];
            p.opacity = row.at("opacity").get<float>();
            p.crop = row.at("crop").get<std::array<float, 4>>();
            if (!std::isfinite(p.opacity) || p.w <= 0 || p.h <= 0 ||
                !std::all_of(box.begin(), box.end(), [](float v){ return std::abs(v) < 65536; }) ||
                !std::all_of(p.crop.begin(), p.crop.end(), [](float v){ return v >= 0 && v <= 32768; }))
                continue;
            p.opacity = std::clamp(p.opacity, 0.1f, 1.f);
            result.pins.push_back(std::move(p));
        }
    } catch (const nlohmann::json::exception &) {
        result.valid = false; // never replace an unreadable state file
    }
    return result;
}

static bool write_preferences(const fs::path &file, const Preferences &prefs)
{
    nlohmann::json data{{"newest_first", prefs.newest}, {"favorites", prefs.favorites}};
    data["pins"] = nlohmann::json::array();
    for (const auto &pin : prefs.pins) {
        data["pins"].push_back({{"name", pin.name}, {"window", {pin.x, pin.y, pin.w, pin.h}},
                                {"crop", pin.crop}, {"opacity", pin.opacity}});
    }
    return atomic_file::write(file, data.dump(2));
}

void Gallery::scan_async()
{
    if (listing.valid()) { scan_again = true; return; }
    listing = worker.submit([dir = folder, first = !loaded || !preferences.valid] {
        Listing result;
        result.files = scan(dir);
        if (first) result.preferences = read_preferences(dir.parent_path() / "screenshot_gallery.json");
        return result;
    });
    scan_again = !listing.valid();
}

bool Gallery::before(const File &a, const File &b) const
{
    const auto first = std::tie(a.stamp, a.name), second = std::tie(b.stamp, b.name);
    return preferences.newest ? first > second : first < second;
}

void Gallery::rebuild_visible()
{
    visible.clear();
    for (size_t i = 0; i < files.size(); ++i)
        if (!only_favorites || favorite(files[i].name)) visible.push_back(i);
}

void Gallery::reverse()
{
    preferences.newest = !preferences.newest;
    std::reverse(files.begin(), files.end());
    dirty = true;
    rebuild_visible();
}

void Gallery::filter(bool favorites)
{
    only_favorites = favorites;
    selected.clear(); // never batch-delete items hidden by a filter
    rebuild_visible();
}

void Gallery::toggle_favorite(const std::string &name)
{
    if (!preferences.favorites.erase(name)) preferences.favorites.insert(name);
    dirty = true;
    if (only_favorites) {
        selected.erase(name);
        rebuild_visible();
    }
}

const File *Gallery::find(const std::string &name) const
{
    const auto it = std::find_if(files.begin(), files.end(), [&](const auto &f){ return f.name == name; });
    return it == files.end() ? nullptr : &*it;
}

std::string Gallery::adjacent(const std::string &name, int step) const
{
    if (visible.empty()) return {};
    for (size_t i = 0; i < visible.size(); ++i) {
        if (at(i).name == name)
            return at((i + visible.size() + step) % visible.size()).name;
    }
    return at(0).name;
}

void Gallery::add(File file)
{
    if (listing.valid()) scan_again = true;
    if (!loaded || find(file.name)) return;
    const auto pos = std::lower_bound(files.begin(), files.end(), file,
        [this](const File &a, const File &b){ return before(a, b); });
    files.insert(pos, std::move(file));
    rebuild_visible();
}

bool Gallery::confirm_delete()
{
    if (confirmation.empty() || deleting.valid()) return false;
    deleting = worker.submit([dir = folder, targets = confirmation] {
        std::vector<Deletion> results;
        for (const auto &file : targets) results.push_back({file, screenshots::remove(dir, file)});
        return results;
    });
    confirmation.clear();
    return deleting.valid();
}

bool Gallery::copy(ImagePtr image)
{
    if (!image || copying.valid()) return false;
    copying = worker.submit([image]{ return copy_to_clipboard(*image); }, image->pixels.size());
    return copying.valid();
}

void Gallery::remember(std::vector<PinState> pins)
{
    if (!loaded || !restore || preferences.pins == pins) return;
    preferences.pins = std::move(pins);
    dirty = true;
}

void Gallery::persist()
{
    if (!dirty || writing.valid() || !preferences.valid) return;
    writing = worker.submit([path = folder.parent_path() / "screenshot_gallery.json", prefs = preferences]{
        return write_preferences(path, prefs);
    });
    dirty = !writing.valid();
}

Notice Gallery::finish_delete()
{
    Notice notice = Notice::none;
    try {
        for (const auto &entry : deleting.get()) {
            const auto &name = entry.file.name;
            if (!entry.result.removed) {
                notice = Notice::delete_failed;
                scan_again = true;
                continue;
            }
            if (!entry.result.cleaned) notice = Notice::cleanup_failed;
            files.erase(std::remove(files.begin(), files.end(), entry.file), files.end());
            removed.push_back(name);
            cache.invalidate(name);
            selected.erase(name);
            if (preferences.favorites.erase(name)) dirty = true;
            auto &pins = preferences.pins;
            const auto first = std::remove_if(pins.begin(), pins.end(), [&](const PinState &p){ return p.name == name; });
            if (first != pins.end()) {
                pins.erase(first, pins.end());
                dirty = true;
            }
        }
        rebuild_visible();
    } catch (const std::exception &) {
        notice = Notice::delete_failed;
        scan_again = true;
    }
    return notice;
}

Notice Gallery::poll(const fs::path &directory, bool open, bool remember_pins)
{
    if (directory.empty()) return Notice::none;
    cache.begin_frame();
    removed.clear();
    restored.clear();
    if (folder.empty()) folder = directory;
    restore = remember_pins;
    if ((open && !opened) || (restore && !loaded && !listing.valid())) scan_async();
    opened = open;
    Notice notice = Notice::none;
    if (ready(listing)) {
        try {
            auto result = listing.get();
            if (result.preferences) {
                preferences = std::move(*result.preferences);
                if (!preferences.valid) notice = Notice::settings_failed;
            }
            std::map<std::string, const File *> next;
            for (const auto &file : result.files) next.emplace(file.name, &file);
            for (const auto &old : files) {
                auto i = next.find(old.name);
                if (i == next.end() || !(old == *i->second)) {
                    cache.invalidate(old.name);
                    selected.erase(old.name);
                    removed.push_back(old.name);
                }
            }
            if (restore && result.preferences && preferences.valid)
                for (const auto &pin : preferences.pins)
                    if (next.count(pin.name)) restored.push_back(pin);
            files = std::move(result.files);
            std::sort(files.begin(), files.end(), [this](const File &a, const File &b){ return before(a, b); });
            loaded = true;
            rebuild_visible();
        } catch (const std::exception &) {
            notice = Notice::failed;
            if (!loaded) preferences.valid = false; // no state loaded, never overwrite a previous layout
            loaded = true; // retry on a subsequent open
        }
    }
    if (ready(deleting)) {
        const auto result = finish_delete();
        if (result != Notice::none) notice = result;
    }
    if (scan_again && !listing.valid()) scan_async();
    if (ready(copying)) {
        try { notice = copying.get() ? Notice::copied : Notice::copy_failed; }
        catch (...) { notice = Notice::copy_failed; }
    }
    if (ready(writing)) {
        try { if (!writing.get()) notice = Notice::settings_failed; }
        catch (...) { notice = Notice::settings_failed; }
    }
    persist();
    return notice;
}

void Gallery::shutdown()
{
    cache.clear();
    // A confirmed deletion is allowed to finish even if the user immediately
    // exits the game. Persist its favorites and pin cleanup before teardown.
    if (deleting.valid()) finish_delete();
    if (writing.valid()) writing.wait();
    writing = {};
    persist();
    if (writing.valid()) writing.wait();
    opened = false;
    loaded = false;
    scan_again = false;
    restore = false;
    dirty = false;
    preferences = {};
    removed.clear();
    restored.clear();
    listing = {};
    files.clear();
    visible.clear();
    selected.clear();
    confirmation.clear();
}
} // namespace screenshots
#endif

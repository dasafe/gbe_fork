#pragma once

#include "screenshot_cache.h"
#include <array>
#include <set>

namespace screenshots {

struct PinState {
    std::string name;
    float x{}, y{}, w{}, h{}, opacity{1};
    std::array<float, 4> crop{};
    bool operator==(const PinState &p) const {
        return name == p.name && x == p.x && y == p.y && w == p.w && h == p.h &&
               opacity == p.opacity && crop == p.crop;
    }
};

struct Preferences {
    bool newest = false;
    std::set<std::string> favorites;
    std::vector<PinState> pins;
    bool valid = true;
};

enum class Notice { none, failed, copied, copy_failed, delete_failed, cleanup_failed, settings_failed };

class Gallery {
    struct Listing {
        std::vector<File> files;
        std::optional<Preferences> preferences;
    };
    struct Deletion { File file; Removed result; };
    Worker worker;
    Cache cache;
    fs::path folder;
    std::future<Listing> listing;
    std::future<std::vector<Deletion>> deleting;
    std::future<bool> copying, writing;
    bool scan_again = false;
    bool loaded = false;
    bool dirty = false;
    bool opened = false;
    bool restore = false;
    std::vector<File> files;
    std::vector<size_t> visible;
    Preferences preferences;
    void scan_async();
    bool before(const File &a, const File &b) const;
    void rebuild_visible();
    Notice finish_delete();
    void persist();
public:
    bool only_favorites = false;
    std::set<std::string> selected;
    std::vector<File> confirmation;
    std::vector<PinState> restored;
    std::vector<std::string> removed;

    Notice poll(const fs::path &directory, bool open, bool remember);
    void shutdown();
    bool initialized() const { return loaded; }
    bool refreshing() const { return listing.valid(); }
    bool newest() const { return preferences.newest; }
    bool busy() const { return deleting.valid(); }
    void add(File file);
    void reverse();
    void filter(bool favorites);
    bool favorite(const std::string &name) const { return preferences.favorites.count(name) != 0; }
    void toggle_favorite(const std::string &name);
    void remember(std::vector<PinState> pins);
    bool confirm_delete();
    bool copy(ImagePtr image);
    size_t size() const { return visible.size(); }
    const File &at(size_t index) const { return files.at(visible.at(index)); }
    const File *find(const std::string &name) const;
    std::string adjacent(const std::string &name, int step) const;
    template<class Factory>
    Cache::Slot *image(const std::string &name, bool is_thumbnail, Factory create) {
        return cache.get(worker, folder, name, is_thumbnail, create);
    }
};
} // namespace screenshots

/* Copyright (C) 2019 Mr Goldberg
   This file is part of the Goldberg Emulator

   The Goldberg Emulator is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public
   License as published by the Free Software Foundation; either
   version 3 of the License, or (at your option) any later version.

   The Goldberg Emulator is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with the Goldberg Emulator; if not, see
   <http://www.gnu.org/licenses/>.  */

#include "dll/save_backup.h"
#include "common_helpers/atomic_file.hpp"
#include "json/json.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#endif

namespace save_backup {
namespace {
namespace fs = std::filesystem;
using namespace std::chrono;
using Json = nlohmann::json;
using Sources = std::map<std::string, fs::path>;
constexpr auto manifest = "manifest.json";
constexpr auto max_manifest_size = 1024 * 1024;
constexpr auto format = "gse-save-backup-v1";

// Serialize publication and pruning across simultaneous instances. An OS lock
// is released even when the game is killed in the middle of a backup.
struct DirectoryLock {
#ifdef _WIN32
    HANDLE handle;
    explicit DirectoryLock(const fs::path &dir) :
        handle(CreateFileW((dir / ".gse-backup.lock").c_str(), GENERIC_WRITE, 0,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)) {}
    bool locked() const { return handle != INVALID_HANDLE_VALUE; }
    ~DirectoryLock() { if (locked()) CloseHandle(handle); }
#else
    int fd;
    explicit DirectoryLock(const fs::path &dir) : fd(open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)) {}
    bool locked() const { return fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0; }
    ~DirectoryLock() { if (fd >= 0) close(fd); }
#endif
};

bool link_or_junction(const fs::path &path)
{
#ifdef _WIN32
    const auto flags = GetFileAttributesW(path.c_str());
    if (flags == INVALID_FILE_ATTRIBUTES) throw std::runtime_error("Cannot inspect backup path");
    return (flags & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    return fs::is_symlink(fs::symlink_status(path));
#endif
}

// Compare whole components, including when a destination was entered with
// different capitalization or reached through a junction.
bool contains(const fs::path &parent, const fs::path &child)
{
    auto part = child.begin();
    for (const auto &name : parent) {
        if (name.empty()) continue;
        if (part == child.end()) return false;
#ifdef _WIN32
        if (CompareStringOrdinal(name.c_str(), -1, part->c_str(), -1, TRUE) != CSTR_EQUAL) return false;
#else
        if (name != *part) return false;
#endif
        ++part;
    }
    return true;
}

Sources resolve_sources(const Options &options, const std::string &id, const fs::path &target)
{
    Sources sources;
    const auto output = fs::weakly_canonical(target);
    const auto gse = fs::weakly_canonical(options.saves);
    auto add = [&](const std::string &key, const fs::path &path) {
        if (!path.is_absolute() || std::find(path.begin(), path.end(), "..") != path.end())
            throw std::runtime_error("Expected an absolute save path");
        const auto src = fs::weakly_canonical(path);
        if (src == src.root_path() || contains(src, output) || contains(output, src) || contains(src, gse))
            throw std::runtime_error("Overlapping backup and save paths");
        if (!fs::exists(path)) return;
        if (!fs::is_directory(path) || link_or_junction(path))
            throw std::runtime_error("Unsafe save path");
        for (const auto &[name, previous] : sources) {
            if (contains(previous, src)) return;
        }
        // Keep the outer folder when two cloud definitions overlap.
        for (auto it = sources.begin(); it != sources.end();) {
            if (contains(src, it->second)) it = sources.erase(it);
            else ++it;
        }
        sources.emplace(key, src);
    };
    add("GSE", options.saves / id);
    for (const auto &[name, path] : options.cloud) {
        if (name.size() <= 3 || name.compare(0, 3, "dir") || name.find_first_not_of("0123456789", 3) != std::string::npos)
            throw std::runtime_error("Invalid cloud directory key");
        add("Cloud/" + name, path);
    }
    return sources;
}

struct File {
    std::string source_key;
    fs::path source;
    uintmax_t size;
    int64_t modified;
    bool operator==(const File &other) const {
        return source_key == other.source_key && source == other.source &&
               size == other.size && modified == other.modified;
    }
};
using Files = std::map<fs::path, File>;

// Only game progress triggers an automatic copy. A published snapshot still
// contains the full AppID directory, including screenshots and playtime.
bool tracks_progress(const fs::path &relative)
{
    auto part = relative.begin();
    if (*part == "Cloud") return true;
    if (*part != "GSE" || ++part == relative.end()) return false;
    return *part == "remote" || *part == "stats" || *part == "achievements.json";
}

#ifdef _WIN32
// WIN32_FIND_DATA already contains the size, write time and reparse flag.
// Querying each file again can dominate the cost of an unchanged launch.
void list_files(Files &files, const std::string &key, const fs::path &root, bool progress_only)
{
    std::vector<fs::path> pending{root};
    const auto prefix = fs::u8path(key);
    while (!pending.empty()) {
        auto dir = std::move(pending.back());
        pending.pop_back();
        WIN32_FIND_DATAW data{};
        const HANDLE handle = FindFirstFileW((dir / L"*").c_str(), &data);
        if (handle == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_NOT_FOUND) continue;
            throw std::runtime_error("Cannot list save directory");
        }
        struct CloseSearch {
            HANDLE handle;
            ~CloseSearch() { FindClose(handle); }
        } close{handle};
        do {
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            const std::wstring_view name(data.cFileName);
            if (name == L"." || name == L"..") continue;
            const auto path = dir / data.cFileName;
            const auto relative = prefix / path.lexically_relative(root);
            if (progress_only && !tracks_progress(relative)) continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                pending.push_back(path);
                continue;
            }
            if (key == "GSE" && atomic_file::is_temporary(path)) continue;
            const auto size = (uint64_t(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
            const auto &time = data.ftLastWriteTime;
            const auto modified = (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
            files.emplace(relative, File{key, path, size, static_cast<int64_t>(modified)});
        } while (FindNextFileW(handle, &data));
        if (GetLastError() != ERROR_NO_MORE_FILES) throw std::runtime_error("Incomplete save directory listing");
    }
}
#endif

Files inventory(const Sources &sources, bool progress_only = false)
{
    Files files;
    for (const auto &[key, root] : sources) {
#ifdef _WIN32
        list_files(files, key, root, progress_only);
#else
        for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator{}; ++it) {
            const auto &entry = *it;
            if (progress_only && key == "GSE" && it.depth() == 0 &&
                !tracks_progress(fs::path("GSE") / entry.path().filename())) {
                it.disable_recursion_pending();
                continue;
            }
            if (link_or_junction(entry.path())) {
                it.disable_recursion_pending();
                continue;
            }
            if (!entry.is_regular_file()) continue;
            if (key == "GSE" && atomic_file::is_temporary(entry.path())) continue;
            const auto relative = fs::u8path(key) / entry.path().lexically_relative(root);
            const auto modified = entry.last_write_time().time_since_epoch().count();
            files.emplace(relative, File{key, entry.path(), entry.file_size(), static_cast<int64_t>(modified)});
        }
#endif
    }
    return files;
}

// On Windows a normal ifstream may prevent the game from replacing its
// file while we read it. Allow concurrent saves and detect changes instead.
class SaveReader {
#ifdef _WIN32
    HANDLE file;
public:
    explicit SaveReader(const fs::path &path)
        : file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)) {}
    ~SaveReader() { if (valid()) CloseHandle(file); }
    bool valid() const { return file != INVALID_HANDLE_VALUE; }
    bool read(char *bytes, size_t count) {
        DWORD n = 0;
        return ReadFile(file, bytes, static_cast<DWORD>(count), &n, nullptr) && n == count;
    }
#else
    std::ifstream file;
public:
    explicit SaveReader(const fs::path &path) : file(path, std::ios::binary) {}
    bool valid() const { return file.good(); }
    bool read(char *bytes, size_t count) { return bool(file.read(bytes, static_cast<std::streamsize>(count))); }
#endif
    SaveReader(const SaveReader &) = delete;
    SaveReader &operator=(const SaveReader &) = delete;
};

bool same_contents(const File &file, const fs::path &dest)
{
    std::array<char, 32768> data, check;
    SaveReader current(file.source);
    std::ifstream written(dest, std::ios::binary);
    if (!current.valid() || !written) return false;
    uintmax_t left = file.size;
    while (left) {
        const auto n = static_cast<size_t>((std::min)(left, uintmax_t(data.size())));
        if (!current.read(data.data(), n) || !written.read(check.data(), n) ||
            !std::equal(data.begin(), data.begin() + n, check.begin())) return false;
        left -= n;
    }
    return true;
}

// Do not inherit read-only attributes from the source. Check close errors
// (including a full volume) and compare against a fresh handle to the save.
bool copy_verified(const File &file, const fs::path &dest)
{
    fs::create_directories(dest.parent_path());
    {
        std::array<char, 32768> data;
        SaveReader in(file.source);
        std::ofstream out(dest, std::ios::binary | std::ios::trunc);
        if (!in.valid() || !out) return false;
        uintmax_t left = file.size;
        while (left) {
            const auto n = static_cast<size_t>((std::min)(left, uintmax_t(data.size())));
            if (!in.read(data.data(), n) || !out.write(data.data(), n)) return false;
            left -= n;
        }
        out.close();
        if (!out || fs::file_size(dest) != file.size) return false;
    }
    if (!same_contents(file, dest)) return false;
    fs::last_write_time(dest, fs::last_write_time(file.source));
    return true;
}

std::tm local_time(int64_t ms)
{
    const auto t = static_cast<std::time_t>(ms / 1000);
    std::tm time{};
#ifdef _WIN32
    if (localtime_s(&time, &t)) throw std::runtime_error("Invalid backup date");
#else
    if (!localtime_r(&t, &time)) throw std::runtime_error("Invalid backup date");
#endif
    return time;
}

std::string folder_name(int64_t ms, bool manual)
{
    const auto time = local_time(ms);
    char date[32]{};
    if (!std::strftime(date, sizeof(date), "%Y-%m-%d_%H-%M-%S", &time))
        throw std::runtime_error("Invalid backup date");
    char fraction[8]{};
    std::snprintf(fraction, sizeof(fraction), "_%03d", static_cast<int>(ms % 1000));
    return std::string(date) + fraction + (manual ? "_manual" : "");
}

struct Snapshot {
    fs::path path;
    int64_t created;
};

bool remove_snapshot(const fs::path &path)
{
    if (link_or_junction(path)) return false;
    for (const auto &entry : fs::recursive_directory_iterator(path)) {
        if (link_or_junction(entry.path())) return false;
    }
    std::error_code ec;
    fs::remove_all(path, ec);
    return !ec;
}

Json read_manifest(const fs::path &path, uint32_t app_id)
{
    const auto info = path / manifest;
    if (!fs::is_regular_file(info) || link_or_junction(info) || fs::file_size(info) > max_manifest_size) return {};
    const auto bytes = atomic_file::read(info);
    if (!bytes) return {};
    auto meta = Json::parse(*bytes, nullptr, false);
    if (!meta.is_object() || !meta.contains("format") || meta["format"] != format ||
        !meta.contains("app_id") || meta["app_id"] != app_id ||
        !meta.contains("manual") || !meta["manual"].is_boolean() ||
        !meta.contains("folder") || !meta.contains("created_ms") || !meta["created_ms"].is_number_unsigned()) return {};
    const auto created = meta["created_ms"].get<int64_t>();
    if (created <= 0 || meta["folder"] != folder_name(created, meta["manual"].get<bool>())) return {};
    return meta;
}

Json progress_index(const Files &files)
{
    auto index = Json::object();
    for (const auto &[relative, file] : files) {
        if (tracks_progress(relative)) {
            index[relative.generic_u8string()] = {{"size", file.size}, {"mtime", file.modified}};
        }
    }
    return index;
}

// Inspect the saved data in bulk to catch missing or truncated files.
// This also supplies original write times for snapshots without an index.
Files saved_progress(const fs::path &folder)
{
    Sources saved;
    for (const auto *key : {"GSE", "Cloud"}) {
        const auto root = folder / key;
        if (fs::is_directory(root) && !link_or_junction(root)) saved.emplace(key, root);
    }
    return inventory(saved, true);
}

bool unchanged(const fs::path &target, uint32_t app_id, const Sources &sources, const Files &progress)
{
    // Date-prefixed folder names sort newest first. Only inspect manifests
    // until the most recent valid automatic snapshot has been found.
    std::vector<fs::path> candidates;
    for (const auto &entry : fs::directory_iterator(target)) {
        const auto &path = entry.path();
        if (path.filename().u8string().size() == 23 && entry.is_directory() && !link_or_junction(path))
            candidates.push_back(path);
    }
    std::sort(candidates.rbegin(), candidates.rend());
    for (const auto &folder : candidates) {
        auto meta = read_manifest(folder, app_id);
        if (meta.is_null() || meta["manual"] != false || meta["folder"] != folder.filename().u8string() ||
            !meta.contains("sources") || !meta["sources"].is_object() || meta["sources"].empty()) continue;
        const auto index = meta.find("progress");
        if (index != meta.end() && (!index->is_object() || index->size() != progress.size())) return false;
        const auto saved = saved_progress(folder);
        if (saved.size() != progress.size()) return false;
        // Check the whole file set first. A later addition, rename or size
        // change can spare us reading a large, re-timestamped save.
        std::vector<const Files::value_type *> touched;
        std::string last_source;
        for (const auto &entry : progress) {
            const auto &[relative, file] = entry;
            if (last_source != file.source_key) {
                last_source = file.source_key;
                if (!meta["sources"].contains(last_source) ||
                    meta["sources"][last_source] != sources.at(last_source).u8string()) return false;
            }
            const auto copy = saved.find(relative);
            if (copy == saved.end() || copy->second.size != file.size) return false;
            auto modified = copy->second.modified;
            if (index != meta.end()) {
                const auto old = index->find(relative.generic_u8string());
                if (old == index->end() || !old->contains("size") || (*old)["size"] != file.size ||
                    !old->contains("mtime") || !(*old)["mtime"].is_number_integer()) return false;
                modified = (*old)["mtime"].get<int64_t>();
            }
            if (modified != file.modified) touched.push_back(&entry);
        }
        for (const auto *entry : touched) {
            if (!same_contents(entry->second, folder / entry->first)) return false;
        }
        return true;
    }
    return false;
}

// A date-like folder alone never authorizes removal. Ignore manual backups,
// foreign folders and any generation containing a source now unavailable.
std::vector<Snapshot> previous_backups(const fs::path &target, uint32_t app_id, const Json &sources)
{
    std::vector<Snapshot> result;
    for (const auto &entry : fs::directory_iterator(target)) {
        const auto &path = entry.path();
        const auto name = path.filename().u8string();
        const bool partial = name.rfind(".partial-", 0) == 0;
        if ((!partial && name.size() != 23) || !entry.is_directory() || link_or_junction(path)) continue;
        const auto meta = read_manifest(path, app_id);
        if (meta.is_null()) continue;
        const auto created = meta["created_ms"].get<int64_t>();
        const auto manual = meta["manual"].get<bool>();
        if (partial) {
            // The exclusive directory lock proves that this is not in use.
            // Reclaim only staging directories we marked before copying.
            if (name == ".partial-" + std::to_string(created) && (!manual || !meta.contains("sources"))) {
                remove_snapshot(path);
            }
            continue;
        }
        if (manual || meta["folder"] != name ||
            !meta.contains("sources") || !meta["sources"].is_object() || meta["sources"].empty()) continue;
        bool covered = true;
        for (const auto &source : meta["sources"].items()) {
            if (!sources.contains(source.key()) || sources[source.key()] != source.value()) covered = false;
        }
        if (covered) result.push_back({path, created});
    }
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) { return a.created > b.created; });
    return result;
}

bool prune(const Options &options, const fs::path &target, uint32_t app_id, const Json &sources, int64_t newest)
{
    auto backups = previous_backups(target, app_id, sources);
    // Clock rollback or an unreadable new manifest: never discard the just-published copy.
    if (backups.empty() || backups.front().created != newest) return false;
    const auto limit = options.mode == Mode::overwrite ? 1u : (std::max)(1u, options.max_backups);
    std::set<int> days, weeks, months;
    bool ok = true;
    for (size_t i = 0; i < backups.size(); ++i) {
        const auto &backup = backups[i];
        bool keep = i < limit;
        if (options.mode == Mode::smart) {
            // Keep the most recent snapshot of each distinct calendar period.
            auto time = local_time(backup.created);
            const int month = time.tm_year * 12 + time.tm_mon;
            const int day = time.tm_year * 366 + time.tm_yday;
            time.tm_mday -= (time.tm_wday + 6) % 7; // Monday
            time.tm_hour = 12;
            time.tm_isdst = -1;
            if (std::mktime(&time) == std::time_t(-1)) return false;
            const int week = time.tm_year * 366 + time.tm_yday;
            if (days.size() < options.keep_daily && days.insert(day).second) keep = true;
            if (weeks.size() < options.keep_weekly && weeks.insert(week).second) keep = true;
            if (months.size() < options.keep_monthly && months.insert(month).second) keep = true;
        }
        if (!keep && !remove_snapshot(backup.path)) ok = false;
    }
    return ok;
}

Status snapshot(const Options &options, uint32_t app_id, bool manual, int64_t created,
                const std::atomic<uint64_t> &batch, uint64_t sequence)
{
    const auto id = std::to_string(app_id);
    const auto base = options.destination.empty() ? options.saves / "Backup" : options.destination;
    if (!app_id || !options.saves.is_absolute() || !base.is_absolute()) return Status::failed;
    const auto target = base / id;
    const auto sources = resolve_sources(options, id, target);
    auto files = inventory(sources, !manual);
    if (files.empty()) return Status::empty;

    fs::create_directories(target);
    if (link_or_junction(target)) return Status::failed;
    DirectoryLock lock(target);
    if (!lock.locked()) return Status::failed;

    if (!manual) {
        if (unchanged(target, app_id, sources, files)) {
            if (sequence != batch.load()) return Status::waiting;
            return Status::unchanged;
        }
        auto full = inventory(sources);
        // A game may write while we are comparing. Retry rather than
        // publishing a different generation, especially an auxiliary-only one.
        for (const auto &[relative, file] : files) {
            const auto found = full.find(relative);
            if (found == full.end() || !(found->second == file)) return Status::failed;
        }
        files = std::move(full);
    }

    fs::path final_path, staging;
    for (;;) {
        final_path = target / folder_name(created, manual);
        staging = target / (".partial-" + std::to_string(created));
        if (!fs::exists(final_path) && fs::create_directory(staging)) break;
        ++created;
    }
    struct Cleanup {
        fs::path path;
        ~Cleanup() { if (!path.empty()) { std::error_code ec; fs::remove_all(path, ec); } }
    } cleanup{staging};

    Json info = {
        {"format", format}, {"app_id", app_id}, {"manual", manual}, {"created_ms", created},
        {"folder", final_path.filename().u8string()}
    };
    if (!atomic_file::write(staging / manifest, info.dump(2))) return Status::failed;
    Json paths = Json::object();
    for (const auto &[relative, file] : files) {
        if (sequence != batch.load()) return Status::waiting;
        if (!copy_verified(file, staging / relative)) return Status::failed;
    }
    for (const auto &[key, source] : sources) {
        if (fs::exists(staging / fs::u8path(key))) paths[key] = source.u8string();
    }
    info["sources"] = paths;
    info["files"] = files.size();
    if (!manual) info["progress"] = progress_index(files);
    auto contents = info.dump(2);
    // Keep large snapshots readable under the existing manifest size limit.
    if (contents.size() > max_manifest_size) {
        info.erase("progress");
        contents = info.dump(2);
    }
    if (!atomic_file::write(staging / manifest, contents)) return Status::failed;
    // A save can span several files. Recheck the whole set, including files
    // created, deleted or renamed after the first directory walk.
    if (resolve_sources(options, id, target) != sources || inventory(sources) != files) return Status::failed;
    if (sequence != batch.load()) return Status::waiting;

    fs::rename(staging, final_path);
    cleanup.path.clear();
    if (!manual) {
        try {
            if (!prune(options, target, app_id, paths, created)) return Status::cleanup_failed;
        } catch (...) {
            return Status::cleanup_failed;
        }
    }
    return Status::saved;
}
} // namespace

Manager::Manager(Options options, LaunchHistory *history)
    : options(std::move(options)), history(history) {}

void Manager::session(uint32_t id, Clock::time_point now)
{
    std::lock_guard lock(mutex);
    if (id == app_id) return;
    app_id = id;
    manual_confirmation_until = (Clock::time_point::min)();
    fallback = now + seconds(10);
    if (!id) {
        rendered = false;
        manual_pending = false;
        write_batch(false);
        if (state == Status::waiting) state = Status::idle;
    }
}

void Manager::request_manual()
{
    std::lock_guard lock(mutex);
    if (!options.enabled || !app_id || state == Status::running) return;
    manual_pending = true;
    manual_confirmation_until = (Clock::time_point::min)();
    state = Status::waiting;
}

bool Manager::manual_saved_recently(Clock::time_point now)
{
    std::lock_guard lock(mutex);
    return now < manual_confirmation_until;
}

void Manager::write_batch(bool begin)
{
    // Begin/End calls are serialized by the client's global mutex.
    if (bool(batch.load() & 1u) != begin) ++batch;
}

void Manager::tick(Clock::time_point now, system_clock::time_point timestamp)
{
    std::unique_lock lock(mutex);
    if (!options.enabled || !app_id || state == Status::running) return;
    if (!automatic_started && history && history->count(app_id)) automatic_started = true;
    const bool automatic = !automatic_started && (rendered.load(std::memory_order_relaxed) || now >= fallback);
    if (!manual_pending && !automatic) return;
    const auto sequence = batch.load();
    if (sequence & 1u) { state = Status::waiting; return; }

    const auto id = app_id;
    const bool manual = manual_pending;
    manual_pending = false;
    state = Status::running;
    lock.unlock();

    const auto created = duration_cast<milliseconds>(timestamp.time_since_epoch()).count();
    Status result = Status::failed;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (attempt) std::this_thread::sleep_for(milliseconds(250));
        if (batch.load() != sequence) { result = Status::waiting; break; }
        try {
            result = snapshot(options, id, manual, created, batch, sequence);
            if (result != Status::failed) break;
        } catch (...) {
            // A file may temporarily be locked or renamed while saving.
        }
    }

    lock.lock();
    if (result == Status::waiting) {
        manual_pending = manual && app_id == id;
    } else if (manual) {
        // Start the confirmation after publishing the snapshot, even for slow drives.
        if (result == Status::saved && app_id == id)
            manual_confirmation_until = Clock::now() + seconds(3);
    } else {
        automatic_started = true;
        if (history && (result == Status::saved || result == Status::unchanged || result == Status::cleanup_failed)) {
            history->insert(id);
        }
    }
    state = result;
}

} // namespace save_backup

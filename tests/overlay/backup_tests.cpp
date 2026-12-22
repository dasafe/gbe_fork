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
#include <cassert>
#include <chrono>
#include <ctime>
#include <iostream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace save_backup;
using namespace std::chrono;
using Wall = system_clock;
using Time = Manager::Clock::time_point;

namespace {
constexpr uint32_t app = 123456;
const Time start{};
const std::string app_name = std::to_string(app);

Wall::time_point at(int month, int day, int hour = 12)
{
    std::tm time{};
    time.tm_year = 125;
    time.tm_mon = month - 1;
    time.tm_mday = day;
    time.tm_hour = hour;
    time.tm_isdst = -1;
    return Wall::from_time_t(std::mktime(&time));
}

void write_file(const fs::path &path, const std::string &bytes)
{
    fs::create_directories(path.parent_path());
    assert(atomic_file::write(path, bytes));
}

Status finish(Manager &manager, Wall::time_point stamp, Time now = start)
{
    const auto deadline = steady_clock::now() + seconds(15);
    do {
        manager.tick(now, stamp);
        const auto status = manager.status();
        if (status != Status::running && status != Status::waiting) return status;
        std::this_thread::sleep_for(milliseconds(2));
    } while (steady_clock::now() < deadline);
    assert(false && "backup did not finish");
    return Status::failed;
}

Status automatic(const Options &options, Wall::time_point stamp)
{
    Manager manager(options);
    manager.session(app, start);
    manager.frame();
    return finish(manager, stamp);
}

std::vector<fs::path> backups(const fs::path &folder, bool manual = false)
{
    std::vector<fs::path> result;
    for (const auto &entry : fs::directory_iterator(folder)) {
        if (!entry.is_directory()) continue;
        const auto name = entry.path().filename().u8string();
        assert(name.find(".partial-") != 0);
        if ((name.find("_manual") != std::string::npos) == manual) result.emplace_back(entry.path());
    }
    std::sort(result.begin(), result.end());
    return result;
}

void triggers_and_sources(const fs::path &root)
{
    const auto saves = root / "GSE Saves";
    const auto source = saves / app_name;
    const auto target = saves / "Backup" / app_name;
    const auto external = root / fs::u8path(u8"Partidas de prueba 日本語");
    const auto name = fs::u8path(u8"perfil/Partida_ñ.sav");
    const std::string bytes = std::string("abc\0def", 7) + std::string(100000, '\x7f');
    write_file(source / "remote" / name, bytes);
    write_file(source / "stats" / "count", "42");
    write_file(source / "achievements.json", "{}");
    write_file(source / ".gse-tmp-1-1234-0", "incomplete");
    write_file(source / "remote" / "real.tmp-1-2-3", "real save");
    write_file(saves / "654321" / "other", "another game");
    write_file(saves / "settings" / "configs.user.ini", "not a save");
    write_file(external / "sub" / ".history", "hidden");
    write_file(external / "empty", "");
    write_file(root / "second" / "slot1.sav", "second");
    std::error_code ec;
    fs::create_directory_symlink(saves / "654321", external / "link", ec);

    Options options;
    options.saves = saves;
    options.cloud = {{"dir1", external}, {"dir2", root / "second"}, {"dir3", root / "absent"},
                     {"dir4", external / "sub"}, {"dir5", external}};
    const auto t = at(12, 1);
    assert(automatic(options, t) == Status::idle);
    assert(!fs::exists(target));

    options.enabled = true;
    Manager manager(options);
    manager.tick(start + seconds(60), t);
    assert(manager.status() == Status::idle);
    manager.session(app, start);
    manager.tick(start + seconds(9), t);
    manager.session(0, start + seconds(9));
    manager.tick(start + seconds(30), t);
    assert(!fs::exists(target));
    manager.session(app, start + seconds(31));
    manager.write_batch(true);
    manager.frame();
    manager.tick(start + seconds(32), t);
    assert(manager.status() == Status::waiting && !fs::exists(target));
    manager.write_batch(false);
    assert(finish(manager, t, start + seconds(33)) == Status::saved);
    assert(!manager.manual_saved_recently());
    assert(backups(target).size() == 1);
    const auto original = backups(target).front();
    assert(original.filename().u8string() == "2025-12-01_12-00-00_000");
    assert(atomic_file::read(original / "GSE" / "remote" / name) == bytes);
    assert(atomic_file::read(original / "GSE" / "stats" / "count") == "42");
    assert(atomic_file::read(original / "GSE" / "achievements.json") == "{}");
    assert(!fs::exists(original / "GSE" / ".gse-tmp-1-1234-0"));
    assert(fs::exists(original / "GSE" / "remote" / "real.tmp-1-2-3"));
    assert(!fs::exists(original / "GSE" / "654321") && !fs::exists(original / "GSE" / "settings"));
    assert(atomic_file::read(original / "Cloud" / "dir1" / "sub" / ".history") == "hidden");
    assert(atomic_file::read(original / "Cloud" / "dir1" / "empty") == "");
    assert(!fs::exists(original / "Cloud" / "dir1" / "link"));
    assert(atomic_file::read(original / "Cloud" / "dir2" / "slot1.sav") == "second");
    assert(!fs::exists(original / "Cloud" / "dir3") && !fs::exists(root / "absent"));
    assert(!fs::exists(original / "Cloud" / "dir4") && !fs::exists(original / "Cloud" / "dir5"));
    assert(fs::is_regular_file(original / "manifest.json"));

    write_file(source / "stats" / "count", "99");
    manager.frame();
    assert(finish(manager, t + hours(2), start + hours(2)) == Status::saved);
    assert(atomic_file::read(original / "GSE" / "stats" / "count") == "42");
    for (int i = 0; i < 2; ++i) {
        manager.request_manual();
        assert(!manager.manual_saved_recently());
        assert(finish(manager, t) == Status::saved);
        assert(manager.manual_saved_recently());
        assert(!manager.manual_saved_recently(steady_clock::now() + seconds(3)));
    }
    manager.session(0);
    assert(!manager.manual_saved_recently());
    const auto manual = backups(target, true);
    assert(manual.size() == 2 && backups(target).size() == 1);
    assert(manual[0].filename().u8string() == "2025-12-01_12-00-00_000_manual");
    assert(atomic_file::read(manual[1] / "GSE" / "stats" / "count") == "99");

    // Without an overlay the fallback requires a live client for ten seconds.
    Manager fallback(options);
    fallback.session(app, start);
    fallback.tick(start + milliseconds(9999), t + hours(3));
    assert(fallback.status() == Status::idle);
    assert(finish(fallback, t + hours(3), start + seconds(10)) == Status::saved);
    assert(!fs::exists(original));
    assert(backups(target).size() == 1 && backups(target, true) == manual);

    // Loss of an external drive must not erase the only copy of its saves.
    fs::rename(root / "second", root / "disconnected");
    assert(automatic(options, t + hours(4)) == Status::saved);
    assert(backups(target).size() == 2);
    fs::rename(root / "disconnected", root / "second");
    assert(automatic(options, t + hours(5)) == Status::saved);
    assert(backups(target).size() == 1 && backups(target, true) == manual);

    options.mode = Mode::rotation;
    options.max_backups = 2;
    for (int i = 6; i <= 8; ++i) {
        write_file(source / "stats" / "count", std::to_string(i));
        assert(automatic(options, t + hours(i)) == Status::saved);
    }
    assert(backups(target).size() == 2 && backups(target, true) == manual);
    assert(backups(target).front().filename().u8string() == "2025-12-01_19-00-00_000");
    options.mode = Mode::smart;
    options.max_backups = 1;
    options.keep_daily = options.keep_weekly = options.keep_monthly = 0;
    write_file(source / "stats" / "count", "9");
    assert(automatic(options, t + hours(9)) == Status::saved);
    assert(backups(target).size() == 1 && backups(target, true) == manual);
}

void progress_changes(const fs::path &root)
{
    Options options;
    options.enabled = true;
    options.saves = root / "saves";
    options.mode = Mode::rotation;
    options.max_backups = 3;
    const auto source = options.saves / app_name;
    const auto target = options.saves / "Backup" / app_name;
    const auto cloud = root / "external";
    options.cloud["dir1"] = cloud;
    const auto slot = source / "remote" / fs::u8path(u8"perfil/partida_ñ.sav");
    const auto level = cloud / "slots" / "level1";
    const auto t = at(5, 1);

    // The first automatic backup needs at least one progress file.
    write_file(source / "playtime.txt", "30");
    write_file(source / "screenshots" / "one.png", "one");
    assert(automatic(options, t) == Status::empty);
    assert(!fs::exists(target));
    write_file(slot, "save 1");
    write_file(level, "level A");
    assert(automatic(options, t) == Status::saved);
    const auto initial = backups(target);
    assert(initial.size() == 1);
    const auto manifest = initial.front() / "manifest.json";
    const auto before = *atomic_file::read(manifest);
    assert(before.find("GSE/remote/perfil/") != std::string::npos);
    assert(before.find("Cloud/dir1/slots/level1") != std::string::npos);
    assert(before.find("playtime.txt") == std::string::npos);

    write_file(source / "playtime.txt", "100");
    write_file(source / "playtime_sessions.json", "{}");
    write_file(source / "logs" / "debug.log", "diagnostics");
    write_file(source / "settings" / "configs.user.ini", "updated");
    write_file(source / "screenshots" / "two.png", "two");
    fs::remove(source / "screenshots" / "one.png");
    assert(automatic(options, t + hours(1)) == Status::unchanged);

    // Rewritten with identical bytes. Force distinct timestamps even on
    // filesystems with coarse write times so the byte comparison must run.
    const auto old_time = fs::last_write_time(slot);
    write_file(slot, "save 1");
    fs::last_write_time(slot, old_time + seconds(10));
    assert(automatic(options, t + hours(2)) == Status::unchanged);
    assert(backups(target) == initial);
    assert(atomic_file::read(manifest) == before);

    Manager manual(options);
    manual.session(app, start);
    manual.request_manual();
    assert(finish(manual, t + hours(3)) == Status::saved);
    assert(backups(target, true).size() == 1);

    // A real same-size change is still detected even if a newer manual
    // backup already contains those bytes.
    write_file(slot, "save 2");
    fs::last_write_time(slot, old_time + seconds(20));
    manual.request_manual();
    assert(finish(manual, t + hours(4)) == Status::saved);
    const auto pinned = backups(target, true);
    assert(pinned.size() == 2);
    assert(automatic(options, t + hours(5)) == Status::saved);
    const auto second = backups(target).back();
    assert(atomic_file::read(second / "GSE" / "playtime.txt") == "100");
    assert(atomic_file::read(second / "GSE" / "screenshots" / "two.png") == "two");

    // Size, path set, and byte differences each trigger a new generation.
    const auto level_time = fs::last_write_time(level);
    write_file(level, "level ABC");
    fs::last_write_time(level, level_time);
    assert(automatic(options, t + hours(6)) == Status::saved);
    const auto three = backups(target);
    assert(three.size() == 3);
    for (int i = 7; i <= 10; ++i) assert(automatic(options, t + hours(i)) == Status::unchanged);
    assert(backups(target) == three);
    LaunchHistory history;
    Manager no_changes(options, &history);
    no_changes.session(app, start);
    no_changes.frame();
    assert(finish(no_changes, t + hours(10)) == Status::unchanged);
    assert(history.count(app) == 1);
    fs::rename(level, cloud / "slots" / "renamed");
    Manager reinitialized(options, &history);
    reinitialized.session(app, start);
    reinitialized.frame();
    reinitialized.tick(start + seconds(20), t + hours(11));
    assert(backups(target) == three);
    assert(automatic(options, t + hours(11)) == Status::saved);
    assert(!fs::exists(initial.front()) && backups(target).size() == 3);
    write_file(source / "achievements.json", R"({"earned":true})");
    assert(automatic(options, t + hours(12)) == Status::saved);
    write_file(source / "stats" / "coins", "25");
    assert(automatic(options, t + hours(13)) == Status::saved);
    fs::remove(slot);
    assert(automatic(options, t + hours(14)) == Status::saved);
    assert(automatic(options, t + hours(15)) == Status::unchanged);
    assert(backups(target).size() == 3 && backups(target, true) == pinned);
}

void legacy_and_missing_data(const fs::path &root)
{
    Options options;
    options.enabled = true;
    options.saves = root / "saves";
    const auto target = options.saves / "Backup" / app_name;
    const auto cloud = root / "cloud";
    options.cloud["dir1"] = cloud;
    write_file(cloud / "profile", "old save");
    assert(automatic(options, at(7, 1)) == Status::saved);
    const auto original = backups(target).front();
    const auto path = original / "manifest.json";
    auto legacy = nlohmann::json::parse(*atomic_file::read(path));
    assert(legacy.erase("progress") == 1);
    write_file(path, legacy.dump());
    assert(automatic(options, at(7, 2)) == Status::unchanged);
    assert(fs::exists(original));
    assert(atomic_file::read(path) == legacy.dump());
    write_file(cloud / "profile", "new progress");
    assert(automatic(options, at(7, 3)) == Status::saved);
    const auto fresh = backups(target).front();
    fs::remove(fresh / "Cloud" / "dir1" / "profile");
    assert(automatic(options, at(7, 4)) == Status::saved);
    const auto restored = backups(target).front() / "Cloud" / "dir1" / "profile";
    assert(atomic_file::read(restored) == "new progress");
    write_file(restored, "truncated");
    assert(automatic(options, at(7, 5)) == Status::saved);
    assert(atomic_file::read(backups(target).front() / "Cloud" / "dir1" / "profile") == "new progress");
}

void client_restart(const fs::path &root)
{
    Options options;
    options.enabled = true;
    options.saves = root / "saves";
    options.mode = Mode::rotation;
    const auto source = options.saves / app_name / "remote" / "slot";
    const auto target = options.saves / "Backup" / app_name;
    write_file(source, "first");
    LaunchHistory history;
    {
        Manager first(options, &history);
        first.session(app, start);
        first.frame();
        assert(finish(first, at(1, 1)) == Status::saved);
    }
    write_file(source, "second");
    Manager restarted(options, &history);
    restarted.session(app, start);
    restarted.frame();
    restarted.tick(start + seconds(20), at(1, 2));
    assert(backups(target).size() == 1);
    restarted.request_manual();
    assert(finish(restarted, at(1, 2)) == Status::saved);
    assert(atomic_file::read(backups(target, true).front() / "GSE" / "remote" / "slot") == "second");
}

void retention(const fs::path &root)
{
    Options options;
    options.enabled = true;
    options.saves = root / "saves";
    options.destination = root / "custom";
    options.cloud["dir1"] = root / "external";
    const auto target = options.destination / app_name;
    write_file(root / "external" / "data", "cloud only");
    options.mode = Mode::smart;
    options.max_backups = 1;
    options.keep_daily = options.keep_weekly = options.keep_monthly = 2;
    for (auto time : {at(11, 12), at(11, 30), at(12, 1), at(12, 5), at(12, 9), at(12, 10), at(12, 10, 13)}) {
        write_file(root / "external" / "data", std::to_string(Wall::to_time_t(time)));
        assert(automatic(options, time) == Status::saved);
    }
    const auto kept = backups(target);
    assert(kept.size() == 4);
    assert(kept[0].filename().u8string() == "2025-11-30_12-00-00_000"); // previous month
    assert(kept[1].filename().u8string() == "2025-12-05_12-00-00_000"); // previous week
    assert(kept[2].filename().u8string() == "2025-12-09_12-00-00_000"); // previous day
    assert(kept[3].filename().u8string() == "2025-12-10_13-00-00_000");
    assert(!fs::exists(options.saves));
    const auto other = target / "2025-10-10_12-00-00_000";
    const auto damaged = target / "2025-11-11_12-00-00_000";
    write_file(other / "manifest.json", *atomic_file::read(kept[0] / "manifest.json"));
    write_file(damaged / "manifest.json", "{");
    write_file(target / "unrelated" / "game.bin", "unrelated");
    const auto previous = duration_cast<milliseconds>(at(11, 30).time_since_epoch()).count();
    const auto partial = target / (".partial-" + std::to_string(previous));
    write_file(partial / "manifest.json", *atomic_file::read(kept[0] / "manifest.json"));
    write_file(partial / "GSE" / "remote" / "slot", "incomplete");
    write_file(target / ".partial-1" / "test", "unrelated");
    options.mode = Mode::overwrite;
    write_file(root / "external" / "data", "new progress");
    assert(automatic(options, at(12, 11)) == Status::saved);
    for (const auto &folder : kept) assert(!fs::exists(folder));
    assert(!fs::exists(partial));
    assert(fs::is_regular_file(target / ".partial-1" / "test"));
    assert(fs::exists(other) && fs::exists(damaged) && fs::exists(target / "unrelated" / "game.bin"));
}

void failures(const fs::path &root)
{
    Options options;
    options.enabled = true;
    options.saves = root / "saves";
    const auto source = options.saves / app_name;
    const auto target = options.saves / "Backup" / app_name;
    const auto slot = source / "remote" / "slot";
    assert(automatic(options, at(1, 1)) == Status::empty);
    Manager manual(options);
    manual.session(app, start);
    manual.request_manual();
    assert(finish(manual, at(1, 1)) == Status::empty);
    assert(!manual.manual_saved_recently());
    assert(!fs::exists(target));
    write_file(slot, "last save");
    assert(automatic(options, at(1, 1)) == Status::saved);
    const auto saved = backups(target);
    assert(saved.size() == 1);

#ifdef _WIN32
    // The metadata fast path can skip a locked, unchanged file. A changed
    // file that cannot be read must still fail without replacing the backup.
    HANDLE unchanged = CreateFileW(slot.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(unchanged != INVALID_HANDLE_VALUE);
    assert(automatic(options, at(1, 2)) == Status::unchanged);
    CloseHandle(unchanged);
    write_file(slot, "last save changed");
    HANDLE handle = CreateFileW(slot.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(handle != INVALID_HANDLE_VALUE);
    assert(!atomic_file::write(slot, "replacement"));
    assert(automatic(options, at(1, 2)) == Status::failed);
    CloseHandle(handle);
    assert(atomic_file::read(slot) == "last save changed");
    assert(backups(target) == saved);
#endif
    options.destination = source / "bad";
    assert(automatic(options, at(1, 3)) == Status::failed);
    Manager invalid(options);
    invalid.session(app, start);
    invalid.request_manual();
    assert(finish(invalid, at(1, 3)) == Status::failed);
    assert(!invalid.manual_saved_recently());
    assert(!fs::exists(options.destination));
    options.destination.clear();
    options.cloud["../escape"] = source;
    assert(automatic(options, at(1, 4)) == Status::failed);
    options.cloud.clear();
    fs::remove(slot);
    assert(automatic(options, at(1, 5)) == Status::empty);
    assert(backups(target) == saved);
    assert(atomic_file::read(saved.front() / "GSE" / "remote" / "slot") == "last save");
}
} // namespace

int main()
{
    const auto root = fs::current_path() / ("backup-tests-" + std::to_string(steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    triggers_and_sources(root / "triggers");
    progress_changes(root / "progress-changes");
    legacy_and_missing_data(root / "legacy");
    client_restart(root / "client-restart");
    retention(root / "retention");
    failures(root / "failures");
    fs::remove_all(root);
    std::cout << "Save backup tests passed\n";
}

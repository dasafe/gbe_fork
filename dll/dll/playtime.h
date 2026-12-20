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

#pragma once

#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>

struct PlaytimeOptions {
    bool record_total = false;
    bool pause_total = false;
    bool pause_session = false;
    bool record_last_duration = false;
    bool record_last_date = false;
    bool record_count = false;
    unsigned minimum_minutes = 0;
    bool history_enabled() const { return record_last_duration || record_last_date || record_count; }
};

struct PlaytimeSnapshot {
    uint64_t total = 0, session = 0, active = 0, paused = 0;
    uint64_t sessions = 0;
    std::optional<uint64_t> last_duration;
    std::optional<std::time_t> last_date;
    unsigned focus_changes = 0;
    bool qualifies = false;
    bool storage_error = false;
};

class PlaytimeCounter {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    static bool game_focused();
    PlaytimeCounter(std::filesystem::path folder, PlaytimeOptions options,
                    bool focused = game_focused(), Time now = Clock::now(),
                    std::time_t start = std::time(nullptr));
    ~PlaytimeCounter();

    // Render and background threads share the same focus transitions. Only the
    // background thread checkpoints to disk, even when the overlay is hidden.
    PlaytimeSnapshot observe(bool focused = game_focused(), Time now = Clock::now());
    void tick(bool focused = game_focused(), Time now = Clock::now());
    void finish(Time now = Clock::now());

private:
    PlaytimeOptions options;
    std::filesystem::path directory;
    std::time_t started;
    Time last_tick, last_save;
    Clock::duration active{}, paused{};
    bool had_focus;
    unsigned focus_changes = 0;
    bool finished = false;
    std::mutex mutex;
    std::mutex writer;

    PlaytimeSnapshot previous;
    std::optional<std::string> total_source, history_source;
    bool total_writable = true, history_writable = true;
    bool qualified_saved = false;
    bool write_error = false;

    void load();
    void save(const PlaytimeSnapshot &snapshot);
    PlaytimeSnapshot advance(bool focused, Time now);
};

std::string playtime_duration(uint64_t seconds);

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

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>

namespace save_backup {

enum class Mode { overwrite, rotation, smart };

struct Options {
    bool enabled = false;
    std::filesystem::path saves, destination;
    std::map<std::string, std::filesystem::path> cloud;
    Mode mode = Mode::overwrite;
    unsigned max_backups = 10;
    unsigned keep_daily = 7, keep_weekly = 4, keep_monthly = 3;
};

enum class Status { idle, waiting, running, saved, unchanged, empty, failed, cleanup_failed };

// Shared by successive client instances in the same game process. Only the
// single backup worker accesses this set, including across API restarts.
using LaunchHistory = std::set<uint32_t>;

// tick() runs on the dedicated backup worker. Rendering and API callbacks
// never hold the state mutex during file I/O.
class Manager {
public:
    using Clock = std::chrono::steady_clock;
    explicit Manager(Options options, LaunchHistory *history = nullptr);

    void session(uint32_t app_id, Clock::time_point now = Clock::now());
    void frame() { rendered.store(true, std::memory_order_relaxed); }
    void tick(Clock::time_point now = Clock::now(),
              std::chrono::system_clock::time_point timestamp = std::chrono::system_clock::now());
    void request_manual();
    bool manual_saved_recently(Clock::time_point now = Clock::now());
    Status status() const { return state.load(); }
    void write_batch(bool begin);

private:
    const Options options;
    LaunchHistory *const history;
    std::mutex mutex;
    uint32_t app_id = 0;
    Clock::time_point fallback{};
    std::atomic<bool> rendered{false};
    bool automatic_started = false;
    bool manual_pending = false;
    Clock::time_point manual_confirmation_until = (Clock::time_point::min)();
    std::atomic<Status> state{Status::idle};
    // An odd sequence means a batch is open. An even but changed sequence
    // means a whole batch happened while we were copying.
    std::atomic<uint64_t> batch{0};
};

} // namespace save_backup

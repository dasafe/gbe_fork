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

#include "dll/playtime.h"
#include "common_helpers/atomic_file.hpp"
#include <charconv>
#include <cstdio>
#include <limits>

namespace {
constexpr auto total_file = "playtime.txt";

uint64_t seconds(PlaytimeCounter::Clock::duration d)
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(d).count());
}

uint64_t add(uint64_t a, uint64_t b)
{
    constexpr auto max_value = (std::numeric_limits<uint64_t>::max)();
    return a > max_value - b ? max_value : a + b;
}

bool load_source(const std::filesystem::path &path, std::optional<std::string> &value)
{
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return !ec;
    if (std::filesystem::file_size(path, ec) > 65536 || ec) return false;
    value = atomic_file::read(path);
    return value.has_value();
}

bool store(const std::filesystem::path &path, std::optional<std::string> &source, std::string bytes)
{
    if (source == bytes) return true;
    if (!atomic_file::write(path, bytes, source.has_value(), source ? &*source : nullptr)) return false;
    source = std::move(bytes);
    return true;
}
}

std::string playtime_duration(uint64_t value)
{
    char formatted[48]{};
    std::snprintf(formatted, sizeof(formatted), "%02llu:%02u:%02u",
        static_cast<unsigned long long>(value / 3600),
        static_cast<unsigned>((value / 60) % 60), static_cast<unsigned>(value % 60));
    return formatted;
}

bool PlaytimeCounter::game_focused()
{
#ifdef _WIN32
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    return fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId();
#else
    return true;
#endif
}

PlaytimeCounter::PlaytimeCounter(std::filesystem::path folder, PlaytimeOptions config,
                                 bool focused, Time now)
    : options(config), directory(std::move(folder)),
      last_tick(now), last_save(now), had_focus(focused)
{
    if (options.record_total && !directory.empty()) load();
}

PlaytimeCounter::~PlaytimeCounter()
{
    finish();
}

void PlaytimeCounter::load()
{
    total_writable = load_source(directory / total_file, total_source);
    if (total_source) {
        const auto first = total_source->find_first_not_of(" \t\r\n");
        const auto end = total_source->find_last_not_of(" \t\r\n") + 1;
        total_writable = false;
        if (first != std::string::npos) {
            uint64_t value{};
            const auto *data = total_source->data();
            const auto parsed = std::from_chars(data + first, data + end, value);
            total_writable = parsed.ec == std::errc{} && parsed.ptr == data + end;
            if (total_writable) initial_total = value;
        }
    }
}

PlaytimeSnapshot PlaytimeCounter::advance(bool focused, Time now)
{
    if (!finished && now >= last_tick) {
        // Charge the elapsed interval to the previous focus state. Neither
        // bucket loses fractions when the user repeatedly switches windows.
        (had_focus ? active : paused) += now - last_tick;
        last_tick = now;
        if (had_focus != focused) ++focus_changes;
        had_focus = focused;
    }
    const auto elapsed = seconds(active + paused);
    const auto foreground = seconds(active);
    PlaytimeSnapshot snapshot;
    snapshot.session = options.pause_session ? foreground : elapsed;
    snapshot.total = add(initial_total, options.pause_total ? foreground : elapsed);
    snapshot.focus_changes = focus_changes;
    snapshot.storage_error = !total_writable || write_error;
    return snapshot;
}

PlaytimeSnapshot PlaytimeCounter::observe(bool focused, Time now)
{
    std::lock_guard lock(mutex);
    return advance(focused, now);
}

void PlaytimeCounter::tick(bool focused, Time now)
{
    std::lock_guard io_lock(writer);
    PlaytimeSnapshot snapshot;
    {
        std::lock_guard lock(mutex);
        if (finished) return;
        snapshot = advance(focused, now);
        if (!options.record_total || directory.empty()) return;
        if (now - last_save < std::chrono::seconds(15)) return;
        last_save = now;
    }
    save(snapshot);
}

void PlaytimeCounter::finish(Time now)
{
    std::lock_guard io_lock(writer);
    PlaytimeSnapshot snapshot;
    {
        std::lock_guard lock(mutex);
        if (finished) return;
        snapshot = advance(had_focus, now);
        finished = true;
    }
    if (options.record_total && !directory.empty()) save(snapshot);
}

void PlaytimeCounter::save(const PlaytimeSnapshot &snapshot)
{
    if (!total_writable || snapshot.total == initial_total) return;
    bool ok;
    try {
        ok = store(directory / total_file, total_source, std::to_string(snapshot.total));
    } catch (const std::exception &) {
        ok = false;
    }
    std::lock_guard lock(mutex);
    write_error = !ok;
}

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
#include "json/json.hpp"
#include <charconv>
#include <cstdio>
#include <limits>

namespace {
constexpr auto total_file = "playtime.txt";
constexpr auto history_file = "playtime_sessions.json";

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
                                 bool focused, Time now, std::time_t start)
    : options(config), directory(std::move(folder)), started(start),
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
            if (total_writable) previous.total = value;
        }
    }
    if (!options.history_enabled()) return;
    history_writable = load_source(directory / history_file, history_source);
    if (!history_source) return;
    const auto json = nlohmann::json::parse(*history_source, nullptr, false);
    history_writable = json.is_object();
    for (const char *key : {"sessions", "last_duration", "last_date"}) {
        if (json.contains(key) && !json.at(key).is_number_unsigned()) history_writable = false;
    }
    if (!history_writable) return;
    if (options.record_count) previous.sessions = json.value("sessions", uint64_t{});
    if (options.record_last_duration && json.contains("last_duration"))
        previous.last_duration = json.at("last_duration").get<uint64_t>();
    if (options.record_last_date && json.contains("last_date"))
        previous.last_date = json.at("last_date").get<std::time_t>();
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
    auto snapshot = previous;
    snapshot.active = seconds(active);
    snapshot.paused = seconds(paused);
    snapshot.session = options.pause_session ? snapshot.active : seconds(active + paused);
    snapshot.total = add(previous.total, options.pause_total ? snapshot.active : seconds(active + paused));
    snapshot.focus_changes = focus_changes;
    snapshot.qualifies = active >= std::chrono::minutes(options.minimum_minutes);
    if (snapshot.qualifies && options.record_count) snapshot.sessions = add(previous.sessions, 1);
    snapshot.storage_error = !total_writable || !history_writable || write_error;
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
        if (now - last_save < std::chrono::seconds(15) &&
            !(snapshot.qualifies && options.history_enabled() && !qualified_saved)) return;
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
    bool ok = true;
    try {
        if (total_writable && snapshot.total != previous.total)
            ok = store(directory / total_file, total_source, std::to_string(snapshot.total));
        if (history_writable && options.history_enabled() && snapshot.qualifies) {
            // Derive every checkpoint from the original count. The current
            // session never replaces the previous session in the open overlay.
            auto history = history_source ? nlohmann::json::parse(*history_source) : nlohmann::json::object();
            if (options.record_count) history["sessions"] = snapshot.sessions;
            if (options.record_last_duration) history["last_duration"] = snapshot.session;
            if (options.record_last_date) history["last_date"] = started;
            ok = store(directory / history_file, history_source, history.dump(2)) && ok;
        }
    } catch (const std::exception &) {
        ok = false;
    }
    if (snapshot.qualifies) qualified_saved = true;
    std::lock_guard lock(mutex);
    write_error = !ok;
}

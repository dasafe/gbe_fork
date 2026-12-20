#include "dll/playtime.h"
#include "common_helpers/atomic_file.hpp"
#include <cassert>

using namespace std::chrono_literals;

int main()
{
    const PlaytimeCounter::Time start{};
    const auto path = std::filesystem::current_path() / "playtime-test";
    assert(std::filesystem::create_directory(path));
    const auto total = path / "playtime.txt";
    const auto history = path / "playtime_sessions.json";
    PlaytimeOptions config{};
    {
        PlaytimeCounter timer(path, config, true, start);
        assert(timer.observe(true, start + 25h).session == 90000);
        assert(playtime_duration(90000) == "25:00:00");
        timer.finish(start + 25h);
        assert(!std::filesystem::exists(total) && !std::filesystem::exists(history));
    }
    config.record_total = config.pause_session = true;
    assert(atomic_file::write(total, "10\r\n"));
    {
        PlaytimeCounter timer(path, config, true, start);
        for (auto now = start; now < start + 300s; now += 3s) {
            timer.tick(false, now + 900ms);
            timer.tick(true, now + 3s);
        }
        auto snapshot = timer.observe(true, start + 300s);
        assert(snapshot.total == 310 && snapshot.active == 90 && snapshot.session == 90 && snapshot.paused == 210);
        timer.finish(start + 301s);
        assert(atomic_file::read(total) == "311" && !std::filesystem::exists(history));
    }
    config.pause_total = true;
    config.minimum_minutes = 10;
    config.record_last_duration = config.record_count = config.record_last_date = true;
    {
        PlaytimeCounter timer(path, config, true, start, 1000);
        timer.tick(false, start + 599s);
        timer.tick(true, start + 620s);
        assert(!std::filesystem::exists(history));
        timer.tick(true, start + 621s);
        const auto snapshot = timer.observe(true, start + 621s);
        assert(snapshot.sessions == 1 && snapshot.qualifies && !snapshot.last_date);
        timer.tick(true, start + 650s);
        timer.finish(start + 652s);
        assert(atomic_file::read(total) == "942");
    }
    const auto saved = atomic_file::read(history);
    {
        PlaytimeCounter timer(path, config, true, start, 3000);
        auto snapshot = timer.observe(true, start + 599s);
        assert(snapshot.sessions == 1 && snapshot.last_date == 1000 && snapshot.last_duration == 631);
        timer.finish(start + 599s);
        assert(atomic_file::read(history) == saved && atomic_file::read(total) == "1541");
    }
    assert(atomic_file::write(total, "12x"));
    assert(atomic_file::write(history, "{"));
    {
        PlaytimeCounter timer(path, config, true, start);
        assert(timer.observe(true, start + 601s).storage_error);
        timer.finish(start + 601s);
        assert(atomic_file::read(total) == "12x" && atomic_file::read(history) == "{");
    }
    assert(std::filesystem::remove(history));
    assert(std::filesystem::remove(total));
    assert(std::filesystem::remove(path));
}

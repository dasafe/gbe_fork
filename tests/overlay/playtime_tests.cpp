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
        assert(snapshot.total == 310 && snapshot.session == 90 && snapshot.focus_changes == 200);
        timer.finish(start + 301s);
        assert(atomic_file::read(total) == "311" && !std::filesystem::exists(history));
    }
    config.pause_total = true;
    config.pause_session = false;
    // The basic counter must leave any history from an older build untouched.
    assert(atomic_file::write(history, "legacy data"));
    {
        PlaytimeCounter timer(path, config, true, start);
        timer.tick(false, start + 14s);
        assert(atomic_file::read(total) == "311");
        timer.tick(false, start + 15s);
        assert(atomic_file::read(total) == "325");
        timer.tick(true, start + 30s);
        const auto snapshot = timer.observe(true, start + 35s);
        assert(snapshot.total == 330 && snapshot.session == 35);
        timer.finish(start + 35s);
        timer.finish(start + 45s);
        assert(atomic_file::read(total) == "330");
        assert(atomic_file::read(history) == "legacy data");
    }
    assert(atomic_file::write(total, "12x"));
    {
        PlaytimeCounter timer(path, config, true, start);
        assert(timer.observe(true, start + 601s).storage_error);
        timer.finish(start + 601s);
        assert(atomic_file::read(total) == "12x" && atomic_file::read(history) == "legacy data");
    }
    assert(std::filesystem::remove(history));
    assert(std::filesystem::remove(total));
    assert(std::filesystem::remove(path));
}

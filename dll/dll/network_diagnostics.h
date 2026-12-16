#pragma once

#include <algorithm>
#include <chrono>
#include <deque>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

// The client and game server share one log but have independent polling state.
// Only pass constant event names and status values here, never SDK payloads.
class NetworkDiagnostics {
    using Clock = std::chrono::steady_clock;
    struct Poll {
        int value{};
        unsigned repeats{};
        Clock::time_point last{};
    };

    // A ticket handle is used only for in-memory matching. The log gets an
    // unrelated sequence number. Keep recent cancelled requests for callbacks
    // that finish after the game cancels the ticket inside the handler.
    struct WebAttempt {
        uint32_t handle;
        uint64_t sequence;
        Clock::time_point queued;
        Clock::time_point delivered{};
        unsigned deliveries{};
        bool cancelled{};
    };
    std::deque<WebAttempt> attempts;
    uint64_t next_attempt{};
    Clock::time_point observe_until{};

    inline static std::mutex log_mutex;
    std::map<std::string_view, Poll> polls;
    std::filesystem::path root;
    uint32_t app{};
    uint32_t eos_app{};
    bool server{};

    template<class Writer>
    void append(const char *source, Writer fields) const
    {
        std::error_code ec;
        const auto dir = root / std::to_string(app);
        std::filesystem::create_directories(dir, ec);
        if (ec) return;
        const auto path = dir / "steamhttp.log";
        const auto length = std::filesystem::file_size(path, ec);
        std::ofstream out(path, !ec && length >= 4 * 1024 * 1024 ? std::ios::trunc : std::ios::app);
        if (!out) return;
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        out << ms / 1000 << " app=" << app << " source=" << source
            << " role=" << (server ? "server" : "client") << " time_ms=" << ms;
        const auto seconds = static_cast<std::time_t>(ms / 1000);
        std::tm local{};
#ifdef _WIN32
        if (localtime_s(&local, &seconds) == 0)
#else
        if (localtime_r(&seconds, &local))
#endif
            out << " local=" << std::put_time(&local, "%Y-%m-%dT%H:%M:%S");
        fields(out);
        out << '\n';
    }

public:
    // Configured once before the SDK interfaces and background worker start.
    void configure(const std::string &save_path, uint32_t id, bool is_server, uint32_t eos_id = 0)
    {
        root = std::filesystem::u8path(save_path);
        app = id;
        server = is_server;
        eos_app = is_server ? 0 : eos_id;
    }

    bool enabled() const { return !root.empty(); }

    bool eos_enabled() const
    {
        if (!enabled() || !eos_app) return false;
        std::lock_guard<std::mutex> lock(log_mutex);
        return app == eos_app;
    }

    void set_app(uint32_t id)
    {
        if (!enabled()) return;
        std::lock_guard<std::mutex> lock(log_mutex);
        app = id;
        polls.clear();
        attempts.clear();
        observe_until = {};
    }

    void web_ticket_queued(uint32_t handle, int result, bool has_data)
    {
        if (!enabled()) return;
        std::lock_guard<std::mutex> lock(log_mutex);
        if (attempts.size() >= 64) attempts.pop_front();
        const auto now = Clock::now();
        attempts.push_back({handle, ++next_attempt, now});
        observe_until = now + std::chrono::seconds(5);
        append("web_ticket", [&](std::ostream &out) {
            out << " attempt=" << next_attempt << " stage=queued result=" << result
                << " has_data=" << has_data << " origin=emulator";
        });
    }

    enum class Stage { dispatch, returned, manual_queue, manual_read, no_listener, removed, expired, cleared, cancel };

    void web_ticket_stage(uint32_t handle, Stage stage)
    {
        if (!enabled()) return;
        std::lock_guard<std::mutex> lock(log_mutex);
        auto it = std::find_if(attempts.rbegin(), attempts.rend(),
            [handle](const WebAttempt &a) { return a.handle == handle; });
        if (it == attempts.rend()) return; // Includes ordinary session tickets.
        auto &a = *it;
        const auto now = Clock::now();
        if (stage == Stage::dispatch || stage == Stage::manual_read) {
            if (a.deliveries == 0) a.delivered = now;
            ++a.deliveries;
        }
        if (stage == Stage::cancel) a.cancelled = true;
        constexpr const char *names[] = {"dispatch", "returned", "manual_queue", "manual_read",
            "no_listener", "removed", "expired", "cleared", "cancel"};
        append("web_ticket", [&](std::ostream &out) {
            out << " attempt=" << a.sequence << " stage=" << names[static_cast<unsigned>(stage)]
                << " elapsed_ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(now - a.queued).count()
                << " deliveries=" << a.deliveries << " cancelled=" << a.cancelled;
            if (a.deliveries)
                out << " since_delivery_ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(now - a.delivered).count();
        });
    }

    bool observing_web_ticket() const
    {
        if (!enabled()) return false;
        std::lock_guard<std::mutex> lock(log_mutex);
        return Clock::now() < observe_until;
    }

    template<class Writer>
    void write(const char *source, Writer fields) const
    {
        if (!enabled()) return;
        std::lock_guard<std::mutex> lock(log_mutex);
        append(source, fields);
    }

    // Repeated frame-by-frame checks should not cause frame-by-frame disk I/O.
    // Always report changes immediately, and never suppress ticket requests.
    template<class T>
    T result(const char *method, T value, bool polling = true)
    {
        if (!enabled()) return value;
        std::lock_guard<std::mutex> lock(log_mutex);
        const int status = static_cast<int>(value);
        unsigned repeats = 0;
        if (polling) {
            const auto now = Clock::now();
            auto [it, first] = polls.try_emplace(method);
            auto &poll = it->second;
            if (!first && poll.value == status && now - poll.last < std::chrono::seconds(2)) {
                ++poll.repeats;
                return value;
            }
            repeats = poll.repeats;
            poll = {status, 0, now};
        }
        append("steam", [&](std::ostream &out) {
            out << " method=" << method << " result=" << status << " origin=emulator";
            if (repeats) out << " prior_repeats=" << repeats;
        });
        return value;
    }
};

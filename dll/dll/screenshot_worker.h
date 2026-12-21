#pragma once

#include <chrono>
#include <condition_variable>
#include <memory>
#include <type_traits>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <utility>

namespace screenshots {

// Started on demand. Jobs own their input and never call Steam, ImGui or the
// renderer. Include the currently running job in the memory budget.
class Worker {
    struct Job {
        std::function<void()> run;
        size_t bytes;
    };
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Job> jobs;
    std::thread thread;
    size_t pending_bytes = 0;
    bool stopping = false;

    void run()
    {
        std::unique_lock lock(mutex);
        for (;;) {
            wake.wait(lock, [&]{ return stopping || !jobs.empty(); });
            if (jobs.empty()) return;
            auto job = std::move(jobs.front());
            jobs.pop_front();
            lock.unlock();
            job.run();
            job.run = {};
            lock.lock();
            pending_bytes -= job.bytes;
        }
    }

public:
    static constexpr size_t budget = 256u * 1024 * 1024;

    enum class Priority { normal, thumbnail, preview };

    template<class Fn>
    auto submit(Fn fn, size_t bytes = 0, Priority priority = Priority::normal)
    {
        using Result = std::invoke_result_t<Fn>;
        std::future<Result> result;
        std::lock_guard lock(mutex);
        // Keep a scroll through a large album from queuing dozens of
        // expensive decodes ahead of a click, a deletion or a state save.
        const auto limit = priority == Priority::thumbnail ? 12u : 48u;
        if (stopping || jobs.size() >= limit || bytes > budget - pending_bytes) return result;
        auto work = std::make_shared<std::packaged_task<Result()>>(std::move(fn));
        if (!thread.joinable()) thread = std::thread([this] { run(); });
        Job job{[work]{ (*work)(); }, bytes};
        if (priority == Priority::preview) jobs.push_front(std::move(job));
        else jobs.push_back(std::move(job));
        pending_bytes += bytes;
        wake.notify_one();
        return work->get_future();
    }

    void stop(bool drain)
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
            if (!drain) jobs.clear();
        }
        wake.notify_one();
        if (thread.joinable()) thread.join();
    }

    ~Worker() { stop(true); }
};

template<class T>
bool ready(const std::future<T> &future)
{
    return future.valid() && future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

} // namespace screenshots

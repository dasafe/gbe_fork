#pragma once

#include <cstdint>
#include <deque>
#include <algorithm>
#include <numeric>
#include <functional>
#include <vector>

class FrameAverage {
    std::deque<uint64_t> samples;
    uint64_t sum = 0;

public:
    void reset() { samples.clear(); sum = 0; }

    void add(int64_t delta_ns, unsigned window_ms, unsigned legacy_frames)
    {
        if (delta_ns <= 0) return;
        // A long gap starts a fresh window. Keep the new measurement so
        // repeated slow frames cannot leave the last good FPS frozen.
        if (delta_ns > 500000000) {
            samples.clear();
            sum = 0;
        }
        samples.push_back(delta_ns);
        sum += delta_ns;
        while (samples.size() > 2000 ||
               (legacy_frames ? samples.size() > legacy_frames :
                samples.size() > 1 && sum > window_ms * 1000000ULL)) {
            sum -= samples.front();
            samples.pop_front();
        }
    }

    double milliseconds() const { return sum ? double(sum) / samples.size() / 1e6 : 0; }
    double fps() const { return sum ? 1e9 * samples.size() / sum : 0; }
};

// FPS equivalent of the mean duration of the slowest 1% of game frames.
// The longer window keeps lows meaningful even at 30 FPS. Select the slowest
// tail only when repainting the number, and never reorder the actual history.
class FrameLows {
    std::deque<int64_t> samples;
    std::vector<int64_t> scratch;
    int64_t total_ns = 0;

public:
    void reset() { samples.clear(); total_ns = 0; }

    void add(int64_t ns)
    {
        if (ns <= 0) return;
        if (ns > 10000000000LL) { reset(); return; }
        samples.push_back(ns);
        total_ns += ns;
        while (samples.size() > 10000 || total_ns > 10000000000LL) {
            total_ns -= samples.front();
            samples.pop_front();
        }
    }

    double fps()
    {
        if (samples.size() < 100) return 0;
        scratch.assign(samples.begin(), samples.end());
        const auto count = (scratch.size() + 99) / 100;
        auto end = scratch.begin() + count;
        std::nth_element(scratch.begin(), end, scratch.end(), std::greater<int64_t>());
        return 1e9 * count / std::accumulate(scratch.begin(), end, int64_t{});
    }
};

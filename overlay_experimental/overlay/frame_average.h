#pragma once

#include <cstdint>
#include <deque>

class FrameAverage {
    std::deque<uint64_t> samples;
    uint64_t sum = 0;

public:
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

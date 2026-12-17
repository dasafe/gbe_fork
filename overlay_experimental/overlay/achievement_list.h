#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace desktop_achievements {

enum class Rarity { common, epic, legendary };

constexpr Rarity rarity(bool unlocked, float percent)
{
    // Unknown (-1) and non-finite values must not receive an accent.
    if (!unlocked || !(percent >= 0.0f && percent <= 10.0f)) return Rarity::common;
    return percent <= 1.0f ? Rarity::legendary : Rarity::epic;
}

struct Highlight {
    float position{}, intensity{}, icon_flash{}, sparkle{};
};

constexpr float smooth_step(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Start on the icon, sustain the light across the frame, then fade before exit.
constexpr Highlight legendary_highlight(float elapsed_ms, float duration_ms)
{
    const float span = (std::min)(duration_ms, 1600.0f);
    if (elapsed_ms <= 0.0f || elapsed_ms >= span) return {};
    const float t = elapsed_ms / span;
    return {
        smooth_step(t),
        smooth_step(t / 0.24f) * smooth_step((1.0f - t) / 0.36f),
        smooth_step(t / 0.20f) * smooth_step((0.55f - t) / 0.35f),
        smooth_step((t - 0.18f) / 0.20f) * smooth_step((0.70f - t) / 0.32f)
    };
}

// Heights vary with wrapping, icon availability, progress and the reveal button.
// Only estimate unvisited rows. Use actual cursor advances once a card is drawn.
struct Rows {
    std::vector<float> offsets;
    float width{}, estimate{};

    void prepare(size_t count, float available, float initial_height)
    {
        if (offsets.size() == count + 1 && width == available && estimate == initial_height) return;
        width = available;
        estimate = initial_height;
        offsets.resize(count + 1);
        for (size_t i = 0; i <= count; ++i) offsets[i] = i * estimate;
    }

    size_t first(float scroll) const
    {
        return std::upper_bound(offsets.begin() + 1, offsets.end(), scroll) - (offsets.begin() + 1);
    }

    // Update all visible boundaries in one pass, then shift the untouched suffix once.
    template<class Draw>
    void visible(float top, float bottom, Draw draw)
    {
        const size_t start = first(top);
        size_t i = start;
        float delta = 0;
        while (i + 1 < offsets.size() && offsets[i] < bottom) {
            const float end = offsets[i] + draw(i, offsets[i]);
            ++i;
            delta = end - offsets[i];
            offsets[i] = end;
        }
        if (delta != 0)
            for (++i; i < offsets.size(); ++i) offsets[i] += delta;
    }
};

struct Order {
    std::vector<size_t> unlocked, locked;
    Rows unlocked_rows, locked_rows;
    bool dirty = true;

    template<class Achievements>
    void refresh(const Achievements &items)
    {
        if (!dirty && unlocked.size() + locked.size() == items.size()) return;
        unlocked.clear();
        locked.clear();
        for (size_t i = 0; i < items.size(); ++i)
            (items[i].achieved ? unlocked : locked).push_back(i);

        std::stable_sort(unlocked.begin(), unlocked.end(), [&](size_t a, size_t b) {
            return items[a].unlock_time > items[b].unlock_time;
        });
        std::stable_sort(locked.begin(), locked.end(), [&](size_t a, size_t b) {
            // Unknown percentages use -1 and sort last.
            return items[a].unlock_percentage > items[b].unlock_percentage;
        });
        unlocked_rows.offsets.clear();
        locked_rows.offsets.clear();
        dirty = false;
    }
};

} // namespace desktop_achievements

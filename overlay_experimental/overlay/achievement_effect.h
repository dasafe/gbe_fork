#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace achievement_effect {

enum class Rarity { common, epic, legendary };

constexpr Rarity rarity(bool unlocked, float percent)
{
    if (!unlocked || !(percent >= 0.0f && percent <= 10.0f)) return Rarity::common;
    return percent <= 1.0f ? Rarity::legendary : Rarity::epic;
}

// Avoid rounding an epic or common achievement down into another tier.
inline std::string percentage_text(float percent)
{
    if (!(percent >= 0.0f && percent <= 100.0f)) return {};
    if (percent == 0) return "0.0%";
    if (percent < 0.1f) return "<0.1%";
    int precision = 1;
    for (const float boundary : {1.0f, 10.0f}) {
        // Include the halfway case. For example, 1.05f is stored just
        // below 1.05 and can round to "1.0%" at one decimal place.
        if (percent <= boundary || percent > boundary + 0.05f) continue;
        if (percent <= boundary + 0.005f) return boundary == 1.0f ? ">1%" : ">10%";
        precision = 2;
    }
    char text[32]{};
    std::snprintf(text, sizeof(text), "%.*f%%", precision, percent);
    return text;
}

// Coordinates relative to the width of the notification. Both renderers use
// the same diagonal and sample the frame where the band intersects its edges.
struct Stop {
    float x;
    uint8_t r, g, b, alpha;
};

inline constexpr std::array<Stop, 7> pearl{{
    {-1.00f, 255, 100, 124,   0},
    {-0.38f, 255, 100, 124,  54},
    {-0.06f, 255, 187, 175,  74},
    { 0.00f, 255, 245, 236, 133},
    { 0.06f, 255, 187, 175,  74},
    { 0.38f, 255, 100, 124,  54},
    { 1.00f, 255, 100, 124,   0}
}};
inline constexpr std::array<Stop, 5> reflection{{
    {-1.00f, 255, 130, 147,   0},
    {-0.36f, 255, 159, 158, 255},
    { 0.00f, 255, 246, 232, 255},
    { 0.36f, 255, 159, 158, 255},
    { 1.00f, 255, 130, 147,   0}
}};

struct Sweep {
    static constexpr float radius = 76.0f / 480.0f;
    static constexpr float slant = 0.18f;
    float center{}, strength{}, pulse{};
    constexpr float at(float row) const { return center + (row - 0.5f) * slant; }
};

inline constexpr int sweep_ms = 700;
inline constexpr int delay_ms = 450;

// Keep the full sweep on short notifications by reducing the initial delay first.
constexpr int delay(int duration_ms)
{
    return std::clamp(duration_ms - sweep_ms, 0, delay_ms);
}

constexpr Sweep legendary_sweep(int elapsed_ms, int duration_ms)
{
    const int span = (std::min)(duration_ms, sweep_ms);
    const int age = elapsed_ms - delay(duration_ms);
    if (age <= 0 || age >= span) return {};
    const float t = float(age) / span;
    const float envelope = 4.0f * t * (1.0f - t);
    return {1.5125f * t - 0.25625f, (std::min)(1.0f, 6.0f * (std::min)(t, 1.0f - t)), envelope * envelope};
}

} // namespace achievement_effect

#ifndef _STEAM_OVERLAY_STATS_H_
#define _STEAM_OVERLAY_STATS_H_

#include <chrono>
#include <cstdint>
#include "frame_average.h"
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "dll/settings.h"
#include "InGameOverlay/ImGui/imgui.h"


class Steam_Overlay_Stats {
private:
    class Settings* settings{};
    
    FrameAverage frame_average{};
    std::optional<std::chrono::steady_clock::time_point> last_frame_timepoint;

    std::chrono::steady_clock::time_point initial_time =
        std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_playtime =
        std::chrono::steady_clock::now();
    std::chrono::steady_clock::duration total_playtime_paused{0};
    std::optional<std::chrono::steady_clock::time_point> playtime_pause_start;
    unsigned active_playtime_hr = 0;
    unsigned active_playtime_min = 0;
    unsigned active_playtime_sec = 0;

    void update_frametime(const std::chrono::steady_clock::time_point &now);
    void update_playtime(const std::chrono::steady_clock::time_point &now);

public:
    ImFont *font = nullptr;
    bool show_fps = false;
    bool show_frametime = false;
    bool show_playtime = false;

    Steam_Overlay_Stats(class Settings* settings);

    bool show_any_stats() const;
    void render_stats(int current_language);
};


#endif // _STEAM_OVERLAY_STATS_H_

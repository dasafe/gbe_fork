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
#include "dll/playtime.h"
#include "InGameOverlay/ImGui/imgui.h"


class Steam_Overlay_Stats {
private:
    class Settings* settings{};
    
    FrameAverage frame_average{};
    FrameLows frame_lows{};
    std::chrono::steady_clock::time_point next_text_refresh{};
    std::string performance_text;
    unsigned last_focus_change = 0;
    int text_language = -1;
    std::optional<std::chrono::steady_clock::time_point> last_frame_timepoint;

    void refresh_performance_text(int current_language);
    void update_frametime(const std::chrono::steady_clock::time_point &now);

public:
    ImFont *font = nullptr;
    bool show_fps = false;
    bool show_fps_low = false;
    bool show_frametime = false;
    bool show_playtime = false;

    Steam_Overlay_Stats(class Settings* settings);

    bool show_any_stats() const;
    void reset_samples();
    void render_stats(int current_language, const PlaytimeSnapshot &time);
};


#endif // _STEAM_OVERLAY_STATS_H_

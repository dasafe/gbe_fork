#include "overlay/steam_overlay_stats.h"
// translation
#include "overlay/steam_overlay_translations.h"
#include <utility>

Steam_Overlay_Stats::Steam_Overlay_Stats(class Settings* settings):
    settings(settings)
{
    show_fps = settings->overlay_always_show_fps;
    show_fps_low = settings->overlay_always_show_fps_1pct_low;
    show_frametime = settings->overlay_always_show_frametime;
    show_playtime = settings->overlay_always_show_playtime;
}

bool Steam_Overlay_Stats::show_any_stats() const
{
    return show_fps || show_fps_low || show_frametime || show_playtime;
}

void Steam_Overlay_Stats::reset_samples()
{
    last_frame_timepoint.reset();
    frame_average.reset();
    frame_lows.reset();
    next_text_refresh = {};
    performance_text.clear();
}

void Steam_Overlay_Stats::update_frametime(const std::chrono::steady_clock::time_point &now)
{
    if (last_frame_timepoint) {
        const auto delta = std::chrono::duration_cast<std::chrono::nanoseconds>(now - *last_frame_timepoint);
        frame_average.add(delta.count(), settings->overlay_fps_avg_window_ms, settings->overlay_fps_avg_frames);
        if (show_fps_low) frame_lows.add(delta.count());
    }
    last_frame_timepoint = now;
}

void Steam_Overlay_Stats::refresh_performance_text(int current_language)
{
    std::ostringstream text;
    auto write_fps = [&](double value) {
        if (value > 0) text << static_cast<unsigned>(value + 0.5);
        else text << "--";
    };
    if (show_fps) {
        text << translationFpsDisplay[current_language];
        write_fps(frame_average.fps());
    }
    if (show_fps_low) {
        if (show_fps) text << " | ";
        text << "1% Low: ";
        write_fps(frame_lows.fps());
    }
    if (show_frametime) {
        if (show_fps || show_fps_low) text << " | ";
        text << translationFrametimeDisplay[current_language];
        if (frame_average.milliseconds() > 0) text << std::fixed << std::setprecision(2) << frame_average.milliseconds();
        else text << "--";
        text << translationFrametimeUnitDisplay[current_language];
    }
    performance_text = text.str();
}

void Steam_Overlay_Stats::render_stats(int current_language, const PlaytimeSnapshot &time)
{
    if (last_focus_change != time.focus_changes) {
        reset_samples();
        last_focus_change = time.focus_changes;
    }
    auto now = std::chrono::steady_clock::now();
    if (show_fps || show_fps_low || show_frametime) {
        update_frametime(now);
        if (now >= next_text_refresh || text_language != current_language) {
            refresh_performance_text(current_language);
            next_text_refresh = now + std::chrono::milliseconds(250);
            text_language = current_language;
        }
    }

    ImGui::PushFont(font);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, settings->overlay_appearance.notification_rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(
        settings->overlay_appearance.stats_background_r,
        settings->overlay_appearance.stats_background_g,
        settings->overlay_appearance.stats_background_b,
        settings->overlay_appearance.stats_background_a
    ));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(
        settings->overlay_appearance.stats_text_r,
        settings->overlay_appearance.stats_text_g,
        settings->overlay_appearance.stats_text_b,
        settings->overlay_appearance.stats_text_a
    ));

    std::string stats_txt = performance_text;
    if (show_playtime) {
        if (!stats_txt.empty()) stats_txt += " | ";
        stats_txt += translationPlaytimeDisplay[current_language];
        stats_txt += playtime_duration(time.session);
    }

    // set FPS box width/height based on text size
    const auto msg_box = ImGui::CalcTextSize(
        stats_txt.c_str(),
        stats_txt.c_str() + stats_txt.size()
    );
    auto &global_style = ImGui::GetStyle();
    const float padding_all_sides = global_style.WindowPadding.y + global_style.WindowPadding.x;
    const auto stats_box = ImVec2(msg_box.x + padding_all_sides, msg_box.y + padding_all_sides);
    ImGui::SetNextWindowSize(stats_box);

    auto &io = ImGui::GetIO();
    const auto anchor_point_x = stats_box.x * settings->overlay_stats_pos_x;
    const auto anchor_point_y = stats_box.y * settings->overlay_stats_pos_y;
    ImGui::SetNextWindowPos({
        io.DisplaySize.x * settings->overlay_stats_pos_x - anchor_point_x,
        io.DisplaySize.y * settings->overlay_stats_pos_y - anchor_point_y
    });

    if (ImGui::Begin("wnd_fps_frametime", nullptr,
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::TextWrapped("%s", stats_txt.c_str());
    }
    ImGui::End();

    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

#pragma once

#ifdef EMU_OVERLAY
#include "dll/vr_config.h"
#include "overlay/vr_openvr_abi.h"
#include "overlay/vr_toast_image.h"
#include <chrono>
#include <functional>
#include <memory>
#include <optional>

class VRCompanion;

// Called under Steam_Overlay::overlay_mutex. Only the companion writer runs
// asynchronously, using owned image buffers and immutable config snapshots.
class VROverlayBridge {
    using Clock = std::chrono::steady_clock;
    VROverlayConfig &cfg;
    gbe_vr::Runtime runtime;
    uint32_t token = 0;
    gbe_vr::IVROverlay_028 *overlay = nullptr;
    gbe_vr::IVRSystem_026 *system = nullptr;
    gbe_vr::VROverlayHandle_t scene = 0, dash = 0, thumbnail = 0;
    Clock::time_point next_probe{}, visible_until{}, next_compose{}, next_preview{};
    enum class Scene { hidden, preview, toast, test };
    Scene visible = Scene::hidden;
    std::unique_ptr<VRCompanion> companion;
    bool companion_only = false;
    bool tab_dirty = true, tab_uploaded = false, setup = false;
    bool tab_flipped = false;
    std::optional<VROverlayConfig> pending_save;
    std::string save_status;
    std::vector<VRDashboardEntry> entries;
    std::string header;
    std::vector<VRDashHitRect> hits;
    VRDashWidget drag = VRDashWidget::none;
    int last_slider_x = -1;
    size_t page = 0;
    VRDashView view{};
    std::vector<VRDashboardEntry> history;
    VRToastImageRequest preview_style{};
    Clock::time_point panel_sample_until{};
    uint32_t preview_duration = 3000;
    bool refresh_preview = false;
    std::vector<VRDashboardEntry> &rows() { return view.history ? history : entries; }
    void load_visible_icons();
    void set_style(VRToastImageRequest &request) const;
    void remember(const VRToastImageRequest &request);
    Clock::time_point last_pose{};
    gbe_vr::HmdMatrix34_t filtered{};
    VRToastAnchor last_anchor{};
    bool last_facing{};
    float last_width = -1, last_alpha = -1;
    int previous_band = -1;
    void stabilize(gbe_vr::HmdMatrix34_t &target, Clock::time_point now);

    bool valid() const;
    void probe();
    void close_native();
    Clock::time_point started{}, next_shimmer{};
    uint32_t animation_ms = 0;
    int slide_x = 0, slide_y = 0;
    VRToastImage original, shimmer;
    bool apply_anchor();
    void update_shimmer(Clock::time_point now);
    bool show(VRToastImage &img, Scene kind, uint32_t duration_ms, const VRToastImageRequest &request);
    void hide();
    void refresh_dashboard();
    void pump_input();
    void activate(VRDashWidget widget, size_t index);
    void slider(VRDashWidget id, float fraction);
    void preview(bool test);
    void leave_setup();

public:
    explicit VROverlayBridge(VROverlayConfig &config);
    ~VROverlayBridge();
    VRFont font, description_font;
    std::function<bool(VRDashboardEntry &)> load_icon;
    void ConfigurePreview(VRToastImageRequest style, uint32_t duration, VRLabels labels);
    bool IsActive() const { return valid() && (cfg.anchor == VRToastAnchor::dashboard_only ? dash != 0 : scene != 0); }
    bool HasDashboard() const { return dash && valid(); }
    bool WantsToast() const { return IsActive() || companion_only; }
    bool Busy() const { return IsActive() && visible == Scene::toast && cfg.anchor != VRToastAnchor::dashboard_only; }
    void Tick();
    bool ShowAchievement(VRToastImageRequest request, uint32_t default_duration_ms);
    void PushAchievementList(std::vector<VRDashboardEntry> list, const std::string &title);
    std::optional<VROverlayConfig> ConsumeSaveRequest();
    void SaveResult(bool success);
};
#endif

#ifdef EMU_OVERLAY

#include "overlay/vr_overlay.h"
#include "json/json.hpp"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <utility>

using namespace std::chrono_literals;

// Companion files are snapshots. Coalesce pending images if compression is
// slower than the producer, while keeping the last twenty history entries.
class VRCompanion {
    using Json = nlohmann::json;
    struct Toast { VRToastImage image; Json info, history; };
    std::deque<Json> history;
    std::optional<Toast> toast;
    std::optional<VRDashboardImage> dashboard;
    std::mutex mutex;
    std::condition_variable changed;
    bool stopping = false;
    std::thread worker;

    template<class Buffer>
    static bool publish(const std::filesystem::path &path, const Buffer &data)
    {
        auto temp = path;
        temp += ".tmp";
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char *>(data.data()), data.size());
        out.close();
        if (!out) return false;
        std::filesystem::rename(temp, path);
        return true;
    }

    void run()
    {
        for (;;) {
            std::unique_lock lock(mutex);
            changed.wait(lock, [&]{ return stopping || toast || dashboard; });
            if (stopping && !toast && !dashboard) return;
            auto next = std::exchange(toast, std::nullopt);
            auto panel = std::exchange(dashboard, std::nullopt);
            lock.unlock();
            try {
                auto dir = std::filesystem::temp_directory_path();
                std::vector<uint8_t> png;
                if (next && EncodeVRToastPNG(next->image, png)) {
                    const auto path = dir / "gbe_vr_achievement_toast.png";
                    if (publish(path, png)) {
                        next->info["image"] = path.u8string();
                        publish(dir / "gbe_vr_achievement_toast.json", next->info.dump());
                        publish(dir / "gbe_vr_dashboard.json", next->history.dump());
                    }
                }
                if (panel && EncodeVRDashboardPNG(*panel, png))
                    publish(dir / "gbe_vr_dashboard.png", png);
            } catch (const std::exception &) {
                // Companion output is optional. Native delivery is independent.
            }
        }
    }

public:
    VRCompanion() : worker([this]{ run(); }) {}
    ~VRCompanion()
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        changed.notify_one();
        worker.join();
    }
    void post(VRToastImage image, const VRToastImageRequest &r, const VROverlayConfig &cfg)
    {
        history.push_front({{"title", r.title}, {"description", r.description}, {"achieved", r.achieved}});
        if (history.size() > 20) history.pop_back();
        Toast snapshot{std::move(image),
            {{"name", r.name}, {"title", r.title}, {"description", r.description}, {"achieved", r.achieved},
             {"for_progress", r.for_progress}, {"rare", r.rare}, {"progress", r.progress},
             {"max_progress", r.max_progress}, {"anchor", vr_anchor_name(cfg.anchor)}, {"width_m", cfg.width_m}},
            {{"history", history}}};
        std::lock_guard lock(mutex);
        toast = std::move(snapshot);
        changed.notify_one();
    }
    void post(VRDashboardImage image)
    {
        std::lock_guard lock(mutex);
        dashboard = std::move(image);
        changed.notify_one();
    }
};

VROverlayBridge::VROverlayBridge(VROverlayConfig &config) : cfg(config) {}
VROverlayBridge::~VROverlayBridge() { close_native(); }

bool VROverlayBridge::valid() const
{
    return overlay && token && runtime.token() == token;
}

void VROverlayBridge::close_native()
{
    // Do not call even DestroyOverlay through an expired vtable.
    if (scene && valid()) overlay->DestroyOverlay(scene);
    if (dash && valid()) overlay->DestroyOverlay(dash);
    scene = dash = thumbnail = token = 0;
    overlay = nullptr;
    system = nullptr;
    visible = Scene::hidden;
    setup = tab_uploaded = false;
    drag = VRDashWidget::none;
    hits.clear();
    tab_dirty = true;
    next_compose = {};
}

void VROverlayBridge::probe()
{
    next_probe = Clock::now() + 2s;
    companion_only = false;
    if (!runtime.load()) {
        companion_only = gbe_vr::Runtime::session_hint();
        return;
    }
    if (!runtime.has_hmd()) {
        close_native();
        return;
    }
    if (!valid()) {
        close_native();
        overlay = static_cast<gbe_vr::IVROverlay_028 *>(runtime.resolve(gbe_vr::k_IVROverlay_Version, true));
        token = runtime.token();
        if (!valid()) {
            companion_only = gbe_vr::Runtime::session_hint();
            return;
        }
    }
    if (!system) system = static_cast<gbe_vr::IVRSystem_026 *>(runtime.resolve(gbe_vr::k_IVRSystem_Version));
    // Only use and destroy handles we created ourselves.
    if (!scene && valid()) {
        gbe_vr::VROverlayHandle_t handle{};
        if (!overlay->CreateOverlay("gbe.scene.toast", "GBE Achievement Toast", &handle)) {
            scene = handle;
            if (valid()) overlay->SetOverlaySortOrder(scene, 10);
        }
    }
    if (!dash && valid()) {
        gbe_vr::VROverlayHandle_t main{}, thumb{};
        if (!overlay->CreateDashboardOverlay("gbe.achievements", "GBE Achievements", &main, &thumb)) {
            dash = main;
            thumbnail = thumb;
            gbe_vr::HmdVector2_t scale{{float(VRDashboardImage::WIDTH), float(VRDashboardImage::HEIGHT)}};
            if (valid()) overlay->SetOverlayInputMethod(dash, gbe_vr::VROverlayInputMethod_Mouse);
            if (valid()) overlay->SetOverlayMouseScale(dash, &scale);
            tab_dirty = true;
        }
    }
    if (!companion && (scene || dash)) companion = std::make_unique<VRCompanion>();
}

// Build the device-relative transform for the current anchor preset.
// OpenVR: +y up, overlay plane faces +z. Wrist presets lay the toast flat
// like a watch dial on the back of the wrist: a 25 deg lay-flat base tips
// the normal up/out of the wrist, tilt_deg fine-tunes toward the eyes, so
// text reads wrist -> fingers during a watch glance. Head floats ahead;
// chest sits low and tips up.
static gbe_vr::HmdMatrix34_t build_anchor_matrix(VRToastAnchor anchor, float ox, float oy, float oz, float tilt_deg)
{
    const float pi = 3.14159265358979323846f;
    float tilt = -tilt_deg * pi / 180.0f; // tip normal from +z toward +y
    float tx = ox, ty = oy, tz = oz;

    switch (anchor) {
        case VRToastAnchor::head:
            tx += 0.0f; ty += -0.05f; tz += -0.60f;
            tilt = 0.0f;
            break;
        case VRToastAnchor::chest:
            tx += 0.0f; ty += -0.40f; tz += -0.55f;
            tilt = -20.0f * pi / 180.0f;
            break;
        case VRToastAnchor::left_wrist:
        case VRToastAnchor::right_wrist:
            // Watch-face: lay flat toward the wrist-back so the face only
            // becomes readable during a watch glance (text wrist -> fingers).
            tilt = -(tilt_deg + 25.0f) * pi / 180.0f;
            break;
        case VRToastAnchor::dashboard_only:
        default:
            break; // user offset + tilt as configured
    }

    float c = cosf(tilt), s = sinf(tilt);
    gbe_vr::HmdMatrix34_t m{};
    m.m[0][0] = 1.0f; m.m[0][1] = 0.0f; m.m[0][2] = 0.0f; m.m[0][3] = tx;
    m.m[1][0] = 0.0f; m.m[1][1] = c;    m.m[1][2] = -s;   m.m[1][3] = ty;
    m.m[2][0] = 0.0f; m.m[2][1] = s;    m.m[2][2] = c;    m.m[2][3] = tz;
    return m;
}

// Work in controller coordinates so SteamVR can still track the wrist.
// The local +Z normal faces the headset, with headset up projected onto
// the panel plane to keep text upright independently of controller roll.
static bool face_headset(gbe_vr::HmdMatrix34_t &panel, const gbe_vr::HmdMatrix34_t &hand,
                         const gbe_vr::HmdMatrix34_t &head)
{
    struct Vec {
        float v[3]{};
        Vec cross(const Vec &b) const {
            return {{v[1]*b.v[2] - v[2]*b.v[1], v[2]*b.v[0] - v[0]*b.v[2], v[0]*b.v[1] - v[1]*b.v[0]}};
        }
        bool normalize() {
            const float length = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
            if (!std::isfinite(length) || length < 0.0001f) return false;
            for (float &x : v) x /= length;
            return true;
        }
    };
    Vec normal{}, up{}, right{};
    for (int i = 0; i < 3; ++i) {
        normal.v[i] = -panel.m[i][3];
        for (int j = 0; j < 3; ++j) {
            normal.v[i] += hand.m[j][i] * (head.m[j][3] - hand.m[j][3]);
            up.v[i] += hand.m[j][i] * head.m[j][1];
            right.v[i] += hand.m[j][i] * head.m[j][0];
        }
    }
    if (!normal.normalize()) return false;
    auto x = up.cross(normal);
    if (!x.normalize()) {
        x = normal.cross(right).cross(normal);
        if (!x.normalize()) return false;
    }
    const auto y = normal.cross(x);
    for (int i = 0; i < 3; ++i) {
        panel.m[i][0] = x.v[i];
        panel.m[i][1] = y.v[i];
        panel.m[i][2] = normal.v[i];
    }
    return true;
}

bool VROverlayBridge::apply_anchor()
{
    if (!scene || !valid() || cfg.anchor == VRToastAnchor::dashboard_only) return false;
    auto anchor = cfg.anchor;
    auto device = gbe_vr::k_HmdIndex;
    auto matrix = build_anchor_matrix(anchor, cfg.offset_x, cfg.offset_y, cfg.offset_z, cfg.tilt_deg);
    if (anchor == VRToastAnchor::left_wrist || anchor == VRToastAnchor::right_wrist) {
        if (system) {
            const auto role = anchor == VRToastAnchor::left_wrist ?
                gbe_vr::ControllerRole_LeftHand : gbe_vr::ControllerRole_RightHand;
            const auto index = system->GetTrackedDeviceIndexForControllerRole(role);
            gbe_vr::TrackedDevicePose poses[64]{};
            if (index > 0 && index < 64 && valid()) {
                system->GetDeviceToAbsoluteTrackingPose(1, 0, poses, index + 1);
                const auto &hand = poses[index];
                const auto &head = poses[gbe_vr::k_HmdIndex];
                if (hand.connected && hand.valid && (!cfg.face_user ||
                    (head.valid && head.connected && face_headset(matrix, hand.transform, head.transform))))
                    device = index;
            }
        }
        if (device == gbe_vr::k_HmdIndex) {
            if (!cfg.fallback_to_head) return false;
            matrix = build_anchor_matrix(VRToastAnchor::head, cfg.offset_x, cfg.offset_y, cfg.offset_z, cfg.tilt_deg);
        }
    }
    if (animation_ms) {
        const auto now = Clock::now();
        const auto remaining = std::min(now - started, visible_until - now);
        const float alpha = std::clamp(std::chrono::duration<float, std::milli>(remaining).count() / animation_ms, 0.f, 1.f);
        // Keep travel small in VR as there is no screen edge to clip against.
        const float travel = cfg.width_m * 0.18f * (1 - alpha);
        for (int i = 0; i < 3; ++i)
            matrix.m[i][3] += travel * (matrix.m[i][0] * slide_x + matrix.m[i][1] * slide_y);
        if (valid()) overlay->SetOverlayAlpha(scene, alpha);
    }
    return valid() && !overlay->SetOverlayTransformTrackedDeviceRelative(scene, device, &matrix) &&
           valid() && !overlay->SetOverlayWidthInMeters(scene, cfg.width_m);
}

void VROverlayBridge::hide()
{
    if (visible != Scene::hidden && valid()) overlay->HideOverlay(scene);
    visible = Scene::hidden;
    original.rgba.clear();
    animation_ms = 0;
}

bool VROverlayBridge::show(VRToastImage &img, Scene kind, uint32_t duration_ms, const VRToastImageRequest &request)
{
    started = Clock::now();
    animation_ms = request.animation_ms;
    slide_x = request.slide_x;
    slide_y = request.slide_y;
    visible_until = started + std::chrono::milliseconds(duration_ms) + 2 * std::chrono::milliseconds(animation_ms);
    if (!animation_ms && valid()) overlay->SetOverlayAlpha(scene, 1.0f);
    if (!apply_anchor() || !valid() ||
        overlay->SetOverlayRaw(scene, img.rgba.data(), img.WIDTH, img.HEIGHT, 4) ||
        !valid() || overlay->ShowOverlay(scene)) {
        hide();
        return false;
    }
    visible = kind;
    original.rgba.clear();
    if (kind == Scene::toast && request.rare) {
        original = img;
        next_shimmer = started + std::chrono::milliseconds(animation_ms) + 450ms;
    }
    return true;
}

void VROverlayBridge::update_shimmer(Clock::time_point now)
{
    if (original.rgba.empty() || now < next_shimmer || !valid()) return;
    const auto elapsed = now - started - std::chrono::milliseconds(animation_ms) - 450ms;
    constexpr int width = VRToastImage::WIDTH, height = VRToastImage::HEIGHT;
    if (elapsed >= 700ms) {
        if (!overlay->SetOverlayRaw(scene, original.rgba.data(), width, height, 4))
            original.rgba.clear();
        return;
    }
    // Same diagonal sweep and tint as the desktop. Limit raw uploads to
    // the brief effect and reuse the scratch buffer across frames.
    next_shimmer = now + 42ms;
    shimmer = original;
    const float t = std::chrono::duration<float, std::milli>(elapsed).count() / 700.f;
    const float band = width * 0.18f;
    const float left = -band + t * (width + 2 * band);
    for (int y = 0; y < height; ++y) {
        const int row = cfg.flip_image_y ? height - 1 - y : y;
        const int x0 = int(left - band * 0.5f * row / height);
        for (int x = std::max(0, x0); x < std::min(width, x0 + int(band)); ++x) {
            auto *p = &shimmer.rgba[(y * width + x) * 4];
            constexpr int tint[] = {255, 224, 115};
            for (int c = 0; c < 3; ++c) p[c] = uint8_t((78 * p[c] + 22 * tint[c]) / 100);
        }
    }
    overlay->SetOverlayRaw(scene, shimmer.rgba.data(), width, height, 4);
}

bool VROverlayBridge::ShowAchievement(const VRToastImageRequest &request, uint32_t default_duration_ms)
{
    if (!WantsToast() || Busy()) return false;
    VRToastImage image;
    if (!ComposeVRToastImage(request, image, &font, description_font.empty() ? &font : &description_font)) return false;
    const auto duration = cfg.duration_sec > 0 ? static_cast<uint32_t>(cfg.duration_sec * 1000) : default_duration_ms;
    bool delivered = false;
    if (cfg.anchor == VRToastAnchor::dashboard_only) {
        if (tab_dirty) refresh_dashboard();
        delivered = HasDashboard() && tab_uploaded && !tab_dirty;
    } else if (IsActive()) {
        delivered = show(image, Scene::toast, duration, request);
    }
    if (thumbnail && valid()) overlay->SetOverlayRaw(thumbnail, image.rgba.data(), image.WIDTH, image.HEIGHT, 4);
    if (!companion) companion = std::make_unique<VRCompanion>();
    companion->post(std::move(image), request, cfg);
    return delivered;
}

void VROverlayBridge::PushAchievementList(std::vector<VRDashboardEntry> list, const std::string &title)
{
    entries = std::move(list);
    header = title;
    page = 0;
    tab_dirty = true;
}

void VROverlayBridge::refresh_dashboard()
{
    if (!HasDashboard()) return;
    next_compose = Clock::now() + 150ms;
    VRDashboardImage img;
    std::vector<VRDashHitRect> next_hits;
    const bool composed = setup ?
        ComposeVRDashboardSetupImage(cfg, save_status.empty() ? "Toast Setup" : save_status, img, next_hits, cfg.flip_image_y) :
        ComposeVRDashboardImage(entries, header, img, cfg.flip_image_y, &next_hits, page, &font);
    if (!composed || !valid() || overlay->SetOverlayRaw(dash, img.rgba.data(), img.WIDTH, img.HEIGHT, 4)) return;
    if (!tab_uploaded && thumbnail && valid())
        overlay->SetOverlayRaw(thumbnail, img.rgba.data(), img.WIDTH, img.HEIGHT, 4);
    hits = std::move(next_hits);
    tab_flipped = cfg.flip_image_y;
    tab_dirty = false;
    tab_uploaded = true;
    if (companion) companion->post(std::move(img));
}

std::optional<VROverlayConfig> VROverlayBridge::ConsumeSaveRequest()
{
    return std::exchange(pending_save, std::nullopt);
}

void VROverlayBridge::SaveResult(bool success)
{
    save_status = success ? "Settings saved" : "Could not save settings";
    tab_dirty = true;
}

void VROverlayBridge::preview(bool test)
{
    if (!setup || !scene || visible == Scene::toast || cfg.anchor == VRToastAnchor::dashboard_only) return;
    next_preview = Clock::now() + 1s;
    VRToastImageRequest request{};
    request.title = test ? "Test achievement" : "Preview toast";
    request.description = test ? "Test achievement" : "Tune until readable at a glance";
    request.flip_y = cfg.flip_image_y;
    VRToastImage image;
    if (ComposeVRToastImage(request, image, &font, description_font.empty() ? &font : &description_font))
        show(image, test ? Scene::test : Scene::preview, 3000, request);
}

void VROverlayBridge::leave_setup()
{
    drag = VRDashWidget::none;
    if (!setup) return;
    setup = false;
    tab_dirty = true;
    save_status.clear();
    if (visible == Scene::preview || visible == Scene::test) hide();
}

void VROverlayBridge::slider(VRDashWidget id, float fraction)
{
    const auto f = std::clamp(fraction, 0.0f, 1.0f);
    switch (id) {
        case VRDashWidget::slider_size: cfg.width_m = 0.08f + 0.22f * f; break;
        case VRDashWidget::slider_ox: cfg.offset_x = f - 0.5f; break;
        case VRDashWidget::slider_oy: cfg.offset_y = f - 0.5f; break;
        case VRDashWidget::slider_oz: cfg.offset_z = f - 0.5f; break;
        case VRDashWidget::slider_tilt: cfg.tilt_deg = 90 * f; break;
        case VRDashWidget::slider_duration: cfg.duration_sec = 16 * f - 1; break;
        default: return;
    }
    save_status.clear();
    tab_dirty = true;
}

void VROverlayBridge::activate(VRDashWidget id)
{
    tab_dirty = true;
    save_status.clear();
    switch (id) {
        case VRDashWidget::tab_achievements: leave_setup(); break;
        case VRDashWidget::tab_setup: setup = true; break;
        case VRDashWidget::previous_page: if (page) --page; break;
        case VRDashWidget::next_page: if ((page + 1) * VR_PAGE_SIZE < entries.size()) ++page; break;
        case VRDashWidget::anchor_cycle:
            cfg.anchor = static_cast<VRToastAnchor>((static_cast<int>(cfg.anchor) + 1) % 5);
            if (cfg.anchor == VRToastAnchor::dashboard_only) hide();
            next_preview = {};
            break;
        case VRDashWidget::check_suppress: cfg.suppress_desktop_achievements = !cfg.suppress_desktop_achievements; break;
        case VRDashWidget::check_face_user: cfg.face_user = !cfg.face_user; break;
        case VRDashWidget::check_fallback: cfg.fallback_to_head = !cfg.fallback_to_head; break;
        case VRDashWidget::check_flip:
            cfg.flip_image_y = !cfg.flip_image_y;
            if (visible == Scene::preview) hide();
            next_preview = {};
            break;
        case VRDashWidget::test_toast: preview(true); break;
        case VRDashWidget::save: pending_save = cfg; break;
        default: break;
    }
}

void VROverlayBridge::pump_input()
{
    using namespace gbe_vr;
    for (int n = 0; n < 32 && HasDashboard(); ++n) {
        VREvent_Compat_t ev{};
        if (!overlay->PollNextOverlayEvent(dash, &ev, sizeof(ev))) break;
        if (ev.event_type == k_VREvent_OverlayHidden || ev.event_type == k_VREvent_DashboardDeactivated) {
            leave_setup();
            continue;
        }
        if (ev.event_type == k_VREvent_MouseButtonUp) {
            drag = VRDashWidget::none;
            continue;
        }
        const bool down = ev.event_type == k_VREvent_MouseButtonDown && (ev.mouse.button & k_VRMouseButton_Left);
        if (!down && (ev.event_type != k_VREvent_MouseMove || drag == VRDashWidget::none)) continue;
        const float x = ev.mouse.x, y = tab_flipped ? ev.mouse.y : VRDashboardImage::HEIGHT - ev.mouse.y;
        if (!std::isfinite(x) || !std::isfinite(y)) continue;
        if (down) drag = VRDashWidget::none;
        for (const auto &hit : hits) {
            if (down) {
                if (x < hit.x0 || x >= hit.x1 || y < hit.y0 || y >= hit.y1) continue;
                if (hit.id >= VRDashWidget::slider_size && hit.id <= VRDashWidget::slider_duration)
                    drag = hit.id;
                else {
                    activate(hit.id);
                    break;
                }
            }
            if (drag == hit.id) {
                slider(drag, (x - hit.x0) / (hit.x1 - hit.x0));
                break;
            }
        }
    }
    if (setup && HasDashboard() && !overlay->IsOverlayVisible(dash)) leave_setup();
}

void VROverlayBridge::Tick()
{
    if (!cfg.enable_vr_overlay) return;
    const auto now = Clock::now();
    if (overlay && !valid()) {
        close_native();
        next_probe = {};
    }
    if (now >= next_probe) probe();
    if (!valid()) return;
    if (visible != Scene::hidden && visible != Scene::preview && now >= visible_until) hide();
    if (dash) pump_input();
    if (visible != Scene::hidden && !apply_anchor()) hide();
    if (visible == Scene::toast) update_shimmer(now);
    if (setup && visible == Scene::hidden && now >= next_preview && cfg.anchor != VRToastAnchor::dashboard_only)
        preview(false);
    if (tab_dirty && now >= next_compose) refresh_dashboard();
}

#endif

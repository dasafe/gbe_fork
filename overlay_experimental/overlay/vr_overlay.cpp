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
using achievement_effect::Rarity;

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
             {"for_progress", r.for_progress}, {"rare", r.tier != Rarity::common}, {"legendary", r.tier == Rarity::legendary},
             {"progress", r.progress},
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
    last_pose = {};
    last_width = last_alpha = -1;
    original.rgba.clear();
    view.panel_sample.reset();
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

namespace {
using Pose = gbe_vr::HmdMatrix34_t;

// Rigid A^-1 B. Filtering in headset space prevents a controller roll from
// rotating the filter itself and gives both tracking devices a common frame.
Pose relative_pose(const Pose &a, const Pose &b)
{
    Pose out{};
    for (int i=0; i<3; ++i)
        for (int j=0; j<4; ++j)
            for (int k=0; k<3; ++k)
                out.m[i][j] += a.m[k][i] * (b.m[k][j] - (j==3 ? a.m[k][3] : 0));
    return out;
}

Pose compose_pose(const Pose &a, const Pose &b)
{
    Pose out{};
    for (int i=0; i<3; ++i) {
        out.m[i][3] = a.m[i][3];
        for (int j=0; j<4; ++j)
            for (int k=0; k<3; ++k) out.m[i][j] += a.m[i][k] * b.m[k][j];
    }
    return out;
}
}

void VROverlayBridge::stabilize(Pose &target, Clock::time_point now)
{
    const float dt = std::chrono::duration<float, std::milli>(now-last_pose).count();
    if (cfg.smoothing_ms > 0 && last_pose != Clock::time_point{} && dt < 250 &&
        last_anchor == cfg.anchor && last_facing == cfg.face_user) {
        const float k = 1.f - std::exp(-dt / cfg.smoothing_ms);
        Pose m = filtered;
        for (int i=0; i<3; ++i)
            for (int j=0; j<4; ++j)
                m.m[i][j] += k * (target.m[i][j] - m.m[i][j]);
        // Rebuild an orthonormal basis so interpolation never scales or shears text.
        auto normalize = [&](int col) {
            float n = 0;
            for (const auto &row : m.m) n += row[col]*row[col];
            if (n < 1e-6f || !std::isfinite(n)) return false;
            for (auto &row : m.m) row[col] /= std::sqrt(n);
            return true;
        };
        auto cross = [&](int dst, int a, int b) {
            for (int i=0; i<3; ++i) {
                const auto &u = m.m[(i+1)%3], &v = m.m[(i+2)%3];
                m.m[i][dst] = u[a]*v[b] - u[b]*v[a];
            }
        };
        cross(0,1,2);
        if (normalize(0) && normalize(2)) {
            cross(1,2,0);
            target = m;
        }
    }
    filtered = target;
    last_pose = now;
    last_anchor = cfg.anchor;
    last_facing = cfg.face_user;
}

bool VROverlayBridge::apply_anchor()
{
    if (!scene || !valid() || cfg.anchor == VRToastAnchor::dashboard_only) return false;
    const auto anchor = cfg.anchor;
    auto device = gbe_vr::k_HmdIndex;
    auto matrix = build_anchor_matrix(anchor, cfg.offset_x, cfg.offset_y, cfg.offset_z, cfg.tilt_deg);
    const auto now = Clock::now();
    float width = cfg.width_m;
    if (anchor == VRToastAnchor::left_wrist || anchor == VRToastAnchor::right_wrist) {
        Pose hand_in_head{};
        bool have_pose = false;
        if (system) {
            const auto role = anchor == VRToastAnchor::left_wrist ?
                gbe_vr::ControllerRole_LeftHand : gbe_vr::ControllerRole_RightHand;
            const auto index = system->GetTrackedDeviceIndexForControllerRole(role);
            gbe_vr::TrackedDevicePose poses[64]{};
            if (index > 0 && index < 64 && valid()) {
                system->GetDeviceToAbsoluteTrackingPose(1, 0, poses, index + 1);
                const auto &hand = poses[index];
                const auto &head = poses[gbe_vr::k_HmdIndex];
                have_pose = hand.connected && hand.valid && head.valid && head.connected;
                if (hand.connected && hand.valid && (!cfg.face_user ||
                    (have_pose && face_headset(matrix, hand.transform, head.transform)))) {
                    device = index;
                    if (have_pose) hand_in_head = relative_pose(head.transform, hand.transform);
                }
            }
        }
        const bool fallback = device == gbe_vr::k_HmdIndex;
        if (fallback && !cfg.fallback_to_head) return false;
        if (fallback || have_pose) {
            auto panel = fallback ?
                build_anchor_matrix(VRToastAnchor::head, cfg.offset_x, cfg.offset_y, cfg.offset_z, cfg.tilt_deg) :
                compose_pose(hand_in_head, matrix);
            stabilize(panel, now);
            if (cfg.angular_size) {
                float d2 = 0;
                for (auto &row : panel.m) d2 += row[3]*row[3];
                width = std::clamp(cfg.width_m * std::sqrt(d2) / .50f, .08f, .30f);
            }
            matrix = fallback ? panel : relative_pose(hand_in_head, panel);
        } else last_pose = {};
    } else last_pose = {};
    float alpha = 1.f;
    if (animation_ms) {
        const auto remaining = std::min(now - started, visible_until - now);
        alpha = std::clamp(std::chrono::duration<float, std::milli>(remaining).count() / animation_ms, 0.f, 1.f);
        const float travel = width * 0.18f * (1 - alpha);
        for (int i = 0; i < 3; ++i)
            matrix.m[i][3] += travel * (matrix.m[i][0] * slide_x + matrix.m[i][1] * slide_y);
    }
    if (last_alpha != alpha && valid() && !overlay->SetOverlayAlpha(scene, alpha)) last_alpha = alpha;
    if (std::abs(last_width-width) > .0005f) {
        if (!valid() || overlay->SetOverlayWidthInMeters(scene, width)) return false;
        last_width = width;
    }
    return valid() && !overlay->SetOverlayTransformTrackedDeviceRelative(scene, device, &matrix);
}

void VROverlayBridge::hide()
{
    if (visible != Scene::hidden && valid()) overlay->HideOverlay(scene);
    visible = Scene::hidden;
    original.rgba.clear();
    animation_ms = 0;
    last_pose = {};
}

bool VROverlayBridge::show(VRToastImage &img, Scene kind, uint32_t duration_ms, const VRToastImageRequest &request)
{
    started = Clock::now();
    animation_ms = request.animation_ms;
    slide_x = request.slide_x;
    slide_y = request.slide_y;
    visible_until = started + std::chrono::milliseconds(duration_ms) + 2 * std::chrono::milliseconds(animation_ms);
    previous_band = -1;
    if (!apply_anchor() || !valid() ||
        overlay->SetOverlayRaw(scene, img.rgba.data(), img.WIDTH, img.height, 4) ||
        !valid() || (visible == Scene::hidden && overlay->ShowOverlay(scene))) {
        hide();
        return false;
    }
    visible = kind;
    original.rgba.clear();
    if (kind != Scene::preview && (img.tier == Rarity::epic || (img.tier == Rarity::legendary && animation_ms))) {
        original = img;
        const int delay = img.tier == Rarity::legendary ? achievement_effect::delay(int(duration_ms)) : achievement_effect::delay_ms;
        next_shimmer = started + std::chrono::milliseconds(animation_ms) + std::chrono::milliseconds(delay);
    }
    return true;
}

void VROverlayBridge::update_shimmer(Clock::time_point now)
{
    if (original.rgba.empty() || now < next_shimmer || !valid()) return;
    const auto slide = std::chrono::milliseconds(animation_ms);
    const auto stationary = now - started - slide;
    const bool legendary = original.tier == Rarity::legendary;
    const int duration = int(std::chrono::duration_cast<std::chrono::milliseconds>(visible_until - started - 2*slide).count());
    const int delay = legendary ? achievement_effect::delay(duration) : achievement_effect::delay_ms;
    const auto elapsed = stationary - std::chrono::milliseconds(delay);
    const int width = VRToastImage::WIDTH, height = int(original.height);
    if (elapsed >= std::chrono::milliseconds(achievement_effect::sweep_ms) || (legendary && now >= visible_until - slide)) {
        if (!overlay->SetOverlayRaw(scene, original.rgba.data(), width, height, 4))
            original.rgba.clear();
        return;
    }
    // Same diagonal sweep and tint as the desktop. Limit raw uploads to
    // the brief effect and reuse the scratch buffer across frames.
    next_shimmer = now + 42ms;
    if (legendary) {
        const int age = int(std::chrono::duration_cast<std::chrono::milliseconds>(stationary).count());
        ComposeVRLegendaryFrame(original, shimmer, achievement_effect::legendary_sweep(age, duration));
        overlay->SetOverlayRaw(scene, shimmer.rgba.data(), width, height, 4);
        return;
    }
    if (previous_band < 0) shimmer = original;
    const float t = std::chrono::duration<float, std::milli>(elapsed).count() / achievement_effect::sweep_ms;
    const float band = width * 0.18f;
    const float left = -band + t * (width + 2 * band);
    // Restore only the strip touched by the previous frame.
    if (previous_band >= 0) {
        const int right = std::min(width, previous_band + int(2*band) + 2);
        for (int y=0; y<height; ++y) {
            const auto offset = (y*width + previous_band)*4;
            std::copy_n(original.rgba.data()+offset, (right-previous_band)*4, shimmer.rgba.data()+offset);
        }
    }
    previous_band = std::clamp(int(left - band*.5f),0,width);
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

bool VROverlayBridge::ShowAchievement(VRToastImageRequest request, uint32_t default_duration_ms)
{
    if (!WantsToast() || Busy()) return false;
    if (request.for_progress) request.tier = Rarity::common;
    set_style(request);
    VRToastImage image;
    if (!ComposeVRToastImage(request, image, &font, description_font.empty() ? &font : &description_font)) return false;
    const auto duration = cfg.duration_sec > 0 ? static_cast<uint32_t>(cfg.duration_sec * 1000) : default_duration_ms;
    remember(request);
    bool delivered = false;
    if (cfg.anchor == VRToastAnchor::dashboard_only) {
        if (tab_dirty) refresh_dashboard();
        delivered = HasDashboard() && tab_uploaded && !tab_dirty;
    } else if (IsActive()) {
        delivered = show(image, Scene::toast, duration, request);
    }
    if (thumbnail && valid()) {
        // The dashboard tab button only needs a small thumbnail.
        constexpr uint32_t step = 4;
        const uint32_t w = image.WIDTH/step, h = image.height/step;
        std::vector<uint8_t> thumb(size_t(w)*h*4);
        for (uint32_t y=0; y<h; ++y)
            for (uint32_t x=0; x<w; ++x)
                std::copy_n(image.rgba.data()+((y*step)*image.WIDTH+x*step)*4,4,thumb.data()+(y*w+x)*4);
        if (valid()) overlay->SetOverlayRaw(thumbnail, thumb.data(), w, h, 4);
    }
    if (!companion) companion = std::make_unique<VRCompanion>();
    companion->post(std::move(image), request, cfg);
    return delivered;
}

void VROverlayBridge::ConfigurePreview(VRToastImageRequest style, uint32_t duration, VRLabels labels)
{
    preview_style = std::move(style);
    preview_duration = duration;
    view.labels = std::move(labels);
    view.body = description_font.empty() ? &font : &description_font;
    tab_dirty = true;
}

void VROverlayBridge::set_style(VRToastImageRequest &request) const
{
    request.flip_y = cfg.flip_image_y;
    request.title_scale = cfg.title_scale;
    request.description_scale = cfg.description_scale;
}

void VROverlayBridge::remember(const VRToastImageRequest &request)
{
    const auto match = std::find_if(entries.begin(),entries.end(),[&](const auto &e) {
        return !request.name.empty() && e.name == request.name;
    });
    VRDashboardEntry event{};
    if (match != entries.end()) event = *match;
    if (!event.hidden) {
        event.name = request.name;
        event.title = request.title;
        event.description = request.description;
        event.progress = request.progress;
        event.max_progress = request.max_progress;
        event.achieved = request.achieved;
        event.tier = request.tier;
    }
    if (view.history && view.selected != SIZE_MAX) ++view.selected;
    history.insert(history.begin(),std::move(event));
    if (history.size() > 20) history.pop_back();
    if (view.history) {
        if (view.selected >= history.size()) view.selected = SIZE_MAX;
        tab_dirty = true;
    }
}

void VROverlayBridge::PushAchievementList(std::vector<VRDashboardEntry> list, const std::string &title)
{
    if (!view.history && view.selected < entries.size()) {
        const auto &key = entries[view.selected].name;
        auto found = std::find_if(list.begin(),list.end(),[&](const auto &e) {return e.name == key;});
        view.selected = found == list.end() ? SIZE_MAX : size_t(found-list.begin());
    }
    entries = std::move(list);
    header = title;
    if (!view.history) page = entries.empty() ? 0 : std::min(page,(entries.size()-1)/VR_PAGE_SIZE);
    tab_dirty = true;
}

// Only resolve icons for the visible page, at most one new lookup per tick.
// A busy Steam lock defers the lookup rather than stalling rendering.
void VROverlayBridge::load_visible_icons()
{
    if (!load_icon || setup || view.panel_sample || !HasDashboard()) return;
    auto &list = rows();
    const bool detail = view.selected < list.size();
    const size_t first = detail ? view.selected : page*VR_PAGE_SIZE;
    for (size_t i=first; i<std::min(list.size(), first+(detail ? 1 : VR_PAGE_SIZE)); ++i) {
        auto &e = list[i];
        if (e.hidden || e.icon_checked) continue;
        if (!overlay->IsOverlayVisible(dash)) return;
        e.icon_checked = load_icon(e);
        if (e.icon_checked && e.icon_size) tab_dirty = true;
        break;
    }
}

void VROverlayBridge::refresh_dashboard()
{
    if (!HasDashboard()) return;
    next_compose = Clock::now() + 100ms;
    VRDashboardImage img;
    std::vector<VRDashHitRect> next_hits;
    const bool composed = setup ?
        ComposeVRDashboardSetupImage(cfg, save_status, img, next_hits, cfg.flip_image_y, &font, view) :
        ComposeVRDashboardImage(rows(), header, img, cfg.flip_image_y, &next_hits, page, &font, view);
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
    save_status = success ? view.labels.saved : view.labels.failed;
    tab_dirty = true;
}

void VROverlayBridge::preview(bool test)
{
    if (visible == Scene::toast) return;
    const bool in_panel = !scene || cfg.anchor == VRToastAnchor::dashboard_only;
    if (in_panel && !test) return;
    const auto &t = view.labels;
    auto request = preview_style;
    set_style(request);
    const auto sample = setup ? view.sample : VRSample::real;
    auto &list = setup ? entries : rows();
    bool retry_icon = false;
    auto *entry = !setup && view.selected < list.size() ? &list[view.selected] : nullptr;
    if (!entry) {
        const auto it = std::find_if(list.begin(),list.end(),[](const auto &e) {return !e.hidden;});
        if (it != list.end()) entry = &*it;
    }
    if (entry && !entry->hidden) {
        if (load_icon && !entry->icon_checked) {
            entry->icon_checked = load_icon(*entry);
            retry_icon = !entry->icon_checked;
        }
        request.icon_rgba = entry->icon_rgba;
        request.icon_size = entry->icon_size;
    }
    request.title = t.test;
    request.description = t.achievements;
    if (sample == VRSample::real && entry && !entry->hidden) {
        request.title = entry->title;
        request.description = entry->description;
        request.tier = entry->tier;
        request.for_progress = !entry->achieved && entry->max_progress;
        request.progress = entry->progress;
        request.max_progress = entry->max_progress;
    } else if (sample == VRSample::epic || sample == VRSample::legendary) {
        const bool legendary = sample == VRSample::legendary;
        request.tier = legendary ? Rarity::legendary : Rarity::epic;
        request.description = legendary ? t.legendary : t.epic;
    } else if (sample == VRSample::progress) {
        request.for_progress = true;
        request.progress = 65;
        request.max_progress = 100;
        request.description = t.progress + "  65 / 100";
    } else if (sample == VRSample::long_text) {
        request.description = entry && !entry->description.empty() ? entry->description : t.description;
        const auto sentence = request.description;
        while (request.description.size() < 180) request.description += "  " + sentence;
    }
    if (!test) request.animation_ms = 0;
    if (in_panel) request.flip_y = false; // The entire dashboard is flipped once.
    VRToastImage image;
    const auto duration = cfg.duration_sec > 0 ? uint32_t(cfg.duration_sec * 1000) : preview_duration;
    if (ComposeVRToastImage(request, image, &font, view.body)) {
        if (in_panel) {
            view.panel_sample = std::move(image);
            panel_sample_until = Clock::now() + std::chrono::milliseconds(duration);
            tab_dirty = true;
        } else {
            show(image, test ? Scene::test : Scene::preview, duration, request);
        }
    }
    refresh_preview = retry_icon;
    next_preview = Clock::now() + 100ms;
}

void VROverlayBridge::leave_setup()
{
    drag = VRDashWidget::none;
    if (view.panel_sample) {
        view.panel_sample.reset();
        tab_dirty = true;
    }
    if (visible == Scene::preview || visible == Scene::test) hide();
    if (!setup) return;
    setup = false;
    tab_dirty = true;
    save_status.clear();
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
        case VRDashWidget::slider_title: cfg.title_scale = .75f + .75f*f; refresh_preview = true; break;
        case VRDashWidget::slider_description: cfg.description_scale = .75f + .75f*f; refresh_preview = true; break;
        case VRDashWidget::slider_smoothing: cfg.smoothing_ms = 150*f; break;
        case VRDashWidget::slider_duration: cfg.duration_sec = 16 * f - 1; break;
        default: return;
    }
    save_status.clear();
    tab_dirty = true;
    // Keep tracking and the toast live, but don't replace the entire SteamVR
    // dashboard texture mid-drag. Commit the panel on release or a short pause.
    next_compose = Clock::now() + 180ms;
}

void VROverlayBridge::activate(VRDashWidget id, size_t index)
{
    if (id != VRDashWidget::test_toast || !save_status.empty() || view.panel_sample)
        tab_dirty = true;
    save_status.clear();
    if (view.panel_sample) {
        view.panel_sample.reset();
        if (id == VRDashWidget::back) return;
    }
    switch (id) {
        case VRDashWidget::tab_achievements:
        case VRDashWidget::tab_history:
            leave_setup();
            view.history = id == VRDashWidget::tab_history;
            view.selected = SIZE_MAX;
            page = 0;
            break;
        case VRDashWidget::entry:
            if (index < rows().size()) {
                view.selected = index;
                view.detail_page = 0;
            }
            break;
        case VRDashWidget::previous_detail: if (view.detail_page) --view.detail_page; break;
        case VRDashWidget::next_detail: ++view.detail_page; break;
        case VRDashWidget::back:
            if (visible == Scene::test) hide();
            view.selected = SIZE_MAX;
            break;
        case VRDashWidget::check_angular: cfg.angular_size = !cfg.angular_size; break;
        case VRDashWidget::sample:
            view.sample = static_cast<VRSample>((int(view.sample)+1)%int(VRSample::count));
            if (visible == Scene::test) hide();
            refresh_preview = true;
            break;
        case VRDashWidget::tab_setup: setup = true; refresh_preview = true; break;
        case VRDashWidget::previous_page: if (page) --page; break;
        case VRDashWidget::next_page: if ((page + 1) * VR_PAGE_SIZE < rows().size()) ++page; break;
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
            if (drag != VRDashWidget::none) next_compose = {};
            drag = VRDashWidget::none;
            continue;
        }
        const bool down = ev.event_type == k_VREvent_MouseButtonDown && (ev.mouse.button & k_VRMouseButton_Left);
        if (!down && (ev.event_type != k_VREvent_MouseMove || drag == VRDashWidget::none)) continue;
        const float x = ev.mouse.x, y = tab_flipped ? ev.mouse.y : VRDashboardImage::HEIGHT - ev.mouse.y;
        if (!std::isfinite(x) || !std::isfinite(y)) continue;
        if (down) {
            if (drag != VRDashWidget::none) next_compose = {};
            drag = VRDashWidget::none;
            last_slider_x = -1;
        }
        for (const auto &hit : hits) {
            if (down) {
                if (x < hit.x0 || x >= hit.x1 || y < hit.y0 || y >= hit.y1) continue;
                if (hit.id >= VRDashWidget::slider_size && hit.id <= VRDashWidget::slider_duration)
                    drag = hit.id;
                else {
                    activate(hit.id,hit.index);
                    break;
                }
            }
            if (drag == hit.id) {
                const int pixel = int(std::clamp(x, float(hit.x0), float(hit.x1)));
                if (pixel != last_slider_x) {
                    last_slider_x = pixel;
                    slider(drag, (x - hit.x0) / (hit.x1 - hit.x0));
                }
                break;
            }
        }
    }
    if ((setup || view.panel_sample || visible == Scene::test) && HasDashboard() && !overlay->IsOverlayVisible(dash)) leave_setup();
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
    if (view.panel_sample && now >= panel_sample_until) {
        view.panel_sample.reset();
        tab_dirty = true;
    }
    if (visible != Scene::hidden && visible != Scene::preview && now >= visible_until) hide();
    if (dash) pump_input();
    if (visible != Scene::hidden && !apply_anchor()) hide();
    if (visible == Scene::toast || visible == Scene::test) update_shimmer(now);
    load_visible_icons();
    if (setup && scene && (visible == Scene::hidden || (visible == Scene::preview && refresh_preview)) &&
        now >= next_preview && cfg.anchor != VRToastAnchor::dashboard_only)
        preview(false);
    if (tab_dirty && now >= next_compose) refresh_dashboard();
}

#endif

// Build with EMU_OVERLAY, vr_overlay.cpp and vr_toast_image.cpp.
// This test supplies the Runtime methods instead of linking vr_runtime.cpp.
#include "overlay/controller_toggle.h"
#include "overlay/frame_average.h"
#include "overlay/vr_overlay.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <thread>

using namespace gbe_vr;
using Handle = VROverlayHandle_t;
using Error = EVROverlayError;
constexpr Error ok = VROverlayError_None;
static uint32_t generation = 1;
static bool connected = true;

static bool use_hand = false;
struct TestSystem : IVRSystem_026 {
    uint32_t GetTrackedDeviceIndexForControllerRole(ETrackedControllerRole role) override {
        return role == ControllerRole_LeftHand ? 1 : 2;
    }
    void GetDeviceToAbsoluteTrackingPose(int, float, TrackedDevicePose *poses, uint32_t count) override {
        auto &head = poses[0];
        auto &hand = poses[count - 1];
        head.valid = head.connected = hand.valid = hand.connected = true;
        head.transform = {{{1,0,0,0}, {0,1,0,0}, {0,0,1,0}}};
        // Controller rolled 90 degrees around Z, half a metre in front.
        hand.transform = {{{0,-1,0,0.06f}, {1,0,0,0}, {0,0,1,-0.5f}}};
    }
#define PAD(n) void _pad##n() override { assert(false); }
    PAD(00) PAD(01) PAD(02) PAD(03) PAD(04) PAD(05) PAD(06) PAD(07) PAD(08)
    PAD(09) PAD(10) PAD(11) PAD(13) PAD(14) PAD(15) PAD(16) PAD(17)
#undef PAD
} tracking;

struct TestOverlay : IVROverlay_028 {
    std::deque<VREvent_Compat_t> events;
    int shows = 0, hides = 0, uploads = 0, destroyed = 0;
    float depth = 0, opacity = 1;
    uint32_t last_device = 0;
    HmdMatrix34_t last_matrix{};
    int scene_uploads = 0;
    bool visible = true, fail_upload = false;

    void click(float x, float y, bool flipped = false) {
        VREvent_Compat_t ev{};
        ev.event_type = k_VREvent_MouseButtonDown;
        ev.mouse = {x, flipped ? y : 1024 - y, k_VRMouseButton_Left, 0};
        events.push_back(ev);
    }
    Error FindOverlay(const char *, Handle *) override { assert(false); return ok; }
    Error CreateOverlay(const char *, const char *, Handle *out) override { *out = 1; return ok; }
    Error CreateDashboardOverlay(const char *, const char *, Handle *main, Handle *thumb) override {
        *main = 2; *thumb = 3; return ok;
    }
    Error DestroyOverlay(Handle) override { ++destroyed; return ok; }
    Error SetOverlayAlpha(Handle, float a) override { opacity = a; assert(a >= 0 && a <= 1); return ok; }
    Error SetOverlaySortOrder(Handle, uint32_t) override { return ok; }
    Error SetOverlayWidthInMeters(Handle, float) override { return ok; }
    Error SetOverlayTransformTrackedDeviceRelative(Handle, uint32_t device, const HmdMatrix34_t *m) override {
        last_device = device;
        last_matrix = *m;
        depth = m->m[2][3];
        return ok;
    }
    Error ShowOverlay(Handle) override { ++shows; return ok; }
    Error HideOverlay(Handle) override { ++hides; return ok; }
    bool IsOverlayVisible(Handle) override { return visible; }
    bool PollNextOverlayEvent(Handle, VREvent_Compat_t *out, uint32_t size) override {
        assert(size == sizeof(*out));
        if (events.empty()) return false;
        *out = events.front();
        events.pop_front();
        return true;
    }
    Error SetOverlayInputMethod(Handle, EVROverlayInputMethod) override { return ok; }
    Error SetOverlayMouseScale(Handle, const HmdVector2_t *) override { return ok; }
    Error SetOverlayRaw(Handle handle, void *pixels, uint32_t w, uint32_t h, uint32_t bpp) override {
        assert(pixels && w && h && bpp == 4);
        if (handle == 1) ++scene_uploads;
        ++uploads;
        return fail_upload ? static_cast<Error>(1) : ok;
    }
    Error SetOverlayFromFile(Handle, const char *) override { assert(false); return ok; }

#define PAD(n) void _pad##n() override { assert(false); }
    PAD(02) PAD(04) PAD(05) PAD(06) PAD(07) PAD(08) PAD(09) PAD(10) PAD(11) PAD(12)
    PAD(13) PAD(14) PAD(15) PAD(17) PAD(18) PAD(19) PAD(21) PAD(23) PAD(24)
    PAD(25) PAD(26) PAD(27) PAD(28) PAD(29) PAD(30) PAD(31) PAD(32) PAD(33) PAD(34)
    PAD(36) PAD(37) PAD(38) PAD(39) PAD(40) PAD(41) PAD(42) PAD(46) PAD(47) PAD(49)
    PAD(51) PAD(53) PAD(54) PAD(55) PAD(56) PAD(57) PAD(58) PAD(59) PAD(60) PAD(61)
    PAD(64) PAD(65) PAD(66)
#undef PAD
} fake;

namespace gbe_vr {
Runtime::~Runtime() = default;
bool Runtime::session_hint() { return false; }
bool Runtime::load() {
    present = []{ return connected; };
    get_token = []{ return generation; };
    return true;
}
void *Runtime::resolve(const char *version, bool) {
    if (use_hand && !std::strcmp(version, k_IVRSystem_Version)) return &tracking;
    return std::strcmp(version, k_IVROverlay_Version) == 0 ? &fake : nullptr;
}
}

static void test_inputs_and_timing()
{
    ControllerButtonState button;
    assert(!button.update(true, true));
    assert(!button.update(true, false));
    assert(button.update(true, true));
    assert(!button.update(true, true));
    assert(!button.update(false, false));
    assert(!button.update(true, true));
    button = {};
    assert(!button.update(true, true));

    FrameAverage avg;
    avg.add(10000000, 500, 0);
    avg.add(30000000, 500, 0);
    assert(avg.fps() == 50 && avg.milliseconds() == 20);
    avg.add(1000000000, 500, 0);
    assert(avg.fps() == 1);
    avg.add(10000000, 500, 0);
    assert(avg.fps() == 100);
    avg.add(40000000, 500, 1);
    assert(avg.fps() == 25);
    for (int i = 0; i < 5; ++i) {
        auto anchor = static_cast<VRToastAnchor>(i);
        assert(parse_vr_anchor(vr_anchor_name(anchor)) == anchor);
    }
}

static void test_dashboard()
{
    VRDashboardImage a, b;
    std::vector<VRDashHitRect> hits;
    assert(ComposeVRDashboardImage({}, "", a));
    assert(ComposeVRDashboardImage({}, "", b, true));
    constexpr size_t stride = VRDashboardImage::WIDTH * 4;
    for (size_t y = 0; y < a.HEIGHT; ++y)
        assert(!std::memcmp(&a.rgba[y * stride], &b.rgba[(a.HEIGHT - 1 - y) * stride], stride));
    std::vector<VRDashboardEntry> list(VR_PAGE_SIZE + 1);
    list.front().title = std::string(200, 'A');
    list.back().title = u8"\u00f1\u4e2d";
    assert(ComposeVRDashboardImage(list, "", a, false, &hits));
    assert(hits.back().id == VRDashWidget::next_page);
    hits.clear();
    assert(ComposeVRDashboardImage(list, "", b, false, &hits, 1));
    assert(hits.back().id == VRDashWidget::previous_page && a.rgba != b.rgba);
}

static void test_native()
{
    VROverlayConfig cfg;
    connected = false;
    { VROverlayBridge flat(cfg); flat.Tick(); assert(!flat.IsActive() && !flat.WantsToast()); }
    connected = true;
    VRToastImageRequest r;
    r.name = r.title = "First";
    {
        VROverlayBridge vr(cfg);
        vr.Tick();
        assert(vr.IsActive() && vr.HasDashboard());
        cfg.fallback_to_head = false;
        assert(!vr.ShowAchievement(r, 10) && fake.shows == 0);
        cfg.fallback_to_head = true;
        fake.fail_upload = true;
        assert(!vr.ShowAchievement(r, 10));
        fake.fail_upload = false;
        assert(vr.ShowAchievement(r, 0) && vr.Busy() && fake.depth == -0.60f);
        assert(!vr.ShowAchievement(r, 0) && fake.shows == 1);
        vr.Tick();
        assert(!vr.Busy() && fake.hides == 1);

        fake.click(400, 74);
        vr.Tick();
        assert(fake.shows == 2);
        fake.visible = false;
        vr.Tick();
        assert(fake.hides == 2);
        fake.visible = true;
        cfg.anchor = VRToastAnchor::dashboard_only;
        cfg.flip_image_y = true;
        vr.PushAchievementList({}, "Achievements");
        assert(vr.ShowAchievement(r, 1000));
        fake.click(400, 74, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(170));
        vr.Tick();
        const int uploads = fake.uploads;
        for (int i = 0; i < 30; ++i) vr.Tick();
        assert(fake.shows == 2 && fake.uploads == uploads);
        fake.click(360, 820, true);
        vr.Tick();
        auto saved = vr.ConsumeSaveRequest();
        assert(saved && saved->flip_image_y && !vr.ConsumeSaveRequest());
        ++generation;
        assert(!vr.IsActive());
        vr.Tick();
        assert(vr.IsActive() && !fake.destroyed);
        ++generation;
    }
    assert(!fake.destroyed);
}

static void test_wrist_effects()
{
    use_hand = true;
    VROverlayConfig cfg;
    VROverlayBridge bridge(cfg);
    bridge.Tick();
    VRToastImageRequest r;
    r.title = "Rare";
    r.rare = true;
    r.animation_ms = 350;
    assert(bridge.ShowAchievement(r, 4000));
    assert(fake.last_device == 1 && fake.opacity < 1);
    auto start = fake.last_matrix;
    std::this_thread::sleep_for(std::chrono::milliseconds(420));
    cfg.anchor = VRToastAnchor::right_wrist;
    bridge.Tick();
    const auto &m = fake.last_matrix;
    assert(fake.last_device == 2 && fake.opacity == 1);
    assert(m.m[1][3] > start.m[1][3]);
    assert(std::abs(m.m[2][2] - 1) < 0.001f && std::abs(m.m[0][1] - 1) < 0.001f);
    cfg.face_user = false;
    const auto before = fake.scene_uploads;
    std::this_thread::sleep_for(std::chrono::milliseconds(560));
    bridge.Tick();
    assert(m.m[2][2] < 0.5f && fake.scene_uploads == before + 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(620));
    bridge.Tick();
    assert(fake.scene_uploads == before + 2);
}

int main()
{
    // Keep companion output separate from a real game.
    auto dir = std::filesystem::current_path() / "overlay-test-output";
    std::filesystem::create_directories(dir);
#ifdef _WIN32
    _wputenv_s(L"TEMP", dir.c_str());
    _wputenv_s(L"TMP", dir.c_str());
#else
    setenv("TMPDIR", dir.c_str(), 1);
#endif
    test_inputs_and_timing();
    test_dashboard();
    test_native();
    test_wrist_effects();
    assert(std::filesystem::file_size(dir / "gbe_vr_achievement_toast.png") > 0);
    std::puts("Overlay tests passed");
}

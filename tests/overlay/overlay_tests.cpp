// Build with EMU_OVERLAY, vr_overlay.cpp and vr_toast_image.cpp.
// This test supplies the Runtime methods instead of linking vr_runtime.cpp.
#include "overlay/controller_toggle.h"
#include "overlay/achievement_list.h"
#include "overlay/frame_average.h"
#include "overlay/vr_overlay.h"
#include "overlay/vr_translations.h"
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
static bool tracked = true;
static float hand_depth = -.5f;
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
        hand.valid = tracked;
        hand.transform = {{{0,-1,0,0.06f}, {1,0,0,0}, {0,0,1,hand_depth}}};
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
    int scene_uploads = 0, panel_uploads = 0;
    int edge_green = 0, glow_alpha = 0;
    int widths = 0;
    float width = 0;
    uint32_t toast_height = 0;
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
    Error SetOverlayWidthInMeters(Handle, float w) override { ++widths; width = w; return ok; }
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
        if (handle == 2) ++panel_uploads;
        if (handle == 1) {
            ++scene_uploads;
            toast_height = h;
            if (h > 31) {
                edge_green = static_cast<uint8_t *>(pixels)[(31*w + w/2)*4 + 1];
                glow_alpha = static_cast<uint8_t *>(pixels)[(20*w + w/2)*4 + 3];
            }
        }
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

static void test_achievement_effects()
{
    using namespace achievement_effect;
    assert(rarity(false, 0.5f) == Rarity::common);
    assert(rarity(true, -1.0f) == Rarity::common);
    assert(rarity(true, 0.0f) == Rarity::legendary);
    assert(rarity(true, 1.0f) == Rarity::legendary);
    assert(rarity(true, 1.01f) == Rarity::epic);
    assert(rarity(true, 10.0f) == Rarity::epic);
    assert(rarity(true, 10.01f) == Rarity::common);
    assert(percentage_text(-1).empty() && percentage_text(101).empty());
    assert(percentage_text(0) == "0.0%" && percentage_text(0.04f) == "<0.1%");
    assert(percentage_text(1) == "1.0%" && percentage_text(1.04f) == "1.04%");
    assert(percentage_text(10.04f) == "10.04%" && percentage_text(10.001f) == ">10%");

    assert(legendary_sweep(449, 6000).strength == 0);
    assert(legendary_sweep(450, 6000).strength == 0);
    const auto peak = legendary_sweep(800, 6000);
    assert(peak.strength == 1 && peak.pulse == 1);
    assert(std::abs(peak.at(0) - .41f) < .001f && std::abs(peak.at(1) - .59f) < .001f);
    assert(legendary_sweep(1149, 6000).strength > 0);
    assert(legendary_sweep(1150, 6000).strength == 0);
    assert(legendary_sweep(150, 300).strength == 1);
    assert(legendary_sweep(300, 300).strength == 0);

    VRToastImageRequest request;
    request.title = "LEGENDARY";
    request.description = std::string(500, 'A');
    request.achieved = true;
    request.tier = Rarity::legendary;
    VRToastImage original, frame, flipped, flipped_frame;
    assert(ComposeVRToastImage(request, original));
    assert(original.height > original.HEIGHT);
    ComposeVRLegendaryFrame(original, frame, peak);
    const int w = original.WIDTH, h = int(original.height);
    auto pixel = [&](const VRToastImage &image, int x, int y) {
        return &image.rgba[(w*y+x)*4];
    };
    const int top = int(peak.at(31.5f/h)*w), bottom = int(peak.at(1-31.5f/h)*w);
    assert(pixel(original,top,31)[1] == 100);
    assert(pixel(frame,top,31)[1] > 240 && pixel(frame,bottom,h-32)[1] > 240);
    assert(pixel(frame,bottom,31)[1] == 100);
    assert(pixel(frame,w/2,20)[3] > pixel(original,w/2,20)[3]);
    assert(pixel(frame,w/2,40)[0] > pixel(original,w/2,40)[0]);
    size_t bright = 0;
    for (size_t i = 0; i < original.rgba.size(); i += 4) {
        if (original.rgba[i+1] > 230) {
            assert(!std::memcmp(&frame.rgba[i], &original.rgba[i], 4));
            ++bright;
        }
    }
    assert(bright > 0);
    request.flip_y = true;
    assert(ComposeVRToastImage(request, flipped));
    ComposeVRLegendaryFrame(flipped, flipped_frame, peak);
    for (int y = 0; y < h; ++y)
        assert(!std::memcmp(pixel(frame,0,y),pixel(flipped_frame,0,h-1-y),w*4));
    ComposeVRLegendaryFrame(original, frame, legendary_sweep(1150,6000));
    assert(frame.rgba == original.rgba);
    request.for_progress = true;
    assert(ComposeVRToastImage(request, frame) && frame.tier == Rarity::common);
}

static void test_achievement_list()
{
    struct Entry { bool achieved; uint32_t unlock_time; float unlock_percentage; };
    std::vector<Entry> items{
        {false, 0, -1}, {true, 10, 4}, {false, 0, 0},
        {true, 30, 7}, {false, 0, 12}, {false, 0, 12}
    };
    desktop_achievements::Order order;
    order.refresh(items);
    assert((order.unlocked == std::vector<size_t>{3, 1}));
    assert((order.locked == std::vector<size_t>{4, 5, 2, 0}));
    items[0].unlock_percentage = 68;
    order.dirty = true;
    order.refresh(items);
    assert(order.locked.front() == 0);

    auto &rows = order.locked_rows;
    rows.prepare(4, 320, 80);
    size_t calls = 0;
    rows.visible(80, 195, [&](size_t i, float y) {
        ++calls;
        assert(i == calls);
        assert(y == (i == 1 ? 80 : 180));
        return i == 1 ? 100.f : 50.f;
    });
    assert(calls == 2);
    assert((rows.offsets == std::vector<float>{0, 80, 180, 230, 310}));
    order.refresh(items);
    assert(rows.first(229) == 2 && rows.first(230) == 3);
    assert(rows.first(310) == 4);
    rows.prepare(4, 640, 80);
    assert(rows.offsets.back() == 320);

    items[0] = {true, 42, 68};
    order.dirty = true;
    order.refresh(items);
    assert(rows.offsets.empty() && order.unlocked.front() == 0);
    rows.prepare(10000, 640, 80);
    calls = 0;
    rows.visible(799600, 800000, [&](size_t i, float) {
        assert(i >= 9995);
        ++calls;
        return 80.f;
    });
    assert(calls == 5);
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

    const auto now = ControllerButtonState::Clock::now();
    assert(!button.update(false, false, now));
    assert(!button.should_poll(now + std::chrono::milliseconds(1999)));
    assert(button.should_poll(now + std::chrono::seconds(2)));
    assert(!button.update(true, true, now + std::chrono::seconds(2)));
    assert(button.should_poll(now + std::chrono::milliseconds(2001)));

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
    avg.reset();
    assert(avg.fps() == 0 && avg.milliseconds() == 0);
    FrameLows lows;
    for (int i = 0; i < 99; ++i) lows.add(10000000);
    assert(lows.fps() == 0);
    lows.add(40000000);
    assert(lows.fps() == 25);
    for (int i = 0; i < 99; ++i) lows.add(10000000);
    lows.add(60000000);
    assert(lows.fps() == 20);
    for (int i = 0; i < 1000; ++i) lows.add(10000000);
    assert(lows.fps() == 100);
    lows.reset();
    assert(lows.fps() == 0);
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
    VRDashView view;
    for (int i = 0; i < VR_LANGUAGE_COUNT; ++i)
        vr_labels(i).visit([](const std::string &text) { assert(!text.empty()); });
    view.labels = vr_labels(22);
    assert(view.labels.left == u8"Mu\u00f1eca izquierda");
    assert(view.labels.epic == u8"\u00c9pico" && view.labels.legendary == "Legendario");
    view.selected = 0;
    list[0].description = std::string(1500, 'W') + "END";
    list[0].max_progress = 20;
    list[0].progress = 12;
    list[0].icon_size = 1;
    list[0].icon_rgba.assign(4, char(255));
    auto contains = [&](VRDashWidget id) {
        return std::any_of(hits.begin(), hits.end(), [=](auto &hit){ return hit.id == id; });
    };
    assert(ComposeVRDashboardImage(list, "", a, false, &hits, 0, nullptr, view));
    assert(contains(VRDashWidget::back) && contains(VRDashWidget::next_detail));
    assert(contains(VRDashWidget::test_toast) && !contains(VRDashWidget::previous_detail));
    view.detail_page = 100;
    assert(ComposeVRDashboardImage(list, "", b, false, &hits, 0, nullptr, view));
    assert(a.rgba != b.rgba && !contains(VRDashWidget::next_detail) && contains(VRDashWidget::previous_detail));
    list[0].hidden = true;
    assert(ComposeVRDashboardImage(list, "", b, true, &hits, 0, nullptr, view));
    assert(!contains(VRDashWidget::test_toast));
    VROverlayConfig config;
    assert(ComposeVRDashboardSetupImage(config, "", b, hits, false));
    assert(contains(VRDashWidget::slider_title) && contains(VRDashWidget::slider_description));
    assert(!contains(VRDashWidget::slider_tilt) && contains(VRDashWidget::check_angular));
    for (const auto &hit : hits)
        assert(hit.x0 < hit.x1 && hit.y0 < hit.y1 && hit.x1 <= b.WIDTH && hit.y1 <= b.HEIGHT);
}

static void test_text()
{
    VRToastImageRequest r;
    VRToastImage a, b;
    assert(!ComposeVRToastImage(r, a));
    r.title = "AA";
    r.description = "Body";
    VRFont font;
    VRGlyph glyph{};
    glyph.width = glyph.height = glyph.advance = VR_FONT_EM;
    glyph.alpha.assign(VR_FONT_EM*VR_FONT_EM, 128);
    font['A'] = glyph;
    r.background[0] = r.background[1] = r.background[2] = 0;
    assert(ComposeVRToastImage(r, a, &font));
    assert(a.height == a.HEIGHT && a.rgba.size() == size_t(a.WIDTH)*a.height*4);
    // Fractional glyph coverage survives rendering over an opaque black background.
    assert(a.rgba[(150*a.WIDTH + 64)*4] == 128);
    r.title_scale = 1.5f;
    assert(ComposeVRToastImage(r, b, &font) && a.rgba != b.rgba);
    r.description_scale = 1.5f;
    r.description = std::string(1000, 'x');
    r.max_progress = 10;
    r.progress = 6;
    r.for_progress = true;
    assert(ComposeVRToastImage(r, a, &font));
    assert(a.height > a.HEIGHT && a.height <= a.MAX_HEIGHT);
    r.flip_y = true;
    assert(ComposeVRToastImage(r, b, &font) && a.height == b.height);
    const size_t stride = a.WIDTH*4;
    for (size_t y=0; y<a.height; ++y)
        assert(!std::memcmp(&a.rgba[y*stride], &b.rgba[(a.height-1-y)*stride], stride));
    std::vector<uint8_t> png;
    assert(EncodeVRToastPNG(b, png));
    assert((uint32_t(png[22])*256 + png[23]) == b.height);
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
        // The panel-only anchor must keep even explicit tests inside the dashboard.
        fake.click(170, 820, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        vr.Tick();
        assert(fake.shows == 2 && fake.uploads > uploads);
        fake.click(140, 950, true);
        vr.Tick();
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
    r.tier = achievement_effect::Rarity::epic;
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

static void test_legendary_wrist()
{
    VROverlayConfig cfg;
    VROverlayBridge bridge(cfg);
    bridge.Tick();
    VRToastImageRequest r;
    r.title = "Legendary";
    r.achieved = true;
    r.tier = achievement_effect::Rarity::legendary;
    r.animation_ms = 100;
    assert(bridge.ShowAchievement(r, 4000));
    const int initial = fake.scene_uploads;
    const int base_alpha = fake.glow_alpha;
    assert(fake.last_device == 1 && fake.edge_green == 100);
    std::this_thread::sleep_for(std::chrono::milliseconds(890));
    bridge.Tick();
    assert(fake.scene_uploads == initial + 1 && fake.glow_alpha > base_alpha);
    std::this_thread::sleep_for(std::chrono::milliseconds(440));
    bridge.Tick();
    assert(fake.scene_uploads == initial + 2 && fake.edge_green == 100 && fake.glow_alpha == base_alpha);
    bridge.Tick();
    assert(fake.scene_uploads == initial + 2);
}

static void test_tracking()
{
    VROverlayConfig cfg;
    cfg.angular_size = true;
    cfg.smoothing_ms = 150;
    VROverlayBridge bridge(cfg);
    bridge.Tick();
    VRToastImageRequest r;
    r.title = "Tracking";
    assert(bridge.ShowAchievement(r, 5000));
    assert(std::abs(fake.width-.22f) < .001f);
    const int initial = fake.widths;
    bridge.Tick();
    assert(fake.widths == initial);
    hand_depth = -.75f;
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    bridge.Tick();
    assert(fake.width > .22f && fake.width < .30f);
    tracked = false;
    bridge.Tick();
    assert(fake.last_device == 0 && fake.depth > -.6f && bridge.Busy());
    tracked = true;
    cfg.smoothing_ms = 0;
    bridge.Tick();
    assert(fake.last_device == 1 && fake.width == .30f);
    hand_depth = -.5f;
    cfg.fallback_to_head = false;
    tracked = false;
    bridge.Tick();
    assert(!bridge.Busy());
    tracked = true;
}

static void test_history_and_preview()
{
    VROverlayConfig cfg;
    VROverlayBridge bridge(cfg);
    VRToastImageRequest style;
    style.animation_ms = 250;
    bridge.ConfigurePreview(style, 2000, vr_labels(22));
    VRDashboardEntry entry;
    entry.name = "real";
    entry.title = "Real";
    entry.description = "Description";
    entry.achieved = true;
    bridge.PushAchievementList({entry}, "1/1");
    int icons = 0;
    bridge.load_icon = [&](VRDashboardEntry &e) {
        ++icons;
        e.icon_size = 1;
        e.icon_rgba.assign(4, char(255));
        return true;
    };
    bridge.Tick();
    assert(icons == 1);
    VRToastImageRequest r;
    r.name = entry.name;
    r.title = entry.title;
    r.achieved = true;
    assert(bridge.ShowAchievement(r, 0));
    auto click = [&](int x, int y) {
        std::this_thread::sleep_for(std::chrono::milliseconds(115));
        fake.click(float(x), float(y));
        bridge.Tick();
    };
    click(780,60); // History
    click(200,218); // Detail
    int shows = fake.shows;
    click(760,950); // Test the actual entry, without consuming a queue slot.
    assert(fake.shows == shows+1 && fake.opacity < 1 && !bridge.Busy());
    click(420,60); // Setup
    click(730,135); // Epic
    click(170,818);
    assert(fake.edge_green == 215 && fake.opacity < 1 && !bridge.Busy());
    click(730,135); // Legendary
    assert(fake.edge_green == 100 && fake.opacity == 1);
    click(170,818);
    assert(fake.edge_green == 100 && fake.opacity < 1 && !bridge.Busy());
    click(730,135); // Progress
    click(730,135); // Long
    assert(fake.toast_height > VRToastImage::HEIGHT);
    click(730,135); // Real
    assert(fake.toast_height == VRToastImage::HEIGHT);
    // The wrist follows the slider while the dashboard keeps its old texture.
    const auto panels = fake.panel_uploads;
    const auto previews = fake.shows;
    click(350,210);
    assert(fake.width < .1f && fake.panel_uploads == panels);
    VREvent_Compat_t ev{};
    ev.event_type = k_VREvent_MouseMove;
    ev.mouse.x = 800;
    fake.events.push_back(ev);
    std::this_thread::sleep_for(std::chrono::milliseconds(115));
    bridge.Tick();
    assert(fake.width > .28f && fake.panel_uploads == panels);
    ev.event_type = k_VREvent_MouseButtonUp;
    fake.events.push_back(ev);
    bridge.Tick();
    assert(fake.panel_uploads == panels + 1 && fake.shows == previews);
    click(600,631);
    click(807,391);
    click(339,437);
    assert(fake.shows == previews);
    click(400,818);
    const auto saved = bridge.ConsumeSaveRequest();
    assert(saved && saved->angular_size && saved->title_scale > 1.45f && saved->description_scale < .8f);
    assert(bridge.ShowAchievement(r, 1000) && bridge.Busy());
    click(170,818);
    assert(bridge.Busy());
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
    test_achievement_effects();
    test_achievement_list();
    test_inputs_and_timing();
    test_text();
    test_dashboard();
    test_native();
    test_wrist_effects();
    test_legendary_wrist();
    test_tracking();
    test_history_and_preview();
    assert(std::filesystem::file_size(dir / "gbe_vr_achievement_toast.png") > 0);
    std::puts("Overlay tests passed");
}

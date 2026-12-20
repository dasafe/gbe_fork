#ifndef __INCLUDED_GBE_VR_TOAST_IMAGE_H__
#define __INCLUDED_GBE_VR_TOAST_IMAGE_H__

// Raw RGBA for native uploads, optionally encoded as PNG for companion tools.
#include "dll/vr_config.h"
#include "overlay/achievement_effect.h"
#include <unordered_map>
#include <optional>
#include <string>
#include <vector>
#include <cstdint>

#ifdef EMU_OVERLAY

// Own the glyph masks separately from ImGui's GPU atlas and lifetime.
inline constexpr int VR_FONT_EM = 64;
struct VRGlyph {
    int width{}, height{}, top{}, left{}, advance{};
    std::vector<uint8_t> alpha;
};
using VRFont = std::unordered_map<uint32_t, VRGlyph>;

struct VRToastImageRequest {
    std::string name{};
    bool achieved = false;
    std::string title{};
    std::string description{};
    std::string icon_rgba{};   // raw RGBA bytes, square; empty = no icon
    uint32_t icon_size = 0;    // width == height when icon present
    uint32_t progress = 0;
    uint32_t max_progress = 0;
    bool for_progress = false;
    achievement_effect::Rarity tier = achievement_effect::Rarity::common;
    bool flip_y = false;
    float background[4] = {0.12f, 0.14f, 0.21f, 1.0f};
    float rounding = 10.0f;
    float title_scale = 1, description_scale = 1;
    uint32_t animation_ms = 0;
    int slide_x = 1, slide_y = 0;
};

// The physical width is set independently by the OpenVR overlay.
struct VRToastImage {
    static constexpr uint32_t WIDTH = 1536;
    static constexpr uint32_t HEIGHT = 432, MAX_HEIGHT = 912;
    uint32_t height = HEIGHT;
    achievement_effect::Rarity tier = achievement_effect::Rarity::common;
    bool flipped{}, has_icon{};
    std::array<uint8_t, 4> background{};
    std::vector<uint8_t> rgba{}; // WIDTH*height*4
};

// Returns false only on empty title+description (nothing to draw).
bool ComposeVRToastImage(const VRToastImageRequest &req, VRToastImage &out, const VRFont *font = nullptr,
                         const VRFont *description_font = nullptr);

// Reuse the output buffer and keep the original (including glyphs) unchanged.
void ComposeVRLegendaryFrame(const VRToastImage &original, VRToastImage &out, achievement_effect::Sweep sweep);

// Dashboard achievements list, 1024x1024 for the SteamVR tab.
struct VRDashboardEntry {
    std::string title{};
    std::string description{};
    std::string name{}, date{};
    std::string icon_rgba{};
    uint32_t icon_size{}, progress{}, max_progress{};
    bool hidden{}, icon_checked{};
    std::string detail{}; // e.g. "12.5%" global unlock rate, may be empty
    bool achieved = false;
    achievement_effect::Rarity tier = achievement_effect::Rarity::common;
};

struct VRDashboardImage {
    static constexpr uint32_t WIDTH = 1024;
    static constexpr uint32_t HEIGHT = 1024;
    std::vector<uint8_t> rgba{}; // WIDTH*HEIGHT*4
};

// Six laser-selectable cards per page, with a separate paginated detail view.
inline constexpr size_t VR_PAGE_SIZE = 6;
enum class VRSample { normal, epic, legendary, progress, long_text, real, count };
struct VRControls {
    std::string left = "Left wrist", right = "Right wrist", head = "Head", chest = "Chest", panel = "Panel",
        width = "Width", tilt = "Tilt", duration = "Duration", face = "Face headset", fallback = "Head fallback",
        suppress = "Hide desktop toast", flip = "Flip vertically", title = "Title", description = "Description",
        smoothing = "Smoothing", angular = "Constant angle", epic = "Epic", legendary = "Legendary", normal = "Normal",
        long_text = "Long text", real = "In game", saved = "Saved", failed = "Save failed";
};
struct VRLabels : VRControls {
    std::string achievements = "Achievements", history = "History", settings = "Settings",
        unlocked = "Unlocked", locked = "Locked", progress = "Progress", save = "Save",
        close = "Close", empty = "No notifications yet", test = "Test achievement", hidden = "Hidden achievement";
    template<class Add> void visit(Add add) const {
        add(achievements);
        add(history);
        add(settings);
        add(unlocked);
        add(locked);
        add(progress);
        add(save);
        add(close);
        add(empty);
        add(test);
        add(hidden);
        add(left);
        add(right);
        add(head);
        add(chest);
        add(panel);
        add(width);
        add(tilt);
        add(duration);
        add(face);
        add(fallback);
        add(suppress);
        add(flip);
        add(title);
        add(description);
        add(smoothing);
        add(angular);
        add(epic);
        add(legendary);
        add(normal);
        add(long_text);
        add(real);
        add(saved);
        add(failed);
    }
};
struct VRDashView {
    VRLabels labels;
    bool history{};
    size_t selected = SIZE_MAX, detail_page{};
    VRSample sample{};
    const VRFont *body{};
    std::optional<VRToastImage> panel_sample;
};
bool ComposeVRDashboardImage(const std::vector<VRDashboardEntry> &entries,
                             const std::string &header,
                             VRDashboardImage &out,
                             bool flip_y = false,
                             std::vector<struct VRDashHitRect> *hits = nullptr,
                             size_t page = 0, const VRFont *font = nullptr, const VRDashView &view = {});

// Interactive dashboard: widget ids for hit-testing the setup view.
enum class VRDashWidget : uint8_t {
    none = 0,
    tab_achievements,
    tab_setup,
    tab_history,
    entry, back, sample, previous_detail, next_detail,
    previous_page,
    next_page,
    anchor_cycle,
    slider_size,
    slider_ox,
    slider_oy,
    slider_oz,
    slider_tilt,
    slider_title,
    slider_description,
    slider_smoothing,
    slider_duration,
    check_angular,
    check_suppress,
    check_fallback,
    check_face_user,
    check_flip,
    test_toast,
    save,
};

struct VRDashHitRect {
    VRDashWidget id = VRDashWidget::none;
    uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0; // canvas px, top-left origin
    size_t index{};
};

// Toast Setup view (1024x1024). Records one hit rect per widget into hits.
bool ComposeVRDashboardSetupImage(const VROverlayConfig &setup,
                                  const std::string &header,
                                  VRDashboardImage &out,
                                  std::vector<VRDashHitRect> &hits,
                                  bool flip_y = false, const VRFont *font = nullptr, const VRDashView &view = {});

// PNG-encode an RGBA image. Returns false on failure.
bool EncodeVRToastPNG(const VRToastImage &img, std::vector<uint8_t> &out_png);
bool EncodeVRDashboardPNG(const VRDashboardImage &img, std::vector<uint8_t> &out_png);

#endif // EMU_OVERLAY

#endif // __INCLUDED_GBE_VR_TOAST_IMAGE_H__

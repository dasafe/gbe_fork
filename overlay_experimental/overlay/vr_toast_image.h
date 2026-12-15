#ifndef __INCLUDED_GBE_VR_TOAST_IMAGE_H__
#define __INCLUDED_GBE_VR_TOAST_IMAGE_H__

// Raw RGBA for native uploads, optionally encoded as PNG for companion tools.
#include "dll/vr_config.h"
#include <unordered_map>
#include <string>
#include <vector>
#include <cstdint>

#ifdef EMU_OVERLAY

// Own the glyph masks separately from ImGui's GPU atlas and lifetime.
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
    bool rare = false;         // <=10% unlock rate: gold border
    bool flip_y = false;
    float background[4] = {0.12f, 0.14f, 0.21f, 1.0f};
    float rounding = 10.0f;
    uint32_t animation_ms = 0;
    int slide_x = 1, slide_y = 0;
};

// The physical width is set independently by the OpenVR overlay.
struct VRToastImage {
    static constexpr uint32_t WIDTH = 2048;
    static constexpr uint32_t HEIGHT = 576;
    std::vector<uint8_t> rgba{}; // WIDTH*HEIGHT*4
};

// Returns false only on empty title+description (nothing to draw).
bool ComposeVRToastImage(const VRToastImageRequest &req, VRToastImage &out, const VRFont *font = nullptr,
                         const VRFont *description_font = nullptr);

// Dashboard achievements list (mirrors the flat achievements window:
// unlocked gold first, then locked gray). 1024x1024 for the SteamVR tab.
struct VRDashboardEntry {
    std::string title{};
    std::string description{};
    std::string detail{}; // e.g. "12.5%" global unlock rate, may be empty
    bool achieved = false;
    bool rare = false;    // achieved + <=10%: gold marker
};

struct VRDashboardImage {
    static constexpr uint32_t WIDTH = 1024;
    static constexpr uint32_t HEIGHT = 1024;
    std::vector<uint8_t> rgba{}; // WIDTH*HEIGHT*4
};

// header example: "GSE Achievements (3/25)". Empty entries => "no data" panel.
// When hits != nullptr, tab-switch rects are appended (canvas px, top-left origin).
inline constexpr size_t VR_PAGE_SIZE = 20;
bool ComposeVRDashboardImage(const std::vector<VRDashboardEntry> &entries,
                             const std::string &header,
                             VRDashboardImage &out,
                             bool flip_y = false,
                             std::vector<struct VRDashHitRect> *hits = nullptr,
                             size_t page = 0, const VRFont *font = nullptr);

// Interactive dashboard: widget ids for hit-testing the setup view.
enum class VRDashWidget : uint8_t {
    none = 0,
    tab_achievements,
    tab_setup,
    previous_page,
    next_page,
    anchor_cycle,
    slider_size,
    slider_ox,
    slider_oy,
    slider_oz,
    slider_tilt,
    slider_duration,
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
};

// Toast Setup view (1024x1024). Records one hit rect per widget into hits.
bool ComposeVRDashboardSetupImage(const VROverlayConfig &setup,
                                  const std::string &header,
                                  VRDashboardImage &out,
                                  std::vector<VRDashHitRect> &hits,
                                  bool flip_y = false);

// PNG-encode an RGBA image. Returns false on failure.
bool EncodeVRToastPNG(const VRToastImage &img, std::vector<uint8_t> &out_png);
bool EncodeVRDashboardPNG(const VRDashboardImage &img, std::vector<uint8_t> &out_png);

#endif // EMU_OVERLAY

#endif // __INCLUDED_GBE_VR_TOAST_IMAGE_H__

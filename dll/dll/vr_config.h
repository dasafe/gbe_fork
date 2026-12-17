#pragma once

#include <cstdint>
#include <string>
#include <cctype>

enum class VRToastAnchor : uint8_t { left_wrist, right_wrist, head, chest, dashboard_only };

inline const char *vr_anchor_name(VRToastAnchor anchor)
{
    switch (anchor) {
        case VRToastAnchor::right_wrist: return "right_wrist";
        case VRToastAnchor::head: return "head";
        case VRToastAnchor::chest: return "chest";
        case VRToastAnchor::dashboard_only: return "dashboard_only";
        default: return "left_wrist";
    }
}

inline VRToastAnchor parse_vr_anchor(std::string v)
{
    for (auto &c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (v == "right_wrist" || v == "right" || v == "r_wrist" || v == "1") return VRToastAnchor::right_wrist;
    if (v == "head" || v == "hmd" || v == "face" || v == "2") return VRToastAnchor::head;
    if (v == "chest" || v == "knee-chest" || v == "knee_chest" || v == "body" || v == "3") return VRToastAnchor::chest;
    if (v == "dashboard_only" || v == "dashboard" || v == "disabled" || v == "none" || v == "4") return VRToastAnchor::dashboard_only;
    return VRToastAnchor::left_wrist;
}

// VR achievement toast placement (mirrors [overlay::vr] in configs.overlay.ini).
// 0=left_wrist, 1=right_wrist, 2=head, 3=chest (knee-chest), 4=dashboard_only
struct VROverlayConfig {
    bool enable_vr_overlay = true;
    VRToastAnchor anchor = VRToastAnchor::left_wrist;
    float width_m = 0.22f;
    float title_scale = 1.0f;
    float description_scale = 1.0f;
    float smoothing_ms = 45.0f;
    bool angular_size = false;
    float offset_x = 0.0f;
    float offset_y = 0.06f;
    float offset_z = 0.0f;
    bool face_user = true;
    float tilt_deg = 45.0f;
    float duration_sec = -1.0f; // <=0 reuses desktop Notification_Duration_Achievement
    bool suppress_desktop_achievements = true; // HMD-exclusive toasts in VR
    bool fallback_to_head = true;
    bool flip_image_y = false; // escape hatch if a runtime shows file images upside-down
};

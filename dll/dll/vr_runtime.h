#pragma once

#include <cstdint>

namespace gbe_vr {
enum EVRInitError : int { VRInitError_None = 0, VRInitError_Init_NotInitialized = 109 };
enum EVRApplicationType : int { VRApplication_Overlay = 2 };
inline constexpr char k_IVROverlay_Version[] = "IVROverlay_028";
inline constexpr char k_IVRSystem_Version[] = "IVRSystem_026";

// The library handle keeps openvr_api loaded. Interfaces belong to a single
// init token and must be discarded when the game shuts down or reinitializes.
class Runtime {
    void *module = nullptr;
    void *(*get_interface)(const char *, EVRInitError *) = nullptr;
    uint32_t (*get_token)() = nullptr;
    bool (*present)() = nullptr;
    uint32_t (*init)(EVRInitError *, EVRApplicationType, const char *) = nullptr;
    void (*shutdown)() = nullptr;
    uint32_t owned_token = 0;

public:
    Runtime() = default;
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;
    ~Runtime();
    bool load();
    bool has_hmd() const { return present && present(); }
    uint32_t token() const { return get_token ? get_token() : 0; }
    void *resolve(const char *version, bool allow_init = false);
    bool running();
    static bool session_hint();
};
}

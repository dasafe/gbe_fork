#include "dll/vr_runtime.h"
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace gbe_vr {
static bool enabled(const char *key)
{
    const char *value = std::getenv(key);
    return value && std::strcmp(value, "1") == 0;
}

bool Runtime::session_hint()
{
    // XR_RUNTIME_JSON only selects a runtime. It does not imply a running session.
    return !enabled("GBE_DISABLE_VR") && (enabled("STEAMVR_RUNNING") || enabled("VR_RUNNING"));
}

bool Runtime::load()
{
    if (enabled("GBE_DISABLE_VR")) return false;
    if (module) return true;
#ifdef _WIN32
    module = LoadLibraryW(L"openvr_api.dll");
    auto symbol = [this](const char *key) { return GetProcAddress(static_cast<HMODULE>(module), key); };
#else
    module = dlopen("libopenvr_api.so", RTLD_NOW | RTLD_LOCAL);
    if (!module) module = dlopen("libopenvr_api.so.1", RTLD_NOW | RTLD_LOCAL);
    auto symbol = [this](const char *key) { return dlsym(module, key); };
#endif
    if (!module) return false;
    present = reinterpret_cast<decltype(present)>(symbol("VR_IsHmdPresent"));
    get_interface = reinterpret_cast<decltype(get_interface)>(symbol("VR_GetGenericInterface"));
    get_token = reinterpret_cast<decltype(get_token)>(symbol("VR_GetInitToken"));
    init = reinterpret_cast<decltype(init)>(symbol("VR_InitInternal2"));
    shutdown = reinterpret_cast<decltype(shutdown)>(symbol("VR_ShutdownInternal"));
    return true;
}

void *Runtime::resolve(const char *version, bool allow_init)
{
    if (!get_interface || !get_token) return nullptr;
    EVRInitError error = VRInitError_None;
    auto ptr = get_interface(version, &error);
    // Never start SteamVR just because a flat game bundles the library.
    // Only attach in overlay mode when a session is explicitly signalled.
    if (!ptr && error == VRInitError_Init_NotInitialized && allow_init &&
        session_hint() && init && shutdown && has_hmd()) {
        const auto started = init(&error, VRApplication_Overlay, nullptr);
        if (error != VRInitError_None || !started) return nullptr;
        owned_token = started;
        ptr = get_interface(version, &error);
    }
    return error == VRInitError_None ? ptr : nullptr;
}

bool Runtime::running()
{
    if (!load()) return session_hint();
    return has_hmd() && (resolve(k_IVRSystem_Version) || session_hint());
}

Runtime::~Runtime()
{
    if (!module) return;
    if (owned_token && owned_token == token()) shutdown();
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(module));
#else
    dlclose(module);
#endif
}
}

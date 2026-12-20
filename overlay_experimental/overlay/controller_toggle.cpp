/* Copyright (C) 2019 Mr Goldberg
   This file is part of the Goldberg Emulator

   The Goldberg Emulator is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public
   License as published by the Free Software Foundation; either
   version 3 of the License, or (at your option) any later version.

   The Goldberg Emulator is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with the Goldberg Emulator; if not, see
   <http://www.gnu.org/licenses/>.  */

#ifdef EMU_OVERLAY

#include "overlay/controller_toggle.h"

#ifdef _WIN32

#include <windows.h>
#include <xinput.h>

namespace {

using XInputGetStateFn = DWORD (WINAPI *)(DWORD dwUserIndex, XINPUT_STATE *pState);

constexpr DWORD XI_MAX_COUNT = 4;

// XINPUT_GAMEPAD_* button bits. Guide is defined here explicitly: not all
// SDK headers ship XINPUT_GAMEPAD_GUIDE, and it's the whole point of this class.
constexpr unsigned short XI_GAMEPAD_GUIDE = 0x0400;
constexpr unsigned short XI_GAMEPAD_START = 0x0010;
constexpr unsigned short XI_GAMEPAD_BACK  = 0x0020;

// The undocumented ordinal-100 XInput export ("XInputGetStateEx") is the only
// one that reports the Guide button.
constexpr WORD XI_GET_STATE_EX_ORDINAL = 100;

// try the newest runtime first; all of these may be present on a given machine
const wchar_t *const XI_DLL_CANDIDATES[] = {
    L"xinput1_4.dll",
    L"xinput1_3.dll",
    L"xinput9_1_0.dll",
};

} // namespace

#endif // _WIN32

ControllerToggle::~ControllerToggle()
{
#ifdef _WIN32
    if (input_lib_ != nullptr) {
        FreeLibrary(static_cast<HMODULE>(input_lib_));
        input_lib_ = nullptr;
    }
#endif
}

void ControllerToggle::Configure(bool enabled, Button button)
{
    Reset();
    enabled_ = enabled;
    button_ = button;

#ifdef _WIN32
    if (!enabled_) return;

    if (!LoadInput()) {
        enabled_ = false;
        return;
    }
#else
    enabled_ = false;
#endif
}

bool ControllerToggle::Poll()
{
#ifdef _WIN32
    if (!enabled_ || get_state_fn_ == nullptr) return false;

    auto get_state = reinterpret_cast<XInputGetStateFn>(get_state_fn_);
    const unsigned short mask = ButtonMask();

    const auto now = ControllerButtonState::Clock::now();
    bool rising = false;
    for (DWORD i = 0; i < XI_MAX_COUNT; ++i) {
        if (!slots_[i].should_poll(now)) continue;
        XINPUT_STATE state{};
        const bool connected = get_state(i, &state) == ERROR_SUCCESS;
        rising |= slots_[i].update(connected, (state.Gamepad.wButtons & mask) != 0, now);
    }
    return rising;
#else
    (void)enabled_;
    (void)button_;
    return false;
#endif
}

#ifdef _WIN32

bool ControllerToggle::LoadInput()
{
    if (get_state_fn_ && (button_ != Button::Guide || guide_available_)) return true;
    if (input_lib_) {
        FreeLibrary(static_cast<HMODULE>(input_lib_));
        input_lib_ = get_state_fn_ = nullptr;
    }

    for (const auto dll_name : XI_DLL_CANDIDATES) {
        HMODULE mod = LoadLibraryW(dll_name);
        if (mod == nullptr) continue;

        auto get_state_ex = reinterpret_cast<XInputGetStateFn>(GetProcAddress(mod, MAKEINTRESOURCEA(XI_GET_STATE_EX_ORDINAL)));
        auto get_state = reinterpret_cast<XInputGetStateFn>(GetProcAddress(mod, "XInputGetState"));

        // prefer the Guide-capable export; fall back to the public one so that
        // start/back still work on runtimes without the undocumented export
        if (get_state_ex != nullptr) {
            input_lib_ = mod;
            get_state_fn_ = reinterpret_cast<void *>(get_state_ex);
            guide_available_ = true;
            return true;
        }
        if (get_state != nullptr && button_ != Button::Guide) {
            input_lib_ = mod;
            get_state_fn_ = reinterpret_cast<void *>(get_state);
            guide_available_ = false;
            return true;
        }

        FreeLibrary(mod);
    }

    return false;
}

unsigned short ControllerToggle::ButtonMask() const
{
    switch (button_) {
        case Button::Guide: return XI_GAMEPAD_GUIDE;
        case Button::Start: return XI_GAMEPAD_START;
        case Button::Back:  return XI_GAMEPAD_BACK;
    }
    return 0;
}

#endif // _WIN32

#endif // EMU_OVERLAY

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

#ifndef __INCLUDED_CONTROLLER_TOGGLE_H__
#define __INCLUDED_CONTROLLER_TOGGLE_H__

#ifdef EMU_OVERLAY

#include <chrono>

// Forget the previous sample on focus loss or disconnect. A held button
// must first be released before it can generate another rising edge.
struct ControllerButtonState {
    using Clock = std::chrono::steady_clock;
    Clock::time_point next_probe{};
    bool should_poll(Clock::time_point now) const { return now >= next_probe; }

    bool sampled = false;
    bool held = false;
    bool update(bool connected, bool down, Clock::time_point now = {}) {
        // Poll occupied slots every frame. Scanning disconnected XInput slots
        // is relatively expensive, and is only needed to detect hot-plug.
        next_probe = connected ? Clock::time_point{} : now + std::chrono::seconds(2);
        const bool pressed = connected && sampled && down && !held;
        sampled = connected;
        held = down;
        return pressed;
    }
};

// Polls a game controller button and reports a single "pressed" rising edge,
// so a controller can open/close the in-game overlay just like the
// keyboard hotkey.
//
// Windows: uses XInput. The Xbox/Guide ("Home") bit is intentionally hidden by
// the public XInputGetState() export, so we resolve the undocumented ordinal 100
// export (XInputGetStateEx), which does report it, once during Configure().
// Non-Windows: currently a no-op stub (Linux evdev BTN_MODE is deferred).
class ControllerToggle
{
public:
    enum class Button
    {
        Guide,
        Start,
        Back,
    };

    ControllerToggle() = default;
    ~ControllerToggle();

    ControllerToggle(ControllerToggle const&) = delete;
    ControllerToggle(ControllerToggle&&) = delete;
    ControllerToggle& operator=(ControllerToggle const&) = delete;
    ControllerToggle& operator=(ControllerToggle&&) = delete;

    // Resolves the input library (once) and arms the poller for `button`.
    // Does nothing when `enabled` is false, so the feature stays off by default.
    void Configure(bool enabled, Button button);

    // Returns true exactly once per physical press (rising edge).
    bool Poll();
    bool Enabled() const { return enabled_; }
    void Reset() { for (auto &slot : slots_) slot = {}; }

private:
    [[maybe_unused]] bool enabled_ = false;
    [[maybe_unused]] Button button_ = Button::Guide;

    ControllerButtonState slots_[4]{};

#ifdef _WIN32
    bool LoadInput();
    unsigned short ButtonMask() const;

    void* input_lib_ = nullptr;
    void* get_state_fn_ = nullptr; // XInputGetState (or ordinal-100 XInputGetStateEx, when available)
    bool guide_available_ = false;
#endif
};

#endif // EMU_OVERLAY

#endif // __INCLUDED_CONTROLLER_TOGGLE_H__

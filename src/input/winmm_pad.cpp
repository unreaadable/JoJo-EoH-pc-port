// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <thread>
#include <windows.h>

#include <mmsystem.h>
#include <xinput.h>

#include "input/winmm_pad.h"

namespace Input {

static bool HasXboxLayout() {
    JOYCAPSW caps{};
    constexpr UINT required = JOYCAPS_HASZ | JOYCAPS_HASR | JOYCAPS_HASU | JOYCAPS_HASPOV;
    return joyGetDevCapsW(JOYSTICKID1, &caps, sizeof(caps)) == JOYERR_NOERROR &&
           caps.wNumButtons == 10 && caps.wNumAxes == 5 && (caps.wCaps & required) == required &&
           caps.wXmin == 0 && caps.wYmin == 0 && caps.wZmin == 0 && caps.wRmin == 0 &&
           caps.wUmin == 0 && caps.wXmax == 65535 && caps.wYmax == 65535 && caps.wZmax == 65535 &&
           caps.wRmax == 65535 && caps.wUmax == 65535;
}

bool ReadLegacyPad(XINPUT_GAMEPAD& pad, bool connected) {
    if (!connected && !HasXboxLayout()) {
        return false;
    }
    JOYINFOEX state{};
    state.dwSize = sizeof(state);
    state.dwFlags = (JOY_RETURNALL & ~JOY_RETURNPOV) | JOY_RETURNPOVCTS;
    if (joyGetPosEx(JOYSTICKID1, &state) != JOYERR_NOERROR) {
        return false;
    }

    constexpr std::array<WORD, 10> buttons{XINPUT_GAMEPAD_A,
                                           XINPUT_GAMEPAD_B,
                                           XINPUT_GAMEPAD_X,
                                           XINPUT_GAMEPAD_Y,
                                           XINPUT_GAMEPAD_LEFT_SHOULDER,
                                           XINPUT_GAMEPAD_RIGHT_SHOULDER,
                                           XINPUT_GAMEPAD_BACK,
                                           XINPUT_GAMEPAD_START,
                                           XINPUT_GAMEPAD_LEFT_THUMB,
                                           XINPUT_GAMEPAD_RIGHT_THUMB};
    pad = {};
    for (size_t i = 0; i < buttons.size(); ++i) {
        if (state.dwButtons & (1u << i)) {
            pad.wButtons |= buttons[i];
        }
    }
    if (state.dwPOV < 36000) {
        constexpr WORD up = XINPUT_GAMEPAD_DPAD_UP;
        constexpr WORD right = XINPUT_GAMEPAD_DPAD_RIGHT;
        constexpr WORD down = XINPUT_GAMEPAD_DPAD_DOWN;
        constexpr WORD left = XINPUT_GAMEPAD_DPAD_LEFT;
        constexpr std::array<WORD, 8> directions{up,   up | right,  right, right | down,
                                                 down, down | left, left,  left | up};
        pad.wButtons |= directions[((state.dwPOV + 2250) / 4500) % 8];
    }
    pad.sThumbLX = static_cast<SHORT>(static_cast<int>(state.dwXpos) - 32768);
    pad.sThumbLY = static_cast<SHORT>(32767 - static_cast<int>(state.dwYpos));
    pad.sThumbRX = static_cast<SHORT>(static_cast<int>(state.dwUpos) - 32768);
    pad.sThumbRY = static_cast<SHORT>(32767 - static_cast<int>(state.dwRpos));
    // The legacy Xbox driver reports both triggers on a single centered axis.
    const int z = static_cast<int>(state.dwZpos) - 32768;
    pad.bLeftTrigger = static_cast<BYTE>(std::max(z, 0) * 255 / 32767);
    pad.bRightTrigger = static_cast<BYTE>(std::max(-z, 0) * 255 / 32768);
    return true;
}

// The game reads its controller in the thread that prepares each frame. Windows needs several
// milliseconds to look for a controller that isn't there, which cost a frame every half second.
bool IsLegacyPadPresent() {
    static std::atomic<ULONGLONG> last_asked{};
    static std::atomic<bool> present{};
    last_asked = GetTickCount64();
    static const bool started = [] {
        std::thread([] {
            for (;; Sleep(500)) {
                if (GetTickCount64() - last_asked < 1000) {
                    present = HasXboxLayout();
                }
            }
        }).detach();
        return true;
    }();
    return started && present;
}

} // namespace Input

// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

struct _XINPUT_GAMEPAD;

namespace Input {

bool ReadLegacyPad(_XINPUT_GAMEPAD& pad, bool connected);

/// Whether there was such a controller the last time it was looked for. Doesn't wait for Windows.
bool IsLegacyPadPresent();

} // namespace Input

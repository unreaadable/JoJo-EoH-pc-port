// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

struct _XINPUT_GAMEPAD;

namespace Input {

bool ReadLegacyPad(_XINPUT_GAMEPAD& pad, bool connected);

} // namespace Input

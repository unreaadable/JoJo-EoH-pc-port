// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "common/types.h"

namespace Libraries::Pad {
struct OrbisPadData;
}

// 60 FPS mode for CUSA04909, from Heaven's Requiem by screambl00dyg0re (see eoh_60fps.c).
namespace Jojo60 {

// Memory reserved after the game's code for the changed parts of it.
constexpr u64 PatchAreaSize = 0x100000;

// The player's choice. Only used offline: both players' games have to run the same way.
inline bool wanted = false;

// Changes the loaded game before it starts. A game file that isn't exactly the one expected is left
// alone and runs at 30 FPS.
void Install(VAddr game, u64 game_size, VAddr patch_area);

// Called once the addresses in the game's tables are filled in, before the game starts.
void OnRelocated();

bool IsActive();

// Called with the samples the game is about to get. Menus run on every second frame at 60 FPS, so a
// button change waits for a frame on which they look.
void OnPadRead(Libraries::Pad::OrbisPadData* data, int count);

} // namespace Jojo60

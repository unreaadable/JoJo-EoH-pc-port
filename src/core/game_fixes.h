// SPDX-FileCopyrightText: Copyright 2026 JoJo EoH PC Community Edition
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/types.h"

namespace Core {

/// Corrects bugs in the game's own code, in memory only. The player's files are not changed.
void ApplyGameFixes(u8* code, u64 size);

} // namespace Core

// SPDX-FileCopyrightText: Copyright 2026 JoJo EoH Standalone Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace Vulkan {
class Runtime;
}

namespace VideoCore {

struct Image;

/// Draws Xbox buttons over the PlayStation ones when the image is one of the game's button
/// textures and the player chose Xbox icons. Call it after the image was uploaded.
void ReplaceButtonIcons(Image& image, Vulkan::Runtime& runtime);

} // namespace VideoCore

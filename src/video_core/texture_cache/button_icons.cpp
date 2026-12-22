// SPDX-FileCopyrightText: Copyright 2026 JoJo EoH Standalone Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <span>
#include <cmrc/cmrc.hpp>
#include <xxhash.h>

#include "common/logging/log.h"
#include "launcher/jojo_launcher.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/texture_cache/button_icons.h"
#include "video_core/texture_cache/image.h"

CMRC_DECLARE(res);

namespace VideoCore {

// Drawn by scripts/make-xbox-icons.py. BC3 stores 4x4 blocks, so everything is a multiple of 4.
struct Icons {
    const char* file;
    s32 x, y;
    u32 width, height;
};

struct ButtonTexture {
    u32 width, height;
    u64 hash;
    std::span<const Icons> icons;
};

static constexpr std::array ButtonIcons{
    Icons{"src/resources/button_icons/face.bc3", 0, 0, 368, 92},
    Icons{"src/resources/button_icons/shoulders.bc3", 0, 104, 396, 72},
    Icons{"src/resources/button_icons/menu.bc3", 0, 192, 188, 60},
};
static constexpr std::array StickIcons{
    Icons{"src/resources/button_icons/stick.bc3", 156, 388, 40, 32},
};

// cmn_button00 and cmn_button01 in data/ui/cmn/PS4/cmn_button00.xfbin
static constexpr std::array Textures{
    ButtonTexture{512, 256, 0x67b6ec440e8fc119, ButtonIcons},
    ButtonTexture{512, 512, 0xa80a198b85d509c0, StickIcons},
};

void ReplaceButtonIcons(Image& image, Vulkan::Runtime& runtime) {
    static const bool enabled = JoJoLauncher::GetActivePromptStyle() == "Xbox";
    const auto& info = image.info;
    if (!enabled || (info.pixel_format != vk::Format::eBc3UnormBlock &&
                     info.pixel_format != vk::Format::eBc3SrgbBlock)) {
        return;
    }
    const auto same_size = [&](const ButtonTexture& texture) {
        return info.size.width == texture.width && info.size.height == texture.height;
    };
    if (info.resources.levels != 1 || info.resources.layers != 1 ||
        std::ranges::none_of(Textures, same_size)) {
        return;
    }

    // The bytes as the game stores them, one per pixel
    const u32 size = std::min(info.guest_size, info.size.width * info.size.height);
    const u64 hash = XXH3_64bits(std::bit_cast<const u8*>(info.guest_address), size);
    const auto texture = std::ranges::find_if(Textures, [&](const ButtonTexture& candidate) {
        return same_size(candidate) && candidate.hash == hash;
    });
    if (texture == Textures.end()) {
        return;
    }

    const auto resources = cmrc::res::get_filesystem();
    for (const Icons& icons : texture->icons) {
        const auto blocks = resources.open(icons.file);
        const auto staging =
            runtime.GetStagingPool().Request(blocks.size(), MemoryType::HostUncached, 16);
        std::memcpy(staging.mapped, blocks.begin(), blocks.size());
        staging.Flush();
        const vk::BufferImageCopy copy{
            .bufferOffset = staging.offset,
            .bufferRowLength = icons.width,
            .bufferImageHeight = icons.height,
            .imageSubresource{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
            .imageOffset = {icons.x, icons.y, 0},
            .imageExtent = {icons.width, icons.height, 1},
        };
        runtime.UploadImage(&image, staging.buffer, std::span{&copy, 1});
    }
    LOG_INFO(Render_Vulkan, "Using Xbox button icons");
}

} // namespace VideoCore

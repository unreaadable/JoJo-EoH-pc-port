// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <utility>

#include "common/assert.h"
#include "common/elf_info.h"
#include "common/logging/log.h"
#include "core/libraries/pad/pad.h"
#include "jojo60/jojo_60fps.h"

extern "C" int eoh_60fps_install(unsigned char* base, uint64_t size, int wanted);
extern "C" void eoh_60fps_relocated(void);

namespace {

VAddr area_next = 0;
VAddr area_end = 0;
bool active = false;
std::atomic<unsigned long long> frames{};

std::mutex gate_mutex;
volatile unsigned char* gate_mode = nullptr;
volatile unsigned char* gate_menu = nullptr;
volatile unsigned char* gate_fast_now = nullptr;
const volatile unsigned char* gate_fast = nullptr;
volatile const unsigned char* gate_parity = nullptr;
volatile const int* gate_battle = nullptr;

} // namespace

extern "C" {

void jojo60_log(const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    text[std::strcspn(text, "\n")] = 0;
    LOG_INFO(Loader, "60 FPS: {}", text);
}

void jojo60_fail(const char* message) {
    UNREACHABLE_MSG("60 FPS: {}", message);
}

void* jojo60_allocate(size_t size) {
    const VAddr at = area_next;
    area_next += (size + 0xfff) & ~size_t{0xfff};
    ASSERT_MSG(area_next <= area_end, "60 FPS: patch area full");
    return reinterpret_cast<void*>(at);
}

unsigned long long jojo60_frames() {
    return frames;
}

void jojo60_set_frame_gate(volatile unsigned char* mode, volatile unsigned char* menu_mode,
                           volatile const unsigned char* parity, volatile const int* battle,
                           const volatile unsigned char* fast_menus,
                           volatile unsigned char* fast_now) {
    std::scoped_lock lock{gate_mutex};
    gate_parity = parity;
    gate_battle = battle;
    gate_menu = menu_mode;
    gate_fast = fast_menus;
    gate_fast_now = fast_now;
    gate_mode = mode;
}

} // extern "C"

namespace Jojo60 {

void Install(VAddr game, u64 game_size, VAddr patch_area) {
    area_next = patch_area;
    area_end = patch_area + PatchAreaSize;
    // The changes are made for this version. Others keep running at 30.
    const bool usable = wanted && Common::ElfInfo::Instance().GameSerial() == "CUSA04909";
    active = eoh_60fps_install(reinterpret_cast<unsigned char*>(game), game_size, usable) != 0;
    if (wanted) {
        LOG_INFO(Loader, "60 FPS mode: {}", active ? "on" : "not available for this game file");
    }
}

void OnRelocated() {
    eoh_60fps_relocated();
}

bool IsActive() {
    return active;
}

// The frame gate is runtime_pad.c's frame_gate in Heaven's Requiem.
void OnPadRead(Libraries::Pad::OrbisPadData* data, int count) {
    ++frames;
    if (!active || count < 1) {
        return;
    }
    std::scoped_lock lock{gate_mutex};
    if (!gate_mode) {
        return;
    }
    static int last_parity = -1;
    static auto shown = decltype(data->buttons){};
    const int parity = *gate_parity;
    if (parity != last_parity) {
        last_parity = parity;
        *gate_mode = *gate_battle ? 2 : *gate_mode == 1 ? 0 : 1;
        const unsigned char fast = gate_fast && *gate_fast;
        *gate_fast_now = fast;
        *gate_menu = *gate_battle ? 2 : fast ? 1 : *gate_mode;
    }
    if (*gate_mode == 0) {
        for (int i = 0; i < count; ++i) {
            data[i].buttons = shown;
        }
    } else {
        shown = data[count - 1].buttons;
    }
}

} // namespace Jojo60

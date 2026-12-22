// SPDX-FileCopyrightText: Copyright 2026 JoJo EoH PC Community Edition
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <functional>
#include <thread>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "core/game_fixes.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace Core {
namespace {

/// A file that another thread is still loading (offsets are the game's)
struct Stream {
    void** vtable;

    u32 Size() {
        return reinterpret_cast<u32 PS4_SYSV_ABI (*)(Stream*)>(vtable[0x38 / 8])(this);
    }
    s32 IsComplete() {
        return reinterpret_cast<s32 PS4_SYSV_ABI (*)(Stream*)>(vtable[0x78 / 8])(this);
    }
};

struct StreamReader {
    u32 position;
    u32 pad0;
    const u8* data;
    u32 available;
    u32 pad1;
    Stream* stream;
    void* mutex; ///< Null when the whole file was loaded beforehand
    volatile s32 cancelled;
};
static_assert(offsetof(StreamReader, stream) == 0x18);
static_assert(offsetof(StreamReader, cancelled) == 0x28);

/// Replaces the game's "is this file finished?" check. The original compared the size loaded so
/// far first and asked whether the file was complete second. When the last part arrived between the
/// two, it either waited forever for more data (endless "Now Loading") or took a file for finished
/// while part of it was still unread.
s32 PS4_SYSV_ABI IsStreamFinished(StreamReader* reader) {
    for (;;) {
        // In this order: once a file is complete, its size no longer changes.
        const s32 complete = reader->stream->IsComplete();
        std::atomic_thread_fence(std::memory_order_acquire);
        if (reader->stream->Size() != reader->position) {
            return 0;
        }
        if (complete != 0) {
            return 1;
        }
        if (reader->mutex == nullptr || reader->cancelled == 1) {
            return 0;
        }
        // Everything so far is read, but the file isn't complete: more data or its end will follow
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

constexpr std::array<u8, 53> StreamFinishedCode = {
    0x55, 0x48, 0x89, 0xe5, 0x53, 0x50, 0x48, 0x89, 0xfb, 0x48, 0x8b, 0x7b, 0x18, 0x48,
    0x8b, 0x07, 0xff, 0x50, 0x38, 0x3b, 0x03, 0x75, 0x15, 0x48, 0x8b, 0x7b, 0x18, 0x48,
    0x8b, 0x07, 0xff, 0x50, 0x78, 0x89, 0xc1, 0xb8, 0x01, 0x00, 0x00, 0x00, 0x85, 0xc9,
    0x75, 0x02, 0x31, 0xc0, 0x48, 0x83, 0xc4, 0x08, 0x5b, 0x5d, 0xc3};

bool WriteCode(u8* address, const u8* bytes, size_t size) {
#ifdef _WIN32
    DWORD old_protection{};
    if (!VirtualProtect(address, size, PAGE_EXECUTE_READWRITE, &old_protection)) {
        return false;
    }
    std::memcpy(address, bytes, size);
    VirtualProtect(address, size, old_protection, &old_protection);
    FlushInstructionCache(GetCurrentProcess(), address, size);
#else
    const auto page_size = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
    const auto begin = reinterpret_cast<uintptr_t>(address) & ~(page_size - 1);
    const auto length = reinterpret_cast<uintptr_t>(address) + size - begin;
    if (mprotect(reinterpret_cast<void*>(begin), length, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        return false;
    }
    std::memcpy(address, bytes, size);
#endif
    return true;
}

} // Anonymous namespace

void ApplyGameFixes(u8* code, u64 size) {
    const auto searcher =
        std::boyer_moore_horspool_searcher(StreamFinishedCode.begin(), StreamFinishedCode.end());
    u8* const end = code + size;
    u8* const site = std::search(code, end, searcher);
    if (site == end) {
        LOG_WARNING(Loader, "File loading fix not applied: this game version has different code");
        return;
    }
    if (std::search(site + 1, end, searcher) != end) {
        LOG_WARNING(Loader, "File loading fix not applied: the code was found more than once");
        return;
    }

    // mov rax, IsStreamFinished; jmp rax
    std::array<u8, 12> jump = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
    const u64 target = reinterpret_cast<u64>(&IsStreamFinished);
    std::memcpy(jump.data() + 2, &target, sizeof(target));
    if (!WriteCode(site, jump.data(), jump.size())) {
        LOG_ERROR(Loader, "File loading fix not applied: the code can't be changed");
        return;
    }
    LOG_INFO(Loader, "Applied file loading fix at {}", fmt::ptr(site));
}

} // namespace Core

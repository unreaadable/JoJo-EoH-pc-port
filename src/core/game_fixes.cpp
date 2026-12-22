// SPDX-FileCopyrightText: Copyright 2026 JoJo EoH PC Community Edition
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "common/thread.h"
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

/// Waits for another thread or the GPU to change a value. The game does it by reading the value over
/// and over without a pause. On the console each of these threads has a processor for itself, but on
/// a PC they can take the ones that the awaited thread and the sound need. When Windows has parked
/// most processors, two waiting threads were enough to stop everything else, sound included, for
/// tens of milliseconds.
template <typename T, typename Condition>
void WaitForValue(const void* address, Condition&& is_ready) {
    const auto& value = *static_cast<const volatile T*>(address);
    const auto start = std::chrono::steady_clock::now();
    while (!is_ready(value)) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(1)) {
            Common::AccurateSleep(std::chrono::microseconds(100), nullptr, false);
            continue;
        }
#ifdef _WIN32
        SwitchToThread(); // Unlike Sleep(0), also runs threads of lower priority
#else
        std::this_thread::yield();
#endif
    }
    std::atomic_thread_fence(std::memory_order_acquire);
}

/// Work given to the GPU, which writes a number when it is done (offsets are the game's, names are
/// guesses)
struct GpuTask {
    GpuTask* next;
    GpuTask* previous;
    u8 pad[0x28];
    u16 done;
};
static_assert(offsetof(GpuTask, done) == 0x38);

struct GpuTaskList {
    u8 pad[0x10];
    GpuTask* tasks; ///< Points to itself when empty
};
static_assert(offsetof(GpuTaskList, tasks) == 0x10);

struct DrawBuffer {
    u64 unknown;
    u64 begin;
    u64 current;
    u64 used;
    u8 pad0[0x10];
    u64 count;
    u8 pad1[0x30];
    s32 is_free;
};
static_assert(offsetof(DrawBuffer, count) == 0x30);
static_assert(offsetof(DrawBuffer, is_free) == 0x68);

void PS4_SYSV_ABI WaitForGpuTask(const GpuTask* task, u16 number) {
    WaitForValue<u16>(&task->done, [number](u16 done) { return done == number; });
}

s32 PS4_SYSV_ABI WaitForFirstGpuTask(const GpuTaskList* list, u16 number) {
    const GpuTask* first = list->tasks->next;
    if (first == list->tasks) {
        return 0;
    }
    WaitForGpuTask(first, number);
    return 1;
}

void PS4_SYSV_ABI WaitForSkinning(const u64* done) {
    WaitForValue<u64>(done, [](u64 value) { return value == 1; });
}

u64 PS4_SYSV_ABI ReuseDrawBuffer(DrawBuffer* buffer) {
    WaitForValue<s32>(&buffer->is_free, [](s32 is_free) { return is_free != 0; });
    buffer->current = buffer->begin;
    buffer->used = 0;
    buffer->count = 0;
    return buffer->begin;
}

constexpr std::array<u8, 46> WaitForFirstGpuTaskCode = {
    0x48, 0x8b, 0x57, 0x10, 0x48, 0x8b, 0x0a, 0x31, 0xc0, 0x48, 0x39, 0xd1, 0x74, 0x1f, 0x0f, 0xb7,
    0xd6, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xb8, 0x01, 0x00, 0x00, 0x00, 0x0f, 0xb7, 0x71, 0x38, 0x39, 0xd6, 0x75, 0xf3, 0xc3};

/// rbx has the task and si the number. No other register that a call may change is in use.
constexpr std::array<u8, 16> WaitForGpuTaskCode = {0x0f, 0xb7, 0xc6, 0x0f, 0x1f, 0x44, 0x00, 0x00,
                                                   0x0f, 0xb7, 0x4b, 0x38, 0x39, 0xc1, 0x75, 0xf8};

/// rax has the address. It comes right after a call, so nothing else is in use.
constexpr std::array<u8, 18> WaitForSkinningCode = {0x66, 0x0f, 0x1f, 0x84, 0x00, 0x00,
                                                    0x00, 0x00, 0x00, 0x48, 0x8b, 0x08,
                                                    0x48, 0x83, 0xf9, 0x01, 0x75, 0xf7};

constexpr std::array<u8, 31> ReuseDrawBufferCode = {
    0x83, 0x7f, 0x68, 0x00, 0x74, 0xfa, 0x48, 0x8b, 0x47, 0x08, 0x48, 0x89, 0x47, 0x10, 0x48, 0xc7,
    0x47, 0x18, 0x00, 0x00, 0x00, 0x00, 0x48, 0xc7, 0x47, 0x30, 0x00, 0x00, 0x00, 0x00, 0xc3};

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
    const auto apply = [&](std::string_view name, std::span<const u8> original,
                           std::initializer_list<u8> setup, auto* function, u8 jump_or_call) {
        const auto searcher =
            std::boyer_moore_horspool_searcher(original.begin(), original.end());
        u8* const end = code + size;
        u8* const site = std::search(code, end, searcher);
        if (site == end) {
            LOG_WARNING(Loader, "{} fix not applied: this game version has different code", name);
            return;
        }
        if (std::search(site + 1, end, searcher) != end) {
            LOG_WARNING(Loader, "{} fix not applied: the code was found more than once", name);
            return;
        }

        // setup; mov rax, function; jmp/call rax; nop...
        std::vector<u8> replacement{setup};
        const u64 target = reinterpret_cast<u64>(function);
        replacement.insert(replacement.end(), {0x48, 0xb8});
        for (u32 i = 0; i < sizeof(target); i++) {
            replacement.push_back(static_cast<u8>(target >> (i * 8)));
        }
        replacement.insert(replacement.end(), {0xff, jump_or_call});
        replacement.resize(original.size(), 0x90);
        if (!WriteCode(site, replacement.data(), replacement.size())) {
            LOG_ERROR(Loader, "{} fix not applied: the code can't be changed", name);
            return;
        }
        LOG_INFO(Loader, "Applied {} fix at {}", name, fmt::ptr(site));
    };

    constexpr u8 Jump = 0xe0;
    constexpr u8 Call = 0xd0;
    apply("file loading", StreamFinishedCode, {}, &IsStreamFinished, Jump);
    apply("draw buffer wait", ReuseDrawBufferCode, {}, &ReuseDrawBuffer, Jump);
    apply("first GPU task wait", WaitForFirstGpuTaskCode, {}, &WaitForFirstGpuTask, Jump);
    // mov rdi, rbx
    apply("GPU task wait", WaitForGpuTaskCode, {0x48, 0x89, 0xdf}, &WaitForGpuTask, Call);
    // mov rdi, rax
    apply("skinning wait", WaitForSkinningCode, {0x48, 0x89, 0xc7}, &WaitForSkinning, Call);
}

} // namespace Core

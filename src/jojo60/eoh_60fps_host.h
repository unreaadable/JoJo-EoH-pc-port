/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What eoh_60fps.c expects from the program around it. Only that file includes this. */
#pragma once
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ABI __attribute__((sysv_abi))

/* jojo_60fps.cpp */
void jojo60_log(const char* format, ...) __attribute__((format(printf, 1, 2)));
__attribute__((noreturn)) void jojo60_fail(const char* message);
/* Memory next to the game's code: readable, writable and executable, zeroed. */
void* jojo60_allocate(size_t size);
unsigned long long jojo60_frames(void);
void jojo60_set_frame_gate(volatile unsigned char* mode, volatile unsigned char* menu_mode,
                           volatile const unsigned char* parity, volatile const int* battle,
                           const volatile unsigned char* fast_menus,
                           volatile unsigned char* fast_now);

static unsigned char* image;
static const size_t page_size = 4096;
static int gpu_enabled;       /* the original's own menu, not part of this port */
static int runtime_r2_vblanks; /* rollback, not part of this port */

#define printf jojo60_log
#define puts(text) jojo60_log("%s", text)
#define putchar(c) ((void)(c))
#define fflush(f) ((void)0)
#define fail jojo60_fail
#define allocate jojo60_allocate
#define runtime_pad_set_frame_gate jojo60_set_frame_gate
/* The game's code stays writable in this port, as its other memory patches need it too. */
#define protect(p, size, flags) ((void)(p))
/* Only asked after the switch in the launcher's settings (eoh_60fps_install). */
#define spartanportgpu_eoh_60fps() 1
#define spartanportgpu_eoh_60fps_status(on, forced) ((void)(on), (void)(forced))
#define spartanportgpu_eoh_fast_menus_flag() ((const unsigned char*)0)
#define spartanportgpu_eoh_motion_blur() 0
#define eoh_mode_watch(size, begin, what) ((void)0)
#define runtime_r2_hidden() 0
#define runtime_pad_camera(side, up) ((void)0)
#define round_page(size) (((size) + page_size - 1) & ~(page_size - 1))

static long long eoh_audit_now_us(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long long)now.tv_sec * 1000000 + now.tv_nsec / 1000;
}
static long long eoh_scene_us(void) {
    static long long start;
    if (!start) start = eoh_audit_now_us();
    return eoh_audit_now_us() - start;
}
static void (*runtime_pad_trace_hook)(uint32_t buttons);
static void eoh_pad_frame(uint32_t buttons) { (void)buttons; }

/* Defined further down in eoh_60fps.c. */
static int install_jump(uint64_t at, unsigned length, unsigned char* stub);

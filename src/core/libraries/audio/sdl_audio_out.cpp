// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <vector>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_hints.h>

#include "common/logging/log.h"
#include "common/thread.h"
#include "core/emulator_settings.h"
#include "core/libraries/audio/audioout.h"
#include "core/libraries/audio/audioout_backend.h"
#include "core/libraries/kernel/threads.h"

// SIMD support detection
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#define HAS_SSE2
#endif

#define SDL_INVALID_AUDIODEVICEID 0

namespace Libraries::AudioOut {

// Volume constants
constexpr float VOLUME_0DB = 32768.0f; // 1 << 15
constexpr float INV_VOLUME_0DB = 1.0f / VOLUME_0DB;
constexpr float VOLUME_EPSILON = 0.001f;
// Timing constants
constexpr u64 VOLUME_CHECK_INTERVAL_US = 50000; // Check every 50ms
constexpr u64 UNDERRUN_REPORT_INTERVAL_US = 10000000;

// Queue management
constexpr u32 RESERVE_MS = 12;
constexpr u32 MAX_EXTRA_BUFFERS = 3;
constexpr u32 MAX_QUEUE_MULTIPLIER = 4;
constexpr int DEFAULT_DEVICE_FRAMES = 512;
constexpr u64 LONGEST_DELAY_US = 100000; // Longer ones are the game loading or pausing
constexpr u64 CALM_TIME_US = 30000000;   // The reserve shrinks after this long without need
constexpr double QUEUE_AVERAGE_S = 0.5;  // Evens out the device taking a whole buffer at a time
constexpr double QUEUE_CORRECTION_S = 2.0;
// Memory alignment for SIMD
constexpr size_t AUDIO_BUFFER_ALIGNMENT = 32;

// Channel positions
enum ChannelPos : u8 {
    FL = 0,
    FR = 1,
    FC = 2,
    LF = 3,
    SL = 4,
    SR = 5,
    BL = 6,
    BR = 7,
    STD_SL = 6,
    STD_SR = 7,
    STD_BL = 4,
    STD_BR = 5
};

class SDLPortBackend : public PortBackend {
public:
    explicit SDLPortBackend(const PortOut& port)
        : frame_size(port.format_info.FrameSize()), guest_buffer_size(port.BufferSize()),
          buffer_frames(port.buffer_frames), sample_rate(port.sample_rate),
          num_channels(port.format_info.num_channels), is_float(port.format_info.is_float),
          is_std(port.format_info.is_std), channel_layout(port.format_info.channel_layout) {

        if (!Initialize(port.type)) {
            LOG_ERROR(Lib_AudioOut, "Failed to initialize SDL audio backend");
        }
    }

    ~SDLPortBackend() override {
        Cleanup();
    }

    void Output(void* ptr) override {
        if (!stream || !internal_buffer || !convert) [[unlikely]] {
            return;
        }

        if (ptr == nullptr) [[unlikely]] {
            return;
        }

        UpdateVolumeIfChanged();
        const u64 current_time = Kernel::sceKernelGetProcessTime();
        convert(ptr, internal_buffer, buffer_frames, nullptr);
        KeepReserve(current_time);

        if (!SDL_PutAudioStreamData(stream, internal_buffer, internal_buffer_size)) [[unlikely]] {
            LOG_ERROR(Lib_AudioOut, "Failed to output to SDL audio stream: {}", SDL_GetError());
        }

        last_output_time.store(current_time, std::memory_order_release);
    }

    bool PacesOutput() const override {
        return stream != nullptr;
    }

    // Sound is never dropped or played faster: only the pace at which the game makes it changes.
    std::chrono::nanoseconds NextInterval() override {
        const double target = QueueTarget();
        const double queued = SDL_GetAudioStreamQueued(stream) / bytes_per_frame;
        average_queue += (queued - average_queue) * buffer_frames / (sample_rate * QUEUE_AVERAGE_S);

        // Below half of the reserve, refill it quickly before the next delay.
        if (queued < buffer_frames + reserve_frames / 2) {
            refilling = true;
        } else if (refilling && queued >= target) {
            refilling = false;
            average_queue = target;
        }

        const double change =
            refilling ? -0.25
                      : std::clamp((average_queue - target) / (sample_rate * QUEUE_CORRECTION_S),
                                   -0.05, 0.05);
        return std::chrono::nanoseconds(
            static_cast<s64>(1e9 * buffer_frames / sample_rate * (1.0 + change)));
    }

    void SetVolume(const std::array<int, 8>& ch_volumes) override {
        if (!stream) [[unlikely]] {
            return;
        }

        float max_channel_gain = 0.0f;
        const u32 channels_to_check = std::min(num_channels, 8u);

        for (u32 i = 0; i < channels_to_check; i++) {
            const float channel_gain = static_cast<float>(ch_volumes[i]) * INV_VOLUME_0DB;
            max_channel_gain = std::max(max_channel_gain, channel_gain);
        }
        game_gain.store(max_channel_gain, std::memory_order_release);

        const float slider_gain = EmulatorSettings.GetVolumeSlider() * 0.01f; // Faster than /100.0f
        const float total_gain = max_channel_gain * slider_gain;

        const float current = current_gain.load(std::memory_order_acquire);
        if (std::abs(total_gain - current) < VOLUME_EPSILON) {
            return;
        }

        // Apply volume change
        if (SDL_SetAudioStreamGain(stream, total_gain)) {
            current_gain.store(total_gain, std::memory_order_release);
            LOG_DEBUG(Lib_AudioOut,
                      "Set combined audio gain to {:.3f} (channel: {:.3f}, slider: {:.3f})",
                      total_gain, max_channel_gain, slider_gain);
        } else {
            LOG_ERROR(Lib_AudioOut, "Failed to set audio stream gain: {}", SDL_GetError());
        }
    }

    u64 GetLastOutputTime() const {
        return last_output_time.load(std::memory_order_acquire);
    }

private:
    bool Initialize(OrbisAudioOutPort type) {
        // Allocate aligned internal buffer for SIMD operations
        internal_buffer_size = buffer_frames * sizeof(float) * num_channels;

#ifdef _WIN32
        internal_buffer = _aligned_malloc(internal_buffer_size, AUDIO_BUFFER_ALIGNMENT);
#else
        if (posix_memalign(&internal_buffer, AUDIO_BUFFER_ALIGNMENT, internal_buffer_size) != 0) {
            internal_buffer = nullptr;
        }
#endif

        if (!internal_buffer) {
            LOG_ERROR(Lib_AudioOut, "Failed to allocate aligned audio buffer of size {}",
                      internal_buffer_size);
            return false;
        }

        // Initialize current gain
        current_gain.store(EmulatorSettings.GetVolumeSlider() * 0.01f, std::memory_order_relaxed);

        if (!OpenDevice(type)) {
            FreeAlignedBuffer();
            return false;
        }

        if (!SelectConverter()) {
            FreeAlignedBuffer();
            return false;
        }

        CalculateReserve();
        return true;
    }

    void Cleanup() {
        if (stream) {
            SDL_DestroyAudioStream(stream);
            stream = nullptr;
        }
        FreeAlignedBuffer();
    }

    void FreeAlignedBuffer() {
        if (internal_buffer) {
#ifdef _WIN32
            _aligned_free(internal_buffer);
#else
            free(internal_buffer);
#endif
            internal_buffer = nullptr;
        }
    }

    void UpdateVolumeIfChanged() {
        const u64 current_time = Kernel::sceKernelGetProcessTime();

        if (current_time - last_volume_check_time < VOLUME_CHECK_INTERVAL_US) {
            return;
        }

        last_volume_check_time = current_time;

        const float config_volume =
            EmulatorSettings.GetVolumeSlider() * 0.01f * game_gain.load(std::memory_order_acquire);
        const float stored_gain = current_gain.load(std::memory_order_acquire);

        // Only update if the difference is significant
        if (std::abs(config_volume - stored_gain) > VOLUME_EPSILON) {
            if (SDL_SetAudioStreamGain(stream, config_volume)) {
                current_gain.store(config_volume, std::memory_order_release);
                LOG_DEBUG(Lib_AudioOut, "Updated audio gain to {:.3f}", config_volume);
            } else {
                LOG_ERROR(Lib_AudioOut, "Failed to set audio stream gain: {}", SDL_GetError());
            }
        }
    }

    // Logs how often the sound ran dry, so it can be seen in a player's log.
    void ReportUnderruns(u64 current_time, u32 new_underruns) {
        unreported_underruns += new_underruns;
        if (current_time - last_report_time < UNDERRUN_REPORT_INTERVAL_US) {
            return;
        }
        last_report_time = current_time;
        if (unreported_underruns > 0) {
            LOG_WARNING(Lib_AudioOut, "{} port ran out of sound {} times in the last 10 seconds",
                        port_name, unreported_underruns);
            unreported_underruns = 0;
        }
    }

    // Keeps some sound ready, so that a late buffer from the game isn't heard.
    void KeepReserve(u64 current_time) {
        const u32 queued = SDL_GetAudioStreamQueued(stream) / bytes_per_frame;
        const u32 new_underruns = underruns.exchange(0, std::memory_order_relaxed);
        const u64 delay = current_time - last_output_time.load(std::memory_order_relaxed);
        if (!started) {
            started = true;
            PutSilence(QueueTarget() - buffer_frames);
            calm_since = last_report_time = current_time;
            return;
        }

        ReportUnderruns(current_time, new_underruns);
        if (queued >= max_queued_frames) [[unlikely]] {
            // Only happens when the device stopped playing, such as when it was unplugged.
            LOG_WARNING(Lib_AudioOut, "{} port: the audio device stopped, dropping {} frames",
                        port_name, queued);
            SDL_ClearAudioStream(stream);
            PutSilence(QueueTarget() - buffer_frames);
        } else if (new_underruns > 0 && queued < buffer_frames) {
            // One longer gap is heard less than several short ones.
            PutSilence(device_frames);
            if (delay < LONGEST_DELAY_US) {
                // The delay was longer than the reserve, so keep more for a while.
                reserve_frames = std::min(reserve_frames + device_frames, max_reserve_frames);
            }
        }

        if (refilling) {
            calm_since = current_time;
        } else if (current_time - calm_since >= CALM_TIME_US) {
            reserve_frames = std::max(reserve_frames - device_frames, min_reserve_frames);
            calm_since = current_time;
        }
    }

    void PutSilence(u32 frames) {
        const std::vector<u8> silence(frames * bytes_per_frame);
        SDL_PutAudioStreamData(stream, silence.data(), static_cast<int>(silence.size()));
    }

    // The average queue, right after a buffer is added, that leaves the reserve untouched when the
    // device takes its next buffer.
    u32 QueueTarget() const {
        return reserve_frames + device_frames / 2 + buffer_frames;
    }

    bool OpenDevice(OrbisAudioOutPort type) {
        // Determine device
        const std::string device_name = GetDeviceName(type);
        port_name = type == OrbisAudioOutPort::PadSpk ? "Controller speaker"
                    : type == OrbisAudioOutPort::Bgm  ? "Music"
                                                      : "Main";
        const SDL_AudioDeviceID dev_id = SelectAudioDevice(device_name, type);

        if (dev_id == SDL_INVALID_AUDIODEVICEID) {
            return false;
        }

        const SDL_AudioSpec fmt = {
            .format = SDL_AUDIO_F32LE,
            .channels = static_cast<u8>(num_channels),
            .freq = static_cast<int>(sample_rate),
        };

        // Create audio stream
        stream = SDL_OpenAudioDeviceStream(dev_id, &fmt, nullptr, nullptr);
        if (!stream) {
            LOG_ERROR(Lib_AudioOut, "Failed to create SDL audio stream: {}", SDL_GetError());
            return false;
        }

        SDL_AudioSpec dev_spec{};
        if (num_channels >= 6 &&
            SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream), &dev_spec, nullptr) &&
            dev_spec.channels >= 1 && dev_spec.channels <= 2) {
            ps4_downmix = true;
            internal_buffer_size = buffer_frames * sizeof(float) * 2;
            LOG_INFO(Lib_AudioOut, "Stereo device: using PS4-accurate {}ch->stereo downmix",
                     num_channels);

            SDL_DestroyAudioStream(stream);
            const SDL_AudioSpec stereo_fmt = {
                .format = SDL_AUDIO_F32LE,
                .channels = 2,
                .freq = static_cast<int>(sample_rate),
            };
            stream = SDL_OpenAudioDeviceStream(dev_id, &stereo_fmt, nullptr, nullptr);
            if (!stream) {
                LOG_ERROR(Lib_AudioOut, "Failed to recreate SDL audio stream: {}", SDL_GetError());
                return false;
            }
        }

        // Configure channel mapping (input is already stereo when folding)
        if (!ps4_downmix && !ConfigureChannelMap()) {
            SDL_DestroyAudioStream(stream);
            stream = nullptr;
            return false;
        }

        // Set initial volume
        const float initial_gain = current_gain.load(std::memory_order_relaxed);
        if (!SDL_SetAudioStreamGain(stream, initial_gain)) {
            LOG_WARNING(Lib_AudioOut, "Failed to set initial audio gain: {}", SDL_GetError());
        }

        // The device asks for more than is queued when the stream has run dry
        SDL_SetAudioStreamGetCallback(
            stream,
            [](void* userdata, SDL_AudioStream*, int additional_amount, int) {
                if (additional_amount > 0) {
                    static_cast<SDLPortBackend*>(userdata)->underruns.fetch_add(
                        1, std::memory_order_relaxed);
                }
            },
            this);

        // Start playback
        if (!SDL_ResumeAudioStreamDevice(stream)) {
            LOG_ERROR(Lib_AudioOut, "Failed to resume audio stream: {}", SDL_GetError());
            SDL_DestroyAudioStream(stream);
            stream = nullptr;
            return false;
        }

        LOG_INFO(Lib_AudioOut, "Opened audio device: {} ({} Hz, {} ch, gain: {:.3f})", device_name,
                 sample_rate, num_channels, initial_gain);
        return true;
    }

    SDL_AudioDeviceID SelectAudioDevice(const std::string& device_name, OrbisAudioOutPort type) {
        if (device_name == "None") {
            LOG_INFO(Lib_AudioOut, "Audio device disabled for port type {}",
                     static_cast<int>(type));
            return SDL_INVALID_AUDIODEVICEID;
        }

        if (device_name.empty() || device_name == "Default Device") {
            return SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
        }

        // Search for specific device
        int num_devices = 0;
        SDL_AudioDeviceID* dev_array = SDL_GetAudioPlaybackDevices(&num_devices);

        if (!dev_array) {
            LOG_WARNING(Lib_AudioOut, "No audio devices found, using default");
            return SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
        }

        SDL_AudioDeviceID selected_device = SDL_INVALID_AUDIODEVICEID;

        for (int i = 0; i < num_devices; i++) {
            const char* dev_name = SDL_GetAudioDeviceName(dev_array[i]);
            if (dev_name && device_name == dev_name) {
                selected_device = dev_array[i];
                break;
            }
        }

        SDL_free(dev_array);

        if (selected_device == SDL_INVALID_AUDIODEVICEID) {
            LOG_WARNING(Lib_AudioOut, "Audio device '{}' not found, using default", device_name);
            return SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
        }

        return selected_device;
    }

    bool ConfigureChannelMap() {
        if (num_channels == 0) {
            return true;
        }

        std::vector<int> channel_map(num_channels);

        if (is_std && num_channels == 8) {
            // Standard 8CH layout requires remapping
            channel_map = {FL, FR, FC, LF, STD_SL, STD_SR, STD_BL, STD_BR};
        } else {
            std::copy_n(channel_layout.begin(), num_channels, channel_map.begin());
        }

        if (!SDL_SetAudioStreamInputChannelMap(stream, channel_map.data(), num_channels)) {
            LOG_ERROR(Lib_AudioOut, "Failed to set channel map: {}", SDL_GetError());
            return false;
        }

        return true;
    }

    std::string GetDeviceName(OrbisAudioOutPort type) const {
        switch (type) {
        case OrbisAudioOutPort::Main:
        case OrbisAudioOutPort::Bgm:
            return EmulatorSettings.GetSDLMainOutputDevice();
        case OrbisAudioOutPort::PadSpk:
            return EmulatorSettings.GetSDLPadSpkOutputDevice();
        default:
            return EmulatorSettings.GetSDLMainOutputDevice();
        }
    }

    static constexpr float DOWNMIX_FRONT = 1.0f;
    static constexpr float DOWNMIX_CENTER = 0.7071f;
    static constexpr float DOWNMIX_SURROUND = 0.7071f;

    static void DownmixS16_8CHToStereoPS4(const void* src, void* dst, u32 frames, const float*) {
        constexpr float INV = 1.0f / 32768.0f;
        const s16* s = static_cast<const s16*>(src);
        float* d = static_cast<float*>(dst);
        for (u32 i = 0; i < frames; i++) {
            const u32 o = i << 3;
            const float center = DOWNMIX_CENTER * s[o + FC];
            d[i * 2 + 0] =
                (DOWNMIX_FRONT * s[o + FL] + center + DOWNMIX_SURROUND * (s[o + 4] + s[o + 6])) *
                INV;
            d[i * 2 + 1] =
                (DOWNMIX_FRONT * s[o + FR] + center + DOWNMIX_SURROUND * (s[o + 5] + s[o + 7])) *
                INV;
        }
    }
    static void DownmixF32_8CHToStereoPS4(const void* src, void* dst, u32 frames, const float*) {
        const float* s = static_cast<const float*>(src);
        float* d = static_cast<float*>(dst);
        for (u32 i = 0; i < frames; i++) {
            const u32 o = i << 3;
            const float center = DOWNMIX_CENTER * s[o + FC];
            d[i * 2 + 0] =
                DOWNMIX_FRONT * s[o + FL] + center + DOWNMIX_SURROUND * (s[o + 4] + s[o + 6]);
            d[i * 2 + 1] =
                DOWNMIX_FRONT * s[o + FR] + center + DOWNMIX_SURROUND * (s[o + 5] + s[o + 7]);
        }
    }

    bool SelectConverter() {
        if (ps4_downmix) {
            convert = is_float ? &DownmixF32_8CHToStereoPS4 : &DownmixS16_8CHToStereoPS4;
            return true;
        }

        if (is_float) {
            switch (num_channels) {
            case 1:
                convert = &ConvertF32Mono;
                break;
            case 2:
                convert = &ConvertF32Stereo;
                break;
            case 8:
                convert = is_std ? &ConvertF32Std8CH : &ConvertF32_8CH;
                break;
            default:
                LOG_ERROR(Lib_AudioOut, "Unsupported float channel count: {}", num_channels);
                return false;
            }
        } else {
            switch (num_channels) {
            case 1:
                convert = &ConvertS16Mono;
                break;
            case 2:
#if defined(HAS_SSE2)
                convert = &ConvertS16StereoSIMD;
#else
                convert = &ConvertS16Stereo;
#endif
                break;
            case 8:
#if defined(HAS_SSE2)
                convert = &ConvertS16_8CH_SIMD;
#else
                convert = &ConvertS16_8CH;
#endif
                break;
            default:
                LOG_ERROR(Lib_AudioOut, "Unsupported S16 channel count: {}", num_channels);
                return false;
            }
        }

        return true;
    }

    void CalculateReserve() {
        SDL_AudioSpec spec{};
        int frames = 0;
        if (!SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream), &spec, &frames) ||
            frames <= 0 || spec.freq <= 0) {
            LOG_WARNING(Lib_AudioOut, "Failed to get SDL buffer size: {}", SDL_GetError());
            frames = DEFAULT_DEVICE_FRAMES;
            spec.freq = sample_rate;
        }

        bytes_per_frame = internal_buffer_size / buffer_frames;
        device_frames = static_cast<u32>(u64(frames) * sample_rate / spec.freq);
        // Devices with large buffers also ask for them at less regular times.
        min_reserve_frames = std::max(sample_rate * RESERVE_MS / 1000, device_frames);
        // Delays are common while the game starts, so begin with more.
        reserve_frames = min_reserve_frames + device_frames;
        max_reserve_frames = min_reserve_frames + device_frames * MAX_EXTRA_BUFFERS;
        max_queued_frames =
            (max_reserve_frames + device_frames + buffer_frames) * MAX_QUEUE_MULTIPLIER;
        average_queue = QueueTarget();

        LOG_INFO(Lib_AudioOut, "{} port: {} to {} frames in reserve (device buffer: {} frames)",
                 port_name, min_reserve_frames, max_reserve_frames, device_frames);
    }

    using ConverterFunc = void (*)(const void* src, void* dst, u32 frames, const float* volumes);

    static void ConvertS16Mono(const void* src, void* dst, u32 frames, const float*) {
        const s16* s = static_cast<const s16*>(src);
        float* d = static_cast<float*>(dst);

        for (u32 i = 0; i < frames; i++) {
            d[i] = s[i] * INV_VOLUME_0DB;
        }
    }

    static void ConvertS16Stereo(const void* src, void* dst, u32 frames, const float*) {
        const s16* s = static_cast<const s16*>(src);
        float* d = static_cast<float*>(dst);

        const u32 num_samples = frames << 1; // * 2
        for (u32 i = 0; i < num_samples; i++) {
            d[i] = s[i] * INV_VOLUME_0DB;
        }
    }

#ifdef HAS_SSE2
    static void ConvertS16StereoSIMD(const void* src, void* dst, u32 frames, const float*) {
        const s16* s = static_cast<const s16*>(src);
        float* d = static_cast<float*>(dst);

        const __m128 scale = _mm_set1_ps(INV_VOLUME_0DB);
        const u32 num_samples = frames << 1;
        u32 i = 0;

        // Process 8 samples at a time (4 stereo frames)
        for (; i + 8 <= num_samples; i += 8) {
            // Load 8 s16 values
            __m128i s16_vals = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&s[i]));

            // Convert to 32-bit integers
            __m128i s32_lo = _mm_cvtepi16_epi32(s16_vals);
            __m128i s32_hi = _mm_cvtepi16_epi32(_mm_srli_si128(s16_vals, 8));

            // Convert to float and scale
            __m128 f_lo = _mm_mul_ps(_mm_cvtepi32_ps(s32_lo), scale);
            __m128 f_hi = _mm_mul_ps(_mm_cvtepi32_ps(s32_hi), scale);

            // Store results
            _mm_storeu_ps(&d[i], f_lo);
            _mm_storeu_ps(&d[i + 4], f_hi);
        }

        // Handle remaining samples
        for (; i < num_samples; i++) {
            d[i] = s[i] * INV_VOLUME_0DB;
        }
    }
#endif

    static void ConvertS16_8CH(const void* src, void* dst, u32 frames, const float*) {
        const s16* s = static_cast<const s16*>(src);
        float* d = static_cast<float*>(dst);

        const u32 num_samples = frames << 3; // * 8
        for (u32 i = 0; i < num_samples; i++) {
            d[i] = s[i] * INV_VOLUME_0DB;
        }
    }

#ifdef HAS_SSE2
    static void ConvertS16_8CH_SIMD(const void* src, void* dst, u32 frames, const float*) {
        const s16* s = static_cast<const s16*>(src);
        float* d = static_cast<float*>(dst);

        const __m128 scale = _mm_set1_ps(INV_VOLUME_0DB);
        const u32 num_samples = frames << 3;
        u32 i = 0;

        // Process 8 samples at a time
        for (; i + 8 <= num_samples; i += 8) {
            __m128i s16_vals = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&s[i]));
            __m128i s32_lo = _mm_cvtepi16_epi32(s16_vals);
            __m128i s32_hi = _mm_cvtepi16_epi32(_mm_srli_si128(s16_vals, 8));
            __m128 f_lo = _mm_mul_ps(_mm_cvtepi32_ps(s32_lo), scale);
            __m128 f_hi = _mm_mul_ps(_mm_cvtepi32_ps(s32_hi), scale);
            _mm_storeu_ps(&d[i], f_lo);
            _mm_storeu_ps(&d[i + 4], f_hi);
        }

        for (; i < num_samples; i++) {
            d[i] = s[i] * INV_VOLUME_0DB;
        }
    }
#endif

    static void ConvertF32Mono(const void* src, void* dst, u32 frames, const float*) {
        std::memcpy(dst, src, frames * sizeof(float));
    }

    static void ConvertF32Stereo(const void* src, void* dst, u32 frames, const float*) {
        std::memcpy(dst, src, frames * 2 * sizeof(float));
    }

    static void ConvertF32_8CH(const void* src, void* dst, u32 frames, const float*) {
        std::memcpy(dst, src, frames * 8 * sizeof(float));
    }

    static void ConvertF32Std8CH(const void* src, void* dst, u32 frames, const float*) {
        const float* s = static_cast<const float*>(src);
        float* d = static_cast<float*>(dst);

        // Channel remapping for standard 8CH layout
        for (u32 i = 0; i < frames; i++) {
            const u32 offset = i << 3; // * 8

            d[offset + FL] = s[offset + FL];
            d[offset + FR] = s[offset + FR];
            d[offset + FC] = s[offset + FC];
            d[offset + LF] = s[offset + LF];
            d[offset + SL] = s[offset + STD_SL];
            d[offset + SR] = s[offset + STD_SR];
            d[offset + BL] = s[offset + STD_BL];
            d[offset + BR] = s[offset + STD_BR];
        }
    }

    // Audio format parameters
    const u32 frame_size;
    const u32 guest_buffer_size;
    const u32 buffer_frames;
    const u32 sample_rate;
    const u32 num_channels;
    const bool is_float;
    const bool is_std;
    // Set when the output device is stereo and we fold 5.1/7.1 ourselves.
    bool ps4_downmix{false};
    const std::array<int, 8> channel_layout;

    alignas(64) std::atomic<u64> last_output_time{0};
    u64 last_volume_check_time{0};
    u64 last_report_time{0};
    const char* port_name{"Main"};
    std::atomic<u32> underruns{0};

    // Buffers
    u32 internal_buffer_size{0};
    void* internal_buffer{nullptr};

    // Converter function pointer
    ConverterFunc convert{nullptr};

    // Volume management
    alignas(64) std::atomic<float> current_gain{1.0f};
    std::atomic<float> game_gain{1.0f};

    // SDL audio stream
    SDL_AudioStream* stream{nullptr};
    u32 bytes_per_frame{0};
    u32 device_frames{0};
    u32 reserve_frames{0};
    u32 min_reserve_frames{0};
    u32 max_reserve_frames{0};
    u32 max_queued_frames{0};
    u32 unreported_underruns{0};
    u64 calm_since{0};
    double average_queue{0.0};
    bool refilling{false};
    bool started{false};
};

std::unique_ptr<PortBackend> SDLAudioOut::Open(PortOut& port) {
    return std::make_unique<SDLPortBackend>(port);
}

} // namespace Libraries::AudioOut

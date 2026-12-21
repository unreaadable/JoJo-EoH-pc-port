#pragma once
#include <windows.h>
#include <xinput.h>
#include <string>

namespace Input {
struct PadSample {
    ULONGLONG tick;
    DWORD status;
    XINPUT_GAMEPAD pad;
};

inline std::wstring PadName(DWORD pid) {
    return L"Local\\JoJoPad_" + std::to_wstring(pid);
}

#ifndef PAD_READER
class PadBridge {
    HANDLE mapping{};
    HANDLE mutex{};
    PadSample* sample{};

public:
    void Start() {
        const auto pid = GetCurrentProcessId();
        const auto name = PadName(pid);
        mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                     sizeof(PadSample), name.c_str());
        if (!mapping || GetLastError() == ERROR_ALREADY_EXISTS) return;
        mutex = CreateMutexW(nullptr, FALSE, (name + L"_mutex").c_str());
        if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) return;
        sample = static_cast<PadSample*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(PadSample)));
        if (!sample) return;
        wchar_t path[32768]{};
        if (!GetModuleFileNameW(nullptr, path, 32768)) return;
        auto exe = std::wstring(path);
        exe.resize(exe.find_last_of(L"\\") + 1);
        exe += L"PadReader.exe";
        auto cmd = L"\"" + exe + L"\" " + std::to_wstring(pid);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }

    bool Read(XINPUT_GAMEPAD& pad) const {
        if (!sample) return false;
        const auto lock = WaitForSingleObject(mutex, 1);
        if (lock != WAIT_OBJECT_0 && lock != WAIT_ABANDONED) return false;
        const auto state = *sample;
        ReleaseMutex(mutex);
        if (!state.tick || state.status != ERROR_SUCCESS || GetTickCount64() - state.tick > 250)
            return false;
        pad = state.pad;
        return true;
    }

    ~PadBridge() {
        if (sample) UnmapViewOfFile(sample);
        if (mutex) CloseHandle(mutex);
        if (mapping) CloseHandle(mapping);
    }
};
inline PadBridge pad_bridge;
#endif
} // namespace Input

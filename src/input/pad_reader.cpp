#include "pad_bridge.h"
#include <mmsystem.h>
#include <cstdlib>

int Input::RunPadReader(DWORD pid) {
    const auto name = Input::PadName(pid);
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, pid);
    HANDLE mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name.c_str());
    HANDLE mutex = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, (name + L"_mutex").c_str());
    if (!parent || !mapping || !mutex) return 2;
    auto* sample = static_cast<Input::PadSample*>(
        MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(Input::PadSample)));
    if (!sample) return 3;
    // Windows waits up to 16 ms by default, a whole frame for the game.
    timeBeginPeriod(1);
    DWORD delay = 0;
    while (WaitForSingleObject(parent, delay) == WAIT_TIMEOUT) {
        XINPUT_STATE state{};
        const DWORD status = XInputGetState(0, &state);
        delay = status == ERROR_SUCCESS ? 2 : 250;
        const auto lock = WaitForSingleObject(mutex, 50);
        if (lock != WAIT_OBJECT_0 && lock != WAIT_ABANDONED) continue;
        *sample = {GetTickCount64(), status, state.Gamepad};
        ReleaseMutex(mutex);
    }
    UnmapViewOfFile(sample);
    CloseHandle(mutex);
    CloseHandle(mapping);
    CloseHandle(parent);
    return 0;
}

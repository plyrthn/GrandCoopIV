#pragma once

#include <windows.h>
#include <cstdint>

namespace gciv {

// GetTickCount only moves in 10 to 16 ms steps, which jitters send timers and packet timestamps.
// This is a QueryPerformanceCounter clock anchored to GetTickCount, so values stay comparable with it.
inline uint32_t NowMs() {
    static LARGE_INTEGER freq{};
    static LARGE_INTEGER t0{};
    static uint32_t base = 0;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&t0);
        base = GetTickCount();
        if (freq.QuadPart == 0) return GetTickCount();
    }
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return base + static_cast<uint32_t>(((t.QuadPart - t0.QuadPart) * 1000) / freq.QuadPart);
}

} // namespace gciv

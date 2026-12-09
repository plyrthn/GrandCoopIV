#pragma once

// Debug builds only: every datagram sent or received by the client is appended to a capture file
// (plugins/GrandCoopIV_capture_<time>.cap) so a session can be decoded and replayed later without the other player.
// Record layout (little endian), after the 8 byte file header "GCAP" + u32 version:
//   u64 unix ms | u32 tick ms | u8 dir (0 rx, 1 tx, 2 note) | u8 pad | u16 len | len bytes
// tools/capdump.py reads it.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#ifdef GCIV_DEBUG
#include <winsock2.h>
#include <windows.h>
#endif

namespace gciv {
namespace Capture {

#ifdef GCIV_DEBUG

namespace detail {
inline FILE*& File() { static FILE* f = nullptr; return f; }
inline std::string& Dir() { static std::string d; return d; }
inline uint64_t& Bytes() { static uint64_t b = 0; return b; }
inline uint32_t& Count() { static uint32_t n = 0; return n; }
inline constexpr uint64_t kMaxBytes = 400ull * 1024 * 1024;

inline uint64_t UnixMs() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t t = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    return (t - 116444736000000000ull) / 10000ull;
}
} // namespace detail

inline void SetDir(const char* pluginsDir) { detail::Dir() = pluginsDir ? pluginsDir : ""; }

inline void Close() {
    if (detail::File()) { std::fclose(detail::File()); detail::File() = nullptr; }
}

// dir: 0 rx, 1 tx, 2 note (text)
inline void Log(uint8_t dir, const void* data, size_t len) {
    if (len > 0xFFFF) return;
    if (!detail::File()) {
        if (detail::Dir().empty() || detail::Bytes() >= detail::kMaxBytes) return;
        SYSTEMTIME st;
        GetLocalTime(&st);
        char name[64];
        std::snprintf(name, sizeof(name), "GrandCoopIV_capture_%04u%02u%02u_%02u%02u%02u.cap",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        detail::File() = std::fopen((detail::Dir() + name).c_str(), "wb");
        if (!detail::File()) return;
        const uint32_t hdr[2] = { 0x50414347u /* "GCAP" */, 1u };
        std::fwrite(hdr, 4, 2, detail::File());
    }
    if (detail::Bytes() >= detail::kMaxBytes) return;
    const uint64_t ms = detail::UnixMs();
    const uint32_t tick = GetTickCount();
    const uint16_t l = static_cast<uint16_t>(len);
    const uint16_t padDir = static_cast<uint16_t>(dir);
    std::fwrite(&ms, 8, 1, detail::File());
    std::fwrite(&tick, 4, 1, detail::File());
    std::fwrite(&padDir, 2, 1, detail::File());
    std::fwrite(&l, 2, 1, detail::File());
    if (len) std::fwrite(data, 1, len, detail::File());
    detail::Bytes() += 16 + len;
    if ((++detail::Count() & 31u) == 0) std::fflush(detail::File());
}

inline void Note(const char* text) { Log(2, text, std::strlen(text)); }

inline void Flush() { if (detail::File()) std::fflush(detail::File()); }

#else

inline void SetDir(const char*) {}
inline void Close() {}
inline void Log(uint8_t, const void*, size_t) {}
inline void Note(const char*) {}
inline void Flush() {}

#endif

} // namespace Capture
} // namespace gciv

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

#ifndef SS_VERSION
#define SS_VERSION "dev"
#endif

namespace ss {

inline std::string toUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

inline std::string toLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string trim(std::string_view s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

// "a, b ,c" -> {"a","b","c"} (lower-cased, empties dropped)
inline std::vector<std::string> splitList(std::string_view s, char sep = ',') {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find(sep, start);
        if (pos == std::string_view::npos) pos = s.size();
        std::string item = toLower(trim(s.substr(start, pos - start)));
        if (!item.empty()) out.push_back(std::move(item));
        start = pos + 1;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Windows APIs resolved at runtime. Resolving dynamically (instead of linking
// directly) means a missing export on an older Windows build can never stop
// the game from starting -- the feature is simply skipped.
// ---------------------------------------------------------------------------
namespace api {

// Our own copy of PROCESS/THREAD_POWER_THROTTLING_STATE so we do not depend on
// a particular Windows SDK version.
struct PowerThrottlingState {
    ULONG Version;
    ULONG ControlMask;
    ULONG StateMask;
};
inline constexpr ULONG kPowerThrottlingVersion           = 1;
inline constexpr ULONG kThrottleExecutionSpeed           = 0x1;
inline constexpr ULONG kThrottleIgnoreTimerResolution    = 0x4; // process only, Win11+
inline constexpr int   kProcessPowerThrottlingClass      = 4;   // PROCESS_INFORMATION_CLASS::ProcessPowerThrottling
inline constexpr int   kThreadPowerThrottlingClass       = 3;   // THREAD_INFORMATION_CLASS::ThreadPowerThrottling

using GetThreadDescription_t       = HRESULT(WINAPI*)(HANDLE, PWSTR*);
using SetThreadDescription_t       = HRESULT(WINAPI*)(HANDLE, PCWSTR);
using SetThreadInformation_t       = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
using SetProcessInformation_t      = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
using SetThreadSelectedCpuSets_t   = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);
using GetSystemCpuSetInformation_t = BOOL(WINAPI*)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
using NtSetTimerResolution_t       = LONG(NTAPI*)(ULONG, BOOLEAN, PULONG);
using TimeBeginPeriod_t            = UINT(WINAPI*)(UINT);

struct Table {
    GetThreadDescription_t       GetThreadDescription       = nullptr;
    SetThreadDescription_t       SetThreadDescription       = nullptr;
    SetThreadInformation_t       SetThreadInformation       = nullptr;
    SetProcessInformation_t      SetProcessInformation      = nullptr;
    SetThreadSelectedCpuSets_t   SetThreadSelectedCpuSets   = nullptr;
    GetSystemCpuSetInformation_t GetSystemCpuSetInformation = nullptr;
    NtSetTimerResolution_t       NtSetTimerResolution       = nullptr;
};

inline const Table& get() {
    static const Table t = [] {
        Table r;
        HMODULE k32  = GetModuleHandleW(L"kernel32.dll");
        HMODULE kb   = GetModuleHandleW(L"kernelbase.dll");
        HMODULE ntdl = GetModuleHandleW(L"ntdll.dll");
        auto find = [&](const char* name) -> FARPROC {
            FARPROC p = k32 ? GetProcAddress(k32, name) : nullptr;
            if (!p && kb) p = GetProcAddress(kb, name);
            return p;
        };
        r.GetThreadDescription       = reinterpret_cast<GetThreadDescription_t>(find("GetThreadDescription"));
        r.SetThreadDescription       = reinterpret_cast<SetThreadDescription_t>(find("SetThreadDescription"));
        r.SetThreadInformation       = reinterpret_cast<SetThreadInformation_t>(find("SetThreadInformation"));
        r.SetProcessInformation      = reinterpret_cast<SetProcessInformation_t>(find("SetProcessInformation"));
        r.SetThreadSelectedCpuSets   = reinterpret_cast<SetThreadSelectedCpuSets_t>(find("SetThreadSelectedCpuSets"));
        r.GetSystemCpuSetInformation = reinterpret_cast<GetSystemCpuSetInformation_t>(find("GetSystemCpuSetInformation"));
        if (ntdl) {
            r.NtSetTimerResolution =
                reinterpret_cast<NtSetTimerResolution_t>(GetProcAddress(ntdl, "NtSetTimerResolution"));
        }
        return r;
    }();
    return t;
}

} // namespace api
} // namespace ss

#include "Log.hpp"
#include "Common.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>

namespace ss::log {
namespace {
std::mutex         g_mutex;
FILE*              g_file = nullptr;
std::atomic<Level> g_level{Level::Info};

const char* levelName(Level l) {
    switch (l) {
    case Level::Debug: return "DEBUG";
    case Level::Info:  return "INFO ";
    case Level::Warn:  return "WARN ";
    case Level::Error: return "ERROR";
    }
    return "?????";
}
} // namespace

void open(const std::wstring& path, Level minLevel) {
    std::lock_guard lock(g_mutex);
    g_level = minLevel;
    if (g_file) return;
    if (_wfopen_s(&g_file, path.c_str(), L"wb") != 0 || !g_file) {
        // Sandboxed (UWP) installs may not allow writing next to the DLL.
        wchar_t tmp[MAX_PATH]{};
        DWORD   n = GetTempPathW(MAX_PATH, tmp);
        if (n > 0 && n < MAX_PATH) {
            std::wstring alt = std::wstring(tmp) + L"ScriptSmooth.log";
            if (_wfopen_s(&g_file, alt.c_str(), L"wb") != 0) g_file = nullptr;
        }
    }
}

void setLevel(Level minLevel) {
    std::lock_guard lock(g_mutex);
    g_level = minLevel;
}

bool enabled(Level lvl) { return static_cast<int>(lvl) >= static_cast<int>(g_level.load()); }

void write(Level lvl, std::string_view msg) {
    std::lock_guard lock(g_mutex);
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::string line = std::format(
        "{:02}:{:02}:{:02}.{:03} [{}] {}\r\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, levelName(lvl), msg
    );
    if (g_file) {
        std::fwrite(line.data(), 1, line.size(), g_file);
        std::fflush(g_file);
    }
    OutputDebugStringA(("[ScriptSmooth] " + line).c_str());
}

} // namespace ss::log

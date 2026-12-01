// ScriptSmooth -- a preload-native mod for Minecraft Bedrock (LeviLauncher / LeviLamina PreLoader).
//
// The DLL is loaded by LeviLauncher's native loader at game start. DllMain does nothing
// except start one background thread; all real work happens there, outside the loader lock.

#include "Common.hpp"
#include "Config.hpp"
#include "Governor.hpp"
#include "Log.hpp"

#include <atomic>
#include <exception>

namespace {

HMODULE           g_module = nullptr;
std::atomic<bool> g_stop{false};

std::wstring moduleDirectory() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(g_module, path.data(), static_cast<DWORD>(path.size()));
        if (n == 0) return L".\\";
        if (n < path.size()) {
            path.resize(n);
            break;
        }
        path.resize(path.size() * 2);
    }
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L".\\" : path.substr(0, slash + 1);
}

DWORD WINAPI governorThread(LPVOID) {
    // Pin the DLL so it can never be unloaded underneath this thread.
    HMODULE pinned = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&governorThread),
        &pinned
    );

    try {
        const std::wstring dir = moduleDirectory();
        ss::log::open(dir + L"ScriptSmooth.log", ss::log::Level::Info);
        ss::log::info("ScriptSmooth {} loaded", SS_VERSION);

        bool       found = false;
        ss::Config cfg   = ss::Config::load(dir + L"config.ini", found);
        ss::log::setLevel(cfg.logLevel);
        if (!found) ss::log::info("No config.ini next to the DLL, using built-in defaults");

        if (!cfg.enabled) {
            ss::log::info("Disabled in config.ini (general.enabled = false). Nothing to do.");
            return 0;
        }

        ss::Governor governor(std::move(cfg));
        governor.run(g_stop);
    } catch (const std::exception& e) {
        ss::log::error("Stopped after an unexpected error: {}", e.what());
    } catch (...) {
        ss::log::error("Stopped after an unknown error");
    }
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH: {
        g_module = module;
        DisableThreadLibraryCalls(module);
        // Creating a thread is allowed here; it only starts running after the loader lock is released.
        if (HANDLE h = CreateThread(nullptr, 0, &governorThread, nullptr, 0, nullptr)) CloseHandle(h);
        break;
    }
    case DLL_PROCESS_DETACH:
        // On process exit (reserved != nullptr) the thread is already gone; nothing to clean up.
        if (reserved == nullptr) g_stop.store(true);
        break;
    default: break;
    }
    return TRUE;
}

// Small export so tools can confirm the mod is loaded and read its version.
extern "C" __declspec(dllexport) const char* ScriptSmooth_Version() { return SS_VERSION; }

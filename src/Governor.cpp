#include "Governor.hpp"
#include "Log.hpp"

#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <vector>

namespace ss {
namespace {

// A sample window counts as "saturated" when the thread was running for at least this
// fraction of it. A hitch is a run of saturated windows on a hot thread.
constexpr double kSaturated = 0.85;
// Threads whose normal load is already above this (e.g. an uncapped render thread that is
// always at 100%) are not reported as hitching -- for them "busy" is the steady state.
constexpr double kAlwaysBusy = 0.75;

constexpr DWORD kThreadAccessFull = THREAD_QUERY_INFORMATION | THREAD_QUERY_LIMITED_INFORMATION |
                                    THREAD_SET_INFORMATION | THREAD_SET_LIMITED_INFORMATION;
constexpr DWORD kThreadAccessLimited = THREAD_QUERY_LIMITED_INFORMATION | THREAD_SET_LIMITED_INFORMATION;

const char* priorityName(int p) {
    switch (p) {
    case THREAD_PRIORITY_IDLE:          return "idle";
    case THREAD_PRIORITY_LOWEST:        return "lowest";
    case THREAD_PRIORITY_BELOW_NORMAL:  return "below_normal";
    case THREAD_PRIORITY_NORMAL:        return "normal";
    case THREAD_PRIORITY_ABOVE_NORMAL:  return "above_normal";
    case THREAD_PRIORITY_HIGHEST:       return "highest";
    case THREAD_PRIORITY_TIME_CRITICAL: return "time_critical";
    default:                            return "?";
    }
}

const char* priorityClassName(DWORD c) {
    switch (c) {
    case NORMAL_PRIORITY_CLASS:       return "normal";
    case ABOVE_NORMAL_PRIORITY_CLASS: return "above_normal";
    case HIGH_PRIORITY_CLASS:         return "high";
    default:                          return "?";
    }
}

double qpcSeconds() {
    static const double inv = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1.0 / static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * inv;
}

bool matchesAny(const std::string& nameLower, const std::vector<std::string>& needles) {
    if (nameLower.empty()) return false;
    for (auto& n : needles) {
        if (nameLower.find(n) != std::string::npos) return true;
    }
    return false;
}

} // namespace

std::string Governor::ThreadInfo::label() const {
    return std::format("'{}' (tid {})", name.empty() ? std::string("<unnamed>") : name, tid);
}

Governor::Governor(Config cfg) : cfg_(std::move(cfg)) {}

Governor::~Governor() {
    for (auto& [tid, t] : threads_) {
        if (t.handle) CloseHandle(t.handle);
    }
}

// ---------------------------------------------------------------------------
// Process-wide tweaks
// ---------------------------------------------------------------------------
void Governor::applyProcessTweaks() {
    const auto& A = api::get();

    if (cfg_.processPriorityClass != 0) {
        if (SetPriorityClass(GetCurrentProcess(), cfg_.processPriorityClass))
            log::info("Process priority set to {}", priorityClassName(cfg_.processPriorityClass));
        else
            log::warn("Could not set process priority (error {})", GetLastError());
    }

    if (cfg_.disablePowerThrottling && A.SetProcessInformation) {
        // ControlMask = "we are taking control of these", StateMask = 0 = "turn them off".
        api::PowerThrottlingState s{
            api::kPowerThrottlingVersion,
            api::kThrottleExecutionSpeed | api::kThrottleIgnoreTimerResolution,
            0};
        BOOL ok = A.SetProcessInformation(GetCurrentProcess(), api::kProcessPowerThrottlingClass, &s, sizeof(s));
        if (!ok) { // Windows 10 doesn't know the timer-resolution flag
            s.ControlMask = api::kThrottleExecutionSpeed;
            ok = A.SetProcessInformation(GetCurrentProcess(), api::kProcessPowerThrottlingClass, &s, sizeof(s));
        }
        if (ok) log::info("Power throttling (EcoQoS) disabled for the game process");
        else log::warn("Could not disable power throttling (error {})", GetLastError());
    }

    if (cfg_.timerResolutionUs > 0) {
        bool done = false;
        if (A.NtSetTimerResolution) {
            ULONG actual = 0;
            LONG  st     = A.NtSetTimerResolution(static_cast<ULONG>(cfg_.timerResolutionUs) * 10u, TRUE, &actual);
            if (st >= 0) {
                done = true;
                log::info(
                    "Timer resolution requested {:.2f} ms, now {:.2f} ms",
                    cfg_.timerResolutionUs / 1000.0,
                    actual / 10000.0
                );
            }
        }
        if (!done) {
            if (HMODULE wm = LoadLibraryW(L"winmm.dll")) {
                auto tbp = reinterpret_cast<api::TimeBeginPeriod_t>(GetProcAddress(wm, "timeBeginPeriod"));
                UINT ms  = static_cast<UINT>(std::max(1, cfg_.timerResolutionUs / 1000));
                if (tbp && tbp(ms) == 0 /* TIMERR_NOERROR */) {
                    done = true;
                    log::info("Timer resolution set to {} ms (timeBeginPeriod)", ms);
                }
            }
        }
        if (!done) log::warn("Could not change timer resolution");
    }
}

// QueryThreadCycleTime reports cycles, not time. Measure how many "cycles" one fully busy
// second is on this machine by spinning briefly on our own thread.
void Governor::calibrate() {
    HANDLE self = GetCurrentThread();
    double best = 0.0;
    for (int i = 0; i < 3; ++i) {
        ULONG64 c0 = 0, c1 = 0;
        QueryThreadCycleTime(self, &c0);
        const double t0 = qpcSeconds();
        double       t1 = t0;
        while (t1 - t0 < 0.03) t1 = qpcSeconds();
        QueryThreadCycleTime(self, &c1);
        best = std::max(best, static_cast<double>(c1 - c0) / (t1 - t0));
        Sleep(5);
    }
    cyclesPerSec_ = best > 1e8 ? best : 3e9;
    log::debug("Cycle counter calibrated: {:.0f} MHz", cyclesPerSec_ / 1e6);
}

// ---------------------------------------------------------------------------
// Thread discovery
// ---------------------------------------------------------------------------
void Governor::refreshName(ThreadInfo& t) {
    auto fn = api::get().GetThreadDescription;
    if (!fn) return;
    PWSTR desc = nullptr;
    if (SUCCEEDED(fn(t.handle, &desc)) && desc) {
        std::string n = toUtf8(desc);
        LocalFree(desc);
        if (n != t.name) {
            t.name      = std::move(n);
            t.nameLower = toLower(t.name);
            applyNameRules(t);
        }
    }
}

void Governor::applyNameRules(ThreadInfo& t) {
    if (t.nameLower.empty()) return;

    if (!t.pinnedByName && matchesAny(t.nameLower, cfg_.boostNames)) {
        t.pinnedByName = true;
        log::info("Thread {} matches boostNames, will always be treated as hot", t.label());
    }
    if (!t.lowered && !t.pinnedByName && matchesAny(t.nameLower, cfg_.lowerNames)) {
        int cur = GetThreadPriority(t.handle);
        if (cur != THREAD_PRIORITY_ERROR_RETURN && cur > THREAD_PRIORITY_BELOW_NORMAL &&
            SetThreadPriority(t.handle, THREAD_PRIORITY_BELOW_NORMAL)) {
            t.lowered = true;
            log::info("Thread {} matches lowerNames, priority lowered to below_normal", t.label());
        }
    }
}

void Governor::discover() {
    // Drop threads that have exited (their ids can be reused by new threads).
    for (auto it = threads_.begin(); it != threads_.end();) {
        DWORD code = 0;
        if (!GetExitCodeThread(it->second.handle, &code) || code != STILL_ACTIVE) {
            CloseHandle(it->second.handle);
            it = threads_.erase(it);
        } else {
            ++it;
        }
    }

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    const DWORD   pid = GetCurrentProcessId();
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    for (BOOL ok = Thread32First(snap, &te); ok; te.dwSize = sizeof(te), ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == selfTid_) continue;

        auto it = threads_.find(te.th32ThreadID);
        if (it != threads_.end()) {
            if (it->second.name.empty()) refreshName(it->second); // games often name threads after start
            continue;
        }

        HANDLE h = OpenThread(kThreadAccessFull, FALSE, te.th32ThreadID);
        if (!h) h = OpenThread(kThreadAccessLimited, FALSE, te.th32ThreadID);
        if (!h) continue;

        const DWORD tid = te.th32ThreadID;
        ThreadInfo  t;
        t.tid     = tid;
        t.handle  = h;
        auto& ref = threads_.emplace(tid, std::move(t)).first->second;
        refreshName(ref);
    }
    CloseHandle(snap);
}

// ---------------------------------------------------------------------------
// Sampling & hitch detection
// ---------------------------------------------------------------------------
void Governor::sample(double elapsedSec) {
    const double elapsedMs = elapsedSec * 1000.0;
    const double alpha     = 1.0 - std::exp(-elapsedSec / 3.0);

    for (auto& [tid, t] : threads_) {
        ULONG64 cyc = 0;
        if (!QueryThreadCycleTime(t.handle, &cyc)) continue;
        if (!t.primed) {
            t.lastCycles = cyc;
            t.primed     = true;
            continue;
        }
        double frac  = static_cast<double>(cyc - t.lastCycles) / (cyclesPerSec_ * elapsedSec);
        t.lastCycles = cyc;
        frac         = std::clamp(frac, 0.0, 1.0);
        const double busyMs = frac * elapsedMs;

        if (t.hot) {
            if (frac >= kSaturated) {
                if (!t.inRun) {
                    t.inRun           = true;
                    t.usageAtRunStart = t.usage;
                    t.runMs           = t.lastBusyMs; // the run probably began inside the previous window
                }
                t.runMs += busyMs;
            } else if (t.inRun) {
                finishRun(t, busyMs);
            }
        } else if (t.inRun) {
            t.inRun = false;
            t.runMs = 0.0;
        }

        t.lastBusyMs = busyMs;
        t.usage += alpha * (frac - t.usage);
    }
}

void Governor::finishRun(ThreadInfo& t, double trailingBusyMs) {
    const double total = t.runMs + trailingBusyMs;
    t.inRun            = false;
    t.runMs            = 0.0;

    if (total < cfg_.hitchThresholdMs) return;
    if (t.usageAtRunStart >= kAlwaysBusy) return;

    ++t.hitchCount;
    t.hitchLongest = std::max(t.hitchLongest, total);
    ++winHitches_;
    ++totalHitches_;
    totalLongest_ = std::max(totalLongest_, total);
    if (total > winLongest_) {
        winLongest_      = total;
        winLongestLabel_ = t.label();
    }
    if (winLinesLogged_ < static_cast<uint32_t>(cfg_.maxHitchLinesPerReport)) {
        ++winLinesLogged_;
        log::info(
            "[hitch] ~{:.0f} ms of non-stop work on {} (its normal load is {:.0f}%)",
            total,
            t.label(),
            t.usageAtRunStart * 100.0
        );
    }
}

// ---------------------------------------------------------------------------
// Hot-thread selection
// ---------------------------------------------------------------------------
void Governor::rebalance() {
    std::vector<ThreadInfo*> ranked;
    ranked.reserve(threads_.size());
    for (auto& [tid, t] : threads_) {
        if (t.primed && !t.lowered) ranked.push_back(&t);
    }
    std::sort(ranked.begin(), ranked.end(), [](const ThreadInfo* a, const ThreadInfo* b) {
        return a->usage > b->usage;
    });

    const int    n    = cfg_.hotThreadCount;
    const double minU = cfg_.hotThreadMinUsage;
    for (size_t r = 0; r < ranked.size(); ++r) {
        ThreadInfo& t    = *ranked[r];
        const int   rank = static_cast<int>(r);
        // Hysteresis: once hot, a thread stays hot until it clearly falls out of the top set.
        const bool want = t.pinnedByName || (rank < n && t.usage >= minU) ||
                          (t.hot && rank < n + 1 && t.usage >= minU * 0.5);
        if (want != t.hot) setHot(t, want, t.pinnedByName ? "name rule" : "cpu usage");
    }
}

void Governor::setHot(ThreadInfo& t, bool hot, const char* reason) {
    const auto& A = api::get();

    if (hot) {
        int cur = GetThreadPriority(t.handle);
        if (cur != THREAD_PRIORITY_ERROR_RETURN && cur < cfg_.hotThreadPriority &&
            SetThreadPriority(t.handle, cfg_.hotThreadPriority)) {
            t.savedPriority   = cur;
            t.priorityChanged = true;
        }
        if (!cpuSets_.preferred.empty() && A.SetThreadSelectedCpuSets) {
            t.cpuSetApplied = A.SetThreadSelectedCpuSets(
                t.handle,
                cpuSets_.preferred.data(),
                static_cast<ULONG>(cpuSets_.preferred.size())
            );
        }
        if (cfg_.highQoS && A.SetThreadInformation) {
            api::PowerThrottlingState s{api::kPowerThrottlingVersion, api::kThrottleExecutionSpeed, 0};
            t.qosApplied = A.SetThreadInformation(t.handle, api::kThreadPowerThrottlingClass, &s, sizeof(s));
        }
        t.hot = true;
        log::info(
            "Boosted {} [{}; load {:.0f}%; priority {}{}{}]",
            t.label(),
            reason,
            t.usage * 100.0,
            priorityName(GetThreadPriority(t.handle)),
            t.cpuSetApplied ? "; performance cores" : "",
            t.qosApplied ? "; high QoS" : ""
        );
    } else {
        if (t.priorityChanged) {
            // Only undo our own change; if the game changed it since, leave it alone.
            if (GetThreadPriority(t.handle) == cfg_.hotThreadPriority) SetThreadPriority(t.handle, t.savedPriority);
            t.priorityChanged = false;
        }
        if (t.cpuSetApplied && A.SetThreadSelectedCpuSets) {
            A.SetThreadSelectedCpuSets(t.handle, nullptr, 0);
            t.cpuSetApplied = false;
        }
        if (t.qosApplied && A.SetThreadInformation) {
            api::PowerThrottlingState s{api::kPowerThrottlingVersion, 0, 0}; // back to system default
            A.SetThreadInformation(t.handle, api::kThreadPowerThrottlingClass, &s, sizeof(s));
            t.qosApplied = false;
        }
        t.hot   = false;
        t.inRun = false;
        t.runMs = 0.0;
        log::info("Released {} (load now {:.0f}%)", t.label(), t.usage * 100.0);
    }
}

// ---------------------------------------------------------------------------
// Reporting
// ---------------------------------------------------------------------------
void Governor::report(double windowSec) {
    std::string hot;
    for (auto& [tid, t] : threads_) {
        if (!t.hot) continue;
        if (!hot.empty()) hot += ", ";
        hot += std::format("{} {:.0f}%", t.label(), t.usage * 100.0);
    }
    if (hot.empty()) hot = "none yet";

    if (winHitches_ > 0) {
        log::info(
            "[report] last {:.0f}s: {} hitch(es), longest ~{:.0f} ms on {}{}. Session: {} hitch(es), longest ~{:.0f} ms. "
            "Hot threads: {}",
            windowSec,
            winHitches_,
            winLongest_,
            winLongestLabel_,
            winHitches_ > winLinesLogged_ ? std::format(" ({} not listed individually)", winHitches_ - winLinesLogged_)
                                          : std::string(),
            totalHitches_,
            totalLongest_,
            hot
        );
    } else {
        log::debug("[report] last {:.0f}s: no hitches. Hot threads: {}", windowSec, hot);
    }
    winHitches_     = 0;
    winLongest_     = 0.0;
    winLinesLogged_ = 0;
    winLongestLabel_.clear();
}

void Governor::dumpThreads(const char* title) {
    std::vector<const ThreadInfo*> list;
    for (auto& [tid, t] : threads_) list.push_back(&t);
    std::sort(list.begin(), list.end(), [](auto* a, auto* b) { return a->usage > b->usage; });

    log::info("---- {} ({} threads) ----", title, list.size());
    log::info("   tid   load  priority       flags        name");
    for (auto* t : list) {
        std::string flags;
        if (t->hot) flags += "hot ";
        if (t->pinnedByName) flags += "named ";
        if (t->lowered) flags += "lowered ";
        log::info(
            "{:>6} {:>5.1f}%  {:<13}  {:<11}  {}",
            t->tid,
            t->usage * 100.0,
            priorityName(GetThreadPriority(t->handle)),
            flags,
            t->name.empty() ? "<unnamed>" : t->name
        );
    }
    log::info("---- end of thread list ----");
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------
void Governor::run(const std::atomic<bool>& stop) {
    selfTid_ = GetCurrentThreadId();
    if (auto fn = api::get().SetThreadDescription) fn(GetCurrentThread(), L"ScriptSmooth governor");

    applyProcessTweaks();

    cpuSets_ = queryCpuSets(cfg_.preferPerformanceCores, cfg_.avoidCpu0);
    if (cpuSets_.hybrid) {
        log::info(
            "Hybrid CPU detected: {} of {} logical processors are performance cores",
            cpuSets_.perfCount,
            cpuSets_.total
        );
    } else {
        log::info("CPU: {} logical processors (not hybrid)", cpuSets_.total);
    }
    if (!cpuSets_.preferred.empty())
        log::info("Hot threads will prefer {} logical processors", cpuSets_.preferred.size());

    calibrate();

    // Let the game create its threads before we start ranking them.
    for (int i = 0; i < cfg_.startupDelaySec * 10 && !stop.load(); ++i) Sleep(100);

    log::info(
        "Monitoring started (sample every {} ms, hitch threshold {} ms, {} hot thread(s))",
        cfg_.sampleIntervalMs,
        cfg_.hitchThresholdMs,
        cfg_.hotThreadCount
    );

    const ULONGLONG start          = GetTickCount64();
    ULONGLONG       nextDiscover   = 0;
    ULONGLONG       nextRebalance  = start + 1000;
    ULONGLONG       nextReport     = start + static_cast<ULONGLONG>(cfg_.reportIntervalSec) * 1000;
    double          lastReportTime = qpcSeconds();
    bool            dumped         = cfg_.dumpThreadsAfterSec == 0;
    const ULONGLONG dumpAt         = start + static_cast<ULONGLONG>(cfg_.dumpThreadsAfterSec) * 1000;

    double last = qpcSeconds();
    while (!stop.load()) {
        Sleep(static_cast<DWORD>(cfg_.sampleIntervalMs));
        const double    now     = qpcSeconds();
        const double    elapsed = now - last;
        const ULONGLONG tick    = GetTickCount64();

        if (tick >= nextDiscover) {
            discover();
            nextDiscover = tick + 2000;
        }
        if (elapsed > 0.001) {
            sample(elapsed);
            last = now;
        }
        if (tick >= nextRebalance) {
            rebalance();
            nextRebalance = tick + 1000;
        }
        if (tick >= nextReport) {
            report(now - lastReportTime);
            lastReportTime = now;
            nextReport     = tick + static_cast<ULONGLONG>(cfg_.reportIntervalSec) * 1000;
        }
        if (!dumped && tick >= dumpAt) {
            dumpThreads("Thread list (use these names for boostNames / lowerNames)");
            dumped = true;
        }
    }
}

} // namespace ss

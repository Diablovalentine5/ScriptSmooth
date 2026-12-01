#pragma once

#include "Common.hpp"
#include "Config.hpp"
#include "CpuTopology.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace ss {

// Watches every thread in the game process, finds the busiest ones (main, render and the
// integrated-server thread that runs add-on scripts) and keeps them on fast cores at a
// slightly higher priority. Also detects hitches: stretches where one of those threads
// was pegged at 100% for longer than the threshold.
class Governor {
public:
    explicit Governor(Config cfg);
    ~Governor();
    Governor(const Governor&)            = delete;
    Governor& operator=(const Governor&) = delete;

    void run(const std::atomic<bool>& stop);

private:
    struct ThreadInfo {
        DWORD       tid    = 0;
        HANDLE      handle = nullptr;
        std::string name;      // UTF-8, may be empty
        std::string nameLower;

        ULONG64 lastCycles = 0;
        bool    primed     = false;
        double  usage      = 0.0; // EWMA of fraction of one core, ~3 s time constant
        double  lastBusyMs = 0.0; // busy time in the previous sample window

        bool hot          = false;
        bool pinnedByName = false;
        bool lowered      = false;
        bool priorityChanged = false;
        bool cpuSetApplied   = false;
        bool qosApplied      = false;
        int  savedPriority   = THREAD_PRIORITY_NORMAL;

        // hitch tracking
        bool   inRun           = false;
        double runMs           = 0.0; // busy ms accumulated in the current saturated run
        double usageAtRunStart = 0.0;

        uint32_t hitchCount   = 0;
        double   hitchLongest = 0.0;

        std::string label() const;
    };

    void applyProcessTweaks();
    void calibrate();
    void discover();
    void refreshName(ThreadInfo& t);
    void applyNameRules(ThreadInfo& t);
    void sample(double elapsedSec);
    void finishRun(ThreadInfo& t, double trailingBusyMs);
    void rebalance();
    void setHot(ThreadInfo& t, bool hot, const char* reason);
    void report(double windowSec);
    void dumpThreads(const char* title);

    Config  cfg_;
    CpuSets cpuSets_;
    double  cyclesPerSec_ = 0.0;
    DWORD   selfTid_      = 0;

    std::unordered_map<DWORD, ThreadInfo> threads_;

    // per-report-window stats
    uint32_t    winHitches_ = 0;
    double      winLongest_ = 0.0;
    std::string winLongestLabel_;
    uint32_t    winLinesLogged_ = 0;
    // session totals
    uint64_t totalHitches_ = 0;
    double   totalLongest_ = 0.0;
};

} // namespace ss

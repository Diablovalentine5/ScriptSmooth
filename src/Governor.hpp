#pragma once

#include "Common.hpp"
#include "Config.hpp"
#include "CpuTopology.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace ss {

// Watches every thread in the game process.
//  * Critical threads (main, MC_SERVER = world tick + add-on scripts, render) are kept on
//    one fast CPU cache domain, at raised priority and high QoS.
//  * Worker pools (chunk streaming, IO, LevelDB) are kept off a few reserved cores, so the
//    critical threads never queue behind them.
//  * Hitches (a critical thread working non-stop past the threshold) are logged, with
//    loading freezes reported separately.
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
        int         nameTries = 0; // unnamed threads are re-checked a few times, then left alone

        ULONG64 lastCycles = 0;
        bool    primed     = false;
        double  usage      = 0.0; // EWMA of fraction of one core, ~3 s time constant
        double  lastBusyMs = 0.0; // busy time in the previous sample window
        double  highLoadSec = 0.0; // how long usage has been >= 90%

        bool critical        = false; // matches criticalNames
        bool worker          = false; // matches workerNames
        bool lowered         = false;
        bool hot             = false;
        bool priorityChanged = false;
        bool cpuSetApplied   = false;
        bool qosApplied      = false;
        bool workerPinned    = false;
        bool bottleneckHinted = false;
        int  savedPriority   = THREAD_PRIORITY_NORMAL;

        // hitch tracking
        bool   inRun           = false;
        bool   dipUsed         = false; // one short dip is tolerated inside a run
        double runMs           = 0.0;
        double usageAtRunStart = 0.0;

        uint32_t winHitches = 0;
        uint32_t winFreezes = 0;

        std::string label() const;
        std::string shortName() const;
    };

    void applyProcessTweaks();
    void logLayout();
    void calibrate();
    void discover();
    void refreshName(ThreadInfo& t);
    void applyNameRules(ThreadInfo& t);
    void sample(double now);
    void finishRun(ThreadInfo& t, double trailingBusyMs);
    void rebalance();
    void setHot(ThreadInfo& t, bool hot, const char* reason);
    void report(double windowSec);
    void dumpThreads(const char* title);

    Config    cfg_;
    CpuLayout layout_;
    double    cyclesPerSec_ = 0.0;
    double    lastSampleTime_ = 0.0;
    // cost of the thread scan, shown in the report
    double    scanMsTotal_ = 0.0;
    double    scanMsMax_   = 0.0;
    uint32_t  scanCount_   = 0;
    DWORD     selfTid_      = 0;

    std::unordered_map<DWORD, ThreadInfo> threads_;

    uint32_t newWorkersPinned_ = 0;

    // per-report-window stats
    uint32_t    winHitches_ = 0;
    uint32_t    winFreezes_ = 0;
    double      winLongestHitch_ = 0.0;
    std::string winLongestLabel_;
    uint32_t    winLinesLogged_ = 0;
    // session totals
    uint64_t totalHitches_ = 0;
    uint64_t totalFreezes_ = 0;
    double   totalLongestHitch_ = 0.0;
};

} // namespace ss

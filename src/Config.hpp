#pragma once

#include "Common.hpp"
#include "Log.hpp"

#include <string>
#include <vector>

namespace ss {

struct Config {
    // [general]
    bool       enabled         = true;
    log::Level logLevel        = log::Level::Info;
    int        startupDelaySec = 5;

    // [system]
    int   timerResolutionUs      = 1000; // 0 = do not touch the system timer
    DWORD processPriorityClass   = ABOVE_NORMAL_PRIORITY_CLASS; // 0 = do not touch
    bool  disablePowerThrottling = true;

    // [threads]
    // Lower-case substrings of thread names (names as seen on Bedrock 1.21.x GDK).
    std::vector<std::string> criticalNames{"minecraft main thread", "mc_server", "rendering pool(0)"};
    std::vector<std::string> workerNames{"streaming pool", "io thread", "leveldb"};
    std::vector<std::string> lowerNames;   // set to below-normal priority
    int    hotThreadCount         = 1;     // extra busy threads picked automatically (besides critical ones)
    double hotThreadMinUsage      = 0.20;  // fraction of one core
    int    hotThreadPriority      = THREAD_PRIORITY_ABOVE_NORMAL;
    bool   preferPerformanceCores = true;  // hybrid Intel CPUs: keep hot threads off E-cores
    bool   avoidCpu0              = false; // keep hot threads off core 0 (where most interrupts land)
    bool   highQoS                = true;  // opt hot threads out of EcoQoS / power throttling

    // [cores]
    bool coreLayout           = true; // master switch for the two options below
    bool sameCacheForCritical = true; // dual-CCD CPUs: keep critical threads on one CCD (largest L3)
    int  reservedCores        = 4;    // physical cores kept free of worker pools (capped at 1/4 of the CPU)

    // [monitor]
    int sampleIntervalMs    = 50;
    int scanIntervalMs      = 5000; // how often new threads are looked for
    int hitchThresholdMs    = 100;
    int freezeThresholdMs   = 1000; // longer than this = loading/saving freeze, reported separately
    int reportIntervalSec   = 60;
    int dumpThreadsAfterSec = 45;
    int maxHitchLinesPerReport = 20;

    // Loads an INI file. Missing file or keys keep the defaults above.
    static Config load(const std::wstring& path, bool& fileFound);
};

} // namespace ss

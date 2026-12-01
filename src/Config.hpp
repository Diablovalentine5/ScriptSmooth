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
    int    hotThreadCount         = 3;     // main / render / server(script) thread on the client
    double hotThreadMinUsage      = 0.20;  // fraction of one core
    int    hotThreadPriority      = THREAD_PRIORITY_ABOVE_NORMAL;
    bool   preferPerformanceCores = true;  // hybrid Intel CPUs: keep hot threads off E-cores
    bool   avoidCpu0              = false; // keep hot threads off core 0 (where most interrupts land)
    bool   highQoS                = true;  // opt hot threads out of EcoQoS / power throttling
    std::vector<std::string> boostNames;   // lower-case substrings, always treated as hot
    std::vector<std::string> lowerNames;   // lower-case substrings, set to below-normal

    // [monitor]
    int sampleIntervalMs    = 50;
    int hitchThresholdMs    = 100;
    int reportIntervalSec   = 60;
    int dumpThreadsAfterSec = 45;
    int maxHitchLinesPerReport = 20;

    // Loads an INI file. Missing file or keys keep the defaults above.
    static Config load(const std::wstring& path, bool& fileFound);
};

} // namespace ss

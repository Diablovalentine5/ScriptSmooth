#pragma once

#include "Common.hpp"
#include "Config.hpp"

#include <string>
#include <vector>

namespace ss {

// How the game's threads are spread over the CPU.
//
//  critical : CPU sets the critical threads (main, server/script, render) may use.
//             On hybrid Intel CPUs this is the P-cores; on dual-CCD Ryzen it is one CCD
//             (the one with the biggest L3, i.e. the 3D V-Cache die on X3D chips).
//             Empty = no restriction.
//  workers  : CPU sets for background worker pools (chunk streaming, IO, LevelDB).
//             Everything except the reserved cores, so the critical threads always
//             have whole cores nobody else competes for. Empty = no restriction.
struct CpuLayout {
    std::vector<ULONG> critical;
    std::vector<ULONG> workers;

    bool   hybrid         = false;
    size_t logical        = 0;
    size_t physicalCores  = 0;
    size_t perfLogical    = 0;
    size_t cacheDomains   = 0;     // L3 domains (CCDs) the critical pool spans before narrowing
    bool   cacheNarrowed  = false; // critical threads restricted to one L3 domain
    double chosenCacheMB  = 0.0;
    size_t reservedCores  = 0;     // physical cores kept free of worker pools
    std::string reservedList;      // e.g. "1, 2, 3, 4"
};

CpuLayout buildCpuLayout(const Config& cfg);

} // namespace ss

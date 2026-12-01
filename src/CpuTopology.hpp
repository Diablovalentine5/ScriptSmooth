#pragma once

#include "Common.hpp"

#include <vector>

namespace ss {

struct CpuSets {
    std::vector<ULONG> preferred; // empty = do not restrict hot threads
    bool               hybrid     = false;
    size_t             total      = 0;
    size_t             perfCount  = 0;
};

// Builds the set of CPUs that hot threads should prefer.
CpuSets queryCpuSets(bool preferPerformanceCores, bool avoidCpu0);

} // namespace ss

#include "CpuTopology.hpp"

#include <algorithm>

namespace ss {

CpuSets queryCpuSets(bool preferPerformanceCores, bool avoidCpu0) {
    CpuSets r;
    auto    fn = api::get().GetSystemCpuSetInformation;
    if (!fn) return r;

    ULONG len = 0;
    fn(nullptr, 0, &len, GetCurrentProcess(), 0);
    if (len == 0) return r;

    std::vector<BYTE> buf(len);
    if (!fn(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), len, &len, GetCurrentProcess(), 0)) return r;

    struct Entry {
        ULONG id;
        WORD  group;
        BYTE  lp;
        BYTE  core;
        BYTE  eff;
    };
    std::vector<Entry> all;
    for (ULONG off = 0; off + sizeof(DWORD) * 2 <= len;) {
        auto* info = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data() + off);
        if (info->Size == 0) break;
        if (info->Type == CpuSetInformation) {
            all.push_back(
                {info->CpuSet.Id,
                 info->CpuSet.Group,
                 info->CpuSet.LogicalProcessorIndex,
                 info->CpuSet.CoreIndex,
                 info->CpuSet.EfficiencyClass}
            );
        }
        off += info->Size;
    }
    r.total = all.size();
    if (all.empty()) return r;

    BYTE minEff = 255, maxEff = 0;
    for (auto& e : all) {
        minEff = std::min(minEff, e.eff);
        maxEff = std::max(maxEff, e.eff);
    }
    r.hybrid    = minEff != maxEff;
    r.perfCount = static_cast<size_t>(std::count_if(all.begin(), all.end(), [&](const Entry& e) { return e.eff == maxEff; }));

    // Physical core that hosts logical processor 0 (both SMT siblings are skipped).
    int core0 = -1;
    for (auto& e : all) {
        if (e.group == 0 && e.lp == 0) core0 = e.core;
    }

    const bool restrictPerf = preferPerformanceCores && r.hybrid;
    for (auto& e : all) {
        if (restrictPerf && e.eff != maxEff) continue;
        if (avoidCpu0 && e.group == 0 && e.core == core0) continue;
        r.preferred.push_back(e.id);
    }

    // No restriction needed, or the restriction would leave nothing: don't touch affinity.
    if ((!restrictPerf && !avoidCpu0) || r.preferred.empty() || r.preferred.size() == all.size()) {
        r.preferred.clear();
    }
    return r;
}

} // namespace ss

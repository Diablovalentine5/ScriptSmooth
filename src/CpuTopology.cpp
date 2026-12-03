#include "CpuTopology.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <utility>

namespace ss {
namespace {

struct Entry {
    ULONG id;
    WORD  group;
    BYTE  lp;   // group-relative logical processor index
    BYTE  core; // group-relative physical core index
    BYTE  llc;  // last-level-cache index
    BYTE  eff;  // efficiency class (higher = faster core)
};
using CoreKey = std::pair<WORD, BYTE>; // (group, core)
using LpKey   = std::pair<WORD, BYTE>; // (group, logical processor)

std::vector<Entry> readCpuSets() {
    std::vector<Entry> all;
    auto               fn = api::get().GetSystemCpuSetInformation;
    if (!fn) return all;

    ULONG len = 0;
    fn(nullptr, 0, &len, GetCurrentProcess(), 0);
    if (len == 0) return all;
    std::vector<BYTE> buf(len);
    if (!fn(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), len, &len, GetCurrentProcess(), 0)) return all;

    for (ULONG off = 0; off + sizeof(DWORD) * 2 <= len;) {
        auto* info = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data() + off);
        if (info->Size == 0) break;
        if (info->Type == CpuSetInformation) {
            all.push_back(
                {info->CpuSet.Id,
                 info->CpuSet.Group,
                 info->CpuSet.LogicalProcessorIndex,
                 info->CpuSet.CoreIndex,
                 info->CpuSet.LastLevelCacheIndex,
                 info->CpuSet.EfficiencyClass}
            );
        }
        off += info->Size;
    }
    return all;
}

// L3 size in bytes for every logical processor.
std::map<LpKey, DWORD> readL3Sizes() {
    std::map<LpKey, DWORD> out;
    DWORD                  len = 0;
    GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
    if (len == 0) return out;
    std::vector<BYTE> buf(len);
    auto* first = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data());
    if (!GetLogicalProcessorInformationEx(RelationCache, first, &len)) return out;

    for (DWORD off = 0; off < len;) {
        auto* p = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
        if (p->Size == 0) break;
        if (p->Relationship == RelationCache && p->Cache.Level == 3) {
            const GROUP_AFFINITY& ga = p->Cache.GroupMask;
            for (unsigned bit = 0; bit < 64; ++bit) {
                if (ga.Mask & (static_cast<KAFFINITY>(1) << bit))
                    out[{ga.Group, static_cast<BYTE>(bit)}] = p->Cache.CacheSize;
            }
        }
        off += p->Size;
    }
    return out;
}

} // namespace

CpuLayout buildCpuLayout(const Config& cfg) {
    CpuLayout L;
    const std::vector<Entry> all = readCpuSets();
    L.logical = all.size();
    if (all.empty()) return L;

    BYTE minEff = 255, maxEff = 0;
    std::set<CoreKey> cores;
    for (auto& e : all) {
        minEff = std::min(minEff, e.eff);
        maxEff = std::max(maxEff, e.eff);
        cores.insert({e.group, e.core});
    }
    L.hybrid        = minEff != maxEff;
    L.physicalCores = cores.size();
    L.perfLogical   = static_cast<size_t>(std::count_if(all.begin(), all.end(), [&](const Entry& e) {
        return e.eff == maxEff;
    }));

    // --- Pool of CPUs the critical threads may use -------------------------------------
    std::vector<Entry> pool;
    for (auto& e : all) {
        if (cfg.preferPerformanceCores && L.hybrid && e.eff != maxEff) continue;
        pool.push_back(e);
    }

    // Keep critical threads on one L3 cache (one CCD) so the main thread and the
    // server/script thread share cache instead of bouncing data between dies.
    std::map<BYTE, size_t> llcCount;
    for (auto& e : pool) ++llcCount[e.llc];
    L.cacheDomains = llcCount.size();
    if (cfg.coreLayout && cfg.sameCacheForCritical && llcCount.size() > 1) {
        const auto l3 = readL3Sizes();
        std::map<BYTE, DWORD> llcSize;
        for (auto& e : pool) {
            auto it = l3.find({e.group, e.lp});
            if (it != l3.end()) llcSize[e.llc] = std::max(llcSize[e.llc], it->second);
        }
        // Biggest L3 wins (X3D V-Cache die); on a tie, the domain with the most CPUs, then the lowest index.
        BYTE best = llcCount.begin()->first;
        for (auto& [idx, count] : llcCount) {
            const DWORD s = llcSize[idx], bs = llcSize[best];
            if (s > bs || (s == bs && count > llcCount[best])) best = idx;
        }
        std::erase_if(pool, [&](const Entry& e) { return e.llc != best; });
        L.cacheNarrowed = true;
        L.chosenCacheMB = llcSize[best] / (1024.0 * 1024.0);
    }

    int core0 = -1; // physical core that hosts logical processor 0 (where most interrupts land)
    for (auto& e : all) {
        if (e.group == 0 && e.lp == 0) core0 = e.core;
    }
    auto isCore0 = [&](const Entry& e) { return e.group == 0 && e.core == core0; };

    if (cfg.avoidCpu0) {
        std::vector<Entry> trimmed = pool;
        std::erase_if(trimmed, isCore0);
        if (!trimmed.empty()) pool = std::move(trimmed);
    }

    if (pool.size() < all.size()) {
        for (auto& e : pool) L.critical.push_back(e.id);
    }

    // --- Reserved cores: worker pools are kept off these -------------------------------
    if (cfg.coreLayout && cfg.reservedCores > 0 && L.physicalCores >= 6) {
        // Never reserve more than a quarter of the machine, so chunk loading keeps enough cores.
        const size_t want = std::min(static_cast<size_t>(cfg.reservedCores), L.physicalCores / 4);

        std::vector<CoreKey> candidates;
        for (auto& e : pool) {
            CoreKey k{e.group, e.core};
            if (std::find(candidates.begin(), candidates.end(), k) == candidates.end()) candidates.push_back(k);
        }
        std::sort(candidates.begin(), candidates.end());
        // Skip core 0 when we can afford to: it is busy with interrupts and DPCs.
        if (candidates.size() > want) {
            std::erase_if(candidates, [&](const CoreKey& k) { return k.first == 0 && k.second == core0; });
        }
        if (candidates.size() > want) candidates.resize(want);

        std::set<CoreKey> reserved(candidates.begin(), candidates.end());
        if (!reserved.empty()) {
            for (auto& e : all) {
                if (!reserved.count({e.group, e.core})) L.workers.push_back(e.id);
            }
            L.reservedCores = reserved.size();
            // Describe them as logical-processor ranges (what Task Manager shows), e.g. "2-9".
            std::vector<std::pair<WORD, int>> lps;
            for (auto& e : all) {
                if (reserved.count({e.group, e.core})) lps.push_back({e.group, e.lp});
            }
            std::sort(lps.begin(), lps.end());
            for (size_t i = 0; i < lps.size();) {
                size_t j = i;
                while (j + 1 < lps.size() && lps[j + 1].first == lps[i].first && lps[j + 1].second == lps[j].second + 1) ++j;
                std::string prefix = lps[i].first == 0 ? std::string() : std::format("group {}: ", lps[i].first);
                if (!L.reservedList.empty()) L.reservedList += ", ";
                L.reservedList += j == i ? std::format("{}{}", prefix, lps[i].second)
                                         : std::format("{}{}-{}", prefix, lps[i].second, lps[j].second);
                i = j + 1;
            }
        }
    }
    return L;
}

} // namespace ss

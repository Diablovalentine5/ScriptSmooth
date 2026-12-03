#include "Config.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace ss {
namespace {

using IniMap = std::unordered_map<std::string, std::string>; // "section.key" -> value

IniMap parseIni(std::ifstream& in) {
    IniMap      map;
    std::string section;
    std::string raw;
    bool        first = true;
    while (std::getline(in, raw)) {
        if (first) { // strip UTF-8 BOM
            first = false;
            if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
                static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF) {
                raw.erase(0, 3);
            }
        }
        std::string line = trim(raw);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = toLower(trim(std::string_view(line).substr(1, line.size() - 2)));
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key   = toLower(trim(std::string_view(line).substr(0, eq)));
        std::string value = trim(std::string_view(line).substr(eq + 1));
        // allow trailing comments: value ; comment
        if (size_t c = value.find(" ;"); c != std::string::npos) value = trim(std::string_view(value).substr(0, c));
        if (size_t c = value.find(" #"); c != std::string::npos) value = trim(std::string_view(value).substr(0, c));
        map[section + "." + key] = value;
    }
    return map;
}

const std::string* find(const IniMap& m, const char* key) {
    auto it = m.find(key);
    return it == m.end() ? nullptr : &it->second;
}

void readBool(const IniMap& m, const char* key, bool& out) {
    if (auto v = find(m, key)) {
        std::string s = toLower(*v);
        if (s == "1" || s == "true" || s == "yes" || s == "on") out = true;
        else if (s == "0" || s == "false" || s == "no" || s == "off") out = false;
        else log::warn("config: '{}' has invalid boolean '{}', keeping default", key, *v);
    }
}

void readInt(const IniMap& m, const char* key, int& out, int lo, int hi) {
    if (auto v = find(m, key)) {
        try {
            out = std::clamp(std::stoi(*v), lo, hi);
        } catch (...) {
            log::warn("config: '{}' has invalid number '{}', keeping default", key, *v);
        }
    }
}

bool parseThreadPriority(const std::string& s, int& out) {
    std::string v = toLower(s);
    if (v == "below_normal") out = THREAD_PRIORITY_BELOW_NORMAL;
    else if (v == "normal") out = THREAD_PRIORITY_NORMAL;
    else if (v == "above_normal") out = THREAD_PRIORITY_ABOVE_NORMAL;
    else if (v == "highest") out = THREAD_PRIORITY_HIGHEST;
    else return false; // time_critical is deliberately not offered
    return true;
}

bool parseProcessPriority(const std::string& s, DWORD& out) {
    std::string v = toLower(s);
    if (v == "unchanged" || v == "none") out = 0;
    else if (v == "normal") out = NORMAL_PRIORITY_CLASS;
    else if (v == "above_normal") out = ABOVE_NORMAL_PRIORITY_CLASS;
    else if (v == "high") out = HIGH_PRIORITY_CLASS;
    else return false; // realtime is deliberately not offered
    return true;
}

} // namespace

Config Config::load(const std::wstring& path, bool& fileFound) {
    Config        c;
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    fileFound = static_cast<bool>(in);
    if (!fileFound) return c;

    IniMap m = parseIni(in);

    readBool(m, "general.enabled", c.enabled);
    if (auto v = find(m, "general.loglevel")) {
        std::string s = toLower(*v);
        if (s == "debug") c.logLevel = log::Level::Debug;
        else if (s == "info") c.logLevel = log::Level::Info;
        else if (s == "warn") c.logLevel = log::Level::Warn;
        else if (s == "error") c.logLevel = log::Level::Error;
    }
    readInt(m, "general.startupdelaysec", c.startupDelaySec, 0, 600);

    readInt(m, "system.timerresolutionus", c.timerResolutionUs, 0, 15625);
    if (c.timerResolutionUs != 0) c.timerResolutionUs = std::max(c.timerResolutionUs, 500);
    if (auto v = find(m, "system.processpriority")) {
        if (!parseProcessPriority(*v, c.processPriorityClass))
            log::warn("config: unknown processPriority '{}', keeping default", *v);
    }
    readBool(m, "system.disablepowerthrottling", c.disablePowerThrottling);

    // "boostNames" is the v1.0 name of criticalNames.
    if (auto v = find(m, "threads.boostnames"); v && !trim(*v).empty()) c.criticalNames = splitList(*v);
    if (auto v = find(m, "threads.criticalnames")) c.criticalNames = splitList(*v);
    if (auto v = find(m, "threads.workernames")) c.workerNames = splitList(*v);
    readInt(m, "threads.hotthreadcount", c.hotThreadCount, 0, 8);
    int minUsagePct = static_cast<int>(c.hotThreadMinUsage * 100.0);
    readInt(m, "threads.hotthreadminusagepercent", minUsagePct, 1, 100);
    c.hotThreadMinUsage = minUsagePct / 100.0;
    if (auto v = find(m, "threads.hotthreadpriority")) {
        if (!parseThreadPriority(*v, c.hotThreadPriority))
            log::warn("config: unknown hotThreadPriority '{}', keeping default", *v);
    }
    readBool(m, "threads.preferperformancecores", c.preferPerformanceCores);
    readBool(m, "threads.avoidcpu0", c.avoidCpu0);
    readBool(m, "threads.highqos", c.highQoS);
    if (auto v = find(m, "threads.lowernames")) c.lowerNames = splitList(*v);

    readBool(m, "cores.corelayout", c.coreLayout);
    readBool(m, "cores.samecacheforcritical", c.sameCacheForCritical);
    readInt(m, "cores.reservedcores", c.reservedCores, 0, 64);

    readInt(m, "monitor.sampleintervalms", c.sampleIntervalMs, 10, 1000);
    readInt(m, "monitor.scanintervalms", c.scanIntervalMs, 1000, 60000);
    readInt(m, "monitor.hitchthresholdms", c.hitchThresholdMs, 20, 60000);
    readInt(m, "monitor.freezethresholdms", c.freezeThresholdMs, c.hitchThresholdMs, 600000);
    readInt(m, "monitor.reportintervalsec", c.reportIntervalSec, 5, 3600);
    readInt(m, "monitor.dumpthreadsaftersec", c.dumpThreadsAfterSec, 0, 3600);
    readInt(m, "monitor.maxhitchlinesperreport", c.maxHitchLinesPerReport, 0, 1000);

    return c;
}

} // namespace ss

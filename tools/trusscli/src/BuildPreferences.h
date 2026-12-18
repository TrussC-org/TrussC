#pragma once

#include "GeneratedFile.h"
#include <filesystem>
#include <stdexcept>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <nlohmann/json.hpp>
#if defined(__linux__) || defined(__APPLE__)
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace trusscliBuild {
using namespace std;

inline string rememberedNativeBuildType(const nlohmann::json& vendor) {
    const auto saved = vendor.value("buildType", nlohmann::json());
    if (saved.is_string()) {
        const auto value = saved.get<string>();
        if (value == "Debug" || value == "Release" || value == "RelWithDebInfo") return value;
    }
    return "RelWithDebInfo";
}

// Save only the native preference, preserving presets and unrelated vendor data.
inline void storeNativeBuildType(const filesystem::path& projectPath, const string& buildType) {
    if (buildType != "Debug" && buildType != "Release" && buildType != "RelWithDebInfo") {
        throw invalid_argument("Unknown build type: " + buildType);
    }
    const auto path = projectPath / "CMakePresets.json";
    string contents;
    {
        ifstream file(path, ios::binary);
        ostringstream buffer;
        buffer << file.rdbuf();
        contents = buffer.str();
    }
    auto updated = nlohmann::json::parse(contents);
    if (!updated.is_object()) throw runtime_error("CMakePresets.json is not an object");
    if (!updated["vendor"].is_object()) updated["vendor"] = nlohmann::json::object();
    if (!updated["vendor"]["trussc"].is_object()) updated["vendor"]["trussc"] = nlohmann::json::object();
    if (buildType == "RelWithDebInfo") updated["vendor"]["trussc"].erase("buildType");
    else updated["vendor"]["trussc"]["buildType"] = buildType;
    writeGeneratedFile(path, updated.dump(2));
}

// The --parallel argument for cmake --build. -j wins. Without it, jobs are
// limited by RAM (~1.5 GB per compile job) to prevent memory exhaustion on
// small machines (SBCs, 8 GB Macs), capped at CPU count + 2. Use available
// RAM on Linux/Windows, total RAM on macOS; elsewhere use CPU count + 2.
inline int parallelBuildJobs(int jobs = 0, bool quiet = true, ostream& output = cout) {
    if (jobs > 0) {
        if (!quiet) output << "  * Parallel jobs: " << jobs << " (-j)\n";
        return jobs;
    }
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
    // Bound (build memory): allow one compile job per 1.5 GiB of RAM, with at least one job.
    const double bytesPerJob = 1.5 * 1024 * 1024 * 1024;
    double ramBytes = 0;
#ifdef __linux__
    ifstream meminfo("/proc/meminfo");
    string line;
    while (getline(meminfo, line)) {
        long availKB = 0;
        if (sscanf(line.c_str(), "MemAvailable: %ld", &availKB) == 1) {
            ramBytes = availKB * 1024.0;
            break;
        }
    }
#elif defined(__APPLE__)
    int64_t memsize = 0;
    size_t len = sizeof(memsize);
    if (sysctlbyname("hw.memsize", &memsize, &len, nullptr, 0) == 0) {
        ramBytes = (double)memsize;
    }
#else
    MEMORYSTATUSEX memoryStatus{};
    memoryStatus.dwLength = sizeof(memoryStatus);
    if (GlobalMemoryStatusEx(&memoryStatus)) {
        ramBytes = (std::max)(1.0, (double)memoryStatus.ullAvailPhys);
    }
#endif
    if (ramBytes > 0) {
        int ramJobs = (std::max)(1, (int)(ramBytes / bytesPerJob));
#ifdef _WIN32
        long cpus = std::thread::hardware_concurrency();
#else
        long cpus = sysconf(_SC_NPROCESSORS_ONLN);
#endif
        // Bound (build CPU): cap the RAM-based job count at online CPU count plus two.
        if (cpus > 0 && ramJobs >= (int)cpus + 2) {
            ramJobs = (int)cpus + 2;
        } else {
            // RAM is the limiting factor
            if (!quiet) output << "  * Parallel jobs limited to " << ramJobs
                 << " (" << fixed << setprecision(1) << ramBytes / (1024.0 * 1024 * 1024)
                 << " GB RAM, ~1.5 GB per job)\n";
        }
        return ramJobs;
    }
#endif
    // Bound (build fallback): use CPU count plus two jobs when RAM detection is unavailable.
    return (std::max)(1u, std::thread::hardware_concurrency()) + 2;
}

inline string parallelBuildArg(int jobs, ostream& output = cout) {
    return "--parallel=" + to_string(parallelBuildJobs(jobs, false, output));
}

} // namespace trusscliBuild

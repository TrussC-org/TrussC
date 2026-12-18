#include <TrussC.h>
#include <chrono>
#include <cerrno>
#include <cmath>
#if defined(TC_BENCH_PROFILE_API) && TC_PROFILER
#include "tc/utils/internal/tcProfilerInternal.h"
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#if defined(__APPLE__)
#include <dlfcn.h>
#endif

namespace {
using namespace tc;
using Clock = std::chrono::steady_clock;
int frameLimit = 6000;
double durationLimit = 0;
double sampleHz = 1000, windowSeconds = 60;
bool sampling = false, churn = false, quiet = false;
Clock::time_point updateStart, drawStart, runStart;
double updateNs = 0, drawNs = 0;
uint64_t measuredFrames = 0, frames = 0;
double checksum = 0;
std::clock_t cpuStart = 0;

#if defined(_MSC_VER)
__declspec(noinline) static double particleStep(double value) {
#else
__attribute__((noinline)) static double particleStep(double value) {
#endif
    return std::sin(value + 0.01) * 0.99999;
}

struct Particle : Node {
    double value = 0.5;
    void update() override { value = particleStep(value); setPos(static_cast<float>(value), 0); }
    void draw() override { value += 0.00001; }
};
struct Spinner : Particle { void update() override { Particle::update(); value *= 0.999; } };
struct Boundary : Node {
    bool first;
    explicit Boundary(bool begin) : first(begin) {}
    void update() override {
        if (first) updateStart = Clock::now();
        else if (frames > 120) updateNs += std::chrono::duration<double, std::nano>(Clock::now() - updateStart).count();
    }
    void draw() override {
        if (first) drawStart = Clock::now();
        else if (frames > 120) {
            drawNs += std::chrono::duration<double, std::nano>(Clock::now() - drawStart).count();
            ++measuredFrames;
        }
        if (!first && durationLimit <= 0 && frames >= static_cast<uint64_t>(frameLimit + 120)) exitApp();
    }
};
struct tcApp : App {
    std::vector<std::shared_ptr<Particle>> particles;
    std::shared_ptr<Boundary> finish;
    bool reported = false;
    double nextSummary = 60;
#if defined(TC_BENCH_PROFILE_API) && TC_PROFILER
    void summary(const char* label) {
        const auto p = getProfile();
        const auto stats = internal::getProfileStats();
        std::string classes;
        for (const auto& c : p.classes) classes += " [" + c.type + " instances=" + std::to_string(c.instances)
            + " samples=" + std::to_string(c.samples) + "]";
        logNotice("Benchmark") << label << " elapsed=" << std::chrono::duration<double>(Clock::now() - runStart).count()
            << " window=" << p.seconds << " samples=" << p.samples << " dropped=" << p.dropped
            << " truncated=" << p.truncated
            << " suspends=" << stats.suspends
            << " mean_suspend_ns=" << (stats.suspends ? static_cast<double>(stats.totalSuspendNs) / stats.suspends : 0)
            << " max_suspend_ns=" << stats.maxSuspendNs
            << " retained_sample_bytes=" << stats.retainedSampleBytes
            << " symbol_bytes=" << stats.symbolBytes
            << " max_stack_copy_bytes=" << stats.maxStackCopyBytes
            << " bytes_per_sample=" << (stats.retainedSamples ? static_cast<double>(stats.retainedSampleBytes) / stats.retainedSamples : 0)
            << classes;
    }
#endif
    void setup() override {
        setFps(VSYNC);
        addChild(std::make_shared<Boundary>(true));
        for (int i = 0; i < 3000; ++i) {
            std::shared_ptr<Particle> node = i % 2 ? std::make_shared<Particle>() : std::make_shared<Spinner>();
            particles.push_back(node); addChild(node);
        }
        finish = std::make_shared<Boundary>(false); addChild(finish);
#if defined(__APPLE__) && TARGET_OS_OSX
        Dl_info info{};
        const auto address = reinterpret_cast<const void*>(&particleStep);
        const bool resolved = dladdr(address, &info) != 0;
        logNotice("StaticSymbol") << "particleStep lookup=" << resolved
            << " name=" << (info.dli_sname ? info.dli_sname : "[unresolved]")
            << " exact=" << (resolved && info.dli_saddr == address) << " module=" << (info.dli_fname ? info.dli_fname : "");
#endif
        runStart = Clock::now();
        cpuStart = std::clock();
#ifdef TC_BENCH_PROFILE_API
        if (sampling && !startProfiling(sampleHz, windowSeconds)) { logError("Benchmark") << "sampler unavailable"; exitApp(1); }
#endif
    }
    void update() override {
        ++frames;
        const double elapsed = std::chrono::duration<double>(Clock::now() - runStart).count();
        if (churn && frames % 60 == 0) {
            const size_t slot = (frames / 60) % particles.size();
            particles[slot]->destroy();
            auto replacement = std::make_shared<Spinner>(); particles[slot] = replacement;
            removeChild(finish); addChild(replacement); addChild(finish);
        }
#if defined(TC_BENCH_PROFILE_API) && TC_PROFILER
        if (sampling && !quiet && elapsed >= nextSummary) {
            summary("periodic");
            nextSummary = elapsed + 60;
        }
        if (sampling && !quiet && !reported && elapsed >= 10) {
            reported = true;
            const auto profile = getProfile();
            logNotice("Benchmark") << "samples=" << profile.samples << " dropped=" << profile.dropped << " truncated=" << profile.truncated << " unattributed=" << profile.unattributed;
            for (const auto& fn : profile.functions) logNotice("Function") << fn.name << " self=" << fn.self << " total=" << fn.total;
            for (const auto& cls : profile.classes) {
                std::ostringstream phases;
                constexpr std::array phaseNames{"Setup", "Prelude", "Event", "Update", "Draw", "Submit", "Present", "Idle", "Cleanup"};
                static_assert(phaseNames.size() == static_cast<size_t>(ProfilePhase::Count));
                for (size_t phase = 0; phase < static_cast<size_t>(ProfilePhase::Count); ++phase)
                    phases << " " << phaseNames[phase] << "=" << cls.byPhase[phase];
                logNotice("Class") << cls.type << " instances=" << cls.instances << " samples=" << cls.samples << phases.str();
            }
            for (const auto& node : profile.nodes) logNotice("Node") << node.id << " " << node.type << " samples=" << node.samples;
#if __has_include("tc/utils/tcObservedClasses.h")
            for (const auto& cls : getObservedClasses(*this)) {
                std::string bases;
                for (const auto& base : cls.bases) bases += (bases.empty() ? "" : ", ") + base;
                logNotice("ObservedClass") << cls.type << " live=" << cls.instances
                    << " bases=" << (cls.inheritanceAvailable ? (bases.empty() ? "(none)" : bases) : "unavailable");
            }
#endif
        }
#endif
        if (durationLimit > 0 && elapsed >= durationLimit) exitApp();
    }
    void cleanup() override {
        for (const auto& particle : particles) checksum += particle->value;
        // Keep final diagnostic aggregation out of the process overhead metrics.
        const double processCpu = static_cast<double>(std::clock() - cpuStart) / CLOCKS_PER_SEC;
        const double elapsed = std::chrono::duration<double>(Clock::now() - runStart).count();
#if defined(TC_BENCH_PROFILE_API) && TC_PROFILER
        if (sampling) summary("final");
        stopProfiling();
#endif
        std::printf("{\"frames\":%llu,\"update_ns\":%.3f,\"draw_ns\":%.3f,\"ns_per_frame\":%.3f,\"checksum\":%.6f,\"process_cpu_seconds\":%.6f,\"wall_seconds\":%.6f}\n",
            static_cast<unsigned long long>(measuredFrames), updateNs, drawNs,
            measuredFrames ? (updateNs + drawNs) / measuredFrames : 0, checksum, processCpu, elapsed);
    }
};
} // namespace
int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frameLimit = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--duration") && i + 1 < argc) durationLimit = std::atof(argv[++i]);
        else if ((!std::strcmp(argv[i], "--hz") || !std::strcmp(argv[i], "--window")) && i + 1 < argc) {
            const bool hz = !std::strcmp(argv[i], "--hz");
            const char* value = argv[++i];
            char* end = nullptr;
            errno = 0;
            const double number = std::strtod(value, &end);
            if (end == value || *end || errno == ERANGE || !std::isfinite(number) || number <= 0) return 2;
            (hz ? sampleHz : windowSeconds) = number;
        }
        else if (!std::strcmp(argv[i], "--sample")) sampling = true;
        else if (!std::strcmp(argv[i], "--churn")) churn = true;
        else if (!std::strcmp(argv[i], "--quiet")) quiet = true;
        else return 2;
    }
    WindowSettings settings; settings.setSize(320, 240);
    return runApp<tcApp>(settings);
}

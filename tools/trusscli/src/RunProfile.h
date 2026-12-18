#pragma once
#include <nlohmann/json.hpp>
#include "IncludeGraph.h"
#include <tc/utils/internal/tcProfileClassify.h>
#include <array>
#include <optional>
#include <memory>
#include <map>
#include <string>
#include <vector>

namespace projectOps {
// byPhase slots in core's order (schema 1, 9 entries).
enum ProfilePhaseSlot : size_t {
    phaseSetup, phasePrelude, phaseEvent, phaseUpdate, phaseDraw, phaseSubmit, phasePresent, phaseIdle, phaseCleanup, phaseSlotCount
};
struct ProfileRow {
    std::string id, type, name, module, address;
    std::optional<double> self, total, instances;
    std::optional<bool> alive;
    bool stub = false;
    double idle = 0;
    std::vector<std::string> collapsed;
    std::array<std::optional<double>, phaseSlotCount> byPhase{};
    std::vector<ProfileRow> children;
};
struct ProfileThread {
    std::string id, name, entry;
    double samples = 0;
    bool main = false;
    std::optional<double> cpuSeconds;  // OS-measured CPU time in the window (a lower bound once exited)
    std::optional<bool> alive;         // false: exited
};
std::string profileThreadLabel(const ProfileThread& thread);
// The user's callable inside a std::thread start trampoline (inlined there in optimized builds), or nullopt.
std::optional<std::string> threadCallable(const std::string& demangled);
std::string threadCallableLabel(const std::string& callable);
struct LifecycleStack {
    std::vector<ProfileRow> frames; // Leaf first.
    std::array<double, lifecycleCount> byPhase{};
};
struct LifecycleClassGroup {
    std::vector<std::string> classes;
    std::vector<ProfileRow> unresolved; // Sparse module offsets for background symbolization.
    std::vector<std::pair<std::string, std::string>> templates; // owner, original callable
    std::array<double, lifecycleCount> byPhase{};
};
struct LifecycleIndex;
struct ProfileView {
    // Immutable, prepared by the monitor worker after symbolization.
    std::shared_ptr<const LifecycleIndex> lifecycleIndex;
    std::vector<LifecycleStack> lifecycleStacks;
    bool hasLifecycleStacks = false;
    bool hasLifecycleClasses = false;
    std::vector<LifecycleClassGroup> lifecycleClasses;
    std::optional<bool> supported, running, truncated;
    std::optional<double> schemaVersion, seconds, sampleHz, samples, dropped, unattributed;
    std::string status;
    std::vector<ProfileRow> functions, nodes, classes;
    std::vector<ProfileThread> threads;
    std::vector<ProfileRow> callTree;
    bool hasCallTree = false;
};
struct LifecycleWeight {
    double samples = 0, share = 0;
    bool available = false;
};
// Stack evidence credits each matching app class (or file union) once per sample.
// Older apps fall back to their scope-attributed class counters.
std::array<LifecycleWeight, lifecycleCount> lifecycleWeights(const ProfileView& profile,
    const std::vector<std::string>& types);
// Rebuild whenever the snapshot's stack names change. Optional count aids regression checks.
void prepareLifecycleWeights(ProfileView& profile, size_t* resolvedFunctions = nullptr);
class LifecycleWeightCache {
public:
    const std::array<LifecycleWeight, lifecycleCount>& get(const ProfileView& profile,
        int64_t pid, unsigned revision, const std::vector<std::string>& types);
private:
    int64_t pid_ = 0;
    unsigned revision_ = 0;
    std::shared_ptr<const LifecycleIndex> index_;
    std::map<std::vector<std::string>, std::array<LifecycleWeight, lifecycleCount>> weights_;
};
using ProfileSource = trussc::internal::ProfileCodeSource;
bool isIdleFunction(const std::string& name);
// Samples in the waiting phases (Present: display/vsync, Idle: the OS loop between frames).
double waitingPhaseSamples(const ProfileRow& row);
double phaseIdleSamples(const ProfileView& profile);  // samples in the Idle phase of any class
double idleSamples(const ProfileView& profile);       // Idle phase + idle leaves among unattributed samples
bool executableModule(const std::string& module, const std::string& executable);  // the app executable itself
bool appModule(const std::string& module, const std::string& executable);  // the executable or a hot-reload guest
ProfileSource profileSource(const ProfileRow& row, const std::string& executable);
std::string classQualifier(const std::string& name);
std::vector<ProfileRow> foldStubs(std::vector<ProfileRow> functions);
// The pane knows the executable, so dotted names and framework binaries need no inference.
std::vector<ProfileRow> foldStubs(std::vector<ProfileRow> functions, const std::string& executable);
std::vector<ProfileRow> prepareCallTree(std::vector<ProfileRow> tree);
std::vector<ProfileRow> ownCodeTree(const std::vector<ProfileRow>& tree, const std::string& executable);
std::vector<ProfileRow> collapseCallChains(std::vector<ProfileRow> roots, const std::string& executable);
std::string shortFunctionName(const std::string& demangled) noexcept;
std::string withoutCloneSuffix(std::string name);  // drops " (.cold.1)" / " [clone .cold]"
ProfileView parseProfile(const nlohmann::json& json, int topN = 200);
std::vector<ProfileRow> parseNodeTree(const nlohmann::json& json);
std::vector<ProfileRow> joinProfileTree(const std::vector<ProfileRow>& tree, const ProfileView& profile);
std::optional<double> profileMilliseconds(double samples, std::optional<double> sampleHz,
                                          std::optional<double> seconds, std::optional<double> fps);
std::optional<double> profilePercent(double samples, std::optional<double> totalSamples);
}

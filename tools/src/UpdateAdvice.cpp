#include "ProjectOps.h"
#include "ProjectGenerator.h"
#include "GeneratedFile.h"
#include "TrussCVersion.h"
#include "TrussC.h"
#include <algorithm>
#include <cctype>
#include <sstream>

using namespace std;
namespace fs = std::filesystem;
namespace projectOps {
namespace {
constexpr size_t maxAdviceFile = 1024 * 1024;
constexpr size_t shortShaLength = 7;
constexpr const char* recordName = ".trussc_last_build.json";

fs::path buildFolder(const AdviceInput& in) {
    return in.buildDir.is_absolute() ? in.buildDir : in.projectPath / in.buildDir;
}

string readEvidence(const fs::path& path) {
    try { return trusscVersion::readBounded(path, maxAdviceFile); }
    catch (const exception&) { return {}; }
}

string frameworkVersion(const fs::path& root) {
    if (root.empty()) return {};
    try {
        auto version = trusscVersion::commitAt(root);
        return version == "unknown" ? string() : version;
    } catch (const exception&) { return {}; }
}

string displayVersion(const string& version) {
    const bool sha = version.size() >= shortShaLength &&
        all_of(version.begin(), version.end(), [](unsigned char c) { return isxdigit(c); });
    return sha ? version.substr(0, shortShaLength) : version;
}

string normalizedText(const string& text) {
    istringstream lines(text);
    string line, result;
    while (getline(lines, line)) {
        const auto end = line.find_last_not_of(" \t\r");
        result += end == string::npos ? "\n" : line.substr(0, end + 1) + "\n";
    }
    while (!result.empty() && result.back() == '\n') result.pop_back();
    return result;
}

string normalizedPath(fs::path path) {
    error_code ec;
    auto canonical = fs::weakly_canonical(path, ec);
    string result = (ec ? path.lexically_normal() : canonical).generic_string();
#ifdef _WIN32
    transform(result.begin(), result.end(), result.begin(), [](unsigned char c) { return tolower(c); });
#endif
    return result;
}

bool ownSource(const AdviceInput& in) {
    if (in.failure.firstErrorFile.empty()) return false;
    string name = in.failure.firstErrorFile;
    replace(name.begin(), name.end(), '\\', '/');
    fs::path path(name);
    if (path.is_relative()) {
        // CMake compiler paths are normally absolute or relative to the build folder.
        path = (name.rfind("../", 0) == 0 ? buildFolder(in) : in.projectPath) / path;
    }
    const auto source = normalizedPath(in.projectPath / "src") + "/";
    return normalizedPath(path).rfind(source, 0) == 0;
}

bool addonHeader(const AdviceInput& in, string name) {
    replace(name.begin(), name.end(), '\\', '/');
    const auto slash = name.find_last_of('/');
    const auto base = slash == string::npos ? name : name.substr(slash + 1);
    if (name.rfind("tcx", 0) == 0 || base.rfind("tcx", 0) == 0 ||
        name.rfind("addons/", 0) == 0 || name.find("/addons/") != string::npos) return true;
    istringstream addons(readEvidence(in.projectPath / "addons.make"));
    string line;
    while (getline(addons, line)) {
        const auto start = line.find_first_not_of(" \t");
        if (start == string::npos || line[start] == '#') continue;
        line = line.substr(start, line.find_first_of(" \t#\r", start) - start);
        try {
            const auto spec = addonVersions::parse(line);
            if (name.rfind(spec.name + "/", 0) == 0) return true;
        } catch (const exception&) { /* Malformed selections are not evidence. */ }
    }
    return false;
}
}

UpdateAdvice adviseUpdate(const AdviceInput& in) {
    if (in.projectPath.empty()) return {};
    using Stage = BuildOutputFilter::FailureStage;
    const auto stage = in.failure.stage;
    error_code addonError, cacheError;
    const auto addonTime = fs::last_write_time(in.projectPath / "addons.make", addonError);
    const auto cacheTime = fs::last_write_time(buildFolder(in) / "CMakeCache.txt", cacheError);
    if (!addonError && !cacheError && addonTime > cacheTime &&
        (stage == Stage::Configure || stage == Stage::Link || addonHeader(in, in.failure.missingHeader)))
        return {UpdateAdvice::Reason::AddonsChanged, "addons.make changed after the last configure."};

    const auto record = tc::Json::parse(readEvidence(buildFolder(in) / recordName), nullptr, false);
    if (record.is_object() && record.contains("framework") && record["framework"].is_string() &&
        (stage == Stage::Configure || stage == Stage::Link || !ownSource(in))) {
        const auto previous = record["framework"].get<string>();
        const auto current = frameworkVersion(in.frameworkRoot);
        if (!previous.empty() && previous != "unknown" && !current.empty() && previous != current)
            return {UpdateAdvice::Reason::FrameworkChanged,
                "TrussC changed since the last successful build (" + displayVersion(previous) +
                " → " + displayVersion(current) + ")."};
    }

    for (const auto* file : {"CMakePresets.json", "CMakeLists.txt"}) {
        error_code ec;
        if (!fs::exists(in.projectPath / file, ec) && !ec)
            return {UpdateAdvice::Reason::GeneratedFilesStale, string(file) + " is missing."};
    }
    // A stale CMakeLists.txt is not evidence for an error in the app's own code.
    if (stage == Stage::Compile && ownSource(in) && in.failure.missingHeader.empty()) return {};
    error_code ec;
    const auto project = fs::weakly_canonical(in.projectPath, ec);
    const auto actual = trusscVersion::readBounded(in.projectPath / "CMakeLists.txt", maxAdviceFile);
    if (!ec && normalizedText(actual) !=
        normalizedText(ProjectGenerator::renderCMakeLists(project.filename().string())))
        return {UpdateAdvice::Reason::GeneratedFilesStale, "CMakeLists.txt was generated by an older trusscli."};
    return {};
}

void recordSuccessfulBuild(const AdviceInput& in) {
    const auto version = frameworkVersion(in.frameworkRoot);
    if (version.empty()) return;
    writeGeneratedFile(buildFolder(in) / recordName,
        tc::Json({{"framework", version}, {"frameworkRoot", in.frameworkRoot.string()}}).dump(2));
}
} // namespace projectOps

#pragma once

// Tools implementation only; no new framework API. Keep the acquisition worker
// embedded so installed trusscli binaries need no checkout or helper script.
#include "OperationLog.h"
#include "EmscriptenDownload.h"
#include "ProcessCapture.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <random>
#include <cstdlib>
#include <cstdint>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace emscriptenSdk {
namespace fs = std::filesystem;
using Json = nlohmann::json;
inline constexpr const char* pinText =
#include "EmscriptenPin.inc"
;
inline constexpr const char* installer =
#include "EmscriptenInstaller.inc"
;
inline const Json& pin() {
    static const Json data = Json::parse(pinText);
    return data;
}
inline std::string version() { return pin().at("version").get<std::string>(); }
inline bool validVersion(const std::string& value) {
    int dots = 0;
    bool digit = false;
    for (const char c : value) {
        if (c == '.' && digit) { ++dots; digit = false; }
        else if (c >= '0' && c <= '9') digit = true;
        else return false;
    }
    return digit && dots == 2;
}
inline fs::path cacheRoot() {
    fs::path root;
    if (const char* value = std::getenv("TRUSSC_CACHE_DIR")) {
        if (!*value) throw std::runtime_error("TRUSSC_CACHE_DIR is empty; unset it or select a cache directory");
        root = fs::absolute(value);
    } else {
#ifdef _WIN32
        const char* homePath = std::getenv("USERPROFILE");
#else
        const char* homePath = std::getenv("HOME");
#endif
        if (!homePath || !*homePath) throw std::runtime_error("cannot find home directory; set TRUSSC_CACHE_DIR");
        root = fs::absolute(fs::path(homePath) / ".trussc");
    }
    // Resolve existing ancestors (including a relocated ~/.trussc) once.
    // Nonexistent suffixes stay lexical until the worker creates them.
    root = fs::weakly_canonical(root);
    if (root == root.root_path()) throw std::runtime_error("TRUSSC_CACHE_DIR must not be a filesystem root; select a cache directory");
    return root;
}
inline fs::path cachePath(const std::string& selected) {
    if (!validVersion(selected)) throw std::runtime_error("invalid pinned Emscripten version");
    return cacheRoot() / "emsdk" / selected;
}
inline std::string host() {
#if defined(_WIN32)
    const std::string os = "windows-";
#elif defined(__APPLE__)
    const std::string os = "macos-";
#elif defined(__linux__)
    const std::string os = "linux-";
#else
    const std::string os = "unsupported-";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    return os + "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return os + "x86_64";
#else
    return os + "unsupported";
#endif
}
inline fs::path toolchain(const fs::path& sdk) {
    return sdk / "upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake";
}
inline bool realDirectories(const fs::path& path) {
    for (auto p = fs::absolute(path); !p.empty(); p = p.parent_path()) {
        const auto status = fs::symlink_status(p);
        if (fs::is_symlink(status) || (fs::exists(status) && !fs::is_directory(status))) return false;
        if (p == p.parent_path()) break;
    }
    return true;
}
inline bool complete(const fs::path& sdk, const std::string& selected) {
    try {
        if (!realDirectories(sdk)) return false;
        const auto marker = sdk / ".installed.json";
        if (!fs::is_regular_file(fs::symlink_status(marker)) || fs::file_size(marker) > 4096) return false;
        std::ifstream input(marker);
        const auto data = Json::parse(input, nullptr, false);
#ifdef _WIN32
        const char* compiler = "upstream/emscripten/emcc.exe";
        const char* node = "node/bin/node.exe";
#else
        const char* compiler = "upstream/emscripten/emcc";
        const char* node = "node/bin/node";
#endif
        return data == Json{{"version", selected}, {"host", host()}} &&
            fs::is_regular_file(toolchain(sdk)) && fs::is_regular_file(sdk / compiler) &&
            fs::is_regular_file(sdk / "upstream/emscripten" / (host().compare(0, 8, "windows-") == 0 ? "em++.exe" : "em++")) &&
            fs::is_regular_file(sdk / "upstream/emscripten" / (host().compare(0, 8, "windows-") == 0 ? "emcmake.exe" : "emcmake")) &&
            fs::is_regular_file(sdk / ".emscripten") &&
            (host().compare(0, 6, "linux-") == 0 || fs::is_regular_file(sdk / "python" /
                (host().compare(0, 8, "windows-") == 0 ? "python.exe" : "bin/python3"))) && fs::is_regular_file(sdk / node) &&
            fs::is_regular_file(sdk / "upstream/bin" / (host().compare(0, 8, "windows-") == 0 ? "clang.exe" : "clang")) &&
            fs::is_regular_file(sdk / "upstream/bin" / (host().compare(0, 8, "windows-") == 0 ? "wasm-opt.exe" : "wasm-opt"));
    } catch (const std::exception&) { return false; }
}
inline std::string cachedToolchain() {
    const auto sdk = cachePath(version());
    return complete(sdk, version()) ? toolchain(sdk).string() : "";
}
inline std::string environmentToolchain() {
    // 1. Check EMSDK environment variable (Official installer)
    const char* envEmsdk = std::getenv("EMSDK");
    if (envEmsdk) {
        fs::path path = fs::path(envEmsdk) / "upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake";
        if (fs::exists(path)) return path.string();
    }

    // 2. Check emcc in PATH (Homebrew, package managers)
    const std::string emccPath = projectOps::findExecutable("emcc");
    if (!emccPath.empty()) {

        fs::path p = emccPath;
        if (fs::exists(p)) {
            // Resolve symlink
            if (fs::is_symlink(p)) {
                p = fs::read_symlink(p);
                // If relative symlink, resolve against parent
                if (p.is_relative()) {
                    p = fs::path(emccPath).parent_path() / p;
                }
            }
            p = fs::canonical(p); // Absolute path to real emcc executable

            // Expected structure (Homebrew): .../bin/emcc
            // Toolchain: .../libexec/cmake/Modules/Platform/Emscripten.cmake

            // Search patterns relative to emcc's directory or parent
            fs::path binDir = p.parent_path();
            fs::path installDir = binDir.parent_path(); // e.g. /opt/.../emscripten/4.0.22

            std::vector<fs::path> candidates = {
                installDir / "libexec/cmake/Modules/Platform/Emscripten.cmake", // Homebrew
                installDir / "cmake/Modules/Platform/Emscripten.cmake",         // Linux standard?
                binDir / "cmake/Modules/Platform/Emscripten.cmake",
                installDir / "upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake" // EMSDK style if in PATH
            };

            for (const auto& candidate : candidates) {
                if (fs::exists(candidate)) {
                    return candidate.string();
                }
            }
        }
    }

    // 3. An explicit cache root selects only its exact pinned, completed SDK.
    // The default home cache is a fallback, not an environment selection.
    return std::getenv("TRUSSC_CACHE_DIR") ? cachedToolchain() : "";
}
inline std::string detectToolchain() {
    const auto selected = environmentToolchain();
    return selected.empty() ? cachedToolchain() : selected;
}

inline std::string runtimePython(const fs::path& sdk) {
#if defined(__linux__)
    (void)sdk;
    const auto result = projectOps::findExecutable("python3");
    if (result.empty()) throw std::runtime_error("Emscripten requires python3 on Linux; install Python 3 before downloading the SDK");
    return result;
#elif defined(_WIN32)
    return (sdk / "python" / "python.exe").generic_string();
#else
    return (sdk / "python" / "bin" / "python3").generic_string();
#endif
}
inline void worker(const std::string& command, const std::string& value,
                   const projectOps::DiagnosticCallback& log, projectOps::CancelHandle* cancel = nullptr,
                   const fs::path& resolvedRoot = {}) try {
    projectOps::ProcessOptions options;
    options.cancel = cancel;
    options.hideConsole = true;
#ifdef _WIN32
    options.noConsole = true;
#endif
    const auto cmake = projectOps::findExecutable("cmake");
    if (cmake.empty()) throw std::runtime_error("Emscripten cache operations require CMake 3.20 or later on PATH");
    // Keep all installer writes in the cache. Private parents and an atomic
    // mode-0700 mkdir keep the verified bytes inaccessible to other users even
    // with umask 000. Windows uses the user's inherited cache ACL.
    const auto selected = command == "install" ? Json::parse(value).at("version").get<std::string>() : value;
    if (!validVersion(selected)) throw std::runtime_error("invalid pinned Emscripten version");
    const auto root = resolvedRoot.empty() ? cacheRoot() : resolvedRoot;
    const auto sdkRoot = root / "emsdk";
    const auto helpers = root / ".emsdk-locks";
    if (!realDirectories(sdkRoot) || !realDirectories(helpers)) throw std::runtime_error("SDK cache internals must be real directories");
    for (const auto& directory : {root, sdkRoot, helpers}) {
        if (!realDirectories(directory)) throw std::runtime_error("SDK cache internals must be real directories");
        fs::create_directories(directory);
#ifndef _WIN32
        fs::permissions(directory, directory == root
            ? fs::perms::group_write | fs::perms::others_write
            : fs::perms::group_all | fs::perms::others_all, fs::perm_options::remove);
#endif
    }
    // A private per-invocation script avoids changing a helper used by another process.
    fs::path scriptDir;
    std::random_device random;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const auto candidate = helpers / ("worker-" + std::to_string(random()) + "-" + std::to_string(random()));
#ifdef _WIN32
        const bool created = fs::create_directory(candidate);
#else
        const bool created = ::mkdir(candidate.c_str(), 0700) == 0;
        if (!created && errno != EEXIST) throw std::runtime_error("cannot create SDK staging directory; check cache permissions/free space, retry or set EMSDK");
#endif
        if (created) { scriptDir = candidate; break; }
    }
    if (scriptDir.empty()) throw std::runtime_error("cannot create Emscripten installer script directory; check cache permissions/free space and retry, or set EMSDK");
    struct Cleanup {
        fs::path path, parent;
        ~Cleanup() {
            try {
                if (realDirectories(path) && fs::weakly_canonical(path).parent_path() ==
                    parent) {
                    std::error_code error;
                    fs::remove_all(path, error);
                }
            } catch (const std::exception&) { /* Cleanup must not mask the operation's error. */ }
        }
    } cleanup{scriptDir, helpers};
    const auto script = scriptDir / "install.cmake";
    {
        std::ofstream output(script, std::ios::binary);
        output << installer;
        output.close();
        if (!output) throw std::runtime_error("cannot write Emscripten installer script; check cache permissions/free space and retry, or set EMSDK");
    }
    const auto child = projectOps::runProcess({cmake, "-Dcommand=" + command,
        "-Dcache=" + root.string(), "-Dversion=" + selected,
        "-Dmanifest=" + (command == "install" ? value : pin().dump()), "-Dhost=" + host(), "-P", script.string()}, [&](const char* data, size_t size) {
            if (log) log(std::string(data, size), projectOps::MessageKind::Output);
        }, options);
    // CMake filesystem errors can bypass fail(). Reap scratch under the same
    // version lock, including after cancellation, without touching verified archives.
    if (command == "install" && (child.stopped || child.exitCode != 0 || (cancel && cancel->stopRequested()))) {
        projectOps::ProcessOptions cleanupOptions;
        cleanupOptions.hideConsole = true;
        projectOps::runProcess({cmake, "-Dcommand=clean", "-Dcache=" + root.string(),
            "-Dversion=" + selected, "-P", script.string()}, {}, cleanupOptions);
    }
    if (child.stopped || (cancel && cancel->stopRequested())) throw std::runtime_error("Emscripten installation stopped; retry to install");
    if (child.exitCode != 0) throw std::runtime_error("Emscripten cache operation failed; see the preceding error. Check cache permissions/free space and retry, or set EMSDK to an existing SDK");
} catch (const fs::filesystem_error& error) {
    throw std::runtime_error(std::string(error.what()) + "; check cache permissions/free space and retry, or set EMSDK to an existing SDK");
}
inline void remove(const std::string& selected) {
    if (!validVersion(selected)) throw std::runtime_error("invalid pinned Emscripten version");
    worker("remove", selected, [](const std::string& text, projectOps::MessageKind kind) {
        projectOps::diagnostic(text, kind);
    });
}
inline void acquire(const std::function<bool(const std::vector<std::string>&)>& confirm,
                    const projectOps::DiagnosticCallback& log, projectOps::CancelHandle* cancel,
                    bool dryRun, const ConfirmDownload& confirmDownload = {}) {
    const auto sdk = cachePath(version());
    if (complete(sdk, version())) return;
    // Preview needs neither an SDK nor its runtime prerequisites, consent or writes.
    if (dryRun) {
        if (log) log("[dry-run] would install Emscripten " + version() + " at " + sdk.string() + "\n",
                     projectOps::MessageKind::Output);
        return;
    }
    if (fs::exists(sdk) || fs::is_symlink(fs::symlink_status(sdk)))
        throw std::runtime_error("Incomplete Emscripten cache at " + sdk.string() + "; delete the folder and retry");
    if (!pin().at("platforms").contains(host()))
        throw std::runtime_error("automatic Emscripten installation is unsupported on " + host() + "; set EMSDK to an existing installation");
#if defined(__linux__)
    (void)runtimePython(sdk); // Runtime prerequisite, checked before asking for download consent.
#endif
    uint64_t bytes = 0;
    for (const auto& artifact : pin().at("platforms").at(host()))
        bytes += artifact.at("size_bytes").get<uint64_t>();
    const DownloadInfo info{version(), bytes, "2 GB", sdk.string(),
        static_cast<int>(pin().at("platforms").at(host()).size())};
    // Decimal MB, rounded to two places from the measured compressed bytes.
    const auto hundredths = (bytes + 5000) / 10000;
    const auto fraction = hundredths % 100;
    const auto size = std::to_string(hundredths / 100) + "." +
        (fraction < 10 ? "0" : "") + std::to_string(fraction) + " MB";
    if (cancel && cancel->stopRequested()) throw std::runtime_error("Emscripten installation stopped");
    const bool approved = confirmDownload ? confirmDownload(info) : confirm && confirm({"Emscripten " + info.version + " (download " + size +
            "; about " + info.disk + " installed) -> " + info.location});
    if (cancel && cancel->stopRequested()) throw std::runtime_error("Emscripten installation stopped");
    if (!approved)
        throw std::runtime_error("Emscripten not found; download was not approved. Re-run with --yes or approve installation in a terminal; alternatively set EMSDK to an existing installation");
    if (log) log("The first WebGPU build also fetches the emdawnwebgpu port.\n", projectOps::MessageKind::Output);
    worker("install", pin().dump(), log, cancel, sdk.parent_path().parent_path());
    if (!complete(sdk, version())) throw std::runtime_error("Emscripten cache is incomplete; delete the folder and retry");
}
inline bool managedToolchain(const std::string& detected) {
    try {
        const auto relative = fs::weakly_canonical(detected).lexically_relative(cacheRoot());
        return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
    } catch (const std::exception&) { return false; }
}
inline std::map<std::string, std::string> environment(const std::string& detected) {
    // The toolchain identifies the SDK that will actually compile, including
    // saved installations outside the current cache root.
    const auto emscripten = fs::path(detected).parent_path().parent_path().parent_path().parent_path();
    const auto sdk = emscripten.parent_path().parent_path();
    std::map<std::string, std::string> result;
    auto existing = [&](const char* key, const fs::path& path) {
        std::error_code ec;
        if (fs::is_regular_file(path, ec)) result[key] = path.generic_string();
    };
    // External SDK users may deliberately select a separate config/runtime.
    // Managed SDKs must ignore stale values left by another shell activation.
    if (!managedToolchain(detected)) {
        for (const char* key : {"EM_CONFIG", "EMSDK_PYTHON"}) {
            std::error_code ec;
            if (const char* value = std::getenv(key); value && fs::is_regular_file(value, ec))
                result[key] = value;
        }
    }
    if (!result.count("EM_CONFIG")) existing("EM_CONFIG", sdk / ".emscripten");
    if (!result.count("EMSDK_PYTHON")) existing("EMSDK_PYTHON", sdk / "python" / "python.exe");
    if (!result.count("EMSDK_PYTHON")) existing("EMSDK_PYTHON", sdk / "python" / "bin" / "python3");
    if (!result.count("EMSDK_PYTHON") && complete(sdk, version())) result["EMSDK_PYTHON"] = runtimePython(sdk);
    existing("EM_NODE_JS", sdk / "node" / "bin" / "node");
    existing("EM_NODE_JS", sdk / "node" / "bin" / "node.exe");
    existing("EM_NODE_JS", sdk / "node" / "node.exe");
#ifdef _WIN32
    // Let the SDK config own the exact root spelling: managed configs use
    // os.path.join, while official emsdk configs use forward slashes. LLVM_ROOT
    // is compared verbatim in sanity.txt; equivalent paths can clear the cache.
    if (!result.count("EM_CONFIG") || fs::path(result.at("EM_CONFIG")) != sdk / ".emscripten") {
#endif
    if (fs::is_directory(sdk / "upstream/bin")) result["EM_LLVM_ROOT"] = (sdk / "upstream/bin").generic_string();
    if (fs::is_directory(sdk / "upstream")) result["EM_BINARYEN_ROOT"] = (sdk / "upstream").generic_string();
#ifdef _WIN32
    }
#endif
#ifdef __APPLE__
    existing("SSL_CERT_FILE", sdk / "python/lib/python3.13/site-packages/certifi/cacert.pem");
#endif
    return result;
}
// Managed SDKs replace stale FindPython3 caches at every configure boundary.
// For external SDKs, tc_web_data fills from EMSDK_PYTHON only when CMake has no
// existing interpreter, preserving explicit cache/preset/command-line choices.
inline void configurePython(std::vector<std::string>& argv,
                            const std::map<std::string, std::string>& env,
                            const std::string& detected) {
    const auto python = env.find("EMSDK_PYTHON");
    if (managedToolchain(detected) && python != env.end())
        argv.push_back("-DPython3_EXECUTABLE=" + python->second);
}
} // namespace emscriptenSdk

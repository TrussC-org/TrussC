#pragma once
#include "tc/utils/tcAnnotations.h"

#include <string>
#include <stdexcept>
#include <sstream>
#include <iomanip>
#include <vector>
#include <bitset>
#include <cstdint>
#include <type_traits>
#include <unordered_map>
#include <cmath>
#include <chrono>
#include <memory>
#include <filesystem>
#include <atomic>
#include <mutex>
#include "tc/utils/tcReflect.h"
#include "tc/utils/tcFileIO.h"   // fs alias + path boundary helpers
#include "../sound/tcSound.h"

// Forward declaration for tcPlatform.h (avoid circular include)
namespace trussc {
    fs::path getExecutableDir();
}

namespace trussc {

// ---------------------------------------------------------------------------
// Data Path (similar to oF's ofToDataPath)
// ---------------------------------------------------------------------------

namespace internal {
    // The data path root, one per process. Defined in tcGlobal.cpp, not
    // inline here: app code sets it (setDataPathRoot) and host code resolves
    // paths with it (e.g. tc_start_recording), so both must reach one copy,
    // also from a Windows hot reload guest DLL.
    //
    // Its compile-time default is "data", or "../../../data" on Apple. On Apple
    // the true root differs by bundle layout and is chosen at runtime (see
    // resolveDataPathRootOnce): macOS releases use Contents/Resources/data,
    // development uses bin/data/ reached via ../../../ from Contents/MacOS/,
    // while iOS uses a FLAT bundle with data/
    // right next to the executable. Existence, not a preprocessor macro, is the
    // source of truth (TARGET_OS_* proved unreliable in the iOS build, and the
    // runtime probe also runs too early in _setup_cb to see a valid executable
    // path — so it happens right before the App's setup(), or on the first
    // getDataPath() call if that comes earlier, from any thread).
    struct DataPathState {
        fs::path root;
        bool userSet = false;            // user called setDataPathRoot()
        std::atomic<bool> probed{false}; // root final (Apple probe done or skipped)
        std::mutex probeMutex;           // guards the probe and setDataPathRoot()
    };
    DataPathState& dataPathState();
}

// Set the data path root
// If relative, resolved relative to executable directory
// If absolute, used as-is (fs::path::is_absolute — handles "C:/..." on Windows too)
// Call it before starting threads that load files (e.g. in setup()): loaders
// read the root without a lock.
inline void setDataPathRoot(const fs::path& path) {
    auto& state = internal::dataPathState();
    std::lock_guard<std::mutex> lock(state.probeMutex);
    state.root = path;
    state.userSet = true;  // explicit choice wins over the probe
}

namespace internal {
// Pick the Apple bundle layout for exe: the flat data/ next to the
// executable (iOS, distributed), then the release bundle's Resources/data,
// then the development bin/data. One folder is chosen, never a fallback per
// file. Skipped if the user set the root explicitly. Kept platform-independent
// so tests can run it on temporary bundle layouts; resolveDataPathRootOnce()
// calls it under probeMutex.
inline void resolveAppleDataPathRootOnce(DataPathState& state, const fs::path& exe) {
    if (state.probed.load(std::memory_order_acquire) || state.userSet) return;
    // Don't latch until the executable path is actually available — early on
    // iOS it can be empty/"/", which would resolve the checks against the CWD.
    // The next call retries.
    if (exe.empty() || exe == fs::path("/")) return;
    std::error_code ec;
    // Release data is covered by the bundle signature; normal macOS builds
    // only have bin/data.
    if (fs::is_directory(exe / "data", ec)) {
        state.root = "data";            // iOS flat bundle / distributed
    } else if (fs::is_directory(exe / "../Resources/data", ec)) {
        state.root = "../Resources/data"; // macOS release bundle
    } else if (fs::is_directory(exe / "../../../data", ec)) {
        state.root = "../../../data";   // macOS dev / bin layout
    }
    // else: keep the compile-time default
    state.probed.store(true, std::memory_order_release);
}

// One-shot: pick the Apple bundle layout (above). Skipped if the user set the
// root explicitly. Elsewhere it only sets the flag.
// Safe to call from any thread: the probe runs once, under probeMutex; later
// calls only read the atomic flag.
inline void resolveDataPathRootOnce() {
    auto& state = dataPathState();
    if (state.probed.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(state.probeMutex);
    if (state.probed.load(std::memory_order_relaxed)) return;
#ifndef __APPLE__
    state.probed.store(true, std::memory_order_release);  // nothing to probe
#else
    if (state.userSet) {
        state.probed.store(true, std::memory_order_release);
        return;
    }
    resolveAppleDataPathRootOnce(state, getExecutableDir());
#endif
}

// The root after resolveDataPathRootOnce(). Until the probe has latched (the
// executable path was not available yet) it is read under probeMutex, since
// another thread may be probing.
inline fs::path currentDataPathRoot() {
    resolveDataPathRootOnce();
    auto& state = dataPathState();
    if (state.probed.load(std::memory_order_acquire)) return state.root;
    std::lock_guard<std::mutex> lock(state.probeMutex);
    return state.root;
}
} // namespace internal

// Get the data path root
inline fs::path getDataPathRoot() {
    return internal::currentDataPathRoot();
}

// For macOS bundle distribution: Set data path to Resources folder
// Will reference xxx.app/Contents/Resources/data/
// No-op on non-macOS platforms
// Like setDataPathRoot(), call it before starting threads that load files.
TC_PLATFORMS("macos,ios") inline void setDataPathToResources() {
    #ifdef __APPLE__
    setDataPathRoot("../Resources/data/");
    #endif
}

// ---------------------------------------------------------------------------
// User data and temp paths (where the app writes)
// ---------------------------------------------------------------------------
// getDataPath() is the bundled data the app reads. Files the app writes and
// keeps go to getUserDataPath(), temporary files to getTempPath(). Both are
// the OS per-user folders, in development and in a packaged app alike:
//
//            getUserDataPath()                      getTempPath()
//   macOS    ~/Library/Application Support/<id>/    $TMPDIR/<id>/
//   Windows  %LOCALAPPDATA%\<app>\                  %TEMP%\<app>\
//   Linux    $XDG_DATA_HOME/<app>/                  $TMPDIR (or /tmp) /<app>/
//            (default ~/.local/share/<app>/)
//   iOS      the app's Library/Application Support/ the app's tmp/
//   Android  the app's internal files folder        the app's cache folder
//   Web      /userdata/ (in memory, not kept)       /tmp/ (in memory)
//
// <id> is the bundle id; <app> is the executable name. The folder is created
// on first use. A write whose path resolves inside the app bundle (macOS /
// iOS) is refused by every core writer, with an Error naming
// getUserDataPath().

namespace internal {
    // Defined in tcGlobal.cpp: one state per process, also for a hot reload
    // guest. Both return an absolute folder and create it on first use.
    fs::path userDataPathRoot();
    fs::path tempPathRoot();
    void setUserDataPathRootState(const fs::path& path);

    // Called by the core writers with the path they were given and the path
    // it resolved to, before anything is created. Returns false, after one
    // Error (module `module`) naming the file and getUserDataPath(), when
    // `resolved` is inside the app bundle. On macOS / iOS, the first relative
    // write into the data folder outside a bundle logs one Notice per process.
    SaveResult checkWriteTarget(const fs::path& requested, const fs::path& resolved,
                          const char* module);

    // Tests: treat `bundle` as the running app bundle (empty: the platform's
    // own again), and forget the cached default folders (the next call reads
    // the environment again).
    void setAppBundlePathForTests(const fs::path& bundle);
    void resetUserDataPathForTests();
}

// Folder for files the app writes and keeps (settings, presets, logs,
// recordings): the OS per-user app folder (see the table above), or the root
// set with setUserDataPathRoot(). An absolute `path` is returned as is.
inline fs::path getUserDataPath(const fs::path& path = "") {
    if (!path.empty() && path.is_absolute()) return path;
    return internal::userDataPathRoot() / path;
}

// Folder for temporary files: the OS may delete them at any time. An
// absolute `path` is returned as is.
inline fs::path getTempPath(const fs::path& path = "") {
    if (!path.empty() && path.is_absolute()) return path;
    return internal::tempPathRoot() / path;
}

// Fix the folder getUserDataPath() returns (installations, several instances,
// tests). Mirrors setDataPathRoot(): a relative root is resolved against the
// executable directory, an absolute one is used as is. A root inside the app
// bundle still gets its writes refused.
inline void setUserDataPathRoot(const fs::path& path) {
    internal::setUserDataPathRootState(path);
}

// ---------------------------------------------------------------------------
// toString - Convert value to string
// ---------------------------------------------------------------------------

namespace internal {
template <class T>
void writeStringValue(std::ostream& out, const T& value) {
    if constexpr (internal::PrintsAsEnumLabel<T>) {
        out << enumLabel(value);
    } else if constexpr (std::is_same_v<T, bool>) {
        // Written as text: libc++ ignores the field width for boolalpha output.
        out << (value ? "true" : "false");
    } else if constexpr (std::is_same_v<T, fs::path>) {
        out << pathToDisplayUtf8(value);
    } else {
        out << value;
    }
}
} // namespace internal

// Basic string conversion
template <class T>
std::string toString(const T& value) {
    std::ostringstream out;
    internal::writeStringValue(out, value);
    return out.str();
}

// Convert to string with specified decimal precision
// Example: toString(6.28318, 2) → "6.28"
template <class T>
std::string toString(const T& value, int precision) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(precision);
    internal::writeStringValue(out, value);
    return out.str();
}

// Convert to string with specified width and fill character
// Example: toString(42, 5, '0') → "00042"
template <class T>
std::string toString(const T& value, int width, char fill) {
    std::ostringstream out;
    out << std::setfill(fill) << std::setw(width);
    internal::writeStringValue(out, value);
    return out.str();
}

// Convert to string with precision, width, and fill character
// Example: toString(6.28, 2, 6, '0') → "006.28"
template <class T>
std::string toString(const T& value, int precision, int width, char fill) {
    std::ostringstream out;
    out << std::fixed << std::setfill(fill) << std::setw(width) << std::setprecision(precision);
    internal::writeStringValue(out, value);
    return out.str();
}

// Convert vector to string
// Example: toString(vector{1,2,3}) → "{1, 2, 3}"
template <class T>
std::string toString(const std::vector<T>& values) {
    std::ostringstream out;
    out << "{";
    for (size_t i = 0; i < values.size(); i++) {
        if (i > 0) out << ", ";
        if constexpr (std::is_same_v<T, bool>) {
            internal::writeStringValue(out, bool(values[i]));
        } else {
            internal::writeStringValue(out, values[i]);
        }
    }
    out << "}";
    return out.str();
}

// ---------------------------------------------------------------------------
// String to Number Conversion
// ---------------------------------------------------------------------------

// Convert string to integer
inline int toInt(const std::string& str) {
    try {
        return std::stoi(str);
    } catch (...) {
        return 0;
    }
}

// Convert string to 64-bit integer
inline int64_t toInt64(const std::string& str) {
    try {
        return std::stoll(str);
    } catch (...) {
        return 0;
    }
}

// Convert string to float
inline float toFloat(const std::string& str) {
    try {
        return std::stof(str);
    } catch (...) {
        return 0.0f;
    }
}

// Convert string to double
inline double toDouble(const std::string& str) {
    try {
        return std::stod(str);
    } catch (...) {
        return 0.0;
    }
}

// Convert string to bool ("true", "TRUE", "1" → true)
inline bool toBool(const std::string& str) {
    if (str.empty()) return false;
    // Convert to lowercase and compare
    std::string lower = str;
    for (auto& c : lower) c = std::tolower(c);
    return (lower == "true" || lower == "1" || lower == "yes");
}

// ---------------------------------------------------------------------------
// toHex - Convert to hexadecimal string
// ---------------------------------------------------------------------------

// Convert number to hexadecimal string
template <class T>
std::string toHex(const T& value) {
    std::ostringstream out;
    out << std::hex << std::uppercase;
    if constexpr (std::is_same_v<std::remove_cv_t<T>, char> ||
                  std::is_same_v<std::remove_cv_t<T>, signed char> ||
                  std::is_same_v<std::remove_cv_t<T>, unsigned char>) {
        // Format the byte value, including signed bytes, rather than a character.
        out << std::setfill('0') << std::setw(2)
            << static_cast<unsigned int>(static_cast<unsigned char>(value));
    } else {
        out << value;
    }
    return out.str();
}

// Convert integer to hexadecimal string (zero-padded)
inline std::string toHex(int value, int width = 0) {
    std::ostringstream out;
    if (width > 0) {
        out << std::setfill('0') << std::setw(width);
    }
    out << std::hex << std::uppercase << value;
    return out.str();
}

// Convert string to hexadecimal string
inline std::string toHex(const std::string& value) {
    std::ostringstream out;
    for (unsigned char c : value) {
        out << std::setfill('0') << std::setw(2) << std::hex << std::uppercase << (int)c;
    }
    return out.str();
}

// ---------------------------------------------------------------------------
// toBinary - Convert to binary string
// ---------------------------------------------------------------------------

// Convert integer to binary string
inline std::string toBinary(int value) {
    return std::bitset<32>(value).to_string();
}

inline std::string toBinary(unsigned int value) {
    return std::bitset<32>(value).to_string();
}

inline std::string toBinary(char value) {
    return std::bitset<8>(value).to_string();
}

inline std::string toBinary(unsigned char value) {
    return std::bitset<8>(value).to_string();
}

// Convert string to binary string (each character as 8 bits)
inline std::string toBinary(const std::string& value) {
    std::string result;
    for (unsigned char c : value) {
        if (!result.empty()) result += " ";
        result += std::bitset<8>(c).to_string();
    }
    return result;
}

// ---------------------------------------------------------------------------
// fromHex - Convert hexadecimal string to number
// ---------------------------------------------------------------------------

inline int hexToInt(const std::string& hexStr) {
    try {
        return std::stoi(hexStr, nullptr, 16);
    } catch (...) {
        return 0;
    }
}

inline unsigned int hexToUInt(const std::string& hexStr) {
    try {
        return static_cast<unsigned int>(std::stoul(hexStr, nullptr, 16));
    } catch (...) {
        return 0;
    }
}

// ---------------------------------------------------------------------------
// Base64 Encoding
// ---------------------------------------------------------------------------

namespace internal {
    static const std::string base64_chars =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "abcdefghijklmnopqrstuvwxyz"
        "0123456789+/";
}

inline std::string toBase64(const unsigned char* bytes, size_t len) {
    std::string ret;
    // Division first keeps the size arithmetic valid up to string::max_size().
    const size_t groups = len / 3 + (len % 3 != 0);
    if (groups > ret.max_size() / 4) throw std::length_error("base64 output too large");
    ret.reserve(groups * 4);
    ret.resize(groups * 4);
    char* output = ret.data();
    const auto& alphabet = internal::base64_chars;
    size_t i = 0;
    for (; len - i >= 3; i += 3, output += 4) {
        output[0] = alphabet[bytes[i] >> 2];
        output[1] = alphabet[((bytes[i] & 3) << 4) | (bytes[i + 1] >> 4)];
        output[2] = alphabet[((bytes[i + 1] & 15) << 2) | (bytes[i + 2] >> 6)];
        output[3] = alphabet[bytes[i + 2] & 63];
    }
    if (i < len) {
        output[0] = alphabet[bytes[i] >> 2];
        output[1] = alphabet[((bytes[i] & 3) << 4) | (len - i == 2 ? bytes[i + 1] >> 4 : 0)];
        output[2] = len - i == 2 ? alphabet[(bytes[i + 1] & 15) << 2] : '=';
        output[3] = '=';
    }

    return ret;
}

inline std::string toBase64(const std::vector<unsigned char>& bytes) {
    return toBase64(bytes.data(), bytes.size());
}

inline std::string toBase64(const std::string& bytes) {
    return toBase64(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
}

inline std::vector<unsigned char> fromBase64(const std::string& encoded) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;   // '=' padding, whitespace, and anything else: skipped
    };
    std::vector<unsigned char> out;
    out.reserve(encoded.size() * 3 / 4);
    int buf = 0, bits = 0;
    for (char c : encoded) {
        int v = val(c);
        if (v < 0) continue;
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((unsigned char)((buf >> bits) & 0xFF));
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// String Operations
// ---------------------------------------------------------------------------

/// Check if string contains another string
/// Same as oF's ofIsStringInString
inline bool isStringInString(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

/// Count occurrences of needle in haystack
/// Matches are nonoverlapping; an empty needle matches nothing.
/// Same as oF's ofStringTimesInString
inline std::size_t stringTimesInString(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return 0;
    const size_t step = needle.size();
    size_t count = 0;
    size_t pos = 0;
    while ((pos = haystack.find(needle, pos)) != std::string::npos) {
        pos += step;
        ++count;
    }
    return count;
}

/// Split string by delimiter
/// Same argument order as oF's ofSplitString
/// @param source Source string
/// @param delimiter Delimiter string
/// @param ignoreEmpty Whether to ignore empty elements
/// @param trim Whether to trim whitespace from each element
inline std::vector<std::string> splitString(const std::string& source, const std::string& delimiter, bool ignoreEmpty = false, bool trim = false) {
    std::vector<std::string> result;
    if (delimiter.empty()) {
        result.push_back(source);
        return result;
    }
    std::string::const_iterator substart = source.begin(), subend;
    while (true) {
        subend = std::search(substart, source.end(), delimiter.begin(), delimiter.end());
        std::string sub(substart, subend);
        if (trim) {
            // Remove leading/trailing whitespace
            size_t start = sub.find_first_not_of(" \t\r\n");
            size_t end = sub.find_last_not_of(" \t\r\n");
            if (start != std::string::npos && end != std::string::npos) {
                sub = sub.substr(start, end - start + 1);
            } else if (start == std::string::npos) {
                sub.clear();
            }
        }
        if (!ignoreEmpty || !sub.empty()) {
            result.push_back(sub);
        }
        if (subend == source.end()) {
            break;
        }
        substart = subend + delimiter.size();
    }
    return result;
}

/// Join string array with delimiter
/// Same as oF's ofJoinString
inline std::string joinString(const std::vector<std::string>& stringElements, const std::string& delimiter) {
    std::string str;
    if (stringElements.empty()) {
        return str;
    }
    auto numStrings = stringElements.size();
    std::string::size_type strSize = delimiter.size() * (numStrings - 1);
    for (const std::string& s : stringElements) {
        strSize += s.size();
    }
    str.reserve(strSize);
    str += stringElements[0];
    for (decltype(numStrings) i = 1; i < numStrings; ++i) {
        str += delimiter;
        str += stringElements[i];
    }
    return str;
}

/// Replace occurrences in string (in-place)
/// Replaces left to right without overlapping or searching the replacement.
/// An empty search string leaves input unchanged.
/// Same as oF's ofStringReplace
inline void stringReplace(std::string& input, const std::string& searchStr, const std::string& replaceStr) {
    if (searchStr.empty()) return;
    auto pos = input.find(searchStr);
    if (pos == std::string::npos) return;
    std::string result;
    result.reserve(input.size());
    std::size_t start = 0;
    while (pos != std::string::npos) {
        result.append(input, start, pos - start);
        result += replaceStr;
        start = pos + searchStr.size();
        pos = input.find(searchStr, start);
    }
    result.append(input, start, std::string::npos);
    input.swap(result);
}

/// Remove leading/trailing whitespace from string
/// Same as oF's ofTrim
inline std::string trim(const std::string& src) {
    size_t start = src.find_first_not_of(" \t\r\n");
    size_t end = src.find_last_not_of(" \t\r\n");
    if (start == std::string::npos) {
        return "";
    }
    return src.substr(start, end - start + 1);
}

/// Remove leading whitespace from string
/// Same as oF's ofTrimFront
inline std::string trimFront(const std::string& src) {
    size_t start = src.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) {
        return "";
    }
    return src.substr(start);
}

/// Remove trailing whitespace from string
/// Same as oF's ofTrimBack
inline std::string trimBack(const std::string& src) {
    size_t end = src.find_last_not_of(" \t\r\n");
    if (end == std::string::npos) {
        return "";
    }
    return src.substr(0, end + 1);
}

/// Convert string to lowercase
/// Same as oF's ofToLower
inline std::string toLower(const std::string& src) {
    std::string dst = src;
    for (auto& c : dst) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return dst;
}

/// Convert string to uppercase
/// Same as oF's ofToUpper
inline std::string toUpper(const std::string& src) {
    std::string dst = src;
    for (auto& c : dst) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return dst;
}

// ---------------------------------------------------------------------------
// Beep / Debug Sound
// ---------------------------------------------------------------------------

// Preset sound types
enum class Beep {
    // Basic
    ping,       // Single beep (default)

    // Positive feedback
    success,    // Two-tone rising (pico)
    complete,   // Task completion fanfare
    coin,       // Game item pickup (sparkly)

    // Negative feedback
    error,      // Low buzz (boo)
    warning,    // Attention (two short beeps)
    cancel,     // Cancel/back

    // UI feedback
    click,      // UI selection click
    typing,     // Key input feedback
    notify,     // Two-tone notification

    // Transition
    sweep       // Screen transition whoosh
};

namespace internal {

// Cache key for preset sounds (negative to avoid collision with frequencies)
inline int presetToKey(Beep type) {
    return -static_cast<int>(type) - 1;
}

// Internal state manager
struct BeepManager {
    std::unordered_map<int, std::shared_ptr<Sound>> cache;
    // Time-based debounce (multi-window safe): keyed on a monotonic clock rather
    // than the main-window frame counter, so the "collapse a burst of beep()
    // calls in one frame into a single beep" guard works identically no matter
    // which window (or a worker thread) triggers it. A local steady_clock read
    // avoids depending on getElapsedTime(), which isn't declared in this header.
    std::chrono::steady_clock::time_point lastBeepTime{};
    bool lastBeepTimeValid = false;
    static constexpr double beepDebounceSeconds = 0.005;  // suppress within ~5 ms
    float volume = 0.5f;
    // Bound (cache): retain 128 sounds; clear the cache before adding a sound when full.
    static constexpr size_t MAX_CACHE_SIZE = 128;

    // Returns true if a beep issued now should be suppressed (a previous beep
    // fired < beepDebounceSeconds ago). Updates the timestamp on a pass.
    bool debounce() {
        auto now = std::chrono::steady_clock::now();
        if (lastBeepTimeValid) {
            double dt = std::chrono::duration<double>(now - lastBeepTime).count();
            if (dt < beepDebounceSeconds) return true;
        }
        lastBeepTime = now;
        lastBeepTimeValid = true;
        return false;
    }

    // Generate sound for a preset type
    std::shared_ptr<Sound> generatePreset(Beep type) {
        auto sound = std::make_shared<Sound>();
        SoundBuffer buffer;

        switch (type) {
            case Beep::ping: {
                buffer.generateSineWave(880.0f, 0.08f, volume);
                buffer.applyADSR(0.005f, 0.02f, 0.3f, 0.05f);
                break;
            }
            case Beep::success: {
                SoundBuffer b1, b2;
                b1.generateSineWave(880.0f, 0.08f, volume);
                b1.applyADSR(0.005f, 0.02f, 0.5f, 0.03f);
                b2.generateSineWave(1100.0f, 0.1f, volume);
                b2.applyADSR(0.005f, 0.02f, 0.5f, 0.05f);
                buffer = b1;
                buffer.mixFrom(b2, static_cast<size_t>(0.07f * 44100), 1.0f);
                buffer.clip();
                break;
            }
            case Beep::complete: {
                SoundBuffer b1, b2, b3, b4;
                b1.generateSineWave(523.0f, 0.1f, volume * 0.7f);
                b1.applyADSR(0.005f, 0.03f, 0.5f, 0.04f);
                b2.generateSineWave(659.0f, 0.1f, volume * 0.8f);
                b2.applyADSR(0.005f, 0.03f, 0.5f, 0.04f);
                b3.generateSineWave(784.0f, 0.1f, volume * 0.9f);
                b3.applyADSR(0.005f, 0.03f, 0.5f, 0.04f);
                b4.generateSineWave(1047.0f, 0.2f, volume);
                b4.applyADSR(0.005f, 0.05f, 0.6f, 0.1f);
                buffer = b1;
                buffer.mixFrom(b2, static_cast<size_t>(0.08f * 44100), 1.0f);
                buffer.mixFrom(b3, static_cast<size_t>(0.16f * 44100), 1.0f);
                buffer.mixFrom(b4, static_cast<size_t>(0.24f * 44100), 1.0f);
                buffer.clip();
                break;
            }
            case Beep::coin: {
                SoundBuffer n1_main, n1_oct, n1_det;
                n1_main.generateSineWave(1318.5f, 0.1f, volume * 0.5f);
                n1_main.applyADSR(0.001f, 0.02f, 0.3f, 0.04f);
                n1_oct.generateSineWave(2637.0f, 0.08f, volume * 0.3f);
                n1_oct.applyADSR(0.001f, 0.015f, 0.2f, 0.03f);
                n1_det.generateSineWave(1324.0f, 0.1f, volume * 0.4f);
                n1_det.applyADSR(0.001f, 0.02f, 0.3f, 0.04f);
                SoundBuffer n2_main, n2_oct, n2_det;
                n2_main.generateSineWave(1975.5f, 0.12f, volume * 0.5f);
                n2_main.applyADSR(0.001f, 0.025f, 0.35f, 0.05f);
                n2_oct.generateSineWave(3951.0f, 0.1f, volume * 0.25f);
                n2_oct.applyADSR(0.001f, 0.02f, 0.2f, 0.04f);
                n2_det.generateSineWave(1982.0f, 0.12f, volume * 0.4f);
                n2_det.applyADSR(0.001f, 0.025f, 0.35f, 0.05f);
                buffer = n1_main;
                buffer.mixFrom(n1_oct, 0, 1.0f);
                buffer.mixFrom(n1_det, 0, 1.0f);
                size_t offset = static_cast<size_t>(0.06f * 44100);
                buffer.mixFrom(n2_main, offset, 1.0f);
                buffer.mixFrom(n2_oct, offset, 1.0f);
                buffer.mixFrom(n2_det, offset, 1.0f);
                buffer.clip();
                break;
            }
            case Beep::error: {
                buffer.generateSquareWave(220.0f, 0.25f, volume * 0.4f);
                buffer.applyADSR(0.01f, 0.05f, 0.6f, 0.1f);
                break;
            }
            case Beep::warning: {
                SoundBuffer b1, b2;
                b1.generateSineWave(880.0f, 0.06f, volume * 0.8f);
                b1.applyADSR(0.002f, 0.02f, 0.5f, 0.02f);
                b2.generateSineWave(880.0f, 0.06f, volume * 0.8f);
                b2.applyADSR(0.002f, 0.02f, 0.5f, 0.02f);
                buffer = b1;
                buffer.mixFrom(b2, static_cast<size_t>(0.1f * 44100), 1.0f);
                buffer.clip();
                break;
            }
            case Beep::cancel: {
                SoundBuffer b1, b2;
                b1.generateSineWave(440.0f, 0.05f, volume * 0.6f);
                b1.applyADSR(0.002f, 0.02f, 0.4f, 0.02f);
                b2.generateSineWave(330.0f, 0.08f, volume * 0.5f);
                b2.applyADSR(0.002f, 0.02f, 0.3f, 0.04f);
                buffer = b1;
                buffer.mixFrom(b2, static_cast<size_t>(0.04f * 44100), 1.0f);
                buffer.clip();
                break;
            }
            case Beep::click: {
                buffer.generateSineWave(1200.0f, 0.02f, volume * 0.6f);
                buffer.applyADSR(0.001f, 0.01f, 0.2f, 0.01f);
                break;
            }
            case Beep::typing: {
                buffer.generateSineWave(600.0f, 0.015f, volume * 0.3f);
                buffer.applyADSR(0.001f, 0.005f, 0.2f, 0.005f);
                SoundBuffer noise;
                noise.generateNoise(0.01f, volume * 0.1f);
                noise.applyADSR(0.001f, 0.003f, 0.1f, 0.003f);
                buffer.mixFrom(noise, 0, 1.0f);
                buffer.clip();
                break;
            }
            case Beep::notify: {
                SoundBuffer b1, b2;
                b1.generateSineWave(880.0f, 0.1f, volume);
                b1.applyADSR(0.005f, 0.03f, 0.5f, 0.05f);
                b2.generateSineWave(660.0f, 0.12f, volume);
                b2.applyADSR(0.005f, 0.03f, 0.5f, 0.07f);
                buffer = b1;
                buffer.mixFrom(b2, static_cast<size_t>(0.12f * 44100), 1.0f);
                buffer.clip();
                break;
            }
            case Beep::sweep: {
                float duration = 0.12f;
                int sr = 44100;
                int numSamples = static_cast<int>(duration * sr);
                buffer.samples.resize(numSamples);
                buffer.channels = 1;
                buffer.sampleRate = sr;
                buffer.numSamples = numSamples;
                for (int i = 0; i < numSamples; i++) {
                    float t = static_cast<float>(i) / sr;
                    float progress = static_cast<float>(i) / numSamples;
                    float freq = 300.0f * std::pow(6.0f, progress);
                    float env = std::sin(progress * HALF_TAU);
                    env = env * env;
                    float noise = (static_cast<float>(rand()) / static_cast<float>(RAND_MAX) - 0.5f) * 0.15f;
                    float sample = (std::sin(TAU * freq * t) + noise * env) * env * volume * 0.4f;
                    buffer.samples[i] = sample;
                }
                break;
            }
        }
        sound->loadFromBuffer(buffer);
        return sound;
    }

    std::shared_ptr<Sound> generateFrequency(float freq) {
        auto sound = std::make_shared<Sound>();
        SoundBuffer buffer;
        buffer.generateSineWave(freq, 0.1f, volume);
        buffer.applyADSR(0.005f, 0.02f, 0.4f, 0.05f);
        sound->loadFromBuffer(buffer);
        return sound;
    }

    void playPreset(Beep type) {
        if (debounce()) return;

        int key = presetToKey(type);
        auto it = cache.find(key);
        if (it == cache.end()) {
            if (cache.size() >= MAX_CACHE_SIZE) cache.clear();
            auto sound = generatePreset(type);
            cache[key] = sound;
            sound->play();
        } else {
            it->second->play();
        }
    }

    void playFrequency(float freq) {
        if (debounce()) return;

        int key = static_cast<int>(freq);
        auto it = cache.find(key);
        if (it == cache.end()) {
            if (cache.size() >= MAX_CACHE_SIZE) cache.clear();
            auto sound = generateFrequency(freq);
            cache[key] = sound;
            sound->play();
        } else {
            it->second->play();
        }
    }

    void setVolume(float vol) {
        volume = (vol < 0.0f) ? 0.0f : (vol > 1.0f) ? 1.0f : vol;
        cache.clear();
    }
};

// Defined in tcGlobal.cpp: one beep cache / volume / debounce per process, so a
// hot reload guest's setBeepVolume() survives reloads on Windows too (#249).
BeepManager& getManager();

} // namespace internal

// Play default beep (ping)
inline void beep() {
    internal::getManager().playPreset(Beep::ping);
}

// Play preset sound
inline void beep(Beep type) {
    internal::getManager().playPreset(type);
}

// Play custom frequency
inline void beep(float frequency) {
    internal::getManager().playFrequency(frequency);
}

// Play custom frequency (int overload)
inline void beep(int frequency) {
    internal::getManager().playFrequency(static_cast<float>(frequency));
}

// Set beep volume (0.0-1.0)
inline void setBeepVolume(float vol) {
    internal::getManager().setVolume(vol);
}

// Get current beep volume
inline float getBeepVolume() {
    return internal::getManager().volume;
}

} // namespace trussc

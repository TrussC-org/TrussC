#include "AddressSymbolizer.h"
#include "RunProfile.h"
#include <charconv>
#include <filesystem>
#include <string_view>
#ifdef __APPLE__
#include "ProcessCapture.h"
#include <condition_variable>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#endif

namespace projectOps {
namespace {
std::optional<uint64_t> hex(std::string_view value) {
    if (value.starts_with("0x") || value.starts_with("0X")) value.remove_prefix(2);
    uint64_t result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result, 16);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) return {};
    return result;
}
}
std::optional<std::string> parseAtosSymbol(const std::string& line) {
    const auto first = line.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto text = line.substr(first, line.find_last_not_of(" \t\r\n") - first + 1);
    if (hex(text)) return {};
    const auto in = text.find(" (in ");
    // Ignore diagnostics and unresolved output rather than displaying them as symbols.
    if (in == std::string::npos || in == 0) return {};
    auto name = text.substr(0, in);
    if (name.starts_with("DYLD-STUB$$")) name = "[stub] " + name.substr(11);
    return name;
}
std::optional<uint64_t> unnamedProfileOffset(const std::string& name, const std::string& module) {
    if (module.empty()) return {};
    const auto prefix = std::filesystem::path(module).filename().string() + "+0x";
    if (!name.starts_with(prefix)) return {};
    const auto digits = std::string_view(name).substr(prefix.size());
    if (digits.find_first_not_of("0123456789abcdefABCDEF") != std::string_view::npos) return {};
    return hex(digits);
}
#ifdef __APPLE__
struct AddressSymbolizer::Impl {
    struct Module {
        std::filesystem::file_time_type mtime;
        std::optional<uint64_t> base;
        // An empty result is a cached miss; pending entries also prevent duplicate requests.
        std::map<uint64_t, std::optional<std::string>> names;
        std::set<uint64_t> pending;
    };
    std::mutex mutex;
    std::condition_variable wake;
    std::map<std::string, Module> modules;
    bool done = false;
    CancelHandle cancel;
    std::thread worker;
    Impl() : worker([this] { run(); }) {}
    ~Impl() {
        { std::lock_guard lock(mutex); done = true; }
        cancel.forceStop();
        wake.notify_all();
        worker.join();
    }
    std::string capture(const std::vector<std::string>& args) {
        std::string output;
        ProcessOptions options;
        options.timeout = std::chrono::seconds(5);
        options.cancel = &cancel;
        const auto result = runProcess(args, [&](const char* data, size_t size) { output.append(data, size); }, options);
        return result.exitCode == 0 ? output : std::string{};
    }
    static std::string address(uint64_t value) {
        std::ostringstream out;
        out << "0x" << std::hex << value;
        return out.str();
    }
    uint64_t textBase(const std::string& path) {
        std::istringstream input(capture({"/usr/bin/otool", "-l", path}));
        std::string key, value;
        bool text = false;
        while (input >> key >> value) {
            if (key == "segname") text = value == "__TEXT";
            if (text && key == "vmaddr") if (auto base = hex(value)) return *base;
            std::string rest;
            std::getline(input, rest);
        }
        return 0x100000000ULL;
    }
    void run() {
        std::unique_lock lock(mutex);
        while (!done) {
            wake.wait(lock, [&] {
                if (done) return true;
                for (const auto& entry : modules) if (!entry.second.pending.empty()) return true;
                return false;
            });
            if (done) break;
            for (auto& [path, module] : modules) {
                if (module.pending.empty()) continue;
                auto offsets = std::move(module.pending);
                module.pending.clear();
                const auto mtime = module.mtime;
                auto base = module.base;
                // std::map references remain valid while lookup inserts other modules.
                lock.unlock();
                if (!base) base = textBase(path);
                std::vector<std::string> args = {"/usr/bin/atos", "-o", path, "-l", address(*base)};
                for (auto offset : offsets) args.push_back(address(*base + offset));
                std::istringstream output(capture(args));
                lock.lock();
                std::error_code error;
                const auto current = std::filesystem::last_write_time(path, error);
                if (!error && current == mtime && module.mtime == mtime) {
                    module.base = base;
                    for (auto offset : offsets) {
                        std::string line;
                        std::getline(output, line);
                        module.names[offset] = offset <= std::numeric_limits<uint64_t>::max() - *base
                            ? parseAtosSymbol(line) : std::nullopt;
                    }
                }
                if (done) break;
            }
        }
    }
};
AddressSymbolizer::AddressSymbolizer() : impl_(std::make_unique<Impl>()) {}
std::optional<std::string> AddressSymbolizer::lookup(const std::string& path, uint64_t offset) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return {};
    const auto mtime = std::filesystem::last_write_time(path, error);
    if (error) return {};
    std::lock_guard lock(impl_->mutex);
    auto& module = impl_->modules[path];
    if (module.mtime != mtime) {
        module = Impl::Module{};
        module.mtime = mtime;
    }
    const auto [entry, inserted] = module.names.try_emplace(offset, std::nullopt);
    if (inserted) {
        module.pending.insert(offset);
        impl_->wake.notify_one();
    }
    return entry->second;
}
#else
struct AddressSymbolizer::Impl {};
AddressSymbolizer::AddressSymbolizer() = default;
std::optional<std::string> AddressSymbolizer::lookup(const std::string&, uint64_t) { return {}; }
#endif
AddressSymbolizer::~AddressSymbolizer() = default;
bool symbolizeProfile(ProfileView& profile, AddressSymbolizer& symbolizer) {
    bool changed = false;
    const auto visit = [&](const auto& recurse, ProfileRow& row) -> void {
        if (auto offset = unnamedProfileOffset(row.name, row.module)) {
            if (auto name = symbolizer.lookup(row.module, *offset)) {
                row.name = *name;
                changed = true;
            }
        }
        for (auto& child : row.children) recurse(recurse, child);
    };
    for (auto& row : profile.functions) visit(visit, row);
    for (auto& row : profile.callTree) visit(visit, row);
    for (auto& group : profile.lifecycleClasses) for (auto& row : group.unresolved) visit(visit, row);
    for (auto& stack : profile.lifecycleStacks) for (auto& row : stack.frames) visit(visit, row);
    return changed;
}
}

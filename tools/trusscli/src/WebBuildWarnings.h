#pragma once

#include <algorithm>
#include <filesystem>
#include <optional>
#include <regex>
#include <string>
#include <tuple>
#include <vector>
#include <utility>

namespace projectOps {
struct WebBuildWarning {
    std::string file;
    int line = 0;
    int column = 0;
    std::string api;
    std::string message;
};

// Observe the original compiler stream, before progress filtering. Clang emits
// the API name in the following attribute note, not in the warning itself.
class WebBuildWarnings {
public:
    WebBuildWarnings(const std::filesystem::path& project,
                     const std::vector<std::filesystem::path>& excluded,
                     const std::filesystem::path& buildDirectory = {})
        : project_(std::filesystem::weakly_canonical(project)),
          buildDirectory_(buildDirectory.empty() ? project_ : std::filesystem::weakly_canonical(buildDirectory)) {
        for (const auto& path : excluded) {
            const auto canonical = std::filesystem::weakly_canonical(path);
            // Examples/tests may themselves live under the framework's core
            // or addons tree. Their own sources still belong to the app.
            if (canonical != project_ && !within(project_, canonical))
                excluded_.push_back(canonical);
        }
    }

    void write(const char* data, size_t size) {
        buffer_.append(data, size);
        size_t end;
        while ((end = buffer_.find('\n')) != std::string::npos) {
            consume(buffer_.substr(0, end));
            buffer_.erase(0, end + 1);
        }
    }

    std::vector<WebBuildWarning> finish() {
        if (!buffer_.empty()) consume(buffer_);
        buffer_.clear();
        flush();
        auto key = [](const WebBuildWarning& value) {
            return std::tie(value.file, value.line, value.column, value.api, value.message);
        };
        std::sort(warnings_.begin(), warnings_.end(), [&](const auto& a, const auto& b) { return key(a) < key(b); });
        warnings_.erase(std::unique(warnings_.begin(), warnings_.end(),
            [&](const auto& a, const auto& b) { return key(a) == key(b); }), warnings_.end());
        return std::move(warnings_);
    }

private:
    static bool within(const std::filesystem::path& file, const std::filesystem::path& root) {
        const auto relative = file.lexically_relative(root);
        return !relative.empty() && *relative.begin() != ".." && !relative.is_absolute();
    }

    void flush() {
        if (pending_) warnings_.push_back(std::move(*pending_));
        pending_.reset();
    }

    void consume(const std::string& raw) {
        static const std::regex ansi("\x1b\\[[0-?]*[ -/]*[@-~]");
        static const std::regex diagnostic(R"(^(.+):([0-9]+):([0-9]+): warning: (not available (?:on Web|with the [^ ]+ backend) \(works (?:on|with): .*\).*) \[-Wuser-defined-warnings\]\r?$)");
        static const std::regex warningHeader(R"(^\S.*:[0-9]+:[0-9]+: warning: )");
        static const std::regex apiNote(R"(note: from 'diagnose_if' attribute on '([^']+)')");
        const auto line = std::regex_replace(raw, ansi, "");
        std::smatch match;
        if (std::regex_search(line, warningHeader)) {
            flush();
            if (!std::regex_match(line, match, diagnostic)) return;
            std::filesystem::path path(match[1].str());
            if (path.is_relative()) {
                const auto fromProject = project_ / path;
                path = std::filesystem::exists(fromProject) ? fromProject : buildDirectory_ / path;
            }
            path = std::filesystem::weakly_canonical(path);
            if (!within(path, project_)) return;
            for (const auto& excluded : excluded_) if (within(path, excluded)) return;
            pending_ = WebBuildWarning{path.lexically_relative(project_).generic_string(),
                std::stoi(match[2]), std::stoi(match[3]), "", match[4]};
        } else if (pending_ && pending_->api.empty() && std::regex_search(line, match, apiNote)) {
            pending_->api = match[1];
        }
    }

    std::filesystem::path project_, buildDirectory_;
    std::vector<std::filesystem::path> excluded_;
    std::string buffer_;
    std::optional<WebBuildWarning> pending_;
    std::vector<WebBuildWarning> warnings_;
};
} // namespace projectOps

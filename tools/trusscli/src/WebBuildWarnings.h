#pragma once

#include <algorithm>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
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
                     const std::filesystem::path& buildDirectory = {}) {
        std::error_code error;
        project_ = std::filesystem::weakly_canonical(project, error);
        if (error) { project_.clear(); return; }
        buildDirectory_ = buildDirectory.empty() ? project_ : std::filesystem::weakly_canonical(buildDirectory, error);
        if (error) { project_.clear(); return; }
        for (const auto& path : excluded) {
            const auto canonical = std::filesystem::weakly_canonical(path, error);
            // Examples/tests may themselves live under the framework's core
            // or addons tree. Their own sources still belong to the app.
            if (!error && canonical != project_ && !within(project_, canonical))
                excluded_.push_back(canonical);
        }
    }

    void write(const char* data, size_t size) {
        while (size) {
            const auto* newline = static_cast<const char*>(std::memchr(data, '\n', size));
            const size_t length = newline ? static_cast<size_t>(newline - data) : size;
            if (!skipping_) {
                if (length > maxLineBytes_ - buffer_.size()) {
                    buffer_.clear();
                    skipping_ = true;
                } else {
                    buffer_.append(data, length);
                }
            }
            if (!newline) break;
            if (!skipping_) consume(buffer_);
            buffer_.clear();
            skipping_ = false;
            data += length + 1;
            size -= length + 1;
        }
    }

    std::vector<WebBuildWarning> finish() {
        if (!buffer_.empty()) consume(buffer_);
        buffer_.clear();
        skipping_ = false;
        flush();
        auto key = [](const WebBuildWarning& value) {
            return std::tie(value.file, value.line, value.column, value.api, value.message);
        };
        std::sort(warnings_.begin(), warnings_.end(), [&](const auto& a, const auto& b) { return key(a) < key(b); });
        warnings_.erase(std::unique(warnings_.begin(), warnings_.end(),
            [&](const auto& a, const auto& b) { return key(a) == key(b); }), warnings_.end());
        return std::move(warnings_);
    }

    // Use the same app/library boundary for the syntax pass and its summary.
    bool includesSource(const std::filesystem::path& source) const {
        std::error_code error;
        const auto path = std::filesystem::weakly_canonical(source, error);
        if (error || project_.empty() || !within(path, project_)) return false;
        for (const auto& excluded : excluded_) if (within(path, excluded)) return false;
        return true;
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

    static bool number(std::string_view text, int& value) {
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && value > 0;
    }

    void consume(const std::string& raw) try {
        if (raw.size() > maxLineBytes_) return;
        // Strip ANSI CSI sequences without recursive regex matching.
        std::string clean;
        for (size_t i = 0; i < raw.size();) {
            if (raw[i] == '\x1b' && i + 1 < raw.size() && raw[i + 1] == '[') {
                size_t end = i + 2;
                while (end < raw.size() && raw[end] >= '0' && raw[end] <= '?') ++end;
                while (end < raw.size() && raw[end] >= ' ' && raw[end] <= '/') ++end;
                if (end < raw.size() && raw[end] >= '@' && raw[end] <= '~') {
                    i = end + 1;
                    continue;
                }
            }
            clean += raw[i++];
        }
        std::string_view line(clean);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto header = line.find(": warning: ");
        if (header != std::string_view::npos) {
            if (line.empty() || line.front() == ' ' || line.front() == '\t') return;
            auto location = line.substr(0, header);
            const auto columnStart = location.rfind(':');
            if (columnStart == std::string_view::npos) return;
            const auto columnText = location.substr(columnStart + 1);
            location = location.substr(0, columnStart);
            const auto rowStart = location.rfind(':');
            if (rowStart == std::string_view::npos || rowStart == 0) return;
            const auto rowText = location.substr(rowStart + 1);
            if (columnText.empty() || rowText.empty() ||
                columnText.find_first_not_of("0123456789") != std::string_view::npos ||
                rowText.find_first_not_of("0123456789") != std::string_view::npos) return;
            flush();
            int row = 0, column = 0;
            if (!number(rowText, row) || !number(columnText, column)) return;
            auto message = line.substr(header + std::string_view(": warning: ").size());
            constexpr std::string_view label = " [-Wuser-defined-warnings]";
            if (message.size() >= label.size() && message.substr(message.size() - label.size()) == label)
                message.remove_suffix(label.size());
            const bool platform = message.find("not available on Web (works on: ") == 0 ||
                message.find("not available on Web without pthreads (works on: ") == 0;
            const bool backend = message.find("not available with the ") == 0 &&
                message.find(" backend (works with: ") != std::string_view::npos;
            if ((!platform && !backend) || message.find(')') == std::string_view::npos || project_.empty()) return;
            std::filesystem::path path(location.substr(0, rowStart));
            std::error_code error;
            if (path.is_relative()) {
                const auto fromProject = project_ / path;
                const bool exists = std::filesystem::exists(fromProject, error);
                if (error) return;
                path = exists ? fromProject : buildDirectory_ / path;
            }
            path = std::filesystem::weakly_canonical(path, error);
            if (error || !includesSource(path)) return;
            pending_ = WebBuildWarning{path.lexically_relative(project_).generic_string(),
                row, column, "", std::string(message)};
        } else if (pending_ && pending_->api.empty()) {
            constexpr std::string_view note = "note: from 'diagnose_if' attribute on '";
            const auto start = line.find(note);
            if (start == std::string_view::npos) return;
            const auto api = line.substr(start + note.size());
            const auto end = api.find('\'');
            if (end != std::string_view::npos) pending_->api = api.substr(0, end);
        }
    } catch (const std::filesystem::filesystem_error&) {
        // Invalid path encoding must not affect the build result.
    }

    std::filesystem::path project_, buildDirectory_;
    std::vector<std::filesystem::path> excluded_;
    static constexpr size_t maxLineBytes_ = 64 * 1024; // Same bound as BuildOutputFilter.
    std::string buffer_;
    bool skipping_ = false;
    std::optional<WebBuildWarning> pending_;
    std::vector<WebBuildWarning> warnings_;
};
} // namespace projectOps

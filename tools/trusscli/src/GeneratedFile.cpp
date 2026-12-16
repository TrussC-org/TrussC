#include "GeneratedFile.h"
#include "TrussC.h"
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace {
std::string normalizeCRLF(const std::string& text) {
    std::string normalized;
    normalized.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
        normalized += text[i];
    }
    return normalized;
}

bool hasSameText(const std::filesystem::path& path, const std::string& text) {
    // Bound (existing generated text): use the CLI's 16 MiB metadata limit.
    // A failed/oversized read only disables the optimization, never the write.
    constexpr size_t limit = 16 * 1024 * 1024;
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return false;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > limit) return false;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::string existing(static_cast<size_t>(size), '\0');
    file.read(existing.data(), static_cast<std::streamsize>(existing.size()));
    if (!file || file.peek() != std::char_traits<char>::eof() || file.bad()) return false;
    return normalizeCRLF(existing) == normalizeCRLF(text);
}
} // namespace

void writeGeneratedFile(const std::filesystem::path& path, const std::string& text) {
    if (hasSameText(path, text)) return;

    std::string bytes;
    bytes.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            bytes += '\n';
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
        } else {
            bytes += text[i];
        }
    }

    // Batch files keep CRLF (.gitattributes: "*.bat text eol=crlf"); cmd.exe
    // misreads labels and goto in LF-only scripts.
    auto extension = path.extension().string();
    for (auto& ch : extension) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (extension == ".bat" || extension == ".cmd") {
        std::string crlf;
        crlf.reserve(bytes.size() + bytes.size() / 16);
        for (char ch : bytes) {
            if (ch == '\n') crlf += '\r';
            crlf += ch;
        }
        bytes.swap(crlf);
    }

    std::filesystem::path resolved;
    auto result = tc::internal::prepareOutputPath(
        path.empty() ? path : std::filesystem::absolute(path), resolved, nullptr);
    if (result) {
        result = tc::internal::atomicWrite(resolved, bytes.data(), bytes.size(), nullptr);
    }
    if (!result) throw std::runtime_error(result.message);
}

void removeBuildDirectory(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    if (!fs::is_symlink(dir)) {
        fs::remove_all(dir);
        return;
    }
    if (!fs::is_directory(dir)) return;  // dangling link, or a link to a file
    // directory_iterator follows the link once; remove_all on each entry
    // removes a nested symlink itself, not its target.
    for (const auto& entry : fs::directory_iterator(dir)) {
        fs::remove_all(entry.path());
    }
}

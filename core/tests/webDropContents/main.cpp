#include "tc/app/internal/tcWebDropFiles.h"
#include <iostream>
#include <iterator>

namespace {
std::string read(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
}
int main() {
    namespace fs = std::filesystem;
    using trussc::internal::WebDropFiles;
    using trussc::internal::webDropContentLimit;
    fs::path root;
    for (uint64_t attempt = 0; root.empty(); ++attempt) {
        const auto candidate = fs::temp_directory_path() /
            ("trussc-webDropContents-test-" + std::to_string(attempt));
        std::error_code error;
        if (fs::create_directory(candidate, error)) root = candidate;
        else if (error && error != std::errc::file_exists) {
            std::cerr << "FAIL: could not create test directory: " << error.message() << '\n';
            return 1;
        }
    }
    WebDropFiles first{root / "1", {}};
    WebDropFiles second{root / "2", {}};
    int failures = 0;
    auto check = [&](bool ok, const char* message) {
        if (!ok) { ++failures; std::cerr << "FAIL: " << message << '\n'; }
    };
    check(webDropContentLimit == 268435456, "existing 256 MiB bound");
    check(first.store(0, "日本語.png", "old", 3), "UTF-8 filename stored");
    check(first.store(1, "日本語.png", "new", 3), "duplicate name stored separately");
    check(first.files[0] != first.files[1] && read(first.files[0]) == "old" &&
        read(first.files[1]) == "new", "same-drop names do not overwrite contents");
    check(second.store(0, "日本語.png", "next", 4), "later drop stored");
    check(second.files[0] != first.files[0] && read(first.files[0]) == "old" &&
        read(second.files[0]) == "next", "later drop keeps old paths readable");
    check(!first.store(2, "large.png", nullptr, webDropContentLimit + 1), "oversized file omitted");
    check(!first.store(3, "missing.png", nullptr, 1), "missing bytes omitted");
    check(!first.store(4, "..", "", 0) && !first.store(5, "", "", 0), "invalid names omitted");
    check(first.store(6, "empty.txt", nullptr, 0), "empty file stored after failures");
    check(first.files.size() == 3 && fs::file_size(first.files.back()) == 0,
        "successful files retain input order, failures omitted");
    check(second.store(1, "../../outside.txt", "ok", 2) &&
        second.files.back().parent_path() == second.folder / "1", "only basename used");
    WebDropFiles blocked{first.files[0], {}};
    check(!blocked.store(0, "blocked.txt", "x", 1) && blocked.files.empty(), "write failure omitted");
    fs::remove_all(root);
    check(!fs::exists(first.files[0]) && !fs::exists(second.files[0]), "run cleanup removes copies");
    std::cout << "webDropContents: " << (failures ? "FAIL" : "PASS") << '\n';
    return failures ? 1 : 0;
}

#include "tc/utils/internal/tcBrowser.h"
#include "../../common/tcCoreTest.h"
#include <cstdio>

namespace {
int failures = 0;
int checks = 0;
void check(bool ok, const char* label) {
    ++checks;
    if (!ok) {
        std::printf("FAIL: launchBrowser: %s\n", label);
        ++failures;
    }
}
} // namespace

TC_CORE_TEST_MAIN() {
    using trussc::internal::browserUrlAllowed;
    const std::vector<std::string> defaults = {"http", "https"};
    for (const auto* url : {"http://x", "https://x", "HTTP://x", "hTtPs://x"}) {
        check(browserUrlAllowed(url, defaults), url);
    }
    for (const auto* url : {"file:///x", "javascript:alert(1)", "vscode://x",
            "ms-msdt:/x", "mailto:a@b", "C:\\Windows\\x.exe", "\\\\server\\share",
            "-x", "", "no scheme", "https://two words", " https://x", "https://x ",
            "1https://x", "ht_tp://x", ":x", "x://x", "https\t://x"}) {
        check(!browserUrlAllowed(url, defaults), url);
    }
    const std::vector<std::string> custom = {"FiLe", "VSCODE"};
    check(browserUrlAllowed("file:///x", custom), "explicit file");
    check(browserUrlAllowed("Vscode://x", custom), "explicit vscode");
    check(!browserUrlAllowed("https://x", custom), "list replaces defaults");
    check(!browserUrlAllowed("https://x", {}), "empty list");
    for (const auto* url : {"http://x", "file:///x", "vscode://x", "*://x"}) {
        check(!browserUrlAllowed(url, {"*"}), "no wildcard");
    }
    check(browserUrlAllowed("https://x", {"*", "HTTPS"}), "wildcard does not prevent explicit entry");
    check(!browserUrlAllowed("file:///x", {"file:"}), "list omits colon");
    check(browserUrlAllowed("ab+c-d.e2:x", {"AB+C-D.E2"}), "RFC scheme characters");
    check(browserUrlAllowed("https://x/a%20b", defaults), "encoded spaces");
    for (int c = 0; c <= 0x7f; ++c) {
        if (c > 0x1f && c != 0x7f) {
            continue;
        }
        const std::string url = std::string("https://x/") + static_cast<char>(c) + "end";
        check(!browserUrlAllowed(url, defaults), "control rejected anywhere");
        check(!browserUrlAllowed(url, {"https"}), "explicit scheme cannot bypass control rejection");
    }
    for (const auto* url : {"C:\\Windows\\x.exe", "c:/x", "\\\\server\\share", "-file:x",
            "file:///two words", "vscode://x\n", "1bad:x", "ht_tp:x"}) {
        check(!browserUrlAllowed(url, {"c", "file", "vscode", "1bad", "ht_tp", "*"}),
            "explicit list cannot bypass syntax validation");
    }
    std::string reason;
    check(!browserUrlAllowed("FILE:///x", defaults, &reason), "reason on disallowed scheme");
    check(reason.find("file") != std::string::npos &&
        reason.find("pass it in the schemes list to allow it") != std::string::npos,
        "refusal names lowercase scheme and hint");
    check(browserUrlAllowed("https://x", defaults, &reason) && reason.empty(), "success clears reason");
    std::printf("launchBrowser: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

#pragma once

#include "PromptInput.h"
#include <iostream>
#include <string>
#include <vector>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace trusscli {
inline auto confirmBuildFetch(bool yes) {
    return [yes](const std::vector<std::string>& missing) {
        std::cout << "Not in cache:\n";
        for (const auto& identity : missing) std::cout << "  " << identity << "\n";
        if (yes) return true;
#ifdef _WIN32
        const bool terminal = _isatty(_fileno(stdin));
#else
        const bool terminal = isatty(fileno(stdin));
#endif
        if (!terminal) {
            std::cerr << "Re-run with --yes, or use a terminal to approve the download.\n";
            return false;
        }
        for (;;) {
            std::cout << "Download now? [Y/n] " << std::flush;
            std::string answer;
            if (!readPromptLine(answer)) return false;
            if (answer.empty() || answer == "y" || answer == "Y") return true;
            if (answer == "n" || answer == "N") return false;
        }
    };
}
} // namespace trusscli

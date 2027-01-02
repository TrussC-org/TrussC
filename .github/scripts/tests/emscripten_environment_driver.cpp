// Environment selection only: the fixtures supply a bundled Python, so no
// executable lookup or child process is needed to exercise the production code.
#include "WebToolchain.h"
#include <iostream>

namespace projectOps {
std::string findExecutable(const std::string&) { return {}; }
}

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "same-toolchain") {
        std::cout << (sameWebToolchain(argv[2], argv[3]) ? "same" : "different");
        return 0;
    }
    if (argc != 2) return 2;
    std::cout << emscriptenSdk::Json(emscriptenSdk::environment(argv[1])).dump();
}

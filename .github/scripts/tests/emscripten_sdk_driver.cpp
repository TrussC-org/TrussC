#include "EmscriptenSdk.h"
#include "DownloadConsent.h"
#include "TrussCVersion.h"
#include "GeneratedFile.h"
#include <iostream>
#include <fstream>
#include <thread>

void writeGeneratedFile(const std::filesystem::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}
int main(int argc, char** argv) {
    try {
        const std::string command = argc > 1 ? argv[1] : "detect";
        if (command == "detect") std::cout << emscriptenSdk::detectToolchain();
        else if (command == "environment") std::cout << emscriptenSdk::Json(emscriptenSdk::environment(emscriptenSdk::detectToolchain())).dump();
        else if (command == "configure-python") {
            const auto detected = emscriptenSdk::detectToolchain();
            std::vector<std::string> args;
            for (int i = 2; i < argc; ++i) args.emplace_back(argv[i]);
            emscriptenSdk::configurePython(args, emscriptenSdk::environment(detected), detected);
            std::cout << emscriptenSdk::Json(args).dump();
        }
        else if (command == "cache") {
            std::vector<std::string> args;
            for (int i = 2; i < argc; ++i) args.emplace_back(argv[i]);
            return trusscVersion::cacheCommand(args);
        } else if (command == "mark") trusscVersion::markCachedUsed(emscriptenSdk::cachePath(emscriptenSdk::version()));
        else if (command == "pin") std::cout << emscriptenSdk::pin().dump();
        else if (command == "cancel-remove") {
            projectOps::CancelHandle cancel;
            std::jthread observer([&](std::stop_token stop) {
                while (!stop.stop_requested()) {
                    if (cancel.state() == projectOps::ProcessState::Running) {
                        cancel.requestStop();
                        return;
                    }
                    std::this_thread::yield();
                }
            });
            emscriptenSdk::worker("remove", emscriptenSdk::version(), {}, &cancel);
        }
        else if (command == "retarget-cache") {
            emscriptenSdk::acquire([&](const std::vector<std::string>&) {
                const auto alias = std::filesystem::path(std::getenv("TRUSSC_CACHE_DIR"));
                std::filesystem::remove(alias);
                std::filesystem::create_directory_symlink(argv[2], alias);
                return true;
            }, [](const std::string& text, projectOps::MessageKind) { std::cout << text; }, nullptr, false);
        }
        else if (command == "acquire") {
            const auto confirm = trusscli::confirmBuildFetch(argc > 2 && std::string(argv[2]) == "yes");
            emscriptenSdk::acquire(confirm, [](const std::string& text, projectOps::MessageKind) {
                std::cout << text;
            }, nullptr, false);
        } else return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}

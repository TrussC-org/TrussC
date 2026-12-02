#include "tc/utils/internal/tcBrowser.h"
#include <cerrno>
#include <future>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>

extern char** environ;

namespace trussc::internal {

bool openBrowserUrl(const std::string& url) {
    // The worker reports spawn acceptance immediately, then reaps off the UI thread.
    std::promise<bool> spawned;
    auto accepted = spawned.get_future();
    try {
        std::thread worker([url, spawned = std::move(spawned)]() mutable {
            pid_t child;
            char command[] = "xdg-open";
            char* argv[] = {command, const_cast<char*>(url.c_str()), nullptr};
            const int result = posix_spawnp(&child, command, nullptr, nullptr, argv, environ);
            spawned.set_value(result == 0);
            if (result == 0) {
                while (waitpid(child, nullptr, 0) == -1 && errno == EINTR) {
                }
            }
        });
        worker.detach();
        return accepted.get();
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace trussc::internal

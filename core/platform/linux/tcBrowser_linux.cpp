#include "tc/utils/internal/tcBrowser.h"
#include "tc/utils/tcThreadName.h"
#include "tc/utils/tcLog.h"
#include <cerrno>
#include <cstring>
#include <future>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>

extern char** environ;

namespace trussc::internal {

bool openBrowserUrl(const std::string& url) {
    // The worker reports spawn acceptance immediately, then reaps off the UI thread.
    std::promise<int> spawned;
    auto accepted = spawned.get_future();
    try {
        std::thread worker([url, spawned = std::move(spawned)]() mutable {
            setCurrentThreadName("tc-browser");
            pid_t child;
            char command[] = "xdg-open";
            char* argv[] = {command, const_cast<char*>(url.c_str()), nullptr};
            const int result = posix_spawnp(&child, command, nullptr, nullptr, argv, environ);
            spawned.set_value(result);
            if (result == 0) {
                while (waitpid(child, nullptr, 0) == -1 && errno == EINTR) {
                }
            }
        });
        worker.detach();
        const int result = accepted.get();
        if (result != 0) {
            logWarning("launchBrowser") << "xdg-open could not be started: " << std::strerror(result);
            return false;
        }
        return true;
    } catch (const std::exception& error) {
        logWarning("launchBrowser") << "Browser launch thread could not start: " << error.what();
        return false;
    }
}

} // namespace trussc::internal

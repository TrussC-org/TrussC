"""Headless Hub click/result paths with the real editor/process helpers (offline)."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipUnless(sys.platform.startswith('linux'), 'fake POSIX editor CLI')
class EditorOpen(unittest.TestCase):
    def test_background_open_and_repeated_banner(self):
        gui = (ROOT / 'tools/trusscli/src/hub/main.cpp').read_text(encoding='utf-8')
        worker = gui[gui.index('template <typename F>'):gui.index('bool hasSetupEnvironment')]
        click = gui[gui.index('    void openProjectAsync('):gui.index('    void launchSelect(')]
        failure = gui[gui.index('    void editorOpenFailed('):gui.index('    void savePreferences(')]
        poll = gui[gui.index('        if (openingFile.valid()'):gui.index('        if (openLog.valid()')]
        with tempfile.TemporaryDirectory(dir=ROOT, prefix='editor-test-') as temporary:
            scratch = Path(temporary)
            (scratch / 'code').write_text('''#!/bin/sh
printf '%s\n' "$@" > "$EDITOR_TEST/arguments"
printf entered > "$EDITOR_TEST/entered"
while [ ! -f "$EDITOR_TEST/release" ]; do sleep 0.01; done
exit 1
''', encoding='utf-8')
            (scratch / 'code').chmod(0o755)
            driver = scratch / 'test.cpp'
            driver.write_text(r'''
#include "IdeHelper.h"
#include "GeneratedFile.h"
#include "ProcessCapture.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <deque>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <thread>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <sys/syscall.h>
// Interpose only the fixture's execve call to hold a child before exec.
// The parent must return from observation before it can release this gate.
const char* execGate = nullptr;
extern "C" int execve(const char* path, char* const argv[], char* const env[]) noexcept {
    if (execGate) {
        const timespec pause{0, 1000000};
        while (access(execGate, F_OK) != 0) nanosleep(&pause, nullptr);
    }
    return static_cast<int>(syscall(SYS_execve, path, argv, env));
}
using Clock = std::chrono::steady_clock;
void setCurrentThreadName(const char*) {}
template<class F> void runOnMainThread(F) {} // UI scheduling is outside this headless fixture.
fs::path utf8ToPath(const std::string& path) { return path; }
namespace projectHub { std::string revealFolder(const fs::path&) { return {}; } }
void writeGeneratedFile(const fs::path& path, const std::string& text) { std::ofstream(path) << text; }
''' + worker + r'''
struct Hub {
    struct {
        std::string path;
        struct { bool hasIde = true; IdeType ide = IdeType::VSCode; } presets;
    } project;
    std::future<std::string> openingProject, openingFile;
    Clock::time_point openStarted{};
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    std::deque<std::pair<std::string, int>> pendingOpens;
    std::string editorWarning;
    bool changed = false;
    void redraw(int) {}
    const std::thread::id uiThread = std::this_thread::get_id();
    void log(const std::string&) { assert(std::this_thread::get_id() == uiThread); }
''' + click + failure + 'void update() {\n' + poll + '\n}\n};\n' + r'''
template<class F> void until(F condition) {
    while (!condition()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path scratch = argv[1];
    // Each observation reaps its helper and leaves no Hub-owned editor or
    // waiting thread. An inherited pipe writer would prevent EOF here.
    auto threads = [] {
        return std::distance(fs::directory_iterator("/proc/self/task"), fs::directory_iterator{});
    };
    const auto originalThreads = threads();
    projectOps::ProcessOptions options;
    options.inheritOutput = true;
    options.detachAfter = std::chrono::milliseconds(1);
    for (int attempt = 0; attempt < 6; ++attempt) {
        int descriptors[2];
        assert(pipe(descriptors) == 0);
        // Exercise a descriptor above the old launchDetached close-loop cap.
        struct rlimit limit;
        assert(getrlimit(RLIMIT_NOFILE, &limit) == 0);
        const int minimum = limit.rlim_cur > 70000 ? 70000 : 3;
        const int highWriter = fcntl(descriptors[1], F_DUPFD, minimum);
        assert(highWriter >= minimum);
        close(descriptors[1]);
        pid_t editor = -1;
        options.spawned = [&](int64_t pid) { editor = static_cast<pid_t>(pid); };
        const auto finished = scratch / ("finished-" + std::to_string(attempt));
        auto result = projectOps::runProcess({"/bin/sh", "-c",
            "while [ ! -f \"$1\" ]; do sleep 0.01; done; touch \"$2\"", "sh",
            (scratch / "finish").string(), finished.string()}, {}, options);
        assert(result.exitCode == 0 && editor > 0);
        assert(threads() == originalThreads);
        int status = 0;
        errno = 0;
        assert(waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD);
        close(highWriter);
        fcntl(descriptors[0], F_SETFL, O_NONBLOCK);
        char byte;
        assert(read(descriptors[0], &byte, 1) == 0);
        close(descriptors[0]);
    }
    std::ofstream(scratch / "finish") << "go";
    for (int attempt = 0; attempt < 6; ++attempt)
        until([&] { return fs::exists(scratch / ("finished-" + std::to_string(attempt))); });
    options.spawned = {};
    const auto gate = (scratch / "exec-release").string();
    execGate = gate.c_str();
    assert(projectOps::runProcess({"/bin/sh", "-c", "touch \"$1\"", "sh",
        (scratch / "exec-finished").string()}, {}, options).exitCode == 0);
    assert(!fs::exists(scratch / "exec-finished"));
    std::ofstream(gate) << "go";
    execGate = nullptr;
    until([&] { return fs::exists(scratch / "exec-finished"); });
    // Success also works, with no diagnostic to post.
    assert(projectOps::runProcess({"/bin/true"}, {}, options).exitCode == 0);
    Hub hub;
    hub.project.path = scratch.string();
    for (bool file : {false, false, true}) {
        fs::remove(scratch / "entered");
        fs::remove(scratch / "release");
        hub.editorWarning.clear(); // Dismiss previous banner, as the UI does.
        if (file) { hub.pendingOpens.emplace_back((scratch / "test.cpp").string(), 17); hub.update(); }
        else hub.openProjectAsync(IdeType::VSCode, false);
        // A handshake proves the handler returned before the CLI can finish;
        // no pass/fail threshold depends on scheduler speed.
        until([&] { return fs::exists(scratch / "entered"); });
        hub.update();
        assert(hub.editorWarning.empty());
        if (file) {
            std::ifstream arguments(scratch / "arguments");
            std::string text((std::istreambuf_iterator<char>(arguments)), {});
            assert(text.find("-g\n" + (scratch / "test.cpp").string() + ":17") != std::string::npos);
        }
        std::ofstream(scratch / "release") << "go";
        until([&] { hub.update(); return !hub.editorWarning.empty(); });
        assert(hub.editorWarning.find("exited with code 1") != std::string::npos);
        assert(hub.openStarted == Clock::time_point{});
        std::cout << "banner: " << hub.editorWarning << '\n';
    }
    fs::remove(scratch / "code");
    hub.editorWarning.clear();
    hub.openProjectAsync(IdeType::VSCode, false);
    until([&] { hub.update(); return !hub.editorWarning.empty(); });
    assert(hub.editorWarning.find("could not be started") != std::string::npos);
}
''', encoding='utf-8')
            exe = scratch / 'test'
            src = ROOT / 'tools/trusscli/src'
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-pthread',
                            '-Wall', '-Wextra', '-Werror', '-I', str(src), str(driver),
                            str(src / 'IdeHelper.cpp'), str(src / 'ProcessCapture.cpp'),
                            '-o', str(exe)], check=True)
            env = dict(os.environ, PATH=str(scratch), EDITOR_TEST=str(scratch))
            # Provide sleep without allowing a developer's real code shim onto PATH.
            (scratch / 'sleep').symlink_to('/bin/sleep')
            (scratch / 'touch').symlink_to('/bin/touch')
            subprocess.run([str(exe), str(scratch)], check=True, env=env, timeout=60)


if __name__ == '__main__':
    unittest.main()

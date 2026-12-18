#!/usr/bin/env python3
"""Linux exit-order regression. Run through tcbuild.sh; no native GUI needed.

Compile the complete production tcAppearance.cpp with counted native seams.
Unlike libstdc++'s trivial recursive_mutex destructor on this Linux target,
CheckedMutex destroys its pthread mutex, reproducing libc++'s exit check.
"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "core/include/tc/app/tcAppearance.cpp"

SHIM = r'''
#pragma once
#include "tc/app/internal/tcAppearance.h"
#include <cstdlib>
#include <mutex>
#include <vector>
struct CheckedMutex : std::recursive_mutex {
    ~CheckedMutex() {
        if (pthread_mutex_destroy(native_handle()) != 0) std::abort();
    }
};
#define TC_MUTEX CheckedMutex
namespace trussc {
class Window {
public:
    bool isOpen() const { return false; }
    Appearance getAppearance() const;
    void setAppearance(Appearance);
private:
    Appearance appearance_ = Appearance::Auto;
};
namespace Thread { inline void getMainThreadId() {} }
namespace internal {
struct AppOwnerScope { explicit AppOwnerScope(std::nullptr_t) {} };
inline std::vector<Window*> openWindows() { return {}; }
inline Window* currentWindow() { return nullptr; }
inline void dispatchAppearanceChanged(Appearance) {}
}
template<class F> void runOnMainThread(F work, internal::AppearanceToken token) {
    if (auto live = token.lock(); live && live->load()) work();
}
}
'''

PROBE = r'''
#include <TrussC.h>
#include <cstdio>
#include <string>
int starts = 0, stops = 0;
trussc::internal::AppearanceToken nativeToken;
namespace trussc::internal {
Appearance startNativeAppearanceWatcher(AppearanceToken token) {
    ++starts;
    nativeToken = token;
    return Appearance::Light;
}
void stopNativeAppearanceWatcher() noexcept {
    auto live = nativeToken.lock();
    if (!live || live->load()) std::_Exit(80); // invalidate before native detach
    ++stops;
}
void applyNativeWindowAppearance(Window&) {}
}
void verifyStopped() {
    if (starts == 0 || starts != stops || !nativeToken.expired()) std::_Exit(81);
    std::puts("watcher stopped exactly once per start; token released");
}
// Model prepareRuntimeExit's hook, which calls shutdownRuntime -> stop.
void runtimeExit() { trussc::internal::stopSystemAppearance(); }
int main(int argc, char** argv) {
    using namespace trussc::internal;
    if (argc != 3) return 2;
    std::atexit(verifyStopped);
    const std::string order = argv[1];
    if (order == "runtime-first" || order == "explicit-stop") std::atexit(runtimeExit);
    startSystemAppearance();
    if (order == "query-first") std::atexit(runtimeExit);
    if (order == "explicit-stop") {
        stopSystemAppearance();
        stopSystemAppearance();
        startSystemAppearance();
        stopSystemAppearance();
    }
    if (std::string(argv[2]) == "std-exit") std::exit(0);
    return 0;
}
'''


def main():
    if sys.platform != "linux":
        print("SKIP: destroyed-pthread-mutex seam requires Linux/libstdc++")
        return 0
    # Optional source argument allows running the identical probe against a
    # saved pre-fix implementation, without changing the working tree.
    source = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else SOURCE
    scratch = ROOT / ".build"
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="appearance-exit-", dir=scratch) as folder:
        folder = Path(folder)
        (folder / "TrussC.h").write_text(SHIM, encoding="utf-8")
        (folder / "probe.cpp").write_text(PROBE, encoding="utf-8")
        binary = folder / "probe"
        subprocess.run([
            os.environ.get("CXX", "g++"), "-std=c++20", "-pthread",
            "-I", str(folder), "-I", str(ROOT / "core/include"),
            "-I", str(SOURCE.parent), str(source), str(folder / "probe.cpp"),
            "-o", str(binary),
        ], check=True)
        failures = 0
        for order in ("runtime-first", "query-first", "explicit-stop", "query-only"):
            for ending in ("std-exit", "return"):
                result = subprocess.run([str(binary), order, ending], capture_output=True,
                                        text=True, encoding="utf-8", timeout=10)
                ok = result.returncode == 0 and "watcher stopped exactly once" in result.stdout
                print(f"{order} / {ending}: {'PASS' if ok else 'FAIL'} ({result.returncode})")
                if not ok:
                    print(result.stdout + result.stderr, end="")
                    failures += 1
        return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

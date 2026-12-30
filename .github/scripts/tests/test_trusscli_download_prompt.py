"""Hub download consent synchronization without a display or SDK download."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipUnless(shutil.which(os.environ.get('CXX', 'c++')), 'requires a C++ compiler')
class DownloadPromptTests(unittest.TestCase):
    def test_approval_cancel_close_and_reuse(self):
        source = r'''
#include "hub/DownloadPrompt.h"
#include <cassert>
#include <chrono>
#include <future>
#include <thread>
int main() {
    assert(gui2::sdkDownloadPercent("-- [download 42% complete]") == 42);
    assert(gui2::sdkDownloadPercent("-- [download 100% complete]") == 100);
    assert(gui2::sdkDownloadPercent("-- [download 0% complete]") == 0);
    assert(gui2::sdkDownloadPercent("-- [download 101% complete]") == -1);
    assert(gui2::sdkDownloadPercent("-- [download nope]") == -1);
    assert(gui2::sdkDownloadPercent("Unpacking Emscripten sdk...") == -1);
    gui2::DownloadPrompt prompt;
    const emscriptenSdk::DownloadInfo items{"6.0.2", 321060000, "1.6 GB", "cache"};
    assert(gui2::sdkDownloadSize(items) == "321 MB");
    assert(gui2::sdkDownloadSize({"v", 321500000, "", ""}) == "322 MB");
    gui2::SdkProgress progress;
    assert(progress.update("-- Downloading Emscripten SDK (1 of 2): sdk: http://127.0.0.1/sdk"));
    assert(!progress.unpacking && progress.archive == 1 && progress.count == 2);
    progress.percent = 100;
    assert(progress.update("-- Unpacking Emscripten SDK (1 of 2): sdk"));
    assert(progress.unpacking && progress.percent == 0);
    assert(progress.update("-- Downloading Emscripten SDK (3 of 3): python"));
    assert(!progress.unpacking && progress.archive == 3 && progress.count == 3);
    assert(!progress.update("-- Downloading Emscripten SDK (0 of 2): sdk"));
    assert(!progress.update("-- Downloading Emscripten SDK (3 of 2): sdk"));
    assert(!progress.update("-- Downloading Emscripten SDK (1 of 2)"));
    assert(!progress.update("-- [download 40% complete]"));
    auto waitPending = [&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!prompt.pending()) {
            assert(std::chrono::steady_clock::now() < deadline);
            std::this_thread::yield();
        }
        assert(prompt.pending()->location == items.location);
    };
    for (const bool approve : {true, false}) {
        prompt.reset();
        auto result = std::async(std::launch::async, [&] { return prompt.request(items); });
        waitPending();
        prompt.answer(approve);
        assert(result.get() == approve);
        assert(!prompt.pending());
    }
    prompt.reset();
    auto closing = std::async(std::launch::async, [&] { return prompt.request(items); });
    waitPending();
    prompt.cancel();
    assert(!closing.get());
    assert(!prompt.pending());
    // Stop may arrive before the operation reaches its request.
    assert(!prompt.request(items));
    prompt.reset();
    auto retry = std::async(std::launch::async, [&] { return prompt.request(items); });
    waitPending();
    prompt.answer(true);
    assert(retry.get());
}
'''
        with tempfile.TemporaryDirectory(prefix='hub-download-prompt-') as scratch:
            base = Path(scratch)
            cpp = base / 'main.cpp'
            binary = base / 'prompt'
            cpp.write_text(source, encoding='utf-8')
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-pthread',
                            '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'tools/trusscli/src'),
                            str(cpp), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)

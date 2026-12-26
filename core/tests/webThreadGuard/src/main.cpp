#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <atomic>
#include <cstdio>
#include <future>

namespace {
class Worker : public tc::Thread {
public:
    std::atomic<int> calls{0};
    ~Worker() override { waitForThread(); }
private:
    void threadedFunction() override { ++calls; }
};
} // namespace

TC_CORE_TEST_MAIN() {
    bool ok = true;
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    int errors = 0;
    int threadErrors = 0;
    int afterErrors = 0;
    int everyErrors = 0;
    auto listener = tc::getLogger().onLog.listen([&](tc::LogEventArgs& e) {
        if (e.level != tc::LogLevel::Error) return;
        ++errors;
        if (e.message.find("threads are not available on Web builds") == std::string::npos) return;
        threadErrors += e.message.find("Thread::startThread()") != std::string::npos;
        afterErrors += e.message.find("Node::callAfterAsync()") != std::string::npos;
        everyErrors += e.message.find("Node::callEveryAsync()") != std::string::npos;
    });
    int callbacks = 0;
    {
        Worker worker;
        tc::Node node;
        for (int attempt = 0; attempt < 3; ++attempt) {
            worker.startThread();
            ok &= !worker.isThreadRunning();
            ok &= worker.getThreadId() == std::thread::id{};
            worker.waitForThread(false);
            worker.stopThread();
            worker.waitForThread();
            // Rejected callbacks must be released, not retained in a task queue.
            auto marker = std::make_shared<int>(0);
            std::weak_ptr<int> weak = marker;
            ok &= node.callAfterAsync(0, [marker, &callbacks] { ++callbacks; }) == 0;
            ok &= node.callEveryAsync(0.001, [marker, &callbacks] { ++callbacks; }) == 0;
            marker.reset();
            ok &= weak.expired();
            node.cancelAsyncTimer(0);
            node.cancelAllAsyncTimers();
        }
        ok &= worker.calls == 0;
    }
    ok &= callbacks == 0;
    ok &= errors == 9 && threadErrors == 3 && afterErrors == 3 && everyErrors == 3;
#else
    // Native (and future pthread Web) paths still start real workers/timers.
    Worker worker;
    for (int attempt = 0; attempt < 3; ++attempt) {
        worker.startThread();
        worker.waitForThread(false);
        ok &= !worker.isThreadRunning();
    }
    ok &= worker.calls == 3;
    tc::Node node;
    node.cancelAsyncTimer(0);
    std::promise<void> afterDone;
    auto afterFuture = afterDone.get_future();
    auto afterId = node.callAfterAsync(0, [&] { afterDone.set_value(); });
    ok &= afterId != 0;
    ok &= afterFuture.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
    node.cancelAsyncTimer(afterId);
    std::atomic<int> ticks{0};
    std::promise<void> everyDone;
    auto everyFuture = everyDone.get_future();
    auto everyId = node.callEveryAsync(0.001, [&] {
        if (++ticks == 2) everyDone.set_value();
    });
    ok &= everyId != 0;
    ok &= everyFuture.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
    node.cancelAllAsyncTimers();
    ok &= ticks >= 2;
#endif
    std::printf("%s webThreadGuard\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

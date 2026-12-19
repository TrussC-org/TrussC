#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>
#if defined(_WIN32)
#include <tlhelp32.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif

using namespace std;
using namespace tc;
namespace {
int failures = 0, rounds = 200;
bool displayMode = false, completed = false;
fs::path imagePath, soundPath, fontPath, videoPath;
unique_ptr<Font> drawnFont;
shared_ptr<Window> retiringWindow;

int64_t processThreads() {
#if defined(_WIN32)
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return -1;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    int64_t count = 0;
    bool okay = Thread32First(snapshot, &entry) != FALSE;
    if (okay) do {
        if (entry.th32OwnerProcessID == GetCurrentProcessId()) ++count;
    } while (Thread32Next(snapshot, &entry));
    okay = okay && GetLastError() == ERROR_NO_MORE_FILES;
    CloseHandle(snapshot);
    return okay ? count : -1;
#elif defined(__APPLE__)
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) return -1;
    for (mach_msg_type_number_t i = 0; i < count; ++i)
        mach_port_deallocate(mach_task_self(), threads[i]);
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_t));
    return count;
#elif defined(__linux__)
    // Do not include a directory iterator's transient file descriptor in counters.
    ifstream status("/proc/self/status");
    string key;
    while (status >> key) {
        if (key == "Threads:") { int64_t count = -1; status >> count; return count; }
        string rest; getline(status, rest);
    }
    return -1;
#else
    return -1;
#endif
}

// No positive allowance: fixed inputs warm up in rounds 1 and 2, all owners
// are destroyed and workers joined before sampling. Even one retained object
// per remaining round is a regression. RSS and elapsed time are never asserted.
constexpr array<const char*, 12> labels = {
    "sokolBytes", "sokolAllocs", "nodes", "textures", "fbos", "threads",
    "workers", "active", "pending", "retainedBytes", "outstanding", "fontCacheBytes"
};
using Counters = array<int64_t, labels.size()>;
Counters counters() {
    const auto usage = internal::resourceLoadUsageForTests();
    return {getSokolMemoryBytes(), getSokolMemoryAllocs(), int64_t(getNodeCount()),
        int64_t(getTextureCount()), int64_t(getFboCount()), processThreads(),
        int64_t(internal::resourceLoadWorkersForTests()), int64_t(usage.active),
        int64_t(usage.pending), int64_t(usage.retainedBytes), int64_t(usage.outstanding),
        int64_t(Font::getTotalCacheMemoryUsage())};
}
bool countersOkay(const Counters& baseline, const Counters& last) {
    if (baseline[5] <= 0 || last[5] <= 0) return false;
    for (size_t i = 0; i < labels.size(); ++i)
        if (last[i] > baseline[i]) return false;
    // No in-flight resource work may be hidden by a nonzero baseline.
    for (size_t i = 6; i <= 10; ++i)
        if (baseline[i] != 0 || last[i] != 0) return false;
    return true;
}
bool checkThresholdRule() {
    Counters baseline{};
    baseline[5] = 2;
    if (!countersOkay(baseline, baseline)) return false;
    for (size_t i = 0; i < labels.size(); ++i) {
        auto grown = baseline;
        ++grown[i];
        if (countersOkay(baseline, grown)) return false;
    }
    auto unreadable = baseline;
    unreadable[5] = -1;
    if (countersOkay(unreadable, unreadable)) return false;
    auto unfinished = baseline;
    unfinished[6] = 1;
    return !countersOkay(unfinished, unfinished);
}
void settleLoads() {
    internal::waitForResourceLoadsForTests();
    internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
    internal::waitForResourceLoadsForTests();
}
bool asyncImageLoad() {
    Image image;
    int notifications = 0;
    bool success = false;
    auto listener = image.onLoad.listen([&](LoadResult& result) {
        ++notifications; success = result.ok() && isMainThread();
    });
    image.loadAsync(imagePath);
    settleLoads();
    return notifications == 1 && success && !image.isLoading() && image.isAllocated();
}
bool asyncSoundLoad() {
    SoundBuffer sound;
    int notifications = 0;
    bool success = false;
    auto listener = sound.onLoad.listen([&](LoadResult& result) {
        ++notifications; success = result.ok() && isMainThread();
    });
    sound.loadAsync(soundPath);
    settleLoads();
    return notifications == 1 && success && !sound.isLoading() && sound.numSamples > 0;
}
bool videoOpenClose() {
    VideoPlayer video;
    // This fixture contains HAP video and PCM audio. Disable device/hardware
    // decoding so the Linux headless path exercises the real software backend.
    video.setUseHwAccel(false);
    bool loaded = false;
#if defined(__linux__) && !defined(__ANDROID__)
    if (!displayMode) loaded = internal::VideoPlayerPlatformAccess::loadHeadlessForTests(video, videoPath);
    else
#endif
        loaded = video.load(videoPath).ok();
    const bool okay = loaded && video.getWidth() > 0 && video.getHeight() > 0;
    video.close();
    return okay && !video.isLoaded();
}
bool fboAllocateRelease() {
    Fbo fbo;
    fbo.allocate(32, 32);
    return fbo.isAllocated();
}
bool fontLoadDrawUnload() {
    // Release the Font after frame retirement. The shared atlas cache remains
    // intentionally warm and its bytes are included in the measured counters.
    drawnFont = make_unique<Font>();
    if (!drawnFont->load(fontPath, 18)) return false;
    drawnFont->drawString("A", 4, 24);
    return drawnFont->isLoaded() && drawnFont->getLoadedGlyphCount() > 0;
}
bool nodeTreeCreateDestroy() {
    auto root = make_shared<Node>();
    for (int i = 0; i < 8; ++i) {
        auto branch = make_shared<Node>();
        root->addChild(branch);
        for (int j = 0; j < 8; ++j) branch->addChild(make_shared<Node>());
    }
    return root->getChildCount() == 8;
}
bool hiddenWindowCreateDestroy() {
    WindowSettings settings;
    settings.setSize(32, 32).setTitle("Soak secondary").setVisible(false);
    auto window = createWindow(settings);
    const bool okay = window && window->isOpen() && !window->isVisible();
    if (window) window->close();
    retiringWindow = std::move(window);
    return okay;
}
bool meshUpload() {
    Mesh mesh;
    mesh.addVertex(0, 0, 0); mesh.addVertex(16, 0, 0); mesh.addVertex(0, 16, 0);
    mesh.addTriangle(0, 1, 2);
    mesh.uploadToGpu();
    return sg_query_buffer_state(mesh.getGpuVertexBuffer()) == SG_RESOURCESTATE_VALID;
}
struct Case { const char* name; bool (*operation)(); bool needsDisplay; };
constexpr array<Case, 8> cases = {{
    {"asyncImageLoad", asyncImageLoad, false}, {"asyncSoundLoad", asyncSoundLoad, false},
#if defined(__linux__) && !defined(__ANDROID__)
    {"videoOpenClose", videoOpenClose, false},
#else
    {"videoOpenClose", videoOpenClose, true},
#endif
    {"fboAllocateRelease", fboAllocateRelease, true},
    {"fontLoadDrawUnload", fontLoadDrawUnload, true},
    {"nodeTreeCreateDestroy", nodeTreeCreateDestroy, false},
    {"hiddenWindowCreateDestroy", hiddenWindowCreateDestroy, true},
    {"meshUpload", meshUpload, true}
}};

struct Harness {
    size_t index = 0;
    int run = 1, round = 0;
    bool operationsOkay = true, pendingSample = false;
    Counters baseline{};
    void advance() {
        if (run == 1) run = 2;
        else { run = 1; ++index; }
    }
    // Display samples are taken on the following update, after the preceding
    // draw/pass/commit and deferred window retirement have completed.
    void sample() {
        if (!pendingSample) return;
        if (retiringWindow && retiringWindow->isOpen()) return;
        retiringWindow.reset();
        drawnFont.reset();
        pendingSample = false;
        if (round == 2) baseline = counters();
        if (round != rounds) return;
        const auto last = counters();
        const bool okay = operationsOkay && countersOkay(baseline, last);
        printf("soak run=%d case=%s rounds=%d", run, cases[index].name, rounds);
        for (size_t i = 0; i < labels.size(); ++i) {
            const int64_t delta = last[i] - baseline[i];
            printf(" %s=%lld/%lld/%+lld", labels[i], (long long)baseline[i],
                   (long long)last[i], (long long)delta);
        }
        printf(" operations=%s %s\n", operationsOkay ? "PASS" : "FAIL", okay ? "PASS" : "FAIL");
        fflush(stdout);
        if (!okay) ++failures;
        round = 0; operationsOkay = true;
        advance();
    }
    bool step() {
        if (pendingSample) return true;
        if (index == cases.size()) { completed = true; return false; }
        if (cases[index].needsDisplay && !displayMode) {
            printf("soak run=%d case=%s SKIP (requires --display)\n", run, cases[index].name);
            advance();
            return true;
        }
        operationsOkay &= cases[index].operation();
        ++round; pendingSample = true;
        return true;
    }
};

struct SoakApp : App {
    Harness harness;
    void setup() override { setFps(1000); }
    void update() override {
        harness.sample();
        if (harness.index == cases.size()) { completed = true; exitApp(); }
    }
    void draw() override { harness.step(); }
    void cleanup() override { drawnFont.reset(); retiringWindow.reset(); }
};

bool fixtures() {
    // __FILE__ also works from the combined runner's bin/ and CI's app bundle.
    const fs::path root = fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path().parent_path();
    imagePath = root / "examples/input_output/imageLoaderExample/bin/data/images/transparency.png";
    soundPath = root / "examples/sound/soundPlayerExample/bin/data/beat_loop.wav";
    fontPath = root / "core/tests/renderTargetState/src/fixture.ttf";
    videoPath = root / "addons/tcxHap/tests/bin/data/sine_sowt.mov";
    for (const auto& path : {imagePath, soundPath, fontPath, videoPath}) {
        if (!fs::is_regular_file(path)) {
            fprintf(stderr, "Missing soak fixture: %s\n", path.string().c_str()); return false;
        }
    }
    return true;
}
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const string arg = argv[i];
        if (arg == "--display") displayMode = true;
        else if (arg == "--rounds" && i + 1 < argc) {
            const string value = argv[++i];
            const auto result = from_chars(value.data(), value.data() + value.size(), rounds);
            if (result.ec != errc{} || result.ptr != value.data() + value.size() || rounds < 3) return 2;
        } else { fprintf(stderr, "Usage: soakTest [--display] [--rounds N>=3]\n"); return 2; }
    }
    if (!checkThresholdRule()) { fprintf(stderr, "Soak threshold self-check failed\n"); return 1; }
    if (!fixtures()) return 1;
    setLogLevel(LogLevel::Warning);
    getMainThreadId();
    internal::appRunToken() = make_shared<atomic<bool>>(true);
    // Initialize the process-lifetime reaper before any case's warm-up.
    settleLoads();
#if defined(__APPLE__)
    // task_threads counts OS workers too. The loader's Foundation autorelease
    // pool can start lazy runtime workers after the first two loads (even PNG
    // uses this pool). Rehearse the image case once before either measured run.
    // TrussC workers are joined by settleLoads; keep zero allowances below so
    // continued growth still fails. Use operations, never a timed delay.
    for (int i = 0; i < rounds; ++i) {
        if (!asyncImageLoad()) {
            fprintf(stderr, "Soak image warm-up failed\n"); return 1;
        }
    }
#endif
    printf("soak counters: round2/roundN/delta; positive deltas fail; two runs; heap outside Sokol is not tracked\n");
    if (displayMode) {
        WindowSettings settings;
        settings.setSize(64, 64).setTitle("Resource soak");
        return tcCoreTest::runDisplayTest<SoakApp>(settings, failures, [] {
            if (!completed) { fprintf(stderr, "Soak interrupted before completion\n"); ++failures; }
        });
    }
    Harness harness;
    while (harness.step()) harness.sample();
    return failures ? 1 : 0;
}

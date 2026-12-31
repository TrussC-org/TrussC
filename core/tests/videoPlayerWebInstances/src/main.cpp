#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>
#include <memory>

namespace {
#ifdef __EMSCRIPTEN__
int failures = 0;
bool completed = false;
void check(const char* label, bool passed) {
    std::printf("videoPlayerWebInstances %s: %s\n", label, passed ? "PASS" : "FAIL");
    if (!passed) ++failures;
}
class PlayersApp : public tc::App {
    std::unique_ptr<tc::VideoPlayer> a;
    tc::VideoPlayer b;
    int stage = 0;
    double deadline = 0;
    float aStart = 0, bStart = 0;
    void setup() override {
        EM_ASM({ Module.tcMakePlayerFixtures(); });
        const double fixtureDeadline = emscripten_get_now() + 30000;
        while (!EM_ASM_INT({ return Module.tcPlayerFixtures || 0; }) &&
               emscripten_get_now() < fixtureDeadline) emscripten_sleep(10);
        check("local browser fixtures", EM_ASM_INT({ return Module.tcPlayerFixtures === 1; }));
        if (failures) { tc::exitApp(1); return; }
        a = std::make_unique<tc::VideoPlayer>();
        check("first load", bool(a->load("/a.webm")));
        a->setVolume(0);
        a->setLoop(true);
        a->play();
        check("second load", bool(b.load("/b.webm")));
        b.setVolume(0);
        b.setLoop(true);
        b.play();
        check("independent dimensions", a->getWidth() == 32 && a->getHeight() == 16 &&
            b.getWidth() == 16 && b.getHeight() == 32);
        aStart = a->getPos(); bStart = b.getPos();
        deadline = emscripten_get_now() + 15000;
    }
    void update() override {
        if (failures || emscripten_get_now() > deadline) {
            check("bounded browser progress", false);
            tc::exitApp(1);
            return;
        }
        if (a) a->update();
        b.update();
        if (stage == 0 && a->getPos() > aStart && b.getPos() > bStart) {
            check("both players advance", true);
            a->setPaused(true); b.setPaused(true);
            a->setPos(0.25f); b.setPos(0.65f);
            a->setSpeed(0.5f); b.setSpeed(1.5f);
            a->setVolume(0.2f); b.setVolume(0.8f);
            a->setLoop(false);
            stage = 1;
        } else if (stage == 1 && a->getPos() > 0.20f && a->getPos() < 0.30f &&
                   b.getPos() > 0.60f && b.getPos() < 0.70f &&
                   EM_ASM_INT({
                       return Array.from(Module.tcVideoPlayers.values()).every(
                           state => !state.video.seeking && state.video.readyState >= 2);
                   })) {
            check("independent seek", true);
            check("independent controls", EM_ASM_INT({
                const states = Array.from(Module.tcVideoPlayers.values());
                const av = states[0].video; const bv = states[1].video;
                return Math.abs(av.volume - 0.2) < 0.001 && Math.abs(bv.volume - 0.8) < 0.001 &&
                    av.playbackRate === 0.5 && bv.playbackRate === 1.5 &&
                    !av.loop && bv.loop && av.paused && bv.paused;
            }));
            stage = 2;
        } else if (stage == 3 && b.getPos() > bStart) {
            check("survivor advances after other destructor", true);
            b.stop();
            check("stop rewinds survivor", b.getPos() == 0);
            b.close(); b.close();
            check("all elements released", EM_ASM_INT({ return Module.tcVideoPlayers.size === 0; }));
            completed = true;
            tc::exitApp(failures ? 1 : 0);
        }
    }
    void draw() override {
        tc::clear(0);
        if (a) a->draw(0, 0);
        b.draw(48, 0);
        if (stage != 2) return;
        const auto* ap = a->getPixels().getData();
        const auto* bp = b.getPixels().getData();
        check("distinct decoded pixels", ap && bp && ap[0] > 200 && ap[2] < 40 &&
            bp[2] > 200 && bp[0] < 40);
        // Read back the actual drawable textures through an Fbo.
        tc::Fbo fbo;
        fbo.allocate(80, 40);
        fbo.begin();
        tc::clear(0);
        a->draw(0, 0); b.draw(48, 0);
        fbo.end();
        tc::Pixels rendered;
        check("GPU readback", fbo.readPixels(rendered));
        const auto* data = rendered.getData();
        const size_t redOffset = (8 * 80 + 8) * 4;
        const size_t blueOffset = (8 * 80 + 56) * 4;
        check("independent GPU draw", data && data[redOffset] > 200 &&
            data[redOffset + 2] < 40 && data[blueOffset + 2] > 200 && data[blueOffset] < 40);
        tc::VideoPlayer moved(std::move(b));
        b = std::move(moved);
        check("move retains live handle", b.isLoaded() && !moved.isLoaded());
        a.reset();
        check("one live element after destructor", EM_ASM_INT({ return Module.tcVideoPlayers.size === 1; }));
        bStart = b.getPos();
        b.setVolume(0); // Permit autoplay again after checking the volume setters.
        b.play();
        stage = 3;
    }
};
#endif
} // namespace

TC_CORE_TEST_MAIN(int, char**) {
#ifdef __EMSCRIPTEN__
    tc::WindowSettings settings;
    settings.setSize(160, 120).setHighDpi(false).setSampleCount(1);
    return tcCoreTest::runDisplayTest<PlayersApp>(settings, failures, [] {
        check("browser scenario completed", completed);
    });
#else
    std::puts("SKIP: videoPlayerWebInstances requires a Web browser");
    return 0;
#endif
}

#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstring>
using namespace tc;
namespace {
int failures = 0;
bool completed = false;
void check(const char* label, bool ok) {
    std::printf("%s scene3D: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
struct Driver : Node { using Node::drawChildren; };
struct Paint : RectNode {
    int draws = 0;
    std::vector<float> eyes;
    void draw() override {
        ++draws;
        eyes.push_back(getCameraPos().x);
        // PBR mesh / sgl line / PBR mesh in written order.
        Material material;
        material.setBaseColor(0, 0, 0).setEmissive(1, 0, 0).setEmissiveStrength(1);
        setMaterial(material);
        drawBox(-10, 0, 0, 8, 12, 2);
        clearMaterial();
        setColor(0, 1, 0);
        setStrokeWeight(3);
        drawLine(-3, 0, 0, 3, 0, 0);
        material.setEmissive(0, 0, 1);
        setMaterial(material);
        drawBox(10, 0, 0, 8, 12, 2);
        clearMaterial();
    }
};
std::shared_ptr<CameraNode> camera(Rect viewport = Rect(0, 0, 1, 1)) {
    auto result = std::make_shared<CameraNode>();
    result->setPos(0, 0, 50);
    result->setOrtho(32, 1, 100);
    result->setViewportNormalized(viewport);
    result->setClearColor(Color(0, 0, 0, 1));
    return result;
}
void pixel(Fbo& fbo, int x, int y, int channel, const char* label, int expected = 255) {
    std::vector<unsigned char> bytes(fbo.getWidth() * fbo.getHeight() * 4);
    check("readPixels", fbo.readPixels(bytes.data()));
    const int offset = (y * fbo.getWidth() + x) * 4;
    std::printf("pixel %d,%d = %u,%u,%u,%u\n", x, y,
        bytes[offset], bytes[offset+1], bytes[offset+2], bytes[offset+3]);
    check(label, std::abs(int(bytes[offset + channel]) - expected) <= 2 && bytes[offset + (channel + 1) % 3] < 10 &&
        bytes[offset + (channel + 2) % 3] < 10);
}
class SceneApp : public App {
    int frame_ = 0;
    Light light_;
public:
    void setup() override {
        // Isolate emissive probes from the framework's default lighting.
        light_.setDirectional(0, 0, -1);
        light_.setDiffuse(0, 0, 0); light_.setAmbient(0, 0, 0); light_.setSpecular(0, 0, 0);
        addLight(light_);
    }
    void draw() override {
        if (frame_++ != 0) { completed = true; exitApp(); return; }
        auto driver = std::make_shared<Driver>();
        auto scene = std::make_shared<Scene3D>();
        auto paint = std::make_shared<Paint>();
        paint->setRect(-16, -16, 32, 32);
        paint->enableEvents();
        driver->addChild(scene);
        scene->addChild(paint);
        auto left = camera(Rect(0, 0, 0.5f, 1));
        auto right = camera(Rect(0.5f, 0, 0.5f, 1));
        scene->addChild(left); scene->addChild(right);
        scene->addChild(camera()); // Unregistered: must not clear or open a pass.
        scene->addCamera(left); scene->addCamera(right);
        scene->addCamera(left); scene->addCamera(nullptr);
        scene->setPos(900, 800, 700); scene->setRot(1); scene->setScale(0);
        check("world coordinates ignore scene transform", paint->localToGlobal(Vec3(0, 0, 0)) == Vec3(-16, -16, 0));
        // Keep the geometry centered; its RectNode hit area is offset locally.
        paint->setPos(0, 0, 0);
        Fbo canvas;
        canvas.allocate(128, 32);
        canvas.begin(0, 0, 0);
        driver->drawChildren();
        canvas.end();
        check("once per registered camera, duplicate and null ignored", paint->draws == 2);
        // Unit emission becomes 231 after the PBR shader's ACES/sRGB transform,
        // matching the existing render-regression emissive probes (tolerance 2).
        for (int offset : {0, 64}) {
            pixel(canvas, offset + 22, 16, 0, "PBR before line in both cameras", 231);
            pixel(canvas, offset + 32, 16, 1, "sgl line in both cameras");
            pixel(canvas, offset + 42, 16, 2, "PBR after line in both cameras", 231);
        }
        // Screen contexts must both pick, even though the child stamp is the last view.
        clear(0, 0, 0);
        driver->drawChildren();
        const auto size = internal::targetLogicalSize();
        check("left screen view picks", driver->findHitNodeFromScreen(size.x / 4, size.y / 2).node == paint);
        check("right screen view picks", driver->findHitNodeFromScreen(3 * size.x / 4, size.y / 2).node == paint);
        auto& window = internal::currentWindowContext();
        for (float x : {size.x / 4, 3 * size.x / 4}) {
            window.mouseX = x + 4; window.mouseY = size.y / 2 - 4;
            check("mouse getters use screen view under pointer",
                std::abs(paint->getMouseX() - 2) < 0.001f && std::abs(paint->getMouseY() - 2) < 0.001f);
        }
        right->setX(10);
        driver->drawChildren();
        window.mouseX = size.x / 4; window.mouseY = size.y / 2;
        window.pmouseX = 3 * size.x / 4; window.pmouseY = size.y / 2;
        check("previous pointer selects its own viewport camera",
            std::abs(paint->getMouseX()) < 0.001f && std::abs(paint->getPMouseX() - 10) < 0.001f);
        right->setX(0);
        auto offscreen = camera();
        Fbo texture;
        texture.allocate(64, 32);
        offscreen->setFbo(texture);
        scene->addCamera(offscreen);
        driver->drawChildren();
        check("Fbo last view does not hide screen picks", driver->findHitNodeFromScreen(size.x / 4, size.y / 2).node == paint);
        scene->removeCamera(left); scene->removeCamera(right);
        driver->drawChildren();
        check("Fbo only world cannot be hit on screen", !driver->findHitNodeFromScreen(size.x / 2, size.y / 2).hit());
        // Display the borrowed Fbo through the existing TextureNode API.
        auto image = std::make_shared<TextureNode>(texture);
        image->setSize(64, 32);
        auto images = std::make_shared<Driver>(); images->addChild(image);
        canvas.begin(0, 0, 0); setupScreenOrtho(); images->drawChildren(); canvas.end();
        pixel(canvas, 32, 16, 1, "camera Fbo shown by TextureNode");
        // Nested worlds run once per outer camera, without multiplying the world pose.
        auto nested = std::make_shared<Scene3D>();
        nested->setPos(500, 500); nested->setRot(1);
        auto inner = camera(); inner->setFbo(texture);
        nested->addCamera(inner);
        auto innerPaint = std::make_shared<Paint>(); nested->addChild(innerPaint);
        scene->addChild(nested);
        scene->removeCamera(offscreen); scene->addCamera(left); scene->addCamera(right);
        canvas.begin(0, 0, 0); driver->drawChildren(); canvas.end();
        check("nested scene repeated for each outer camera", innerPaint->draws == 2);
        pixel(texture, 32, 16, 1, "nested scene pixel");
        // Registration order is independent of tree order.
        left->setPos(1, 0, 50); right->setPos(2, 0, 50);
        paint->eyes.clear();
        canvas.begin(0, 0, 0); driver->drawChildren(); canvas.end();
        check("registration order", paint->eyes == std::vector<float>({1, 2}));
        scene->removeCamera(left); scene->removeCamera(right);
        int warnings = 0;
        auto listener = getLogger().onLog.listen([&](const LogEventArgs& e) {
            if (e.message == "[Scene3D] no registered camera; subtree skipped") ++warnings;
        });
        int before = paint->draws;
        canvas.begin(0, 0, 1); driver->drawChildren(); driver->drawChildren(); canvas.end();
        pixel(canvas, 32, 16, 2, "no camera draws nothing");
        check("empty warning gated and children skipped", warnings == 1 && paint->draws == before);
        check("removed cameras cannot leave stale hits", !driver->findHitNodeFromScreen(32, 16).hit());
        scene->addCamera(left); scene->removeCamera(left);
        canvas.begin(); driver->drawChildren(); canvas.end();
        check("empty warning repeats after registration state change", warnings == 2);
    }
};
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc < 2 || std::strcmp(argv[1], "--gpu-check") != 0) {
        std::puts("SKIP: use --gpu-check for Scene3D pixel tests"); return 0;
    }
    WindowSettings settings; settings.setSize(128, 64);
    return tcCoreTest::runDisplayTest<SceneApp>(settings, failures, [] { check("completed", completed); });
}

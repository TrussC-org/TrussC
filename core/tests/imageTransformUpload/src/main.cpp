#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>
#include <cstring>

using namespace tc;

namespace {
int failures = 0;
bool completed = false;
void check(bool ok, const char* label) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
class TransformApp : public App {
    Image image_;
    Fbo target_;
    void expectPixels() {
        target_.allocate(image_.getWidth(), image_.getHeight());
        target_.begin(0, 0, 0, 0);
        setColor(1.0f);
        image_.draw(0, 0);
        target_.end();
        std::vector<unsigned char> bytes(image_.getPixels().getTotalBytes());
        check(target_.readPixels(bytes.data()), "transform FBO readback succeeds");
        check(std::memcmp(bytes.data(), image_.getPixels().getData(), bytes.size()) == 0,
              "draw sees transformed pixels without update");
    }
public:
    void setup() override {
        // Covers uploads before a render pass, and the exact allocate/resize
        // sequence from the Decision (all-zero CPU buffer).
        image_.allocate(16, 16, 4);
        image_.resize(192, 192);
        expectPixels();
    }
    void draw() override {
        if (completed) return;
        for (bool mipmaps : {false, true}) {
            image_.allocate(4, 4, 4, mipmaps);
            for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x)
                image_.setColor(x, y, Color(x < 2 ? 1.0f : 0.0f, y < 2 ? 1.0f : 0.0f, 0, 1));
            image_.resize(8, 8);
            expectPixels();
            image_.halve();
            expectPixels();
            image_.crop(1, 1, 2, 2);
            expectPixels();
            image_.mirror(true, true);
            expectPixels();
            // If update() attempted another upload it would copy the altered
            // CPU buffer. A synchronized transform must leave dirty_ false.
            image_.getPixels().setColor(0, 0, Color(0, 0, 1, 1));
            image_.update();
            target_.begin(0, 0, 0, 0);
            setColor(1.0f);
            image_.draw(0, 0);
            target_.end();
            unsigned char bytes[16]{};
            check(target_.readPixels(bytes), "post-transform update readback succeeds");
            check(bytes[2] == 0, "update after transform is a no-op");
            image_.setDirty();
            image_.update();
            expectPixels();
        }
        completed = true;
        exitApp();
    }
};
} // namespace
TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc <= 1 || std::strcmp(argv[1], "--gpu-check") != 0) {
        std::printf("SKIP: imageTransformUpload needs --gpu-check and a display\n");
        return 0;
    }
    WindowSettings settings;
    settings.setSize(32, 32);
    settings.setHighDpi(false);
    return tcCoreTest::runDisplayTest<TransformApp>(settings, failures, [] {
        check(completed, "all transforms completed");
    });
}

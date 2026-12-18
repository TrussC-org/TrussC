    // Fixed-size camera destination keeps probes independent of window DPI.
    Fbo cameraCanvas_;
    bool drawCameraNodeScene() {
        if (name().rfind("cameraNode", 0) != 0) return false;
        if (is("cameraNodeCurrent")) {
            const auto size = internal::targetLogicalSize();
            auto inherited = scopedViewport(Rect(10, 10, 64, 32));
            setCameraPos(3, 4, 5);
            enableDepthTest();
            const auto parentCamera = internal::currentTarget().camera;
            CameraNode current;
            current.setPos(0, 0, 10);
            current.setOrtho(size.y, 1, 100);
            current.setClearColor(Color(0, 0, 0, 1));
            {
                auto pass = current.scopedView();
                check(name()+" active on full current destination", pass.active() &&
                    internal::currentTarget().viewport.x == 0 && getViewportWidth() == int(size.x));
                if (pass.active()) { setColor(1, 0, 0); drawRect(-8, -8, 16, 16); }
            }
            const auto& restored = internal::currentTarget();
            check(name()+" restore parent camera viewport and enabled depth", restored.camera.currentCameraContext == parentCamera.currentCameraContext &&
                getCameraPos() == Vec3(3, 4, 5) && restored.viewportLogicalOrigin == Vec2(10, 10) && isDepthTestEnabled());
            setupScreenOrtho();
            setColor(0, 1, 0); drawRect(0, 0, 8, 8);
            return true;
        }
        const bool tiles = is("cameraNodeTiles");
        const int canvasWidth = tiles ? 127 : 128, canvasHeight = tiles ? 65 : 64;
        const int samples = tiles ? 4 : 1;
        if (!cameraCanvas_.isAllocated() || cameraCanvas_.getWidth() != canvasWidth ||
            cameraCanvas_.getHeight() != canvasHeight || cameraCanvas_.getSampleCount() != samples)
            cameraCanvas_.allocate(canvasWidth, canvasHeight, samples);
        {
            const Color blue(0, 0, 1, 1);
            internal::RenderPassScope initial(cameraCanvas_, &blue);
        }
        const auto parentCamera = internal::currentTarget().camera;
        const auto parentViewport = internal::currentTarget().viewport;
        const bool parentDepth = isDepthTestEnabled();
        const auto parentScissor = internal::currentTarget().currentScissor;
        const Mat4 parentModel = internal::currentTarget().currentMatrix;
        CameraNode camera;
        camera.setFbo(cameraCanvas_);
        camera.setPos(0, 0, is("cameraNodeSingle") ? 80 : 10);
        if (!is("cameraNodeSingle")) camera.setOrtho(64, 1, 100);
        auto box = [](Color color, float z = 0) {
            setColor(color);
            auto matrix = scopedMatrix();
            translate(0, 0, z);
            drawRect(-8, -8, 16, 16);
        };
        if (is("cameraNodeProjection")) {
            for (int stage = 0; stage < 4; ++stage) {
                camera.setViewportNormalized(Rect(float(stage) / 4, 0, 0.25f, 1));
                camera.setPos(stage == 1 ? 5 : 0, 0, 10);
                camera.setProjection(Mat4::frustum(-1, 3, -4, 4, 1, 100));
                if (stage == 2) camera.setPerspective(TAU / 4, 1, 100);
                if (stage == 3) {
                    camera.setMatrices(Mat4::lookAt(Vec3(0, 0, 10), Vec3(0, 0, 0), Vec3(0, 1, 0)),
                        Mat4::perspective(TAU / 4, 0.5f, 1, 100));
                    camera.setPos(999, 999, 999);
                }
                auto pass = camera.scopedView();
                check(name()+" stage active", pass.active());
                if (pass.active()) { setColor(1, 0, 0); drawRect(-1, -1, 2, 2); }
            }
        } else if (is("cameraNodeTiles")) {
            for (int y = 0; y < 2; ++y) for (int x = 0; x < 3; ++x) {
                camera.setViewportNormalized(Rect(float(x) / 3, float(y) / 2, 1.0f / 3, 0.5f));
                camera.setClearColor(Color(float(x == 0), float(x == 1), float(y)));
                auto pass = camera.scopedView();
                check(name()+" tile active", pass.active());
            }
        } else if (is("cameraNodeSplit")) {
            camera.setViewportNormalized(Rect(0, 0, 0.5f, 1));
            camera.setClearColor(Color(1, 0, 0));
            { auto pass = camera.scopedView(); check(name()+" left active", pass.active()); }
            camera.setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
            camera.setClearColor(Color(0, 1, 0));
            { auto pass = camera.scopedView(); check(name()+" right active", pass.active()); }
        } else if (is("cameraNodeParent")) {
            auto rig = std::make_shared<Node>();
            auto child = std::make_shared<CameraNode>();
            child->setFbo(cameraCanvas_); child->setPos(0, 0, 10); child->setOrtho(64, 1, 100);
            rig->addChild(child);
            child->setViewportNormalized(Rect(0, 0, 0.5f, 1));
            { auto pass = child->scopedView(); if (pass.active()) box(Color(1, 0, 0)); }
            rig->setPos(20, 0, 0); rig->setScale(2, 3, 4);
            child->setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
            { auto pass = child->scopedView();
              if (pass.active()) { check(name()+" moving lighting eye", getCameraPos() == Vec3(20, 0, 40)); translate(20, 0, 0); box(Color(0, 1, 0)); } }
        } else if (is("cameraNodeDirect")) {
            camera.setPos(999, 999, 999);
            camera.setMatrices(Mat4::lookAt(Vec3(0, 0, 10), Vec3(0, 0, 0), Vec3(0, 1, 0)),
                               Mat4::ortho(-64, 64, -32, 32, 1, 100));
            auto pass = camera.scopedView();
            if (pass.active()) { check(name()+" direct lighting eye", getCameraPos() == Vec3(0, 0, 10)); box(Color(1, 0, 0)); }
        } else if (is("cameraNodeExpired")) {
            int warnings = 0;
            auto listener = getLogger().onLog.listen([&](const LogEventArgs& e) {
                if (e.level == LogLevel::Warning && e.message.find("[CameraNode] borrowed Fbo") == 0) ++warnings;
            });
            { Fbo expired; camera.setFbo(expired); }
            for (int i = 0; i < 2; ++i) { auto pass = camera.scopedView(); check(name()+" expired inactive", !pass.active()); }
            check(name()+" warning once", warnings == 1);
        } else if (is("cameraNodeDepth")) {
            // First two thirds retain depth when clearing is disabled; the
            // last third clears both color and depth before the farther box.
            for (int side = 0; side < 3; ++side) {
                camera.setViewportNormalized(Rect(float(side) / 3, 0, 1.0f / 3, 1));
                camera.enableClear();
                { auto pass = camera.scopedView(); if (pass.active()) box(Color(1, 0, 0), 2); }
                if (side < 2) camera.disableClear();
                { auto pass = camera.scopedView(); if (pass.active()) box(Color(0, 1, 0), -2); }
            }
            camera.setViewportNormalized(Rect(0, 0, 1.0f / 3, 1));
            camera.disableClear();
            { auto pass = camera.scopedView(); if (pass.active()) box(Color(0, 0, 1), -4); }
        } else {
            auto pass = camera.scopedView();
            check(name()+" active", pass.active());
            if (pass.active()) box(Color(1, 0, 0));
        }
        const auto& restored = internal::currentTarget();
        check(name()+" restore camera viewport depth scissor model", restored.camera.currentCameraContext == parentCamera.currentCameraContext &&
            restored.camera.currentViewMatrix.m[0] == parentCamera.currentViewMatrix.m[0] &&
            restored.camera.cameraPosition == parentCamera.cameraPosition && restored.viewport.x == parentViewport.x &&
            restored.viewport.w == parentViewport.w && isDepthTestEnabled() == parentDepth &&
            restored.currentScissor.x == parentScissor.x && restored.currentScissor.active == parentScissor.active &&
            restored.currentMatrix.m[3] == parentModel.m[3]);
        setColor(1, 1, 1);
        cameraCanvas_.draw(0, 0);
        return true;
    }
    void assertCameraNodeAlpha() {
        if (is("cameraNodeTiles")) {
            std::array<unsigned char, 127 * 65 * 4> pixels{};
            bool tiled = cameraCanvas_.readPixels(pixels.data());
            for (int y = 0; y < 65; ++y) for (int x = 0; x < 127; ++x) {
                const int column = x < 42 ? 0 : x < 85 ? 1 : 2;
                const int row = y < 33 ? 0 : 1;
                const int i = (y * 127 + x) * 4;
                tiled = tiled && pixels[i] == (column == 0 ? 255 : 0) &&
                    pixels[i+1] == (column == 1 ? 255 : 0) && pixels[i+2] == row * 255 && pixels[i+3] == 255;
            }
            check(name()+" every MSAA pixel matches tile including shared and outer edges", tiled);
        }
        if (is("cameraNodeSingle")) {
            std::array<unsigned char, 128 * 64 * 4> pixels{};
            check(name()+" own clear is transparent RGBA", cameraCanvas_.readPixels(pixels.data()) &&
                pixels[(4 * 128 + 4) * 4] == 0 && pixels[(4 * 128 + 4) * 4 + 3] == 0);
        }
    }
    bool assertCameraNodeScene(const Pixels& pixels, bool offscreen, const std::string& label, float s) {
        if (name().rfind("cameraNode", 0) != 0) return false;
        if (is("cameraNodeProjection")) {
            expect(pixels, offscreen, label+" lens shift", 8, 32, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" node moves shifted view", 36, 32, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" perspective restored", 80, 32, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" direct ignores pose", 112, 32, {255,0,0,255}, s, 0);
            for (int x : {16, 40, 72, 104})
                expect(pixels, offscreen, label+" exterior "+std::to_string(x), x, 32, {0,0,0,255}, s, 0);
        } else if (is("cameraNodeCurrent")) {
            expect(pixels, offscreen, label+" current destination geometry", pixels.getWidth() / s / 2, pixels.getHeight() / s / 2, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" parent viewport drawing restored", 12, 12, {0,255,0,255}, s, 0);
        } else if (is("cameraNodeTiles")) {
            expect(pixels, offscreen, label+" right bottom edge", 126, 64, {0,0,255,255}, s, 0);
            expect(pixels, offscreen, label+" shared corner", 84, 32, {0,255,0,255}, s, 0);
        } else if (is("cameraNodeSplit")) {
            expect(pixels, offscreen, label+" first camera retained", 16, 32, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" second camera", 96, 32, {0,255,0,255}, s, 0);
        } else if (is("cameraNodeParent")) {
            expect(pixels, offscreen, label+" original pose", 32, 32, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" moved parent pose", 96, 32, {0,255,0,255}, s, 0);
        } else if (is("cameraNodeExpired")) {
            expect(pixels, offscreen, label+" expired target not cleared", 64, 32, {0,0,255,255}, s, 0);
        } else if (is("cameraNodeDepth")) {
            expect(pixels, offscreen, label+" retained near depth left", 21, 32, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" retained near depth middle", 64, 32, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" cleared depth right", 106, 32, {0,255,0,255}, s, 0);
        } else {
            expect(pixels, offscreen, label+" camera geometry", 64, 32, {255,0,0,255}, s, 0);
            expect(pixels, offscreen, label+" transparent clear over black", 4, 4, {0,0,0,255}, s, 0);
        }
        return true;
    }

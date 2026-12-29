    void drawViewportNodeBaseline() {
        struct Paint : Node {
            void draw() override { setColor(1,0,0); drawRect(0,0,32,32); }
        };
        struct Driver : Node { using Node::drawChildren; };
        auto driver = std::make_shared<Driver>();
        auto viewport = std::make_shared<ViewportNode>();
        viewport->setRect(16,16,64,64);
        viewport->addChild(std::make_shared<Paint>());
        auto layer = std::make_shared<LayerNode>();
        layer->setRect(96,16,64,64);
        layer->addChild(std::make_shared<Paint>());
        driver->addChild(viewport); driver->addChild(layer); driver->drawChildren();
    }
    // #1835: the same additive overlap before/inside/after every viewport boundary.
    void drawViewportBlendScene(float w, float h, bool offscreen) {
        const bool depth = variant_ % 2 != 0;
        if (depth) enableDepthTest(); else disableDepthTest();
        setBlendMode(BlendMode::Add);
        const Rect full(0, 0, w, h);
        const Rect normalized(0, 0, 1, 1);
        const auto selection = internal::currentTarget().selectedPipeline;
        auto state = [&] {
            check(name()+" blend/depth selection retained", getBlendMode() == BlendMode::Add &&
                isDepthTestEnabled() == depth && internal::currentTarget().selectedPipeline == selection);
        };
        auto pair = [&](float x, float y) {
            setColor(0.4f, 0.4f, 0.4f, 1);
            drawRect(x, y, 24, 8); drawRect(x+12, y, 24, 8);
        };
        for (int row = 0; row < 12; ++row) {
            const float y = 8.0f + row*14;
            pair(8, y);
            switch (row) {
                case 0: setViewport(full); state(); pair(64,y); break;
                case 1: setViewportNormalized(normalized); state(); pair(64,y); break;
                case 2: resetViewport(); state(); pair(64,y); break;
                case 3: pushViewport(full); state(); pair(64,y); popViewport(); break;
                case 4: pushViewport(); setViewport(full); state(); pair(64,y); popViewport(); break;
                case 5: pushViewportNormalized(normalized); state(); pair(64,y); popViewport(); break;
                case 6: { auto scope = scopedViewport(full); state(); pair(64,y); break; }
                case 7: { auto scope = scopedViewport(); setViewport(full); state(); pair(64,y); break; }
                case 8: { auto scope = scopedViewportNormalized(normalized); state(); pair(64,y); break; }
                case 9: {
                    struct Probe : Node {
                        std::function<void()> paint;
                        // beginDraw runs before Node's intentional style reset.
                        void beginDraw() override { paint(); }
                    };
                    struct AddViewport : ViewportNode {
                        void draw() override { setBlendMode(BlendMode::Add); }
                    };
                    auto viewport = std::make_shared<AddViewport>(); viewport->setSize(w,h);
                    auto child = std::make_shared<Probe>();
                    child->paint = [&] { state(); pair(64,y); };
                    viewport->addChild(child);
                    struct Driver : Node { using Node::drawChildren; };
                    auto driver = std::make_shared<Driver>();
                    driver->addChild(viewport); driver->drawChildren();
                    // Node traversal resets style on exit, independently of viewport scope.
                    setBlendMode(BlendMode::Add);
                    break;
                }
                case 10: {
                    // CameraNode deliberately enables depth, but must keep Add.
                    CameraNode camera; camera.setViewportNormalized(normalized);
                    camera.disableClear();
                    camera.setMatrices(internal::currentTarget().camera.currentViewMatrix,
                        internal::currentTarget().camera.currentProjectionMatrix);
                    auto pass = camera.scopedView();
                    check(name()+" camera keeps Add and enables depth", pass.active() &&
                        getBlendMode() == BlendMode::Add && isDepthTestEnabled() &&
                        internal::currentTarget().selectedPipeline.blend == BlendMode::Add);
                    pair(64,y);
                    break;
                }
                case 11: pushViewport(); state(); pair(64,y); popViewport(); break;
            }
            state(); pair(120,y);
        }
        for (auto blend : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply,
                BlendMode::Screen, BlendMode::Subtract, BlendMode::Disabled}) {
            setBlendMode(blend);
            const auto saved = internal::currentTarget().selectedPipeline;
            { auto scope = scopedViewport(full);
              check(name()+" all blend selections retained", getBlendMode() == blend &&
                  isDepthTestEnabled() == depth && internal::currentTarget().selectedPipeline == saved); }
            check(name()+" all blend selections restored", internal::currentTarget().selectedPipeline == saved);
        }
        setBlendMode(BlendMode::Add);
        if (std::getenv("TC_VIEWPORT_TIMING")) {
            // A CPU frame-recording sample, including 2000 viewport flushes/draws.
            auto scope = scopedViewport();
            const auto start = std::chrono::steady_clock::now();
            for (int i=0; i<2000; ++i) {
                setViewport(full);
                drawRect(-20,-20,4,4);
            }
            const double ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now()-start).count();
            std::printf("VIEWPORT_TIMING %s variant=%d switches=2000 cpu_ms=%.6f\n",
                offscreen ? "fbo" : "screen", variant_, ms);
        }
        // Screen setup deliberately keeps its existing pipeline selection.
        setupScreenPerspective();
        check(name()+" explicit perspective still selects Geometry3D", internal::currentTarget().selectedPipeline ==
            internal::ImmediateSelection{internal::PipelineRole::Geometry3D, BlendMode::Alpha, true});
        setupScreenOrtho();
        check(name()+" explicit ortho still selects Alpha", internal::currentTarget().selectedPipeline ==
            internal::fillSelection(BlendMode::Alpha, depth));
        setBlendMode(BlendMode::Alpha);
        disableDepthTest();
    }
    void assertViewportBlendScene(const Pixels& px, bool offscreen, const std::string& label, float s) {
        for (int row=0; row<12; ++row) for (int x : {8,64,120}) {
            const float y = 12.0f + row*14;
            expect(px,offscreen,label+" single",float(x+4),y,{102,102,102,255},s,0);
            expect(px,offscreen,label+" additive overlap",float(x+16),y,{204,204,204,255},s,0);
        }
    }

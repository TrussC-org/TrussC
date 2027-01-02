    Fbo lightNodeAuto_, lightNodeManual_;
    bool drawLightNodeScene() {
        if (name().rfind("lightNode", 0) != 0) return false;
        struct LitMesh : Node {
            void draw() override {
                Material material;
                material.setBaseColor(0.7f, 0.4f, 0.2f).setRoughness(0.6f);
                setMaterial(material);
                drawBox(16);
                clearMaterial();
            }
        };
        const bool nested = is("lightNodeNested"), split = is("lightNodeSplit");
        auto render = [&](Fbo& canvas, bool automatic) {
            if (!canvas.isAllocated()) canvas.allocate(128, 64);
            canvas.begin(0, 0, 0);
            Light outside, sun, bulb;
            outside.setDirectional(0, 0, -1); outside.setIntensity(0.15f);
            sun.setDirectional(-0.5f, -1, -0.8f); sun.setIntensity(2);
            bulb.setPoint(14, 8, 20); bulb.setDiffuse(0.3f, 0.5f, 1);
            bulb.setAttenuation(1, 0, 0.001f);
            clearLights(); addLight(outside);
            if (!automatic) { addLight(sun); addLight(bulb); }
            auto scene = std::make_shared<Scene3D>();
            auto driver = std::make_shared<TreeDriver>(); driver->addChild(scene);
            auto addViews = [&](std::shared_ptr<Scene3D> world, int count) {
                for (int i = 0; i < count; ++i) {
                    auto camera = std::make_shared<CameraNode>();
                    camera->setPos(0, 0, 60); camera->setOrtho(40, 1, 120);
                    camera->setViewportNormalized(Rect(float(i) / count, 0, 1.0f / count, 1));
                    camera->setClearColor(Color(0, 0, 0, 1));
                    world->addChild(camera); world->addCamera(camera);
                }
            };
            addViews(scene, split ? 2 : 1);
            auto content = scene;
            if (nested) {
                content = std::make_shared<Scene3D>(); scene->addChild(content);
                content->setPos(1000, 2000, 3000); // Independent origin.
                addViews(content, 1);
            }
            content->addChild(std::make_shared<LitMesh>()); // Mesh precedes lights.
            if (automatic) {
                auto directional = std::make_shared<LightNode>();
                directional->setDirectional(-0.5f, -1, -0.8f).setIntensity(2);
                scene->addChild(directional);
                auto rig = std::make_shared<Node>(); content->addChild(rig);
                auto point = std::make_shared<LightNode>();
                point->setPoint(4, 8, 20).setDiffuse(0.3f, 0.5f, 1).setAttenuation(1, 0, 0.001f);
                rig->addChild(point); rig->setX(10); // Deterministic update of a moving parent.
            }
            driver->drawChildren();
            check(name()+" restores external lights", getNumLights() == (automatic ? 1 : 3) &&
                internal::currentWindowContext().activeLights.front() == &outside);
            clearLights();
            canvas.end();
        };
        render(lightNodeAuto_, true);
        render(lightNodeManual_, false);
        setupScreenOrtho(); disableDepthTest(); setColor(1);
        lightNodeAuto_.draw(0, 0, 128, 64);
        lightNodeManual_.draw(128, 0, 128, 64);
        return true;
    }
    void assertLightNodeScene(const Pixels& px, bool offscreen, float scaleFactor) {
        if (name().rfind("lightNode", 0) != 0) return;
        bool identical = true, illuminated = false;
        for (int y = 0; y < int(64 * scaleFactor); ++y) {
            for (int x = 0; x < int(128 * scaleFactor); ++x) {
                const auto a = pixel(px, x, y), b = pixel(px, x + int(128 * scaleFactor), y);
                for (int c = 0; c < (offscreen ? 4 : 3); ++c) {
                    identical = identical && a[c] == b[c];
                    if (c < 3 && a[c] > 20) illuminated = true;
                }
            }
        }
        check(name()+ (offscreen ? ".fbo" : ".screen") +" automatic/manual displayed pixels", identical && illuminated);
    }

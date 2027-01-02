// #2177: identical views made with automatic Scene3D maps and manual passes.
Fbo sceneShadowAuto_, sceneShadowManual_, sceneShadowControl_;
struct ShadowMeshNode : Node {
    Mesh mesh;
    Material material;
    const Texture* texture = nullptr;
    bool meshNoFill = false;
    void draw() override {
        setMaterial(material);
        if (meshNoFill) noFill();
        if (texture) mesh.draw(*texture);
        else mesh.draw();
        if (meshNoFill) fill();
        clearMaterial();
    }
};
struct ShadowActionNode : Node {
    std::function<void()> action;
    void draw() override { if (action) action(); }
};
struct ShadowWorld : Scene3D { using Scene3D::drawChildren; };
bool drawSceneShadowScene() {
    if (!name().starts_with("sceneShadow")) return false;
    const bool spot = is("sceneShadowSpot");
    const bool cutout = is("sceneShadowCutout");
    const bool split = is("sceneShadowSplit");
    const bool nested = is("sceneShadowNested");
    const bool sibling = is("sceneShadowSibling");
    const bool before = is("sceneShadowManualBefore") || is("sceneShadowGrowth");
    const bool after = is("sceneShadowManualAfter") || is("sceneShadowGrowth");
    const bool growth = is("sceneShadowGrowth");
    const bool disabled = is("sceneShadowDisable");
    const bool removed = is("sceneShadowRemoval");
    const bool reset = is("sceneShadowReset");
    const bool excluded = is("sceneShadowOptOut");
    const int lightCount = is("sceneShadowOverflow") ? 5 : 1;
    auto render = [&](Fbo& destination, bool automatic, bool control) {
        clearLights();
        auto& context = internal::currentWindowContext();
        ++context.resourceTickCount;
        if (growth) { context.shadow.storage.reset(); context.shadow.count = 0; }
        if (!destination.isAllocated()) destination.allocate(128, 64);
        destination.begin(0, 0, 0, 1);
        const int worlds = sibling ? 2 : 1;
        for (int w = 0; w < worlds; ++w) {
            clearLights();
            auto scene = std::make_shared<ShadowWorld>();
            auto addViews = [&](std::shared_ptr<Scene3D> target, int count) {
                for (int c = 0; c < count; ++c) {
                    auto camera = std::make_shared<CameraNode>();
                    camera->setPos(0, 0, 100);
                    camera->setOrtho(64, 1, 200);
                    const float width = 1.0f / (worlds * count);
                    camera->setViewportNormalized(Rect(w / float(worlds) + c * width, 0, width, 1));
                    camera->disableClear();
                    target->addCamera(camera);
                }
            };
            addViews(scene, split ? 2 : 1);
            auto receiverWorld = scene;
            if (nested) {
                receiverWorld = std::make_shared<ShadowWorld>();
                receiverWorld->setPos(900, 800, 700);
                scene->addChild(receiverWorld);
                addViews(receiverWorld, 1);
            }
            auto caster = std::make_shared<ShadowMeshNode>();
            caster->mesh = createPlane(18, 24);
            caster->meshNoFill = is("sceneShadowMeshNoFill");
            caster->material.setBaseColor(0.6f, 0.3f, 0.2f).setRoughness(1);
            caster->setPos(w ? 12 : -14, 0, 18);
            caster->setCastShadow(!excluded);
            scene->addChild(caster);
            auto receiver = std::make_shared<ShadowMeshNode>();
            receiver->mesh = createPlane(110, 54);
            receiver->material.setBaseColor(0.5f, 0.5f, 0.5f).setRoughness(1);
            receiverWorld->addChild(receiver);
            Pixels alpha;
            alpha.allocate(4, 4, 4);
            for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x)
                alpha.setColor(x, y, Color(1, 1, 1, (x + y) % 2 ? 1 : 0));
            Texture alphaTexture;
            if (cutout) {
                alphaTexture.allocate(alpha);
                caster->material.setAlphaMode(AlphaMode::Cutout).setAlphaCutoff(0.4f).setBaseColor(0.6f, 0.3f, 0.2f, 0.8f);
                caster->texture = &alphaTexture; // Overrides a different Material texture.
                caster->material.setBaseColorTexture(&normalMap_);
                for (int i = 0; i < caster->mesh.getNumVertices(); ++i)
                    caster->mesh.addColor(Color(1, 1, 1, i % 3 ? 1 : 0.2f));
            }
            std::array<Light, 5> manual;
            std::array<std::shared_ptr<LightNode>, 5> nodes;
            Light preceding, following;
            auto configure = [&](Light& light, int i) {
                if (spot) {
                    light.setSpot(0, 0, 100, 0, 0, -1, 0, 0.5f);
                    light.setProjectorAspect(1.5f);
                    light.setLensShift(0.1f, -0.05f);
                } else light.setDirectional((w ? -0.6f : 0.6f) + i * 0.08f, 0, -1);
                light.setAmbient(0.02f, 0.02f, 0.02f);
                light.setSpecular(0, 0, 0);
                light.setIntensity(lightCount == 5 ? 0.22f : 1.0f);
                light.enableShadow(64);
                light.setShadowBias(0.1f);
                light.setShadowArea(Vec3(0), 80);
            };
            for (int i = 0; i < lightCount; ++i) {
                configure(manual[i], i);
                nodes[i] = std::make_shared<LightNode>();
                if (spot) nodes[i]->setSpot(Vec3(0, 0, 100), Vec3(0, 0, -1), 0, 0.5f).setProjectorAspect(1.5f).setLensShift(0.1f, -0.05f);
                else nodes[i]->setDirectional((w ? -0.6f : 0.6f) + i * 0.08f, 0, -1);
                nodes[i]->setAmbient(0.02f, 0.02f, 0.02f).setSpecular(0, 0, 0).setIntensity(lightCount == 5 ? 0.22f : 1.0f)
                    .enableShadow(64).setShadowBias(0.1f).setShadowArea(Vec3(0), 80);
                if (automatic) scene->addChild(nodes[i]);
            }
            configure(preceding, 0); preceding.setIntensity(0.15f);
            configure(following, 0); following.setIntensity(0.2f);
            if (growth) following.enableShadow(256);
            if (before) addLight(preceding);
            if (after) addLight(following);
            if (!automatic) for (int i = 0; i < lightCount; ++i) addLight(manual[i]);
            auto manualPass = [&](Light& light, bool cast) {
                beginShadowPass(light);
                if (cast) {
                    Material depth = caster->material;
                    if (cutout) depth.setBaseColorTexture(&alphaTexture);
                    setMaterial(depth);
                    auto matrix = scopedMatrix();
                    resetMatrix();
                    multMatrix(caster->getLocalMatrix());
                    shadowDraw(caster->mesh);
                    clearMaterial();
                }
                endShadowPass();
            };
            auto passes = [&] {
                if (before && !control) manualPass(preceding, !excluded);
                if (!automatic && !control) for (int i = 0; i < lightCount; ++i) manualPass(manual[i], !excluded);
            };
            auto followingNode = std::make_shared<ShadowActionNode>();
            followingNode->setCastShadow(false);
            followingNode->action = [&] { if (after && !control) manualPass(following, !excluded); };
            scene->insertChild(0, followingNode);
            if (control) for (int i = 0; i < lightCount; ++i) nodes[i]->disableShadow();
            if (disabled || removed || reset) {
                // Warm one frame, then disable/remove the light or move the caster.
                // Clear the warm picture before recording the next frame.
                passes();
                scene->drawChildren();
                clear(0, 0, 0, 1);
                ++context.resourceTickCount;
                if (disabled) { nodes[0]->disableShadow(); manual[0].disableShadow(); }
                if (removed) {
                    scene->removeChild(nodes[0]);
                    removeLight(manual[0]);
                }
                if (reset) caster->setX(14);
            }
            if (!disabled && !removed) passes();
            scene->drawChildren();
        }
        clearLights();
        destination.end();
    };
    render(sceneShadowAuto_, true, false);
    render(sceneShadowManual_, false, false);
    render(sceneShadowControl_, true, true);
    setupScreenOrtho();
    disableDepthTest();
    setColor(1);
    sceneShadowAuto_.draw(0, 0, 128, 64);
    sceneShadowManual_.draw(128, 0, 128, 64);
    return true;
}
void assertSceneShadowScene(const Pixels& px, bool offscreen, float scaleFactor) {
    if (!name().starts_with("sceneShadow")) return;
    bool identical = true;
    for (int y = 0; y < int(64 * scaleFactor); ++y) for (int x = 0; x < int(128 * scaleFactor); ++x) {
        const auto a = pixel(px, x, y), b = pixel(px, x + int(128 * scaleFactor), y);
        for (int c = 0; c < (offscreen ? 4 : 3); ++c) identical &= a[c] == b[c];
    }
    check(name() + (offscreen ? ".fbo" : ".screen") + " automatic/manual shadow pixels", identical);
    Pixels actual, control;
    actual.allocate(128, 64, 4); control.allocate(128, 64, 4);
    check(name() + " paired readback", sceneShadowAuto_.readPixels(actual.getData()) && sceneShadowControl_.readPixels(control.getData()));
    size_t changed = 0;
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 128; ++x) {
        const auto a = pixel(actual, x, y), b = pixel(control, x, y);
        changed += a[0] < b[0] - 3 || a[1] < b[1] - 3 || a[2] < b[2] - 3;
    }
    const bool noMap = is("sceneShadowOptOut") || is("sceneShadowDisable") || is("sceneShadowRemoval");
    check(name() + " shadow/control difference", noMap ? changed == 0 : changed > 8);
}

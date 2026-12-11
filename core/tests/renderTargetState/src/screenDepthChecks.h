// Default perspective screen, no camera, no enableDepthTest(): frame setup
// selects the always-depth-tested 3D pipeline, and the resetStyle() that
// Node::drawTree runs before every draw() must leave it selected.
const internal::ImmediateSelection screen3DSelection{internal::PipelineRole::Geometry3D, BlendMode::Alpha, true};
bool screenDepthPending = false;
int screenDepthCaptures = 0;
Vec2 screenDepthProbes[3];
EventListener screenDepthAfterFrame;

void captureScreenDepthFixture() {
    if (!screenDepthPending) return;
    Pixels pixels;
    check("default-screen depth readback", grabScreen(pixels));
    if (pixels.isAllocated()) {
        const char* names[] = {"App draw", "child Node draw", "explicit setBlendMode"};
        const char* labels[] = {
            "default perspective screen: near shape drawn first hides the far one in App::draw",
            "default perspective screen: near shape drawn first hides the far one in a child Node draw",
            "explicit setBlendMode still selects the depth-less blend pipeline (far shape drawn second wins)"};
        const float scale = internal::targetPixelScale();
        for (int i = 0; i < 3; ++i) {
            const int x = int(screenDepthProbes[i].x * scale), y = int(screenDepthProbes[i].y * scale);
            const auto c = pixels.getColor(x, y);
            std::printf("SCREEN DEPTH %s center=(%.0f,%.0f,%.0f)\n", names[i], c.r * 255, c.g * 255, c.b * 255);
            expectPixel(pixels, x, y, i == 2 ? Color(0, 1, 0) : Color(1, 0, 0), labels[i]);
        }
    }
    screenDepthPending = false;
    ++screenDepthCaptures;
}

// Near red quad first, far green quad second, overlapping at the center.
void drawScreenDepthPair(Vec2 center) {
    for (bool nearQuad : {true, false}) {
        setColor(nearQuad ? Color(1, 0, 0) : Color(0, 1, 0));
        pushMatrix();
        translate(center.x, center.y, nearQuad ? 10.0f : -10.0f);
        drawRect(-20, -20, 40, 40);
        popMatrix();
    }
}

class ScreenDepthChild : public Node {
    void draw() override {
        check("child Node draw starts with the screen 3D selection",
              internal::currentTarget().selectedPipeline == screen3DSelection && !isDepthTestEnabled());
        drawScreenDepthPair(screenDepthProbes[1]);
    }
};

// Run in the frame before the fixture. The depth flag persists across frames
// and Fbo returns hand it back, so clear what the earlier fixtures left; doing
// it in the fixture's own frame would replace the selection under test.
void prepareScreenDepthFixture() {
    disableDepthTest();
    resetStyle();
}

// Called from the root App's draw(): the frame's screen setup and the root
// drawTree()'s resetStyle() have already run, and nothing else has.
void drawScreenDepthFixture() {
    auto& target = internal::currentTarget();
    check("frame start: the screen 3D selection survives drawTree's resetStyle",
          getDefaultScreenFov() > 0 && !isDepthTestEnabled() && getBlendMode() == BlendMode::Alpha &&
          target.selectedPipeline == screen3DSelection);
    clear(0, 0, 0);
    const float w = float(getWindowWidth()), h = float(getWindowHeight());
    for (int i = 0; i < 3; ++i) screenDepthProbes[i] = Vec2(w * float(2 * i + 1) / 6, h / 2);
    drawScreenDepthPair(screenDepthProbes[0]);

    pushStyle(); setColor(0, 0, 1); popStyle();
    check("popStyle with the same blend keeps the screen 3D selection", target.selectedPipeline == screen3DSelection);
    resetStyle();
    check("resetStyle with the same blend keeps the screen 3D selection", target.selectedPipeline == screen3DSelection);
    // A coverage pipeline left loaded must still be replaced by the style reset.
    internal::loadTemporaryPipeline(internal::activeCoverage2D());

    // The child's own drawTree() resets the style once more before its draw().
    auto parent = internal::makeConstructedApp<App>();
    parent->addChild(std::make_shared<ScreenDepthChild>());
    parent->handleDraw();
    check("the screen 3D selection survives a whole Node tree", target.selectedPipeline == screen3DSelection);

    // Explicit selection is unchanged: blend pipelines follow the depth flag.
    setBlendMode(BlendMode::Alpha);
    check("explicit setBlendMode selects the blend pipeline by the depth flag",
          target.selectedPipeline == internal::fillSelection(BlendMode::Alpha, false));
    drawScreenDepthPair(screenDepthProbes[2]);
    resetStyle();
    check("resetStyle keeps following the depth flag on a blend pipeline",
          target.selectedPipeline == internal::fillSelection(BlendMode::Alpha, false));

    // A style restore whose blend differs from the 3D selection's still applies it.
    setBlendMode(BlendMode::Add);
    pushStyle();
    setupScreenFov(getDefaultScreenFov());
    check("screen setup selects the 3D pipeline again", target.selectedPipeline == screen3DSelection);
    popStyle();
    check("popStyle applies a different blend over the screen 3D selection",
          getBlendMode() == BlendMode::Add && target.selectedPipeline == internal::fillSelection(BlendMode::Add, false));
    resetStyle();
    screenDepthPending = true;
}

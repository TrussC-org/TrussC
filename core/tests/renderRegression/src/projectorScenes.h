// #1916: aspect captured from texture dimensions, with last-call precedence.
Texture projectorSquare_, projectorWide_;
Mesh projectorWall_;
Light projectorLight_;

void setupProjectorScenes() {
    Pixels pixels;
    pixels.allocate(16, 16, 4);
    std::memset(pixels.getData(), 255, 16 * 16 * 4);
    projectorSquare_.allocate(pixels);
    pixels.allocate(16, 9, 4);
    std::memset(pixels.getData(), 255, 16 * 9 * 4);
    projectorWide_.allocate(pixels);
    projectorWall_ = createPlane(224, 160);

    Light light;
    Texture unallocated;
    check("projector default aspect", light.getProjectorAspect() == 16.0f / 9.0f);
    light.setProjectorAspect(2.25f);
    light.setProjectionTexture(nullptr);
    check("projector null preserves manual aspect", light.getProjectorAspect() == 2.25f);
    light.setProjectionTexture(&unallocated);
    check("projector unallocated preserves aspect and attaches pointer",
          light.getProjectorAspect() == 2.25f && light.getProjectionTexture() == &unallocated);
    light.setProjectionTexture(&projectorSquare_);
    check("projector square texture overrides manual aspect", light.getProjectorAspect() == 1.0f);
    light.setProjectorAspect(1.5f);
    check("projector manual aspect overrides texture", light.getProjectorAspect() == 1.5f);
    light.setProjectionTexture(&projectorWide_);
    check("projector later texture overrides manual aspect", light.getProjectorAspect() == 16.0f / 9.0f);
    Fbo resized;
    resized.allocate(9, 16);
    light.setProjectionTexture(&resized.getTexture());
    check("projector portrait texture aspect", light.getProjectorAspect() == 9.0f / 16.0f);
    resized.allocate(32, 16);
    check("projector resize keeps captured aspect", light.getProjectorAspect() == 9.0f / 16.0f);
    light.setProjectionTexture(&resized.getTexture());
    check("projector reattachment captures resized aspect", light.getProjectorAspect() == 2.0f);
    light.setProjectionTexture(nullptr);
    check("projector detach preserves captured aspect",
          light.getProjectorAspect() == 2.0f && !light.hasProjectionTexture());
    light.setProjectionTexture(&unallocated);
    check("projector unallocated preserves captured aspect", light.getProjectorAspect() == 2.0f);
}

bool drawProjectorScene() {
    if (!is("projectorSquareAspect") && !is("projectorWideAspect")) return false;
    clearLights();
    projectorLight_.setSpot(128, 96, 100, 0, 0, -1, 0, std::atan(0.4f));
    projectorLight_.setAmbient(0, 0, 0);
    projectorLight_.setSpecular(0, 0, 0);
    projectorLight_.setProjectorAspect(16.0f / 9.0f);
    projectorLight_.setProjectionTexture(is("projectorSquareAspect") ? &projectorSquare_ : &projectorWide_);
    addLight(projectorLight_);
    Material wall;
    wall.setBaseColor(1, 1, 1).setRoughness(1);
    setMaterial(wall); setColor(1, 1, 1);
    pushMatrix(); translate(128, 96); projectorWall_.draw(); popMatrix();
    clearMaterial(); clearLights(); addLight(light_);
    return true;
}

void assertProjectorScene(const Pixels& px, const std::string& label, float s) {
    if (!is("projectorSquareAspect") && !is("projectorWideAspect")) return;
    // Measure the illuminated footprint on a wall facing the light, rather
    // than accepting a new image as its own baseline. Check both target paths.
    int illuminatedWidth = 0, illuminatedHeight = 0;
    for (int x = 0; x < 256; ++x)
        illuminatedWidth += px.getColor(int(x*s), int(96*s)).r > 0.2f;
    for (int y = 0; y < 192; ++y)
        illuminatedHeight += px.getColor(int(128*s), int(y*s)).r > 0.2f;
    const int expectedWidth = is("projectorSquareAspect") ? 80 : 142;
    std::printf("PROJECTOR %s footprint: %dx%d\n", label.c_str(), illuminatedWidth, illuminatedHeight);
    check(label+" projected height", std::abs(illuminatedHeight - 80) <= 2);
    check(label+" projected width", std::abs(illuminatedWidth - expectedWidth) <= 2);
    if (is("projectorSquareAspect"))
        check(label+" square stays square", illuminatedWidth == illuminatedHeight);
}

// Included inside the shaderAlpha fixture's anonymous namespace.
struct WarningShader : Shader {
    BlendDesc blend = BlendDesc::premultipliedAdd();
    sg_pipeline_desc createPipelineDesc() override {
        auto desc = Shader::createPipelineDesc();
        desc.colors[0].blend = internal::blendState2D(BlendMode::Custom, blend);
        return desc;
    }
};
struct LegacyFullscreenShader : FullscreenShader {
    sg_pipeline_desc createPipelineDesc() override {
        auto desc = FullscreenShader::createPipelineDesc();
        desc.colors[0].blend = internal::blendState2D(BlendMode::Add);
        return desc;
    }
};
void ownBlendChecks() {
    std::vector<std::string> warnings;
    size_t allWarningCount = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning) ++allWarningCount;
        if (event.level == LogLevel::Warning && event.message.find("ignored since v0.9.1 (#1757)") != std::string::npos)
            warnings.push_back(event.message);
    });
    auto labelledDescriptor = +[](sg_backend backend) -> const sg_shader_desc* {
        static sg_shader_desc desc;
        desc = *alpha_shader_desc(backend);
        desc.label = "particle_shader";
        return &desc;
    };
    WarningShader legacy;
    const BlendDesc fixtures[] = {BlendDesc::premultipliedAdd(),
        {{BlendFactor::SrcAlpha, BlendFactor::One}, {BlendFactor::One, BlendFactor::One}},
        {{BlendFactor::One, BlendFactor::One, BlendOp::Maximum}, {BlendFactor::Zero, BlendFactor::One}}};
    const char* suggestions[] = {"shader.setBlendDesc(BlendDesc::premultipliedAdd());",
        "shader.setBlendMode(BlendMode::Add);",
        "shader.setBlendDesc(BlendDesc{{BlendFactor::One, BlendFactor::One, BlendOp::Maximum}, {BlendFactor::Zero, BlendFactor::One, BlendOp::Add}});"};
    for (int i = 0; i < 3; ++i) {
        legacy.blend = fixtures[i];
        check("warning fixture loads", legacy.load(labelledDescriptor));
        check("warning includes label, blend, replacement and pasteable setter", warnings.size() == size_t(i+1) &&
            warnings.back().find("particle_shader: the blend in createPipelineDesc() (rgb ") != std::string::npos &&
            warnings.back().find("Draws use the current global blend mode") != std::string::npos &&
            warnings.back().find(suggestions[i]) != std::string::npos);
    }
    check("warning reports non-Add op", warnings.back().find("rgb One/One Maximum, alpha Zero/One") != std::string::npos);
    auto unlabelledDescriptor = +[](sg_backend backend) -> const sg_shader_desc* {
        static sg_shader_desc desc;
        desc = *alpha_shader_desc(backend);
        desc.label = nullptr;
        return &desc;
    };
    check("unlabelled warning fixture loads", legacy.load(unlabelledDescriptor));
    check("missing shader label is omitted", warnings.back().find("[Shader] the blend in createPipelineDesc()") == 0);
    Shader shader;
    shader.setBlendDesc(BlendDesc::premultipliedAdd());
    check("own blend can be set before load", shader.load(overlay_shader_desc));
    Shader moved(std::move(shader));
    Fbo target;
    target.allocate(32,16);
    target.begin();
    setBlendMode(BlendMode::Alpha);
    setCustomBlendDesc(customBlend());
    clear();
    moved.drawVertices(3);
    auto desc = sg_query_pipeline_desc(internal::currentTarget().deferredShaderDraws.back().pipeline);
    check("move and load retain own blend", desc.colors[0].blend.src_factor_rgb == SG_BLENDFACTOR_ONE &&
        desc.colors[0].blend.dst_factor_rgb == SG_BLENDFACTOR_ONE);
    BlendDesc invalid;
    invalid.alpha.src = BlendFactor::SrcColor;
    moved.setBlendDesc(invalid);
    moved.drawVertices(3);
    desc = sg_query_pipeline_desc(internal::currentTarget().deferredShaderDraws.back().pipeline);
    check("invalid descriptor retains own blend", desc.colors[0].blend.src_factor_rgb == SG_BLENDFACTOR_ONE);
    setColor(0,1,0,0.5f);
    drawRect(0,0,32,16);
    check("later shape keeps global selection", internal::currentTarget().selectedPipeline == internal::fillSelection(BlendMode::Alpha, false) &&
        getCustomBlendDesc() == customBlend());
    target.end();
    Pixels pixels; pixels.allocate(32,16,4);
    check("later shape readback", target.readPixels(pixels.getData()));
    auto color = pixels.getColor(16,8);
    check("later shape uses global Alpha", std::abs(color.r-0.5f) < 2.f/255 && std::abs(color.g-0.9f) < 2.f/255 && std::abs(color.a-0.75f) < 2.f/255);

    LegacyFullscreenShader legacyFullscreen;
    const auto warningCount = allWarningCount;
    check("fullscreen recipe fixture loads", legacyFullscreen.load(fullscreen_shader_desc));
    check("fullscreen recipe blend does not warn at load", allWarningCount == warningCount);
    for (int scenario = 0; scenario < 3; ++scenario) {
        target.begin();
        clear(0.1f,0.1f,0.1f,0.5f);
        setBlendMode(BlendMode::Multiply);
        if (scenario == 1) legacyFullscreen.setBlendMode(BlendMode::Alpha);
        if (scenario == 2) legacyFullscreen.clearBlendMode();
        legacyFullscreen.draw();
        target.end();
        check("fullscreen recipe readback", target.readPixels(pixels.getData()));
        color = pixels.getColor(16,8);
        std::printf("fullscreen recipe scenario=%d red=%f alpha=%f\n", scenario, color.r, color.a);
        const float red = scenario == 1 ? 0.125f : 0.15f;
        const float alpha = scenario == 1 ? 0.625f : 0.75f;
        check(scenario == 1 ? "fullscreen own Alpha overrides additive recipe pixels" :
            scenario == 2 ? "fullscreen clear restores additive recipe pixels" :
            "fullscreen recipe composites additively",
            std::abs(color.r-red) < 2.f/255 && std::abs(color.a-alpha) < 2.f/255);
    }
    FullscreenShader fullscreen;
    check("fullscreen loads", fullscreen.load(fullscreen_shader_desc));
    for (int scenario = 0; scenario < 5; ++scenario) {
        target.begin();
        clear(0.1f,0.1f,0.1f,0.5f);
        setBlendMode(BlendMode::Alpha);
        if (scenario == 1) fullscreen.setBlendMode(BlendMode::Add);
        if (scenario == 2) fullscreen.setBlendDesc(BlendDesc::premultipliedAdd());
        if (scenario == 3) fullscreen.clearBlendMode();
        fullscreen.draw();
        check("fullscreen preserves global blend", getBlendMode() == BlendMode::Alpha && getCustomBlendDesc() == customBlend());
        target.end();
        check("fullscreen readback", target.readPixels(pixels.getData()));
        color = pixels.getColor(16,8);
        const float red = scenario == 1 ? 0.15f : scenario == 2 ? 0.3f : 0.2f;
        const float alpha = (scenario == 1 || scenario == 2) ? 0.75f : 0.25f;
        check("fullscreen own blend and clear overwrite pixels", std::abs(color.r-red) < 2.f/255 && std::abs(color.a-alpha) < 2.f/255);
    }
    resetBlendMode();
}

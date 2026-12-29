// #1913: retained points must capture blend state at submission, on both targets.
static constexpr BlendMode pointBlendModes[] = {BlendMode::Alpha, BlendMode::Add,
    BlendMode::Multiply, BlendMode::Screen, BlendMode::Subtract, BlendMode::Disabled, BlendMode::Custom};
void drawPointBlendScene(float w, float h) {
    clear(0.5f, 0.5f, 0.5f, 1);
    auto custom = BlendDesc::premultipliedAdd(); custom.premultiplySource = true;
    for (int row = 0; row < 3; ++row) {
        setCustomBlendDesc(row == 1 ? BlendDesc::addKeepAlpha() : custom);
        setPointStyle(row == 0 ? PointStyle::Round : row == 1 ? PointStyle::Square : PointStyle::Pixel);
        setPointSize(18);
        for (int col = 0; col < 8; ++col) {
            setBlendMode(pointBlendModes[col == 7 ? 0 : col]);
            setColor(1, 1, 1, col == 0 ? 1 : 0.5f);
            Mesh mesh; mesh.setMode(PrimitiveMode::Points);
            mesh.addVertex((16.5f + col*30)*w/256, (32.5f + row*48)*h/192, 0);
            mesh.addColor(0.8f, 0.4f, 0.2f, col == 0 ? 1 : 0.5f);
            mesh.draw();
            const auto selection = row == 2 ? internal::getPointPipeline().getPrimPipeline() :
                internal::getPointPipeline().getPipeline();
            const auto desc = sg_query_pipeline_desc(selection.raw);
            const auto blend = getBlendMode();
            check("point depth-write policy", desc.depth.write_enabled == internal::blendModeWritesDepth(blend));
            check("point coverage policy", desc.alpha_to_coverage_enabled == (blend == BlendMode::Alpha && row != 2));
            check("point blend enabled", desc.colors[0].blend.enabled ==
                (blend != BlendMode::Alpha && blend != BlendMode::Disabled));
        }
    }
    setColor(1,1,1); resetBlendMode();
}
void assertPointBlendScene(const Pixels& px, bool offscreen, const std::string& label, float s) {
    constexpr Rgba expected[] = {{204,102,51,255}, {179,154,141,255},
        {122,109,102,255}, {153,141,134,255}, {77,102,115,255}, {204,102,51,64}, {179,154,141,255}};
    for (int row = 0; row < 3; ++row) for (int col = 0; col < 7; ++col) {
        // Search the 3x3 neighborhood for Pixel: native point rasterization may
        // choose either adjacent pixel on a high-DPI window.
        if (row == 2) {
            bool found = false;
            const int cx = int((16.5f + col*30)*s), cy = int((32.5f + row*48)*s);
            for (int y = cy-1; y <= cy+1; ++y) for (int x = cx-1; x <= cx+1; ++x) {
                auto actual = pixel(px,x,y);
                bool match = true;
                for (int c=0; c < (offscreen ? 4 : 3); ++c)
                    match &= std::abs(actual[c]-expected[col][c]) <= 1;
                found |= match;
            }
            check(label+" Pixel blend "+std::to_string(col),found);
        } else {
            expect(px,offscreen,label+" style "+std::to_string(row)+" blend "+std::to_string(col),
                16.5f+col*30,32.5f+row*48,expected[col],s,1);
        }
    }
}

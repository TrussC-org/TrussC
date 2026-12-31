    // #1921: the same camera/occluder for rounded, squircle and radius-zero rects.
    bool drawRoundedRectScene(float w, float h) {
        if (!is("roundedRectDepth") && !is("roundedRect2D")) return false;
        const bool depth = is("roundedRectDepth");
        CameraNode camera;
        camera.setMatrices(Mat4::lookAt(Vec3(w/2,h/2,200), Vec3(w/2,h/2,0), Vec3(0,1,0)),
                           Mat4::ortho(-w/2,w/2,h/2,-h/2,1,500));
        auto pass = camera.scopedView();
        check(name()+" camera active", pass.active());
        if (!pass.active()) return true;
        enableDepthTest();
        auto style = scopedStyle();
        setCurveTolerance(0.1f);
        for (int row = 0; row < 4; ++row) {
            const bool outline = row % 2 != 0;
            const bool negativeSize = row >= 2;
            for (int col = 0; col < (depth ? 3 : 4); ++col) {
                const float x = 8.0f + col*(depth ? 84 : 62), y = 12.0f + row*44;
                const float width = depth ? 64.0f : 48.0f;
                fill();
                if (depth) {
                    setColor(1,0,0);
                    drawBox(x+14,y+14,-25,36,40,10);
                }
                if (outline) noFill();
                setColor(1,1,0);
                const Vec3 pos(x + (negativeSize ? width : 0), y + (negativeSize ? 28 : 0), depth ? -50 : 0);
                const Vec2 size(negativeSize ? -width : width, negativeSize ? -28 : 28);
                if (depth && col == 1) drawRectSquircle(pos,size,10);
                else {
                    constexpr float radii[] = {10,0,100,-1};
                    if (!depth && col >= 2) setCurveResolution(32);
                    drawRectRounded(pos,size,depth ? (col == 2 ? 0 : 10) : radii[col]);
                    setCurveTolerance(0.1f);
                }
            }
        }
        fill();
        return true;
    }
    void assertRoundedRectScene(const Pixels& px, bool offscreen, const std::string& label, float s) {
        if (is("roundedRectDepth")) {
            for (int row = 0; row < 4; ++row) for (int col = 0; col < 3; ++col) {
                const float x = 8.0f + col*84, y = 12.0f + row*44;
                bool hidden = true, visible = false;
                // Whole region catches straight edges AND arc vertices in outline mode.
                for (int dy = -2; dy < 30; ++dy) for (int dx = -2; dx < 30; ++dx) {
                    const auto pixel = at(px,x+dx+0.5f,y+dy+0.5f,s);
                    hidden = hidden && pixel[0] == 255 && pixel[1] == 0 && pixel[2] == 0;
                }
                for (int dy = -1; dy < 30; ++dy) for (int dx = 38; dx < 66; ++dx) {
                    const auto pixel = at(px,x+dx+0.5f,y+dy+0.5f,s);
                    visible = visible || (pixel[0] == 255 && pixel[1] == 255 && pixel[2] == 0);
                }
                const auto cell = label+" row "+std::to_string(row)+" column "+std::to_string(col);
                check(cell+" hidden behind box", hidden);
                check(cell+" visible beside box", visible);
            }
        } else if (is("roundedRect2D")) {
            for (int row = 0; row < 4; row += 2) for (int col = 0; col < 4; ++col)
                expect(px,offscreen,label+" filled interior",32+col*62,26+row*44,{255,255,0,255},s,0);
        }
    }

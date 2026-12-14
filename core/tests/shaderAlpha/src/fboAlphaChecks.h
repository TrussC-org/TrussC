// #1819 / #1820: also exercised by the display renderRegression scenes.
void fboAlphaChecks() {
    Fbo source, target;
    source.allocate(32, 16);
    target.allocate(64, 16);
    const char* recording = std::getenv("TC_FBO_ALPHA_OUTPUT");
    if (recording) fs::create_directories(recording);
    auto capture = [&](const std::string& label, int expectedRed, int expectedGreen) {
        Pixels pixels;
        const bool read = target.readPixels(pixels);
        check("Fbo alpha readback", read);
        if (!read) return;
        bool correct = true, equal = true;
        for (int x : {8, 40}) {
            const auto value = pixels.getColor(x, 8);
            std::printf("%s x=%d rgba=%d,%d,%d,%d\n", label.c_str(), x,
                int(std::lround(value.r*255)), int(std::lround(value.g*255)),
                int(std::lround(value.b*255)), int(std::lround(value.a*255)));
            correct &= std::abs(value.r*255-expectedRed) <= 1 &&
                std::abs(value.g*255-expectedGreen) <= 1 &&
                std::abs(value.b*255-expectedGreen) <= 1 && value.a == 1;
        }
        for (int y = 0; y < 16; ++y) for (int x = 0; x < 32; ++x)
            equal &= pixels.getColor(x,y) == pixels.getColor(x+32,y);
        check("Fbo/Image match expected RGBA", correct);
        check("Fbo/Image identical pixels", equal);
        if (recording) check("Fbo alpha PNG saved", pixels.save(fs::path(recording)/(label+".png")).ok());
    };
    source.begin(1,0,0,1); source.end();
    Image image;
    image.allocate(32,16,4);
    for (int y = 0; y < 16; ++y) for (int x = 0; x < 32; ++x)
        image.getPixels().setColor(x,y,Color(1,0,0,1));
    image.setDirty(); image.update();
    for (int scenario = 0; scenario < 4; ++scenario) {
        const float alpha = scenario == 0 ? 0 : scenario == 2 ? 1 : 0.5f;
        target.begin(0.5f,0.5f,0.5f,1);
        setBlendMode(BlendMode::Alpha);
        setColor(scenario == 3 ? 0.5f : 1.0f,1,1,alpha);
        source.draw(0,0); image.draw(32,0);
        target.end();
        capture("tint"+std::to_string(scenario), scenario == 2 ? 255 : scenario == 1 ? 192 : 128,
            scenario == 2 ? 0 : scenario == 0 ? 128 : 64);
    }
    for (int scenario = 0; scenario < 3; ++scenario) {
        source.begin(0,0,0,0);
        setColor(1,0,0, scenario == 0 ? 0 : scenario == 1 ? 0.5f : 1);
        drawRect(0,0,32,16);
        source.end();
        Pixels raw;
        check("raw Fbo readback", source.readPixels(raw));
        // Reuse a destination whose texture previously held premultiplied pixels.
        image.getTexture().setPremultipliedAlpha(true);
        check("copyTo succeeds", source.copyTo(image));
        check("copyTo marks destination straight", !image.getTexture().isPremultipliedAlpha());
        if (raw.isAllocated() && image.isAllocated()) {
            const auto rawPixel = raw.getColor(8,8);
            const auto copied = image.getPixels().getColor(8,8);
            check("copyTo preserves alpha", rawPixel.a == copied.a);
            check("copyTo straight RGB", copied.r == (scenario == 0 ? 0 : 1));
            check("readPixels retains premultiplied RGB", rawPixel.r == rawPixel.a);
        }
        target.begin(0.5f,0.5f,0.5f,1);
        setColor(1,1,1,1); source.draw(0,0); image.draw(32,0);
        target.end();
        capture("copy"+std::to_string(scenario), scenario == 0 ? 128 : scenario == 1 ? 192 : 255,
            scenario == 0 ? 128 : scenario == 1 ? 64 : 0);
    }
    // A raw clear can contain straight RGB; copyTo must honor the public flag.
    source.begin(0.25f,0,0,0.5f); source.end();
    source.getTexture().setPremultipliedAlpha(false);
    image.getTexture().setPremultipliedAlpha(true);
    check("straight source copy succeeds", source.copyTo(image));
    check("straight source destination flag", !image.getTexture().isPremultipliedAlpha());
    Pixels raw;
    check("straight source raw readback", source.readPixels(raw));
    if (raw.isAllocated() && image.isAllocated()) {
        check("straight source copy preserves all bytes", raw.getColor(8,8) == image.getPixels().getColor(8,8));
        const auto copied = image.getPixels().getColor(8,8);
        check("straight source RGB unchanged", std::lround(copied.r*255) == 64 &&
            std::lround(copied.a*255) == 128);
    }
    target.begin(0.5f,0.5f,0.5f,1);
    setBlendMode(BlendMode::Alpha); setColor(1,1,1,1);
    source.draw(0,0); image.draw(32,0);
    target.end();
    capture("straightSource", 96, 64);
    setColor(1,1,1);
}

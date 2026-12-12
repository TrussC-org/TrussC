// Shared drawing helpers of the bitmapStringScale test, and its --dump <dir>
// mode: draws the bitmap string forms that existed before scale, alignment and
// screenFixed became independent (the scale form as "follows the transform",
// which is what it did then), under several matrices, and writes each result
// as a raw RGBA file. Comparing the files of two builds shows whether a change
// to the bitmap string code altered any of those pictures.
#pragma once

#include <TrussC.h>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace bitmapStringScaleTest {

constexpr int kW = 320, kH = 240;
using Image8 = std::vector<unsigned char>;

struct MatrixCase {
    const char* name;
    std::function<void()> apply;
};

inline std::vector<MatrixCase> matrixCases() {
    return {
        {"identity", [] {}},
        {"translate", [] { tc::translate(30.0f, 20.0f); }},
        {"rotate90", [] { tc::translate(200.0f, 40.0f); tc::rotate(tc::QUARTER_TAU); }},
        {"rotate30", [] { tc::translate(120.0f, 60.0f); tc::rotate(tc::TAU / 12.0f); }},
        {"scale2", [] { tc::translate(40.0f, 30.0f); tc::scale(2.0f, 2.0f); }},
        {"mixed", [] { tc::translate(150.0f, 50.0f); tc::rotate(tc::TAU / 16.0f); tc::scale(1.5f, 1.5f); }},
    };
}

// Draws into `fbo` under `matrix` and returns the pixels.
template<class F>
Image8 renderUnder(tc::Fbo& fbo, const MatrixCase& matrix, F&& drawFn) {
    fbo.begin(0, 0, 0, 1);
    tc::pushMatrix();
    matrix.apply();
    tc::setColor(1.0f, 1.0f, 1.0f);
    drawFn();
    tc::popMatrix();
    fbo.end();
    Image8 px(kW * kH * 4);
    if (!fbo.readPixels(px.data())) px.clear();
    return px;
}

// The scale form as it behaved before screenFixed was split from it: it
// follows the transform.
inline void drawScaleFollowing(const std::string& text, float x, float y, float scale) {
    tc::drawBitmapString(text, x, y, scale, false);
}

struct LegacyForm {
    const char* name;
    std::function<void(const std::string&, float, float)> draw;
};

inline std::vector<LegacyForm> legacyForms() {
    using tc::Direction;
    return {
        {"plainFixed", [](const std::string& t, float x, float y) { tc::drawBitmapString(t, x, y); }},
        {"plainFollow", [](const std::string& t, float x, float y) { tc::drawBitmapString(t, x, y, false); }},
        {"alignedFixed", [](const std::string& t, float x, float y) {
            tc::drawBitmapString(t, x, y, Direction::Center, Direction::Center); }},
        {"alignedFollow", [](const std::string& t, float x, float y) {
            tc::internal::getDefaultContext().drawBitmapString(t, x, y, Direction::Right, Direction::Bottom, false); }},
        {"scale2Follow", [](const std::string& t, float x, float y) { drawScaleFollowing(t, x, y, 2.0f); }},
        {"scale2FollowCentered", [](const std::string& t, float x, float y) {
            tc::setTextAlign(Direction::Center, Direction::Center);
            drawScaleFollowing(t, x, y, 2.0f);
            tc::setTextAlign(Direction::Left, Direction::Top);
        }},
        {"scale1Follow", [](const std::string& t, float x, float y) { drawScaleFollowing(t, x, y, 1.0f); }},
        {"rightBottomFixed", [](const std::string& t, float x, float y) {
            tc::drawBitmapString(t, x, y, Direction::Right, Direction::Bottom); }},
        {"styleCenteredFixed", [](const std::string& t, float x, float y) {
            tc::setTextAlign(Direction::Center, Direction::Center);
            tc::drawBitmapString(t, x, y);
            tc::setTextAlign(Direction::Left, Direction::Top);
        }},
        {"highlight", [](const std::string& t, float x, float y) {
            tc::drawBitmapStringHighlight(t, x, y, tc::Color(1, 0, 0), tc::Color(1, 1, 1)); }},
        {"highlightCentered", [](const std::string& t, float x, float y) {
            tc::setTextAlign(Direction::Center, Direction::Center);
            tc::drawBitmapStringHighlight(t, x, y, tc::Color(1, 0, 0), tc::Color(1, 1, 1));
            tc::setTextAlign(Direction::Left, Direction::Top);
        }},
    };
}

constexpr float kAnchorX = 24.0f, kAnchorY = 18.0f;

// Writes <dir>/<matrix>_<form>_<text index>.rgba for every combination.
inline bool dumpLegacyForms(tc::Fbo& fbo, const std::filesystem::path& dir) {
    const std::vector<std::string> texts = {"Hi", "A\nBB"};
    bool ok = true;
    for (const MatrixCase& m : matrixCases()) {
        for (const LegacyForm& f : legacyForms()) {
            for (size_t i = 0; i < texts.size(); ++i) {
                const Image8 px = renderUnder(fbo, m, [&] { f.draw(texts[i], kAnchorX, kAnchorY); });
                const auto file = dir / (std::string(m.name) + "_" + f.name + "_" + std::to_string(i) + ".rgba");
                FILE* out = std::fopen(file.string().c_str(), "wb");
                if (!out || px.empty() || std::fwrite(px.data(), 1, px.size(), out) != px.size()) ok = false;
                if (out) std::fclose(out);
            }
        }
    }
    return ok;
}

} // namespace bitmapStringScaleTest

#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../fontAtlasR8/src/compactAccess.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool ok) {
    if (!ok) { std::printf("FAIL: %s\n", label); ++failures; }
}
bool approxEq(float a, float b) { return std::fabs(a - b) < 0.001f; }
struct TestFont : Font { using Font::calcAlignOffset; };

void verify(TestFont& font, bool gridFit) {
    font.setGridFit(gridFit);
    const float ascent = font.getAscent(), descent = font.getDescent();
    const float lineH = font.getLineHeight();
    const float leading = (lineH - (ascent - descent)) / 2;
    for (int lines : {1, 3}) {
        const std::string text = lines == 1 ? "A" : "A\nA\nA";
        for (Direction v : {Direction::Top, Direction::Center, Direction::Bottom, Direction::Baseline}) {
            const float boxTop = v == Direction::Center ? -lines * lineH / 2 :
                                 v == Direction::Bottom ? -lines * lineH : 0;
            const float first = v == Direction::Baseline ? 0 : boxTop + leading + ascent;
            check("subclass alignment offset", approxEq(font.calcAlignOffset(text, Direction::Left, v).y + ascent, first));
            std::vector<float> baselines;
            font.forEachGlyph(text, 30, 100.25f, Direction::Left, v,
                [&](const Font::PlacedGlyph& g) { baselines.push_back(g.baselineY); });
            check("glyph count", baselines.size() == size_t(lines));
            GlyphBatch batch;
            batch.setFont(font);
            batch.setAlign(Direction::Left, v);
            batch.add(text, 30, 100.25f);
            for (int i = 0; i < lines && i < int(baselines.size()); ++i) {
                const float offset = first + i * lineH;
                const float expected = 100.25f + (gridFit ? std::round(offset) : offset);
                check("baseline formula", approxEq(baselines[i], expected));
                check("batch string formula", approxEq(internal::FontAtlasCompactionTestAccess::baseline(batch, i), expected));
            }
            batch.clear();
            batch.add(uint32_t('A'));
            const float single = v == Direction::Baseline ? 0 :
                leading + ascent - (v == Direction::Center ? lineH / 2 : v == Direction::Bottom ? lineH : 0);
            check("batch independent glyph formula", approxEq(internal::FontAtlasCompactionTestAccess::baseline(batch, 0), gridFit ? std::round(single) : single));
            setTextAlign(Direction::Right, v);
            const auto box = font.getBBox(text);
            check("bbox line box", approxEq(box.x, 0) && approxEq(box.y, 0) && approxEq(box.height, lines * lineH));
            check("bbox width", approxEq(box.width, font.getWidth(text)) && approxEq(box.width, font.getWidth("A")));
            check("height", approxEq(font.getHeight(text), lines * lineH));
        }
    }
}
// Vertical flow has em cells, while line height spaces columns on x.
void verifyVertical(TestFont& font) {
    font.setGridFit(false);
    font.setWritingMode(WritingMode::VerticalRL);
    font.setTcyLatin(TcyMode::Upright);
    for (Direction v : {Direction::Top, Direction::Center, Direction::Bottom, Direction::Baseline}) {
        const float height = 3.f * font.getSize();
        const float top = v == Direction::Center ? -height / 2 : v == Direction::Bottom ? -height : 0;
        int index = 0;
        font.forEachGlyph("AAA", 0, 100, Direction::Left, v, [&](const Font::PlacedGlyph& g) {
            check("vertical em cell anchor", approxEq(g.baselineY, 100 + top + font.getAscent() + index * font.getSize()));
            ++index;
        });
        check("vertical cell count", index == 3);
    }
    const float em = font.getSize(), pitch = font.getLineHeight();
    auto metrics = [&](const std::string& text, int columns, float height) {
        const auto box = font.getBBox(text);
        check("vertical width follows column pitch", approxEq(font.getWidth(text), columns * pitch));
        check("vertical height follows layout", approxEq(font.getHeight(text), height));
        check("vertical bbox extends left", approxEq(box.x, -columns * pitch) && approxEq(box.y, 0)
            && approxEq(box.width, columns * pitch) && approxEq(box.height, height));
    };
    metrics("", 0, 0);
    metrics("\n", 2, 0);
    metrics("AAA\nA\n", 3, 3 * em);
    metrics("A\tA", 1, 2 * em);
    std::vector<Font::PlacedGlyph> placed;
    font.forEachGlyph("AAA\nA", 0, 0, Direction::Right, Direction::Top,
        [&](const Font::PlacedGlyph& g) { placed.push_back(g); });
    check("vertical layout emits four glyphs", placed.size() == 4);
    if (placed.size() == 4) {
        check("metrics match glyph column spacing", approxEq(font.getWidth("AAA\nA"),
            2 * (placed[0].drawX - placed[3].drawX)));
        check("metrics match glyph cell advance", approxEq(font.getHeight("AAA\nA"),
            placed[2].baselineY - placed[0].baselineY + em));
    }
    font.setWritingMode(WritingMode::Horizontal);
    const float runWidth = font.getWidth("AAA");
    font.setWritingMode(WritingMode::VerticalRL);
    font.setTcyLatin(TcyMode::Rotate);
    metrics("AAA", 1, runWidth);
    font.setTcyLatin(TcyMode::Combine);
    metrics("AAA", 1, em);
    font.setTcyDigits(2, TcyMode::Combine, TcyMode::Upright);
    metrics("12\n123", 2, 3 * em);
    font.setTcyLatin(TcyMode::Upright);
    font.enableWrap(true);
    font.setMaxLineLength(2 * em);
    metrics("あいうえお", 3, 2 * em);
    font.enableWrap(false);
    font.setWritingMode(WritingMode::Horizontal);
}
// Line spacing is resolved against the current atlas, including after reload.
void verifyLineHeightSettings(const std::filesystem::path& path) {
    TestFont font;
    font.setLineHeightEm(1.5f);
    check("unloaded em height", approxEq(font.getLineHeight(), 0));
    for (int size : {18, 36}) {
        check("em fixture loads", bool(font.load(path, size)));
        check("em before load and reload", approxEq(font.getLineHeight(), 1.5f * font.getDefaultLineHeight()));
        verify(font, false);
        verify(font, true);
        verifyVertical(font);
    }
    font.setLineHeightEm(2.f);
    check("em after load", approxEq(font.getLineHeight(), 2.f * font.getDefaultLineHeight()));
    Font copied(font), assigned;
    assigned = font;
    Font moved(std::move(copied)), moveAssigned;
    moveAssigned = std::move(assigned);
    for (Font* clone : {&moved, &moveAssigned}) {
        check("copied and moved em", approxEq(clone->getLineHeight(), 2.f * clone->getDefaultLineHeight()));
        check("copied em fixture reloads", bool(clone->load(path, 18)));
        check("copied and moved em reload", approxEq(clone->getLineHeight(), 2.f * clone->getDefaultLineHeight()));
    }
    font.setLineHeight(23.f);
    check("pixels override em", approxEq(font.getLineHeight(), 23.f));
    check("pixel fixture reloads", bool(font.load(path, 18)));
    check("pixels survive reload", approxEq(font.getLineHeight(), 23.f));
    font.setLineHeightEm(1.5f);
    check("em overrides pixels", approxEq(font.getLineHeight(), 1.5f * font.getDefaultLineHeight()));
    font.resetLineHeight();
    check("reset clears em", approxEq(font.getLineHeight(), font.getDefaultLineHeight()));
    font.setLineHeight(23.f);
    font.resetLineHeight();
    check("reset clears pixels", approxEq(font.getLineHeight(), font.getDefaultLineHeight()));
    for (float value : {0.f, -1.f}) {
        font.setLineHeight(23.f);
        font.setLineHeightEm(value);
        check("nonpositive em selects default", approxEq(font.getLineHeight(), font.getDefaultLineHeight()));
        font.setLineHeightEm(2.f);
        font.setLineHeight(value);
        check("nonpositive pixels selects default", approxEq(font.getLineHeight(), font.getDefaultLineHeight()));
    }
    Font pixelsBeforeLoad;
    pixelsBeforeLoad.setLineHeight(23.f);
    check("unloaded pixel height", approxEq(pixelsBeforeLoad.getLineHeight(), 23.f));
    check("preconfigured pixels fixture loads", bool(pixelsBeforeLoad.load(path, 18)));
    check("pixels before load", approxEq(pixelsBeforeLoad.getLineHeight(), 23.f));
}
void runChecks() {
    check("CPU layout needs no GPU", !sg_isvalid());
    TestFont unloaded;
    unloaded.setWritingMode(WritingMode::VerticalRL);
    check("unloaded vertical metrics", unloaded.getWidth("A") == 0 && unloaded.getHeight("A") == 0
        && unloaded.getBBox("A").width == 0);
    // A Retina headless run reports pixel scale 2, where grid fitting does
    // not land; pixel-perfect mode keeps the rounded path covered there too.
    const bool pixelPerfect = internal::pixelPerfectMode();
    internal::pixelPerfectMode() = true;
    const auto src = std::filesystem::path(__FILE__).parent_path();
    for (bool withGap : {false, true}) {
        TestFont font;
        const auto path = withGap ? src / "half-leading.ttf" : src / "../../renderTargetState/src/fixture.ttf";
        verifyLineHeightSettings(path);
        check("fixture loads", bool(font.load(path, 18)));
        if (!font.isLoaded()) continue;
        check("ascent", approxEq(font.getAscent(), 14.4f));
        check("descent", approxEq(font.getDescent(), -3.6f));
        check("hhea lineGap", approxEq(font.getDefaultLineHeight(), withGap ? 27.f : 18.f));
        for (float custom : {0.f, 31.25f, 12.f}) {
            if (custom == 0) font.resetLineHeight();
            else font.setLineHeight(custom);
            verify(font, false);
            verify(font, true);
            verifyVertical(font);
        }
    }
    internal::pixelPerfectMode() = pixelPerfect;
}
struct ValignApp : App {
    void setup() override {
        runChecks();
        exitApp();
    }
};
} // namespace

TC_CORE_TEST_MAIN() {
    check("headless run", runHeadlessApp<ValignApp>() == 0);
    std::printf("fontValign: %d failures\n", failures);
    return failures ? 1 : 0;
}

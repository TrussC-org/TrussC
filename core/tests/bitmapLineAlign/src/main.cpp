#include <TrussC.h>
#include "../../common/tcCoreTest.h"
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
void verify(const std::string& text, const std::vector<float>& widths) {
    auto& ctx = internal::getDefaultContext();
    for (Direction h : {Direction::Left, Direction::Center, Direction::Right}) {
        const float factor = h == Direction::Center ? -0.5f : h == Direction::Right ? -1.f : 0.f;
        for (Direction v : {Direction::Top, Direction::Center, Direction::Bottom, Direction::Baseline}) {
            const auto block = internal::bitmapAlignOffset(ctx.getBitmapStringWidth(text), ctx.getBitmapStringHeight(text), h, v);
            const char* p = text.data();
            const char* end = p + text.size();
            for (float width : widths) {
                const float localX = internal::bitmapLineOffset(p, end, h, block.x);
                check("line anchor", approxEq(block.x + localX, width * factor));
                check("line inside highlight", localX >= 0 && localX + width <= ctx.getBitmapStringWidth(text));
                while (p < end && *p != '\n') ++p;
                if (p < end) ++p;
            }
            check("vertical anchor unchanged", approxEq(block.y, v == Direction::Center ? -ctx.getBitmapStringHeight(text) / 2 :
                  v == Direction::Bottom ? -ctx.getBitmapStringHeight(text) : v == Direction::Baseline ? -float(bitmapfont::CHAR_HEIGHT) : 0));
        }
    }
}
struct AlignApp : App {
    void setup() override {
        const float cell = bitmapfont::CELL_W;
        verify("A\nAAAA", {cell, 4 * cell});
        verify("AAAA\nA", {4 * cell, cell});
        verify("\nA\n\n", {0, cell, 0, 0});
        verify("", {0});
        verify("A\tB\nAA", {10 * cell, 2 * cell});
        verify("A\r\x01\nB", {cell, cell});
        // A registered full-width glyph and an unregistered UTF-8 placeholder.
        static const uint8_t pixels[26] = {};
        bitmapfont::registerGlyph({0xE000, pixels, bitmapfont::Width::Fullwidth});
        verify("\xee\x80\x80\n\xee\x80\x81", {2 * cell, cell});
        setBitmapLineHeight(23.5f);
        verify("A\nAAAA\n", {cell, 4 * cell, 0});
        setBitmapLineHeight(float(bitmapfont::CELL_H));
        Font font;
        const auto fixture = std::filesystem::path(__FILE__).parent_path() / "../../renderTargetState/src/fixture.ttf";
        check("font fixture loads", bool(font.load(fixture, 18)));
        if (font.isLoaded()) {
            font.setGridFit(false);
            for (Direction h : {Direction::Left, Direction::Center, Direction::Right}) {
                const float factor = h == Direction::Center ? -0.5f : h == Direction::Right ? -1.f : 0.f;
                std::vector<float> starts;
                font.forEachGlyph("A\nAAAA", 200, 100, h, Direction::Top,
                    [&](const Font::PlacedGlyph& g) { starts.push_back(g.drawX); });
                check("font glyph count", starts.size() == 5);
                if (starts.size() == 5) {
                    check("font first line anchor", approxEq(starts[0], 200 + factor * font.getWidth("A")));
                    check("font second line anchor", approxEq(starts[1], 200 + factor * font.getWidth("AAAA")));
                }
            }
        }
        exitApp();
    }
};
} // namespace
TC_CORE_TEST_MAIN() {
    check("headless layout", runHeadlessApp<AlignApp>() == 0);
    std::printf("bitmapLineAlign: %d failures\n", failures);
    return failures ? 1 : 0;
}

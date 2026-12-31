// =============================================================================
// bitmapStringScale — scale, alignment and screenFixed are independent for the
// 2D drawBitmapString forms.
//
// The (text, x, y, scale) form used to follow the current transform (rotation
// and scale) while every other 2D form is screen-fixed by default, and scale
// and alignment could not be combined. Now:
//   - (text, x, y, scale, screenFixed = true) is screen-fixed by default: the
//     position goes through the matrix, the glyphs are `scale` times their
//     pixel size and stay upright. screenFixed = false follows the transform.
//   - (text, x, y, scale, h, v, screenFixed = true) combines scale and
//     alignment, and the aligned free function takes screenFixed.
//   - The alignment offset is scaled with the glyphs in both modes.
//   - Screen-fixed text is aligned on screen: only the anchor goes through the
//     matrix, so centered text is centered on the transformed anchor under any
//     rotation or scale (the offset used to be rotated and scaled with the
//     matrix). Following text is aligned in local coordinates.
//     drawBitmapStringHighlight follows the same rule; its box stays on its text.
//   - Without rotation or scale in the matrix, the forms without scale draw
//     exactly what they drew before.
//   - Screen-fixed text (2D forms, drawBitmapStringHighlight, Vec3 forms) is
//     drawn on whole pixels: at a fractional position it is exactly the text
//     at the nearest pixel, never a garbled in-between picture.
//
// Headless part (always runs): the overload set resolves as intended.
// Pixel part (--gpu-check, Xvfb works on Linux): draws into an Fbo under
// identity / translated / rotated / scaled matrices and compares pixels.
// `--gpu-check --dump <dir>` also writes the pre-existing forms as raw RGBA
// files (see dump.h) for before/after comparisons across builds.
// Blend checks (#1824) cover the 2D, aligned, scaled, highlighted and camera
// billboard paths in an Fbo. --benchmark-bitmap additionally reports the median
// CPU submission time of 5000 bitmap draws (11 warmed samples per blend mode).
// =============================================================================

#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "dump.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace std;
using namespace tc;
using namespace bitmapStringScaleTest;

namespace {

int failures = 0;
bool completed = false;
bool benchmarkBitmap = false;
filesystem::path dumpDir;

void check(const string& name, bool ok) {
    printf("%-84s %s\n", name.c_str(), ok ? "PASS" : "FAIL");
    fflush(stdout);
    if (!ok) ++failures;
}

// ---------------------------------------------------------------------------
// Overload set: every documented call shape resolves (to exactly one overload).
// ---------------------------------------------------------------------------
template<class... Args>
concept Draws = requires(const string& text, Args... args) { drawBitmapString(text, args...); };
template<class... Args>
concept ContextDraws = requires(internal::RenderContext& ctx, const string& text, Args... args) {
    ctx.drawBitmapString(text, args...);
};

static_assert(Draws<float, float>);
static_assert(Draws<float, float, bool>);
static_assert(Draws<float, float, float>);
static_assert(Draws<float, float, float, bool>);
static_assert(Draws<float, float, Direction, Direction>);
static_assert(Draws<float, float, Direction, Direction, bool>);
static_assert(Draws<float, float, float, Direction, Direction>);
static_assert(Draws<float, float, float, Direction, Direction, bool>);
// An int scale is fine wherever a later argument tells it from screenFixed.
static_assert(Draws<float, float, int, bool>);
static_assert(Draws<float, float, int, Direction, Direction>);
// int positions, as in drawBitmapString("x", 24, 24, 2.0f)
static_assert(Draws<int, int>);
static_assert(Draws<int, int, bool>);
static_assert(Draws<int, int, float>);
static_assert(Draws<int, int, float, bool>);
static_assert(Draws<int, int, float, Direction, Direction, bool>);
// Vec3 (billboard) forms
static_assert(Draws<Vec3>);
static_assert(Draws<Vec3, bool>);
static_assert(Draws<Vec3, float>);
static_assert(Draws<Vec3, Direction, Direction>);
static_assert(Draws<Vec3, Direction, Direction, bool>);
// Not a call shape: alignment needs both directions.
static_assert(!Draws<float, float, Direction>);
static_assert(!Draws<float, float, float, Direction>);
// RenderContext mirrors the free functions.
static_assert(ContextDraws<float, float, float, bool>);
static_assert(ContextDraws<float, float, float, Direction, Direction, bool>);
static_assert(ContextDraws<float, float, Direction, Direction, bool>);

// ---------------------------------------------------------------------------
// Pixel part
// ---------------------------------------------------------------------------

struct Box {
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
    bool empty() const { return x1 < 0; }
    void add(int x, int y) {
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x > x1) x1 = x;
        if (y > y1) y1 = y;
    }
    int width() const { return x1 - x0 + 1; }
    int height() const { return y1 - y0 + 1; }
    string str() const {
        return "[" + to_string(x0) + "," + to_string(y0) + " - " + to_string(x1) + "," + to_string(y1) + "]";
    }
};

Box inkBox(const Image8& img) {
    Box box;
    if (img.empty()) return box;
    for (int y = 0; y < kH; ++y) for (int x = 0; x < kW; ++x) {
        const unsigned char* p = &img[(y * kW + x) * 4];
        if (p[0] > 128 && p[1] > 128 && p[2] > 128) box.add(x, y);
    }
    return box;
}
// The highlight background (red in these tests), including the pixels the
// white text covers: the box of everything that is not black.
Box litBox(const Image8& img) {
    Box box;
    if (img.empty()) return box;
    for (int y = 0; y < kH; ++y) for (int x = 0; x < kW; ++x) {
        const unsigned char* p = &img[(y * kW + x) * 4];
        if (p[0] > 128) box.add(x, y);
    }
    return box;
}
bool closeTo(int a, int b, int tolerance = 1) { return abs(a - b) <= tolerance; }
bool closeTo(const Box& a, const Box& b, int tolerance = 1) {
    return !a.empty() && !b.empty() && closeTo(a.x0, b.x0, tolerance) && closeTo(a.y0, b.y0, tolerance) &&
           closeTo(a.x1, b.x1, tolerance) && closeTo(a.y1, b.y1, tolerance);
}

class ScaleApp : public App {
public:
    void setup() override { fbo_.allocate(kW, kH); }

    void draw() override {
        if (completed) return;
        if (!dumpDir.empty()) check("dump the pre-existing forms", dumpLegacyForms(fbo_, dumpDir));
        pixelChecks();
        blendChecks();
        if (benchmarkBitmap) bitmapBenchmark();
        completed = true;
        exitApp();
    }

private:
    template<class F>
    Image8 under(const MatrixCase& m, F&& drawFn) {
        Image8 px = renderUnder(fbo_, m, drawFn);
        if (px.empty()) check(string("readPixels under ") + m.name, false);
        return px;
    }

    // Where the matrix puts the local point (x, y) on screen.
    Vec2 onScreen(const MatrixCase& m, float x, float y) {
        Vec2 out;
        renderUnder(fbo_, m, [&] {
            const Mat4 mat = getMatrix();
            out = Vec2(mat.m[0] * x + mat.m[1] * y + mat.m[3], mat.m[4] * x + mat.m[5] * y + mat.m[7]);
        });
        return out;
    }

    // Two pictures of the same text at the same screen position. When that
    // position is on the pixel grid they must be identical; at a fractional
    // position (30 degree turns) the lit boxes must agree within a pixel.
    static bool samePicture(const Image8& a, const Image8& b, bool onGrid) {
        if (a == b) return true;
        return !onGrid && closeTo(inkBox(a), inkBox(b)) && closeTo(litBox(a), litBox(b));
    }

    // Screen-fixed text lands on whole pixels: a block whose top-left falls
    // between pixels is drawn exactly as the same text on the nearest pixel
    // (half a pixel goes right / down). The glyphs are sampled without
    // filtering, so a block half a pixel off the grid used to lose or double
    // pixel rows and columns ("no radius" read like mirrored letters).
    void pixelGridChecks(const MatrixCase& identity) {
        const string label = "no radius small";
        const Rect size = getBitmapStringBBox(label);
        const Direction C = Direction::Center, L = Direction::Left, T = Direction::Top;
        const Color red(1, 0, 0), white(1, 1, 1);
        const float fractions[] = {0.0f, 0.25f, 0.5f, 0.75f};
        auto nearest = [](float v) { return std::floor(v + 0.5f); };
        auto fractionTag = [](float fx, float fy) {
            char buf[32];
            snprintf(buf, sizeof buf, " (+%.2f, +%.2f)", fx, fy);
            return string(buf);
        };
        // Runs `wrong(fx, fy)` for every fractional offset and reports the
        // offsets it returns true for in one line.
        auto everyFraction = [&](const string& name, const function<bool(float, float)>& wrong) {
            string bad;
            for (float fx : fractions) for (float fy : fractions) {
                if (fx == 0.0f && fy == 0.0f) continue;
                if (wrong(fx, fy)) bad += fractionTag(fx, fy);
            }
            check(name + (bad.empty() ? "" : "; wrong at" + bad), bad.empty());
        };
        // The text drawn Left/Top on a whole pixel: the picture every check
        // below compares with.
        auto onGrid = [&](float gx, float gy, float scale) {
            return under(identity, [&] { drawBitmapString(label, gx, gy, scale, L, T); });
        };
        {
            const Box ink = inkBox(onGrid(40.0f, 100.0f, 1.0f));
            check("grid: the reference label is drawn " + ink.str(),
                  !ink.empty() && ink.x0 >= 40 && ink.x1 < 40 + (int)size.width);
        }

        for (float scale : {1.0f, 2.0f}) for (bool centered : {false, true}) {
            // Anchors that keep the whole block inside the Fbo at scale 2.
            const float ax = centered ? 160.0f : 40.0f, ay = centered ? 120.0f : 100.0f;
            const float ox = centered ? -size.width / 2 * scale : 0.0f;
            const float oy = centered ? -size.height / 2 * scale : 0.0f;
            const Direction h = centered ? C : L, v = centered ? C : T;
            const string tag = string("grid: scale ") + (scale == 1.0f ? "1 " : "2 ") +
                               (centered ? "Center/Center" : "Left/Top");
            everyFraction(tag + " at a fractional anchor == the text on the nearest pixel", [&](float fx, float fy) {
                const Image8 got = under(identity, [&] { drawBitmapString(label, ax + fx, ay + fy, scale, h, v); });
                return got != onGrid(nearest(ax + fx + ox), nearest(ay + fy + oy), scale);
            });
            // A whole-pixel anchor under a fractional translation: a child
            // node of a parent placed between pixels.
            everyFraction(tag + " under a fractional translation == the text on the nearest pixel",
                          [&](float fx, float fy) {
                const MatrixCase shifted{"shifted", [&] { translate(30.0f + fx, 20.0f + fy); }};
                const Image8 got = under(shifted, [&] { drawBitmapString(label, ax - 30, ay - 20, scale, h, v); });
                return got != onGrid(nearest(ax + fx + ox), nearest(ay + fy + oy), scale);
            });
        }

        // drawBitmapStringHighlight: its text lands where drawBitmapString puts
        // it, and the box moves with the text, so both stay on whole pixels.
        for (bool centered : {false, true}) {
            const float ax = centered ? 160.0f : 40.0f, ay = centered ? 120.0f : 100.0f;
            const float ox = centered ? -size.width / 2 : 0.0f, oy = centered ? -size.height / 2 : 0.0f;
            const string tag = string("grid: highlight ") + (centered ? "Center/Center" : "Left/Top");
            auto highlightAt = [&](float px, float py, bool center) {
                if (center) setTextAlign(C, C);
                const Image8 px8 = under(identity, [&] { drawBitmapStringHighlight(label, px, py, red, white); });
                setTextAlign(L, T);
                return px8;
            };
            everyFraction(tag + " at a fractional anchor == the highlight on the nearest pixel",
                          [&](float fx, float fy) {
                return highlightAt(ax + fx, ay + fy, centered) !=
                       highlightAt(nearest(ax + fx + ox), nearest(ay + fy + oy), false);
            });
            everyFraction(tag + " text is the drawBitmapString text, pixel for pixel", [&](float fx, float fy) {
                const Image8 highlight = highlightAt(ax + fx, ay + fy, centered);
                const Image8 plain = onGrid(nearest(ax + fx + ox), nearest(ay + fy + oy), 1.0f);
                if (highlight.empty() || plain.empty()) return true;
                for (size_t i = 0; i < highlight.size(); i += 4) {
                    const bool inkH = highlight[i] > 128 && highlight[i + 1] > 128 && highlight[i + 2] > 128;
                    const bool inkP = plain[i] > 128 && plain[i + 1] > 128 && plain[i + 2] > 128;
                    if (inkH != inkP) return true;
                }
                return false;
            });
            everyFraction(tag + " box is the measured size plus padding, on whole pixels", [&](float fx, float fy) {
                const Box lit = litBox(highlightAt(ax + fx, ay + fy, centered));
                const int gx = (int)nearest(ax + fx + ox), gy = (int)nearest(ay + fy + oy);
                return lit.empty() || lit.x0 != gx - 4 || lit.y0 != gy ||
                       lit.width() != (int)size.width + 8 || lit.height() != (int)size.height;
            });
        }

        // Vec3 (billboard) form, screen-fixed: same rule. Its position comes
        // out of the camera projection, so an anchor exactly half way between
        // two pixels may land on either of them.
        for (bool centered : {false, true}) {
            const float ax = centered ? 160.0f : 40.0f, ay = centered ? 120.0f : 100.0f;
            const float ox = centered ? -size.width / 2 : 0.0f, oy = centered ? -size.height / 2 : 0.0f;
            const Direction h = centered ? C : L, v = centered ? C : T;
            const string tag = string("grid: Vec3 ") + (centered ? "Center/Center" : "Left/Top");
            everyFraction(tag + " at a fractional anchor == the text on a neighbouring pixel", [&](float fx, float fy) {
                const Image8 got = under(identity, [&] {
                    drawBitmapString(label, Vec3(ax + fx, ay + fy, 0.0f), h, v, true); });
                if (got.empty()) return true;
                // Candidates: the nearest pixel, and the other neighbour
                // where the block is exactly half way.
                const float bx = ax + fx + ox, by = ay + fy + oy;
                vector<float> xs = {nearest(bx)}, ys = {nearest(by)};
                if (bx - std::floor(bx) == 0.5f) xs.push_back(std::floor(bx));
                if (by - std::floor(by) == 0.5f) ys.push_back(std::floor(by));
                for (float gx : xs) for (float gy : ys) if (got == onGrid(gx, gy, 1.0f)) return false;
                return true;
            });
        }
    }

    void pixelChecks() {
        const string text = "Hi";
        const float x = kAnchorX, y = kAnchorY;
        const Rect bbox = getBitmapStringBBox(text);
        const float w = bbox.width, h = bbox.height;
        auto& ctx = internal::getDefaultContext();
        const Direction C = Direction::Center, L = Direction::Left, T = Direction::Top;
        const Direction R = Direction::Right, B = Direction::Bottom;

        const vector<MatrixCase> matrices = matrixCases();
        auto matrix = [&](const string& name) -> const MatrixCase& {
            for (const MatrixCase& m : matrices) if (name == m.name) return m;
            return matrices.front();
        };
        const MatrixCase& identity = matrix("identity");

        // Reference: the unscaled, unrotated text.
        const Box ref = inkBox(under(identity, [&] { drawBitmapString(text, x, y); }));
        check("reference text lit pixels " + ref.str(), !ref.empty());
        if (ref.empty()) return;

        // --- scale 1 of the new forms == the forms without scale, under every matrix
        for (const MatrixCase& m : matrices) {
            const string tag = string(m.name) + ": ";
            const Image8 plainFixed = under(m, [&] { drawBitmapString(text, x, y); });
            const Image8 plainFollow = under(m, [&] { drawBitmapString(text, x, y, false); });
            const Image8 alignedFixed = under(m, [&] { drawBitmapString(text, x, y, C, C); });
            const Image8 alignedFollow = under(m, [&] { ctx.drawBitmapString(text, x, y, R, B, false); });
            check(tag + "(x, y, 1.0f) == (x, y)",
                  under(m, [&] { drawBitmapString(text, x, y, 1.0f); }) == plainFixed);
            check(tag + "(x, y, 1.0f, false) == (x, y, false)",
                  under(m, [&] { drawBitmapString(text, x, y, 1.0f, false); }) == plainFollow);
            check(tag + "(x, y, 1.0f, h, v) == (x, y, h, v)",
                  under(m, [&] { drawBitmapString(text, x, y, 1.0f, C, C); }) == alignedFixed);
            check(tag + "(x, y, 1.0f, h, v, false) == context (x, y, h, v, false)",
                  under(m, [&] { drawBitmapString(text, x, y, 1.0f, R, B, false); }) == alignedFollow);
            check(tag + "free (x, y, h, v, false) == context (x, y, h, v, false)",
                  under(m, [&] { drawBitmapString(text, x, y, R, B, false); }) == alignedFollow);
            check(tag + "free (x, y, h, v, true) == (x, y, h, v)",
                  under(m, [&] { drawBitmapString(text, x, y, C, C, true); }) == alignedFixed);
            check(tag + "true as the 4th argument is screenFixed, not a scale",
                  under(m, [&] { drawBitmapString(text, x, y, true); }) == plainFixed);

            // Forms without h / v read the current alignment; forms with them do not.
            const Image8 scaledFixed = under(m, [&] { drawBitmapString(text, x, y, 2.0f); });
            const Image8 scaledFollow = under(m, [&] { drawBitmapString(text, x, y, 2.0f, false); });
            setTextAlign(C, C);
            const Image8 globalFixed = under(m, [&] { drawBitmapString(text, x, y, 2.0f); });
            const Image8 globalFollow = under(m, [&] { drawBitmapString(text, x, y, 2.0f, false); });
            const Image8 explicitFixed = under(m, [&] { drawBitmapString(text, x, y, 2.0f, L, T); });
            const Image8 explicitFollow = under(m, [&] { drawBitmapString(text, x, y, 2.0f, L, T, false); });
            setTextAlign(L, T);
            check(tag + "scale + setTextAlign(Center, Center) == scale + (Center, Center), fixed",
                  globalFixed == under(m, [&] { drawBitmapString(text, x, y, 2.0f, C, C); }));
            check(tag + "scale + setTextAlign(Center, Center) == scale + (Center, Center), following",
                  globalFollow == under(m, [&] { drawBitmapString(text, x, y, 2.0f, C, C, false); }));
            check(tag + "explicit (Left, Top) ignores setTextAlign, fixed", explicitFixed == scaledFixed);
            check(tag + "explicit (Left, Top) ignores setTextAlign, following", explicitFollow == scaledFollow);

            // Following text is aligned in local coordinates, and the offset
            // is scaled with the glyphs: a centered block of scale 2 starts one
            // whole (unscaled) size before the anchor.
            check(tag + "scale 2 Center/Center == Left/Top moved by (-w, -h), following",
                  under(m, [&] { drawBitmapString(text, x, y, 2.0f, C, C, false); }) ==
                  under(m, [&] { drawBitmapString(text, x - w, y - h, 2.0f, L, T, false); }));
            check(tag + "scale 2 Right/Bottom == Left/Top moved by (-2w, -2h), following",
                  under(m, [&] { drawBitmapString(text, x, y, 2.0f, R, B, false); }) ==
                  under(m, [&] { drawBitmapString(text, x - 2 * w, y - 2 * h, 2.0f, L, T, false); }));

            // Screen-fixed text: only the anchor goes through the matrix; the
            // alignment is applied on screen. So it is the same text drawn
            // Left/Top, without a matrix, at the transformed anchor minus the
            // aligned part of its (scaled) size.
            const Vec2 a = onScreen(m, x, y);
            const bool onGrid = a.x == std::round(a.x) && a.y == std::round(a.y);
            auto atScreen = [&](float sx, float sy, float scale) {
                return under(identity, [&] { drawBitmapString(text, sx, sy, scale, L, T); });
            };
            check(tag + "Left/Top fixed == the text at the transformed anchor",
                  samePicture(plainFixed, atScreen(a.x, a.y, 1.0f), onGrid));
            check(tag + "scale 2 Left/Top fixed == the scaled text at the transformed anchor",
                  samePicture(scaledFixed, atScreen(a.x, a.y, 2.0f), onGrid));
            check(tag + "Center/Center fixed is centered on the transformed anchor",
                  samePicture(alignedFixed, atScreen(a.x - w / 2, a.y - h / 2, 1.0f), onGrid));
            check(tag + "scale 2 Center/Center fixed is centered on the transformed anchor",
                  samePicture(under(m, [&] { drawBitmapString(text, x, y, 2.0f, C, C); }),
                              atScreen(a.x - w, a.y - h, 2.0f), onGrid));
            check(tag + "Right/Bottom fixed ends at the transformed anchor",
                  samePicture(under(m, [&] { drawBitmapString(text, x, y, R, B); }),
                              atScreen(a.x - w, a.y - h, 1.0f), onGrid));
            check(tag + "scale 2 Right/Bottom fixed ends at the transformed anchor",
                  samePicture(under(m, [&] { drawBitmapString(text, x, y, 2.0f, R, B); }),
                              atScreen(a.x - 2 * w, a.y - 2 * h, 2.0f), onGrid));
            check(tag + "setTextAlign(Center, Center) fixed is centered on the transformed anchor",
                  samePicture(globalFixed, atScreen(a.x - w, a.y - h, 2.0f), onGrid));
            {
                // The lit box of the centered text has the transformed anchor
                // in its middle, whatever the matrix does.
                const Box centered = inkBox(under(m, [&] { drawBitmapString(text, x, y, 2.0f, C, C); }));
                const float inkCx = 2 * (ref.x0 + ref.x1 + 1) / 2.0f - 2 * x;   // ink center inside the block
                const float inkCy = 2 * (ref.y0 + ref.y1 + 1) / 2.0f - 2 * y;
                check(tag + "scale 2 centered ink sits around the transformed anchor " + centered.str(),
                      std::abs((centered.x0 + centered.x1 + 1) / 2.0f - (a.x - w + inkCx)) <= 1.0f &&
                      std::abs((centered.y0 + centered.y1 + 1) / 2.0f - (a.y - h + inkCy)) <= 1.0f &&
                      closeTo(centered.width(), 2 * ref.width()) && closeTo(centered.height(), 2 * ref.height()));
            }

            // drawBitmapStringHighlight: same rule, and its box stays on its text.
            for (bool centeredAlign : {false, true}) {
                const string htag = tag + (centeredAlign ? "highlight centered: " : "highlight: ");
                if (centeredAlign) setTextAlign(C, C);
                const Image8 highlight = under(m, [&] {
                    drawBitmapStringHighlight(text, x, y, Color(1, 0, 0), Color(1, 1, 1)); });
                const Image8 plain = under(m, [&] { drawBitmapString(text, x, y); });
                setTextAlign(L, T);
                const float ox = centeredAlign ? -w / 2 : 0, oy = centeredAlign ? -h / 2 : 0;
                const Image8 expected = under(identity, [&] {
                    drawBitmapStringHighlight(text, a.x + ox, a.y + oy, Color(1, 0, 0), Color(1, 1, 1)); });
                check(htag + "text where drawBitmapString puts it", inkBox(highlight).str() == inkBox(plain).str());
                check(htag + "== the highlight at the transformed anchor", samePicture(highlight, expected, onGrid));
                const Box lit = litBox(highlight);
                check(htag + "box is the measured size plus padding, around the text " + lit.str(),
                      closeTo(lit.width(), (int)w + 8) && closeTo(lit.height(), (int)h) &&
                      closeTo(lit.x0, (int)std::floor(a.x + ox) - 4) && closeTo(lit.y0, (int)std::floor(a.y + oy)));
            }
        }

        // --- no rotation or scale in the matrix: both modes draw the same picture
        for (const char* name : {"identity", "translate"}) {
            const MatrixCase& m = matrix(name);
            const Image8 fixed = under(m, [&] { drawBitmapString(text, x, y, 2.0f); });
            const Box ink = inkBox(fixed);
            check(string(name) + ": scale 2 ink is twice the size " + ink.str(),
                  ink.width() == 2 * ref.width() && ink.height() == 2 * ref.height());
            check(string(name) + ": scale 2 fixed == scale 2 following",
                  fixed == under(m, [&] { drawBitmapString(text, x, y, 2.0f, false); }));
        }
        {
            // Centered at scale 2: the ink's offset from the anchor doubles.
            const MatrixCase& m = matrix("translate");
            const Box one = inkBox(under(m, [&] { drawBitmapString(text, x, y, C, C); }));
            const Box two = inkBox(under(m, [&] { drawBitmapString(text, x, y, 2.0f, C, C); }));
            const int ax = 30 + (int)x, ay = 20 + (int)y;   // the anchor on screen
            check("translate: centered scale 2 stays centered on the anchor " + two.str() + " vs " + one.str(),
                  two.x0 - ax == 2 * (one.x0 - ax) && two.y0 - ay == 2 * (one.y0 - ay) &&
                  two.width() == 2 * one.width() && two.height() == 2 * one.height());
        }

        // --- screenFixed = true (default): position transformed, glyphs upright, size = scale
        {
            // rotate90: translate(200, 40) + quarter turn maps (x, y) to (200 - y, 40 + x).
            const MatrixCase& m = matrix("rotate90");
            const Image8 fixed = under(m, [&] { drawBitmapString(text, x, y, 2.0f); });
            const Image8 expected = under(identity, [&] { drawBitmapString(text, 200 - y, 40 + x, 2.0f); });
            const Box ink = inkBox(fixed);
            check("rotate90: scale 2 is screen-fixed by default " + ink.str(),
                  ink.width() == 2 * ref.width() && ink.height() == 2 * ref.height());
            check("rotate90: scale 2 fixed == the same text at the transformed position", fixed == expected);
            const Box follow = inkBox(under(m, [&] { drawBitmapString(text, x, y, 2.0f, false); }));
            check("rotate90: scale 2 following is rotated (ink box turned) " + follow.str(),
                  follow.width() == 2 * ref.height() && follow.height() == 2 * ref.width());
        }
        {
            // scale2: translate(40, 30) + scale(2) maps (x, y) to (40 + 2x, 30 + 2y).
            const MatrixCase& m = matrix("scale2");
            const Image8 fixed = under(m, [&] { drawBitmapString(text, x, y, 2.0f); });
            const Box ink = inkBox(fixed);
            check("scale2: scale 2 fixed ignores the matrix scale (twice, not four times) " + ink.str(),
                  ink.width() == 2 * ref.width() && ink.height() == 2 * ref.height());
            check("scale2: scale 2 fixed == the same text at the transformed position",
                  fixed == under(identity, [&] { drawBitmapString(text, 40 + 2 * x, 30 + 2 * y, 2.0f); }));
            const Image8 follow = under(m, [&] { drawBitmapString(text, x, y, 2.0f, false); });
            const Box followInk = inkBox(follow);
            check("scale2: scale 2 following multiplies with the matrix scale (four times) " + followInk.str(),
                  followInk.width() == 4 * ref.width() && followInk.height() == 4 * ref.height());
            check("scale2: scale 2 following == scale 4 at the transformed position",
                  follow == under(identity, [&] { drawBitmapString(text, 40 + 2 * x, 30 + 2 * y, 4.0f, false); }));
            check("scale2: centered scale 2 fixed is centered on the transformed position",
                  under(m, [&] { drawBitmapString(text, x, y, 2.0f, C, C); }) ==
                  under(identity, [&] { drawBitmapString(text, 40 + 2 * x - w, 30 + 2 * y - h, 2.0f); }));
            check("scale2: ...not where the offset would land if it were scaled by the matrix",
                  under(m, [&] { drawBitmapString(text, x, y, 2.0f, C, C); }) !=
                  under(identity, [&] { drawBitmapString(text, 40 + 2 * (x - w), 30 + 2 * (y - h), 2.0f); }));
        }
        for (const char* name : {"rotate30", "mixed"}) {
            const MatrixCase& m = matrix(name);
            const Image8 fixed = under(m, [&] { drawBitmapString(text, x, y, 2.0f); });
            const Image8 follow = under(m, [&] { drawBitmapString(text, x, y, 2.0f, false); });
            const Box ink = inkBox(fixed);
            const Box plain = inkBox(under(m, [&] { drawBitmapString(text, x, y); }));
            check(string(name) + ": scale 2 fixed stays upright at twice the size " + ink.str(),
                  closeTo(ink.width(), 2 * ref.width()) && closeTo(ink.height(), 2 * ref.height()));
            check(string(name) + ": scale 2 fixed starts where the unscaled fixed text starts",
                  closeTo(ink.x0 - 2 * (ref.x0 - (int)x), plain.x0 - (ref.x0 - (int)x), 2) &&
                  closeTo(ink.y0 - 2 * (ref.y0 - (int)y), plain.y0 - (ref.y0 - (int)y), 2));
            check(string(name) + ": scale 2 following is a different (rotated) picture", fixed != follow);
            const Box followInk = inkBox(follow);
            check(string(name) + ": scale 2 following is not upright " + followInk.str(),
                  followInk.height() > 2 * ref.height() + 2);
        }

        pixelGridChecks(identity);

        // --- Vec3 forms keep their billboard rule; at z = 0 without a transform
        //     they land where the 2D forms do.
        check("identity: Vec3(x, y, 0) == (x, y)",
              inkBox(under(identity, [&] { drawBitmapString(text, Vec3(x, y, 0)); })).str() == ref.str());
        check("identity: Vec3(x, y, 0) scale 2 lands where (x, y, 2.0f) does",
              inkBox(under(identity, [&] { drawBitmapString(text, Vec3(x, y, 0), 2.0f); })).str() ==
              inkBox(under(identity, [&] { drawBitmapString(text, x, y, 2.0f); })).str());
        check("identity: Vec3 aligned free form takes screenFixed",
              inkBox(under(identity, [&] { drawBitmapString(text, Vec3(x, y, 0), C, C, true); })).str() ==
              inkBox(under(identity, [&] { drawBitmapString(text, x, y, C, C); })).str());
    }

    // Exercise every public entry point against literal blend equations. The
    // Alpha mask locates solid glyph pixels without depending on glyph layout.
    void blendChecks() {
        const Direction C = Direction::Center;
        const Color source(0.25f, 0.5f, 0.75f, 0.5f);
        const Color destination(0.25f, 0.5f, 0.75f, 1);
        EasyCam camera;
        camera.setDistance(180);
        for (int path = 0; path < 11; ++path) {
            auto drawPath = [&](Color color) {
                setColor(color);
                switch (path) {
                    case 0: drawBitmapString("R", 80, 80); break;
                    case 1: drawBitmapString("R", 80, 80, false); break;
                    case 2: drawBitmapString("R", 80, 80, 2.0f); break;
                    case 3: drawBitmapString("R", 80, 80, C, C); break;
                    case 4: drawBitmapString("R", 80, 80, 2.0f, C, C, false); break;
                    case 5: drawBitmapString("R", Vec3(80, 80, 0)); break;
                    case 6: drawBitmapStringHighlight("R", 80, 80, Color(0,0,0,0), color); break;
                    default:
                        camera.begin();
                        if (path == 7) drawBitmapString("R", Vec3(0,0,0));
                        if (path == 8) drawBitmapString("R", Vec3(0,0,0), 2.0f);
                        if (path == 9) drawBitmapString("R", Vec3(0,0,0), C, C);
                        if (path == 10) drawBitmapString("R", 80, 80, 2.0f, C, C);
                        camera.end();
                        break;
                }
            };
            auto render = [&](BlendMode blend, Color color, Color background) {
                pushStyle();
                setBlendMode(blend);
                fbo_.begin(background.r, background.g, background.b, background.a);
                drawPath(color);
                check("bitmap draw preserves blend mode", getBlendMode() == blend);
                fbo_.end();
                popStyle();
                Image8 px(kW*kH*4);
                if (!fbo_.readPixels(px.data())) px.clear();
                return px;
            };
            const auto mask = render(BlendMode::Alpha, Color(1), Color(0,0,0,1));
            const BlendMode modes[] = {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply,
                BlendMode::Screen, BlendMode::Subtract, BlendMode::Disabled};
            // Destination/source are both (.25,.5,.75), source alpha is .5.
            const int expected[][4] = {{64,128,191,255}, {96,192,255,255}, {40,96,167,255},
                {88,160,215,255}, {32,64,95,255}, {64,128,191,128}};
            for (int i = 0; i < 6; ++i) {
                const auto px = render(modes[i], source, destination);
                bool matches = !mask.empty() && !px.empty();
                int ink = 0;
                if (matches) for (size_t j = 0; j < mask.size(); j += 4) {
                    if (mask[j] != 255) continue;
                    ++ink;
                    for (int channel = 0; channel < 4; ++channel)
                        matches &= closeTo(px[j+channel], expected[i][channel]);
                }
                check("bitmap blend path " + to_string(path) + " mode " + to_string(i), matches && ink > 0);
            }
        }
        // Highlight background must follow the same mode as its foreground.
        pushStyle();
        setBlendMode(BlendMode::Add);
        fbo_.begin(destination.r, destination.g, destination.b, destination.a);
        drawBitmapStringHighlight("R", 80, 80, Color(0,0,0), Color(0,0,0));
        fbo_.end();
        Pixels pixels; pixels.allocate(kW,kH,4);
        check("highlight readback", fbo_.readPixels(pixels.getData()));
        const Color background = pixels.getColor(77,80);
        check("Add black highlight background is invisible", closeTo(int(background.r*255),64) &&
            closeTo(int(background.g*255),128) && closeTo(int(background.b*255),191));
        popStyle();
    }

    // CPU draw submission only; no timing threshold is used for correctness.
    void bitmapBenchmark() {
        pushStyle();
        for (BlendMode blend : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply, BlendMode::Screen}) {
            setBlendMode(blend);
            vector<double> samples;
            for (int trial = 0; trial < 12; ++trial) {
                fbo_.begin(0,0,0,1);
                setColor(1);
                drawBitmapString("A", 0, 0); // warm atlas and pipeline
                const auto start = chrono::steady_clock::now();
                for (int i = 0; i < 5000; ++i) drawBitmapString("A", 0, 0);
                const auto finish = chrono::steady_clock::now();
                fbo_.end();
                if (trial) samples.push_back(chrono::duration<double, milli>(finish-start).count());
            }
            sort(samples.begin(), samples.end());
            printf("BITMAP_BENCH mode=%d calls=5000 median_ms=%.6f trials=11\n", int(blend), samples[samples.size()/2]);
        }
        popStyle();
    }

    Fbo fbo_;
};

} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
    check("overload set resolves (compile-time checks)", true);
    bool gpu = false;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--gpu-check") == 0) gpu = true;
        else if (strcmp(argv[i], "--benchmark-bitmap") == 0) benchmarkBitmap = true;
        else if (strcmp(argv[i], "--dump") == 0 && i + 1 < argc) dumpDir = argv[++i];
    }
    if (!gpu) {
        printf("SKIP pixel checks: bitmapStringScale needs --gpu-check and a display\n");
        return failures ? 1 : 0;
    }
    if (!dumpDir.empty()) filesystem::create_directories(dumpDir);
    WindowSettings settings;
    settings.setSize(kW, kH);
    settings.setHighDpi(false);
    return tcCoreTest::runDisplayTest<ScaleApp>(settings, failures, [] {
        check("pixel checks completed", completed);
        printf("\n%s  (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
    });
}

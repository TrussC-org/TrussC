// =============================================================================
// bitmapStringExample - Text with the built-in bitmap font.
//
// drawBitmapString() needs no font file. It draws ASCII out of the box, at
// any whole-number scale, with the alignment you ask for.
// You can add glyphs of your own with registerGlyphs() (here: a heart, a star,
// a smiley and a walking figure), and swap a glyph's picture every frame with
// updateGlyph() to animate it. Characters with no glyph show as a hollow box.
// =============================================================================

#include "tcApp.h"

using namespace std;
using namespace tc;

// ---------------------------------------------------------------------------
// Hand-authored glyphs (compile-time)
// ---------------------------------------------------------------------------
namespace {

// A heart, fullwidth (16x13).
constexpr auto HEART = bitmapfont::compile16x13({
    "................",
    "..###.....###...",
    ".#####...#####..",
    ".######.######..",
    ".#############..",
    ".#############..",
    "..###########...",
    "...#########....",
    "....#######.....",
    ".....#####......",
    "......###.......",
    ".......#........",
    "................"
});

// A star, fullwidth.
constexpr auto STAR = bitmapfont::compile16x13({
    "................",
    ".......#........",
    "......###.......",
    "......###.......",
    ".#############..",
    "..###########...",
    "...#########....",
    "....#######.....",
    "...#########....",
    "...####.####....",
    "..###.....###...",
    "..#.........#...",
    "................"
});

// A tiny pixel character, fullwidth — 2 walk-cycle frames for the animation.
constexpr auto CHAR_FRAME_0 = bitmapfont::compile16x13({
    "................",
    "......####......",
    "......#..#......",
    "......####......",
    ".....######.....",
    ".#...######...#.",
    ".#...######...#.",
    ".#####....#####.",
    ".....######.....",
    "......#..#......",
    "......#..#......",
    "......#..#......",
    ".....##..##....."
});
constexpr auto CHAR_FRAME_1 = bitmapfont::compile16x13({
    "................",
    "......####......",
    "......#..#......",
    "......####......",
    ".....######.....",
    "..#..######..#..",
    "...#.######.#...",
    "....##....##....",
    ".....######.....",
    "......#..#......",
    "......#..#......",
    ".....##..##.....",
    "....##....##...."
});

// Halfwidth custom glyph: a tiny smiley to drop into ASCII strings.
constexpr auto SMILEY = bitmapfont::compile8x13({
    "........",
    "........",
    "........",
    "........",
    "..####..",
    ".#....#.",
    "#.#..#.#",
    "#......#",
    "#.#..#.#",
    "#..##..#",
    ".#....#.",
    "..####..",
    "........"
});

}  // namespace

void tcApp::setup() {
    // Register custom glyphs. Codepoints in the Private Use Area (U+E000..)
    // never collide with real characters — perfect for ad-hoc additions.
    static constexpr bitmapfont::Glyph GLYPHS[] = {
        { 0x2665, HEART.data(),   bitmapfont::Width::Fullwidth },   // ♥
        { 0x2605, STAR.data(),    bitmapfont::Width::Fullwidth },   // ★
        { 0xE000, CHAR_FRAME_0.data(), bitmapfont::Width::Fullwidth }, // animated
        { 0xE100, SMILEY.data(),  bitmapfont::Width::Halfwidth },  // smiley (PUA)
    };
    bitmapfont::registerGlyphs(GLYPHS);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    const float left = 60, right = 560;

    // Animate: swap the picture of U+E000 between two frames, six times a second
    int frame = int(getElapsedTimef() * 6) % 2;
    bitmapfont::updateGlyph(0xE000, frame == 0 ? CHAR_FRAME_0.data() : CHAR_FRAME_1.data());

    // The positions passed to the aligned strings: x for the upper three, y for the lower three
    setColor(0.95f, 0.42f, 0.40f);
    drawLine(right + 160, 84, right + 160, 170);
    drawLine(right, 262, right + 330, 262);

    // ---- Labels ----
    setColor(0.55f);
    drawBitmapString("scale 1", left, 60);
    drawBitmapString("scale 2", left, 130);
    drawBitmapString("scale 4", left, 210);
    drawBitmapString("Left, Center, Right", right, 60);
    drawBitmapString("Top, Center, Bottom", right, 210);
    drawBitmapString("registerGlyphs() and updateGlyph()", left, 340);
    drawBitmapString("characters with no glyph", left, 450);

    // ---- Text ----
    setColor(0.9f);

    // Scale: the last argument
    drawBitmapString("The quick brown fox jumps over the lazy dog 0123456789", left, 82);
    drawBitmapString("Hello, world!", left, 152, 2.0f);
    drawBitmapString("RETRO", left, 232, 4.0f);

    // Horizontal alignment: which side of the text sits on x
    setTextAlign(Direction::Left, Direction::Top);
    drawBitmapString("Left", right + 160, 86, 2.0f);
    setTextAlign(Direction::Center, Direction::Top);
    drawBitmapString("Center", right + 160, 114, 2.0f);
    setTextAlign(Direction::Right, Direction::Top);
    drawBitmapString("Right", right + 160, 142, 2.0f);

    // Vertical alignment: which part of the text sits on y
    setTextAlign(Direction::Left, Direction::Top);
    drawBitmapString("Top", right, 262, 2.0f);
    setTextAlign(Direction::Left, Direction::Center);
    drawBitmapString("Center", right + 80, 262, 2.0f);
    setTextAlign(Direction::Left, Direction::Bottom);
    drawBitmapString("Bottom", right + 210, 262, 2.0f);

    // Back to the default for everything else
    setTextAlign(Direction::Left, Direction::Top);

    // Registered glyphs, written as UTF-8: [walker] walks past [star] [heart] [smiley]
    drawBitmapString("\xee\x80\x80 walks past \xe2\x98\x85 \xe2\x99\xa5 \xee\x84\x80", left, 364, 3.0f);

    // Kanji and Hangul are not registered, so they show as boxes
    drawBitmapString("Kanji: \xe6\xbc\xa2\xe5\xad\x97 / Hangul: \xed\x95\x9c", left, 474, 3.0f);
}

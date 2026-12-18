// =============================================================================
// textureExample - Texture filter and wrap modes.
//
// Filter: how a small image looks when it is drawn large.
//         Nearest keeps the pixels sharp, Linear blends between them.
//         Image::resize() is a different thing: it makes a new, larger image
//         on the CPU with bicubic interpolation, which is smoother than Linear.
// Wrap:   what is shown when you ask for an area larger than the image.
//         Repeat tiles it, ClampToEdge stretches its last pixels,
//         MirroredRepeat tiles it flipped every other time.
// =============================================================================

#include "tcApp.h"

// Pixel art, one character per pixel
static const char* kHeart[16] = {
    "................",
    "..XXXX....XXXX..",
    ".XrrrrX..XrrrrX.",
    "XrwwrrrXXrrrrrrX",
    "XrwrrrrrrrrrrrrX",
    "XrrrrrrrrrrrrrsX",
    "XrrrrrrrrrrrrrsX",
    "XrrrrrrrrrrrrssX",
    ".XrrrrrrrrrrrsX.",
    "..XrrrrrrrrrsX..",
    "...XrrrrrrrsX...",
    "....XrrrrrsX....",
    ".....XrrrsX.....",
    "......XrsX......",
    ".......XX.......",
    "................",
};

static const char* kBrick[8] = {
    "mmmmmmmm",
    "lbbmlbbm",
    "lbbmlbbm",
    "dddmdddm",
    "mmmmmmmm",
    "bmlbbmlb",
    "bmlbbmlb",
    "dmdddmdd",
};

static Color colorOf(char c) {
    switch (c) {
        case 'X': return Color(0.35f, 0.10f, 0.14f);   // heart outline
        case 'r': return Color(0.95f, 0.42f, 0.40f);   // heart
        case 'w': return Color(1.00f, 0.85f, 0.82f);   // heart highlight
        case 's': return Color(0.78f, 0.28f, 0.32f);   // heart shade
        case 'b': return Color(0.80f, 0.42f, 0.30f);   // brick
        case 'l': return Color(0.90f, 0.55f, 0.40f);   // brick, lit side
        case 'd': return Color(0.58f, 0.28f, 0.20f);   // brick, shaded side
        case 'm': return Color(0.55f, 0.55f, 0.50f);   // mortar
    }
    return Color(0, 0, 0, 0);                           // '.': transparent
}

// Make a size x size image from the rows above
static void makeImage(Image& image, const char* rows[], int size) {
    image.allocate(size, size, 4);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            image.setColor(x, y, colorOf(rows[y][x]));
        }
    }
    image.update();   // send the pixels to the GPU
}

void tcApp::setup() {
    makeImage(heartNearest, kHeart, 16);
    heartNearest.setFilter(TextureFilter::Nearest);

    makeImage(heartLinear, kHeart, 16);
    heartLinear.setFilter(TextureFilter::Linear);

    makeImage(heartResized, kHeart, 16);
    heartResized.resize(192, 192);

    makeImage(brickRepeat, kBrick, 8);
    brickRepeat.setFilter(TextureFilter::Nearest);
    brickRepeat.setWrap(TextureWrap::Repeat);

    makeImage(brickClamp, kBrick, 8);
    brickClamp.setFilter(TextureFilter::Nearest);
    brickClamp.setWrap(TextureWrap::ClampToEdge);

    makeImage(brickMirrored, kBrick, 8);
    brickMirrored.setFilter(TextureFilter::Nearest);
    brickMirrored.setWrap(TextureWrap::MirroredRepeat);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    const float size = 192;   // 12 screen pixels per heart pixel, 8 per brick pixel
    const float filterY = 90, wrapY = 350;

    // Backgrounds of the two heart tiles
    setColor(0.15f, 0.17f, 0.22f);
    drawRect(60, filterY, size, size);
    drawRect(300, filterY, size, size);
    drawRect(540, filterY, size, size);

    // Filter: 16 pixels drawn 192 wide
    setColor(1.0f);
    heartNearest.draw(60, filterY, size, size);
    heartLinear.draw(300, filterY, size, size);
    heartResized.draw(540, filterY);
    heartNearest.draw(780, filterY, 16, 16);

    // Wrap: ask for 24 x 24 pixels of an 8 x 8 image, three tiles each way
    brickRepeat.getTexture().drawSubsection(60, wrapY, size, size, 0, 0, 24, 24);
    brickClamp.getTexture().drawSubsection(300, wrapY, size, size, 0, 0, 24, 24);
    brickMirrored.getTexture().drawSubsection(540, wrapY, size, size, 0, 0, 24, 24);

    setColor(0.9f);
    drawBitmapString("TextureFilter::Nearest", 60, filterY - 22);
    drawBitmapString("TextureFilter::Linear", 300, filterY - 22);
    drawBitmapString("Image::resize()", 540, filterY - 22);
    drawBitmapString("16 x 16", 780, filterY - 22);
    drawBitmapString("TextureWrap::Repeat", 60, wrapY - 22);
    drawBitmapString("TextureWrap::ClampToEdge", 300, wrapY - 22);
    drawBitmapString("TextureWrap::MirroredRepeat", 540, wrapY - 22);
}

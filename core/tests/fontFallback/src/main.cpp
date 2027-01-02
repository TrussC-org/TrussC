#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "../../common/tcFontFallbackFixture.h"
#include <array>
#include <cstdio>
#include <chrono>

namespace trussc::internal {
// Test-only access for face selection, async readiness, and metric checks.
// No policy switch is added to Font's public API or to production layout.
struct FontFallbackTestAccess {
    static size_t fallbackCount(const Font& font) { return font.fallbacks_.size(); }
    static size_t pendingCount(const Font& font) { return font.pendingFallbacks_.size(); }
    static const Font& firstFallback(const Font& font) { return *font.fallbacks_.front(); }
    // Native file decode uses the same child ownership/publication path as a
    // Web URL, while allowing deterministic completion without network access.
    static void pendingFace(Font& font, const fs::path& path) {
        auto face = std::make_shared<Font>();
        face->loadAsync(path, font.logicalSize_);
        font.fallbacks_.push_back(std::move(face));
    }
    // Exercise the production Web set state machine with real prepared local
    // faces. No fetch, CDN, clock, or browser is involved.
    static bool namedReadiness(const Font& main, const Font& extra, bool failExtra, bool cached, bool failLast = true) {
        Font target(main); // A reload must hide even a previously loaded main.
        Font::AsyncState state;
        state.key = main.cacheKey_;
        state.input = {"offline named set", state.key.fontPath, state.key.faceIndex, false};
        state.namedUrls = {state.key.fontPath, extra.cacheKey_.fontPath, "offline third file"};
        state.candidate = main.atlasManager_;
        state.cached = cached;
        state.dpi = main.dpiScale_;
        state.size = main.logicalSize_;
        state.result = LoadResult::success();
        target.namedLoading_ = true;
        if (!Font::advanceNamedUrl(state) || target.isLoaded() || state.candidate) return false;
        state.candidate = failExtra ? nullptr : extra.atlasManager_;
        state.result = failExtra ? LoadResult::fail(LoadError::DecodeFailed, "offline failure") : LoadResult::success();
        state.cached = cached;
        if (!Font::advanceNamedUrl(state) || target.isLoaded()) return false;
        // A later failure must still preserve an earlier successful member.
        state.candidate = failLast ? nullptr : main.atlasManager_;
        state.result = failLast ? LoadResult::fail(LoadError::DecodeFailed, "offline final failure") : LoadResult::success();
        state.urlTimeout = failLast;
        if (Font::advanceNamedUrl(state) || !state.result || state.urlTimeout || target.isLoaded()) return false;
        target.applyAsync(state);
        return target.isLoaded() && target.fallbacks_.size() == (failExtra ? 0u : 1u) + (failLast ? 0u : 1u) &&
            (failExtra || !target.getGlyphPath(U'日').empty());
    }
    static bool namedFirstFailure() {
        Font target;
        Font::AsyncState state;
        state.namedUrls = {"offline main", "offline extra"};
        state.result = LoadResult::fail(LoadError::DecodeFailed, "offline main failure");
        target.namedLoading_ = true;
        if (Font::advanceNamedUrl(state) || !state.namedFiles.empty()) return false;
        target.applyAsync(state);
        return !target.isLoaded() && !state.result;
    }
    static FontAtlasManager* face(const Font& font, uint32_t cp) { return font.faceFor(cp); }
    static std::array<float, 3> metrics(const Font& font, int rule, const std::u32string& line) {
        std::vector<FontAtlasManager*> faces;
        if (rule == 1) faces.push_back(font.atlasManager_.get());
        else if (rule == 3) faces = font.loadedFaces();
        else for (uint32_t cp : line) faces.push_back(font.faceFor(cp));
        if (faces.empty()) faces.push_back(font.atlasManager_.get());
        std::array<float, 3> result{};
        for (auto* face : faces) {
            result[0] = std::max(result[0], face->getLineHeight() / font.dpiScale_);
            result[1] = std::max(result[1], face->getAscent() / font.dpiScale_);
            result[2] = std::min(result[2], face->getDescent() / font.dpiScale_);
        }
        return result;
    }
};
}
using namespace tc;
namespace {
int failures = 0;
bool gpuCompleted = false;
fs::path fixture, fallbackFile, secondFallbackFile, pictureDir;
void check(const char* name, bool ok) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}
bool approxEq(float a, float b) { return std::fabs(a - b) < 0.0001f; }
void nameTableChecks() {
    const std::string root = "https://cdn.jsdelivr.net/fontsource/fonts/";
    for (const auto& pair : std::array<std::pair<const char*, const char*>, 3>{{
        {"Noto Sans", "noto-sans"}, {"Noto Serif", "noto-serif"}, {"Noto Sans Mono", "noto-sans-mono"}}}) {
        const auto urls = internal::webFontUrls(pair.first);
        check("Latin name resolves to pinned main", urls == std::vector<std::string>{root + pair.second + "@5.3.1/latin-400-normal.ttf"});
    }
    for (const auto& pair : std::array<std::pair<const char*, const char*>, 2>{{
        {"Noto Sans JP", "noto-sans-jp"}, {"Noto Serif JP", "noto-serif-jp"}}}) {
        check("JP name resolves to Latin then Japanese at same pin", internal::webFontUrls(pair.first) ==
            std::vector<std::string>{root + pair.second + "@5.3.2/latin-400-normal.ttf",
                                     root + pair.second + "@5.3.2/japanese-400-normal.ttf"});
    }
    check("unknown Web name rejected", internal::webFontUrls("unknown face").empty());
}
void cpuChecks() {
    nameTableChecks();
    Font font, mainOnly, japanese;
    check("fallback before main fails", !font.addFallback(fallbackFile));
    check("main loads", bool(font.load(fixture, 24)));
    check("reference main loads", bool(mainOnly.load(fixture, 24)));
    check("fallback reference loads", bool(japanese.load(fallbackFile, 24)));
    using Readiness = internal::FontFallbackTestAccess;
    check("named set publishes all successful files together", Readiness::namedReadiness(mainOnly, japanese, false, false, false));
    check("named set waits for every file before publication", Readiness::namedReadiness(mainOnly, japanese, false, false));
    check("named set cached files obey same readiness", Readiness::namedReadiness(mainOnly, japanese, false, true));
    check("named set secondary failures publish main after all attempts", Readiness::namedReadiness(mainOnly, japanese, true, false));
    check("named set first failure remains fatal", Readiness::namedFirstFailure());
    const float missingWidth = font.getWidth("日"); // Cache main .notdef first.
    check("fallback appends", bool(font.addFallback(fallbackFile)));
    using Access = internal::FontFallbackTestAccess;
    check("first face containing A wins", Access::face(font, 'A') == Access::face(mainOnly, 'A'));
    check("missing glyph selects fallback after earlier miss", Access::face(font, U'日') == Access::face(japanese, U'日'));
    check("fallback width replaces missing glyph", !approxEq(missingWidth, font.getWidth("日")) &&
          approxEq(font.getWidth("A日"), mainOnly.getWidth("A") + japanese.getWidth("日")));
    check("missing everywhere uses main notdef", Access::face(font, U'語') == Access::face(mainOnly, 'A'));
    check("fallback outline", !font.getGlyphPath(U'日').empty() &&
          font.getGlyphPath(U'日').getVertices().size() == japanese.getGlyphPath(U'日').getVertices().size());
    check("largest line height", approxEq(font.getLineHeight(), std::max(mainOnly.getLineHeight(), japanese.getLineHeight())));
    check("largest ascent", approxEq(font.getAscent(), std::max(mainOnly.getAscent(), japanese.getAscent())));
    check("deepest descent", approxEq(font.getDescent(), std::min(mainOnly.getDescent(), japanese.getDescent())));
    const auto pages = font.getAtlasCount();
    const auto bytes = font.getMemoryUsage();
    const auto glyphs = font.getLoadedGlyphCount();
    check("same main face is a no-op", bool(font.addFallback(fixture)));
    for (int i = 0; i < 10000; ++i) font.addFallback(fallbackFile);
    check("per-frame duplicates have bounded list", Access::fallbackCount(font) == 1);
    check("same shared face counted once", font.getAtlasCount() == pages && font.getMemoryUsage() == bytes && font.getLoadedGlyphCount() == glyphs);
    check("duplicate fallbacks preserve metrics", font.getLineHeight() == std::max(mainOnly.getLineHeight(), japanese.getLineHeight()) &&
          font.getAscent() == std::max(mainOnly.getAscent(), japanese.getAscent()) &&
          font.getDescent() == std::min(mainOnly.getDescent(), japanese.getDescent()));
    check("aggregate memory", bytes == mainOnly.getMemoryUsage() + japanese.getMemoryUsage());
    check("aggregate glyph count", glyphs == mainOnly.getLoadedGlyphCount() + japanese.getLoadedGlyphCount());
    check("aggregate atlas lookup", font.getAtlas(pages - 1) != nullptr && font.getAtlas(pages) == nullptr);
    Font ordered(font);
    check("second fallback appends", bool(ordered.addFallback(secondFallbackFile)));
    Font differentList(mainOnly);
    check("independent fallback appends", bool(differentList.addFallback(secondFallbackFile)));
    Font secondReference;
    secondReference.load(secondFallbackFile, 24);
    check("shared main cache does not share fallback selection", Access::face(differentList, U'日') == Access::face(secondReference, U'日') && Access::face(font, U'日') == Access::face(japanese, U'日'));
    check("main-only cached miss stays isolated", approxEq(mainOnly.getWidth("日"), missingWidth));
    Font larger;
    larger.load(fallbackFile, 60);
    check("fallback uses main size despite differently sized cached font", approxEq(font.getWidth("日"), japanese.getWidth("日")) && !approxEq(font.getWidth("日"), larger.getWidth("日")));
    const auto ink = font.getGlyphInkBox(U'日');
    const auto referenceInk = japanese.getGlyphInkBox(U'日');
    check("fallback ink bounds match supplying face", ink.x == referenceInk.x && ink.y == referenceInk.y && ink.width == referenceInk.width && ink.height == referenceInk.height);
    check("boundary has no kerning", approxEq(font.getWidth("A日A"), 2 * mainOnly.getWidth("A") + japanese.getWidth("日")));
    check("first fallback with the glyph wins", Access::face(ordered, U'日') == Access::face(japanese, U'日'));
#ifndef __EMSCRIPTEN__
    check("native URL fallback reports unsupported", font.addFallback("https://example.invalid/font.ttf").error == LoadError::UnsupportedFormat);
    check("unsupported fallback preserves main", font.isLoaded());
#endif
    Font copied(font), moved(std::move(copied)), assigned;
    assigned = moved;
    check("copy and move retain fallback", approxEq(assigned.getWidth("日"), japanese.getWidth("日")));
    check("failed fallback preserves main", !font.addFallback(fixture.parent_path() / "missing-font.ttf") && font.isLoaded());
    check("invalid fallback face rejected", !font.addFallback(fallbackFile, 1));
    font.enableWrap(true);
    font.setMaxLineLength(font.getWidth("A日") - 1);
    check("wrap measures fallback advances", font.getHeight("A日") == 2 * font.getLineHeight());
    font.enableWrap(false);
    font.setWritingMode(WritingMode::VerticalRL);
    japanese.setWritingMode(WritingMode::VerticalRL);
    float actualBaseline = 0, expectedBaseline = 0;
    font.forEachGlyph("日", 0, 0, Direction::Right, Direction::Top, [&](const Font::PlacedGlyph& p) { actualBaseline = p.baselineY; });
    japanese.forEachGlyph("日", 0, 0, Direction::Right, Direction::Top, [&](const Font::PlacedGlyph& p) { expectedBaseline = p.baselineY; });
    check("vertical baseline uses supplying face", actualBaseline == expectedBaseline);
    font.setOversampling(2);
    check("option change preserves fallback", !font.getGlyphPath(U'日').empty());
    font.addFallback(fallbackFile);
    check("option change keeps additions idempotent", Access::fallbackCount(font) == 1);
    font.clearAtlas();
    check("clear covers every face", font.getLoadedGlyphCount() == 0);
    check("atlas clear retains fallback list", Access::fallbackCount(font) == 1 && !font.getGlyphPath(U'日').empty());
    check("addition after atlas clear stays idempotent", bool(font.addFallback(fallbackFile)) && Access::fallbackCount(font) == 1);
    check("reload main succeeds", bool(font.load(fixture, 24)));
    check("reload clears fallbacks", font.getGlyphPath(U'日').empty());
    check("addition after reload loads a new fallback", bool(font.addFallback(fallbackFile)) && !font.getGlyphPath(U'日').empty());
}
void settleFallbacks() {
    internal::waitForResourceLoadsForTests();
#ifdef __EMSCRIPTEN__
    internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
#endif
    internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
}
void lifetimeChecks() {
    using Access = internal::FontFallbackTestAccess;
    Font font, reference;
    reference.load(fallbackFile, 31);
    font.loadAsync(fixture, 31);
    for (int i = 0; i < 10000; ++i) font.addFallback(fallbackFile);
    check("pending main deduplicates requests", Access::pendingCount(font) == 1);
    settleFallbacks();
    check("fallback queued before main commits uses new size", font.isLoaded() && approxEq(font.getWidth("日"), reference.getWidth("日")));
    font.loadAsync(fixture, 19);
    font.addFallback(fallbackFile);
    settleFallbacks();
    reference.load(fallbackFile, 19);
    check("async reload uses replacement size", approxEq(font.getWidth("日"), reference.getWidth("日")));
    font.load(fixture, 19);
    Access::pendingFace(font, fallbackFile);
    Font copy(font), moved(std::move(font)), assigned;
    assigned = copy;
    copy.load(fixture, 19);
    settleFallbacks();
    check("pending child survives copy/move and source reload", !moved.getGlyphPath(U'日').empty() && !assigned.getGlyphPath(U'日').empty() && copy.getGlyphPath(U'日').empty());
    {
        Font destroyed;
        destroyed.load(fixture, 19);
        Access::pendingFace(destroyed, fallbackFile);
    }
    settleFallbacks();
    check("destroy pending child drains safely", true);
    Font survivor;
    {
        Font destroyed;
        destroyed.load(fixture, 19);
        Access::pendingFace(destroyed, fallbackFile);
        survivor = destroyed;
    }
    settleFallbacks();
    check("copied child survives source destruction", !survivor.getGlyphPath(U'日').empty());
    for (bool oversampling : {true, false}) {
        Font source;
        source.load(fixture, 19);
        Access::pendingFace(source, fallbackFile);
        Font observer(source);
        settleFallbacks();
        if (oversampling) source.setOversampling(2);
        else source.setMipmaps(false);
        check(oversampling ? "completed shared fallback oversampling stays independent" : "completed shared fallback mipmaps stay independent",
            !observer.getGlyphPath(U'日').empty() &&
            (oversampling ? Access::firstFallback(observer).getOversampling() == 1 && Access::firstFallback(source).getOversampling() == 2
                          : Access::firstFallback(observer).getMipmaps() && !Access::firstFallback(source).getMipmaps()));

        Font pending;
        pending.load(fixture, 19);
        Access::pendingFace(pending, fallbackFile);
        Font survivor(pending);
        if (oversampling) pending.setOversampling(2);
        else pending.setMipmaps(false);
        settleFallbacks();
        check(oversampling ? "oversampling cancels only this copy's pending fallback" : "mipmap change cancels only this copy's pending fallback",
            !survivor.getGlyphPath(U'日').empty() && !Access::firstFallback(pending).isLoading() &&
            !Access::firstFallback(pending).isLoaded());
    }
    const auto broken = fs::path(fallbackFile.string() + "-broken.ttf");
    { std::ofstream out(broken); out << "broken font"; }
    int errors = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) { if (e.level == LogLevel::Error) ++errors; });
    Font failed;
    failed.load(fixture, 19);
    Access::pendingFace(failed, broken);
    settleFallbacks();
    check("bad async fallback logs exactly one error and preserves main", errors == 1 && failed.isLoaded() && !failed.getGlyphPath('A').empty());
    errors = 0;
    check("bad synchronous fallback rejected", !failed.addFallback(broken));
    check("bad synchronous fallback logs one error", errors == 1 && failed.isLoaded());
    // A sparse file reaches the main font's pre-allocation 1 GiB bound without
    // storing a large fixture or allocating its payload.
    fs::resize_file(broken, 0x40000000u);
    errors = 0;
    check("oversized fallback rejected before allocation", !failed.addFallback(broken));
    check("oversized fallback logs one error and keeps main", errors == 1 && failed.isLoaded());
    fs::remove(broken);
    font.loadAsync(fixture, 19);
    font.addFallback(fallbackFile);
    font.clearAtlas();
    settleFallbacks();
    check("clear cancels main load and queued requests", !font.isLoading() && Access::pendingCount(font) == 0 && Access::fallbackCount(font) == 0);
}
struct CpuApp : App {
    void setup() override { cpuChecks(); lifetimeChecks(); exitApp(); }
};

struct PictureApp : App {
    Fbo fbo;
    void independentAlignmentChecks() {
        Font font;
        check("alignment main loads", bool(font.load(fixture, 36)));
        font.setGridFit(false);
        internal::FontFallbackTestAccess::pendingFace(font, fallbackFile);
        GlyphBatch batch;
        batch.setFont(font);
        const std::array directions{Direction::Top, Direction::Center, Direction::Bottom, Direction::Baseline};
        const std::array<uint32_t, 2> codepoints{U'A', U'日'};
        const std::array<std::string, 2> strings{"A", "日"};
        auto matrix = [](size_t column, size_t row) {
            return Mat4::translate(100.f + float(column) * 180, 80.f + float(row) * 130, 0)
                * Mat4::scale(0.75f);
        };
        auto add = [&] {
            for (size_t row = 0; row < 2; ++row) {
                batch.setAlignToInk(row == 1);
                for (size_t column = 0; column < directions.size(); ++column) {
                    batch.setAlign(Direction::Center, directions[column]);
                    for (auto cp : codepoints) batch.add(cp, matrix(column, row), Color(1));
                }
            }
        };
        add(); // Cold glyphs, before the asynchronous face has been published.
        settleFallbacks();
        auto compare = [&](const char* label) {
            fbo.begin(0, 0, 0, 1);
            batch.draw();
            fbo.end();
            Pixels actual, expected;
            check("independent batch readback", fbo.readPixels(actual));
            fbo.begin(0, 0, 0, 1);
            setColor(1);
            for (size_t row = 0; row < 2; ++row) for (size_t column = 0; column < directions.size(); ++column) {
                pushMatrix();
                setMatrix(matrix(column, row));
                for (size_t i = 0; i < codepoints.size(); ++i) {
                    if (row == 1) {
                        const auto center = font.getGlyphInkBox(codepoints[i]).getCenter();
                        font.drawString(strings[i], -center.x, -center.y, Direction::Left, Direction::Baseline);
                    } else font.drawString(strings[i], 0, 0, Direction::Center, directions[column]);
                }
                popMatrix();
            }
            fbo.end();
            check("independent reference readback", fbo.readPixels(expected));
            check(label, actual.getTotalBytes() == expected.getTotalBytes() &&
                std::memcmp(actual.getData(), expected.getData(), actual.getTotalBytes()) == 0);
        };
        compare("arriving fallback replays each independent alignment and ink pivot");
        font.clearAtlas();
        compare("atlas clear reacquires glyphs without changing independent alignment");
        for (int spacing = 0; spacing < 3; ++spacing) {
            font.resetLineHeight();
            if (spacing == 1) font.setLineHeightEm(1.5f);
            if (spacing == 2) font.setLineHeight(40);
            batch.setFont(font);
            add();
            compare("fallback independent alignment follows committed line height");
        }
    }
    bool render(Font& font, const std::string& text, Pixels& pixels, bool batch = false) {
        fbo.begin(0, 0, 0, 1);
        setColor(1, 1, 1);
        if (batch) {
            GlyphBatch glyphs;
            glyphs.setFont(font);
            glyphs.setAlign(Direction::Left, Direction::Baseline);
            glyphs.add(text, 20, 80);
            glyphs.draw();
        } else font.drawString(text, 20, 80, Direction::Left, Direction::Baseline);
        fbo.end();
        pixels.allocate(900, 300, 4);
        return fbo.readPixels(pixels.getData());
    }
    void setup() override { fbo.allocate(900, 300); }
    void draw() override {
        Font font, mainOnly, japanese;
        check("GPU main", bool(font.load(fixture, 36)) && bool(mainOnly.load(fixture, 36)));
        check("GPU fallback", bool(japanese.load(fallbackFile, 36)) && bool(font.addFallback(fallbackFile)));
        font.setGridFit(false);
        mainOnly.setGridFit(false);
        japanese.setGridFit(false);
        Pixels actual, expected;
        check("GPU reads fallback", render(font, "日", actual) && render(japanese, "日", expected));
        check("fallback pixels match supplying face", (actual.getTotalBytes() == expected.getTotalBytes() && std::memcmp(actual.getData(), expected.getData(), actual.getTotalBytes()) == 0));
        Pixels missing;
        check("GPU reads missing main glyph", render(mainOnly, "日", missing));
        check("fallback changes missing-glyph pixels", std::memcmp(actual.getData(), missing.getData(), actual.getTotalBytes()) != 0);
        if (!pictureDir.empty()) {
            fs::create_directories(pictureDir);
            check("fallback before save", bool(missing.save(pictureDir / "fallback-before.png")));
            check("fallback after save", bool(actual.save(pictureDir / "fallback-after.png")));
        }
        check("GPU reads overlap", render(font, "A", actual) && render(mainOnly, "A", expected));
        check("overlap pixels remain main face", (actual.getTotalBytes() == expected.getTotalBytes() && std::memcmp(actual.getData(), expected.getData(), actual.getTotalBytes()) == 0));
        check("GPU reads batch", render(font, "A日A", actual, true) && render(font, "A日A", expected));
        check("GlyphBatch matches immediate fallback pixels", (actual.getTotalBytes() == expected.getTotalBytes() && std::memcmp(actual.getData(), expected.getData(), actual.getTotalBytes()) == 0));
        GlyphBatch retained;
        retained.setFont(font);
        retained.setAlign(Direction::Left, Direction::Baseline);
        retained.add("A日A", 20, 80);
        font.clearAtlas();
        fbo.begin(0, 0, 0, 1);
        retained.draw();
        fbo.end();
        check("retained batch reads after clear", fbo.readPixels(actual.getData()));
        check("retained batch rebuilds every face after clear", std::memcmp(actual.getData(), expected.getData(), actual.getTotalBytes()) == 0);
        Font arriving;
        arriving.load(fixture, 36);
        arriving.setGridFit(false);
        internal::FontFallbackTestAccess::pendingFace(arriving, fallbackFile);
        GlyphBatch delayed;
        delayed.setFont(arriving);
        delayed.setAlign(Direction::Left, Direction::Baseline);
        delayed.add("A日A", 20, 80);
        settleFallbacks();
        check("arriving fallback reference pixels", render(arriving, "A日A", expected));
        fbo.begin(0, 0, 0, 1);
        delayed.draw();
        fbo.end();
        check("pending GlyphBatch reads", fbo.readPixels(actual.getData()));
        check("pending GlyphBatch relayout matches completed font", std::memcmp(actual.getData(), expected.getData(), actual.getTotalBytes()) == 0);
        independentAlignmentChecks();
        if (!pictureDir.empty()) comparisons();
        gpuCompleted = true;
        exitApp();
    }
    void comparisons() {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
        Font latinMain, japaneseMain;
        check("comparison Latin main", bool(latinMain.load("FreeSans", 28)) && bool(latinMain.addFallback(TC_FONT_SANS_JA)));
        check("comparison Japanese main", bool(japaneseMain.load(TC_FONT_SANS_JA, 28)) && bool(japaneseMain.addFallback("FreeSans")));
        const std::array<std::string, 4> lines{"TrussC draws text 0123456789.", "日本語の文章を描きます。", "Mixed text: 東京で creative coding.", "A final Latin line with numbers 2026."};
        const std::array<std::u32string, 4> cps{U"TrussC draws text 0123456789.", U"日本語の文章を描きます。", U"Mixed text: 東京で creative coding.", U"A final Latin line with numbers 2026."};
        fs::create_directories(pictureDir);
        Pixels contact;
        contact.allocate(2700, 600, 4);
        for (int order = 0; order < 2; ++order) for (int rule = 1; rule <= 3; ++rule) {
            Font& font = order == 0 ? latinMain : japaneseMain;
            font.setGridFit(false);
            fbo.begin(0.96f, 0.96f, 0.96f, 1);
            setColor(0.1f, 0.1f, 0.1f);
            drawBitmapString(std::string(order == 0 ? "FreeSans main / Noto Sans CJK JP fallback" : "Noto Sans CJK JP main / FreeSans fallback") + " - rule " + std::to_string(rule), 20, 20);
            float top = 60;
            for (size_t line = 0; line < lines.size(); ++line) {
                const auto m = internal::FontFallbackTestAccess::metrics(font, rule, cps[line]);
                const float baseline = top + (m[0] - (m[1] - m[2])) / 2 + m[1];
                setColor(0.75f, 0.8f, 0.85f);
                drawLine(15, baseline, 880, baseline);
                setColor(0.1f, 0.1f, 0.1f);
                font.drawString(lines[line], 20, baseline, Direction::Left, Direction::Baseline);
                std::printf("metrics order=%d rule=%d line=%zu height=%.3f ascent=%.3f descent=%.3f baseline=%.3f\n", order, rule, line, m[0], m[1], m[2], baseline);
                top += m[0];
            }
            fbo.end();
            Pixels pixels;
            pixels.allocate(900, 300, 4);
            check("comparison read", fbo.readPixels(pixels.getData()));
            check("comparison save", bool(pixels.save(pictureDir / (std::to_string(order) + "-rule-" + std::to_string(rule) + ".png"))));
            for (int row = 0; row < 300; ++row) std::memcpy(contact.getData() + ((order * 300 + row) * 2700 + (rule - 1) * 900) * 4, pixels.getData() + row * 900 * 4, 900 * 4);
        }
        check("contact sheet save", bool(contact.save(pictureDir / "contact-sheet.png")));
#endif
    }
};
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    fixture = fs::absolute(fs::path(__FILE__).parent_path() / "../../renderTargetState/src/fixture.ttf");
    for (auto dir = getExecutableDir(); !fs::exists(fixture) && dir.has_relative_path(); dir = dir.parent_path()) {
        if (fs::exists(dir / "renderTargetState/src/fixture.ttf")) fixture = dir / "renderTargetState/src/fixture.ttf";
    }
    fallbackFile = fs::temp_directory_path() / ("trussc-font-fallback-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ttf");
    check("remap existing fixture", tcCoreTest::writeFallbackFixture(fixture.parent_path() / "../../fontValign/src/half-leading.ttf", fallbackFile));
    secondFallbackFile = fs::path(fallbackFile.string() + "-second.ttf");
    check("second remapped fixture", tcCoreTest::writeFallbackFixture(fixture, secondFallbackFile));
    if (argc > 1 && std::string(argv[1]) == "--gpu-check") {
        if (argc > 2) pictureDir = fs::absolute(argv[2]);
        WindowSettings settings;
        settings.width = 900;
        settings.height = 300;
        return tcCoreTest::runDisplayTest<PictureApp>(settings, failures, [] { check("GPU checks completed", gpuCompleted); fs::remove(fallbackFile); fs::remove(secondFallbackFile); });
    }
    check("headless run", runHeadlessApp<CpuApp>() == 0);
    fs::remove(fallbackFile);
    fs::remove(secondFallbackFile);
    return failures ? 1 : 0;
}

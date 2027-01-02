// #821, PR 0. Frame-indexed scenes: no elapsed-time inputs or external assets.
#include <TrussC.h>
#include <tcxImGui.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "regression.glsl.h"
#include <array>
#include <chrono>
#include <functional>
#include <cstdio>
#include <cstring>
#include <set>
#if defined(SOKOL_GLCORE)
#include <GL/gl.h>
#elif defined(SOKOL_GLES3)
#include <GLES3/gl3.h>
#elif defined(SOKOL_D3D11)
#include <d3d11.h>
#include <dxgi.h>
#elif defined(SOKOL_METAL)
#include <objc/message.h>
#include <objc/runtime.h>
#endif
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#include <X11/Xlib.h>
#endif

using namespace tc;
namespace {
using Json = nlohmann::json;
using Rgba = std::array<int, 4>;
struct Scene { const char* name; int tolerance; };
// Baseline comparison tolerances (maximum difference in any RGBA8 channel).
// Only rasterized 3D/MSAA scenes have a nonzero allowance; never auto-adjust.
constexpr Scene scenes[] = {
    {"cameraNodeProjection", 0}, {"cameraNodeCurrent", 0}, {"cameraNodeSingle", 0}, {"cameraNodeSplit", 0}, {"cameraNodeParent", 0},
    {"cameraNodeExpired", 0}, {"cameraNodeDirect", 0}, {"cameraNodeDepth", 0}, {"cameraNodeTiles", 0},
    {"strokeRoundStartSquareEnd", 0}, {"strokeAlternatingMiterRoundBevel", 0},
    {"strokeClosedMixedJoins", 0}, {"strokeMidCapChangeEndOnly", 0},
    {"strokeConstantStyles", 0},
    {"cpuNormalUniformSphere", 0},
    {"cpuNormalUniformBox", 0},
    {"cpuNormalNonUniform", 0},
    {"cpuNormalRotated", 0},
    {"cpuNormalMirror", 0},
    {"pbrNormalUniformSphere", 0},
    {"pbrNormalUniformBox", 0},
    {"pbrNormalNonUniform", 0},
    {"pbrNormalRotated", 0},
    {"pbrNormalMirror", 0},
    {"pbrNormalTangent", 0},
    {"pbrDefaultLight", 2}, {"pbrLightAmbientAo", 2},
    {"pbrLightStates", 2}, {"pbrShadowEnabledState", 2}, {"pbrShadowDisabledState", 2},
    {"defaultDepth", 0}, {"pushShaderDraws", 0}, {"blendModes", 0}, {"text", 0}, {"premultImage", 0},
    {"fboTintAlpha", 0}, {"fboCopyStraightAlpha", 0},
    {"fboClearLoad", 0}, {"msaaResolve", 2}, {"transformPbr", 2},
    {"easyCamFbo", 2}, {"scissorFbo", 0}, {"fullscreenShader", 0},
    {"pbrShadowFbo", 2}, {"pointMeshTransform", 2},
    {"resizePixelPerfect", 0}, {"userShaderOtherFormat", 0},
    {"readbackRoundTrip", 0}, {"midFrameFlush", 0}, {"midPassClear", 0},
    {"sglFboInterrupt", 0}, {"textureImmediate", 0}, {"msaaInterrupted", 2}, {"depthStencil", 0}, {"imguiWindowFbo", 0},
    {"indexedVertices", 0}, {"fontLineHeightEm", 0}, {"tweenRotationZ", 0},
    {"projectorSquareAspect", 2}, {"projectorWideAspect", 2},
    {"roundedRectDepth", 0}, {"roundedRect2D", 0},
    {"viewportBlend", 0}, {"viewportNodeBaseline", 0},
    {"pointBlendModes", 0}, {"pushShaderPrimitives", 0},
    {"lightNodePose", 0}, {"lightNodeNested", 0}, {"lightNodeSplit", 0},
    {"sceneShadowDirectional", 0},
    {"sceneShadowSpot", 0},
    {"sceneShadowCutout", 0},
    {"sceneShadowOptOut", 0},
    {"sceneShadowSplit", 0},
    {"sceneShadowNested", 0},
    {"sceneShadowSibling", 0},
    {"sceneShadowManualBefore", 0},
    {"sceneShadowManualAfter", 0},
    {"sceneShadowOverflow", 0},
    {"sceneShadowGrowth", 0},
    {"sceneShadowDisable", 0},
    {"sceneShadowRemoval", 0},
    {"sceneShadowReset", 0},
    {"sceneShadowMeshNoFill", 0}

};
class StepTween : public TweenMod {
public:
    using TweenMod::earlyUpdate;
};
class TreeDriver : public Node {
public:
    using Node::drawChildren;
};
class TweenCard : public Node {
public:
    void draw() override {
        setColor(1, 0, 0);
        drawRect(-32, -40, 64, 80);
    }
};
int failures = 0;
bool completed = false;
std::string mode;
fs::path baseline, output;
std::set<std::string> baselineScenes;
Json accepted = Json::object();

Json loadAccepted(const fs::path& path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("Cannot read accepted file: " + path.string());
    const Json entries = Json::parse(file, nullptr, false);
    if (!entries.is_object())
        throw std::runtime_error("Invalid accepted file (expected object): " + path.string());
    for (const auto& entry : entries.items()) {
        const auto& value = entry.value();
        if (!value.is_object() || !value.contains("maxPixels") ||
            !value["maxPixels"].is_number_integer() || value["maxPixels"] < 0 ||
            !value.contains("reason") || !value["reason"].is_string())
            throw std::runtime_error("Invalid accepted entry " + entry.key() +
                ": expected non-negative integer maxPixels and string reason");
    }
    return entries;
}

std::set<std::string> loadBaselineScenes(const fs::path& directory) {
    const auto path = directory / "samples.json";
    std::ifstream file(path);
    if (!file) throw std::runtime_error("Cannot read baseline samples.json: " + path.string());
    const Json recording = Json::parse(file, nullptr, false);
    if (!recording.is_object() || recording.empty())
        throw std::runtime_error("Invalid baseline samples.json: " + path.string());
    std::set<std::string> result;
    for (const auto& entry : recording.items()) {
        // Recorded keys are <scene>.<target> or <scene>.<variant>.<target>.
        const auto dot = entry.key().find('.');
        if (dot == std::string::npos || dot == 0 || dot + 1 == entry.key().size() || !entry.value().is_object())
            throw std::runtime_error("Invalid capture in baseline samples.json: " + entry.key());
        result.insert(entry.key().substr(0, dot));
    }
    for (const auto& image : fs::directory_iterator(directory)) {
        const auto filename = image.path().filename().string();
        if (!image.is_regular_file() || image.path().extension() != ".png" || filename.ends_with(".diff.png"))
            continue;
        const auto stem = image.path().stem().string();
        const auto scene = stem.substr(0, stem.find('.'));
        if (!result.contains(scene))
            throw std::runtime_error("Baseline manifest and images disagree: " + filename +
                " has no scene entry in baseline samples.json");
    }
    return result;
}

void check(const std::string& label, bool ok) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label.c_str());
    if (!ok) ++failures;
}
std::string gpuName() {
#if defined(SOKOL_GLCORE) || defined(SOKOL_GLES3)
    const auto* text = glGetString(GL_RENDERER);
    return text ? reinterpret_cast<const char*>(text) : "unavailable";
#elif defined(SOKOL_D3D11)
    auto* device = static_cast<ID3D11Device*>(const_cast<void*>(sg_d3d11_device()));
    IDXGIDevice* dxgi = nullptr;
    IDXGIAdapter* adapter = nullptr;
    DXGI_ADAPTER_DESC desc = {};
    std::string result = "unavailable";
    if (device && SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi)))) {
        if (SUCCEEDED(dxgi->GetAdapter(&adapter))) {
            if (SUCCEEDED(adapter->GetDesc(&desc))) {
                char utf8[512] = {};
                WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, utf8, sizeof(utf8), nullptr, nullptr);
                result = utf8;
            }
            adapter->Release();
        }
        dxgi->Release();
    }
    return result;
#elif defined(SOKOL_METAL)
    // Objective-C runtime calls keep this combined-test source ordinary C++.
    auto sendObject = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend);
    auto sendText = reinterpret_cast<const char* (*)(id, SEL)>(objc_msgSend);
    id device = reinterpret_cast<id>(const_cast<void*>(sg_mtl_device()));
    id name = sendObject(device, sel_registerName("name"));
    const char* text = sendText(name, sel_registerName("UTF8String"));
    return text ? text : "unavailable";
#else
    return "unsupported";
#endif
}
Rgba pixel(const Pixels& pixels, int x, int y) {
    const Color c = pixels.getColor(x, y);
    return {int(std::lround(c.r * 255)), int(std::lround(c.g * 255)),
            int(std::lround(c.b * 255)), int(std::lround(c.a * 255))};
}

class RegressionApp : public App {
    Fbo target_, tintSource_, copySource_;
    Image tintImage_, copiedImage_;
    tcx::imgui::Manager screenUi_, fboUi_;
    Texture premult_, coverage_;
    Mesh triangle_, points_, receiver_;
    Material emissive_;
    Light light_;
    EasyCam camera_;
    Shader user_, grid_, drawUv_;
    IndexBuffer gridEven_, gridOdd_;
    Image shaderImage_;
    Fbo shaderSource_;
    FullscreenShader fullscreen_, discard_;
    EventListener after_, afterUi_;
    Json samples_ = Json::object();
    Json scissorEvidence_ = Json::object();
    std::array<tc::Font, 3> lineHeightFonts_;
    size_t scene_ = 0;
    int phase_ = 0, variant_ = 0, settleFrames_ = 0;
    int logicalW_ = 256, logicalH_ = 192;
    std::set<std::string> captured_;
    std::string gpu_;

    const std::string name() const { return scenes[scene_].name; }
    bool is(const char* text) const { return name() == text; }
    float screenScale() const { return internal::pixelPerfectMode() ? 1.0f : getDpiScale(); }
    float probeScale(bool offscreen) const {
        // fboClearLoad copies a framebuffer-sized Fbo 1:1 onto the screen;
        // its test geometry and readback probes both use attachment pixels.
        return offscreen || is("fboClearLoad") ? 1.0f : screenScale();
    }
    void rect(float x, float y, float w, float h, Color color) {
        setColor(color); drawRect(x, y, w, h);
    }
    void pattern(float w, float h) {
        rect(0, 0, w/2, h/2, Color(1, 0, 0));
        rect(w/2, 0, w/2, h/2, Color(0, 1, 0));
        rect(0, h/2, w/2, h/2, Color(0, 0, 1));
        rect(w/2, h/2, w/2, h/2, Color(1, 1, 0));
    }
    void pbr(float x, float y) {
        setMaterial(emissive_);
        pushMatrix(); translate(x, y); rotate(0.19f); scale(1.1f, 0.9f);
        triangle_.draw(); popMatrix(); clearMaterial();
    }
    #include "followupScenes.h"
    #include "normalScenes.h"
    #include "lightScenes.h"
    #include "projectorScenes.h"
    #include "defaultLightScene.h"
    #include "strokeScenes.h"
    #include "cameraNodeScenes.h"
    #include "roundedRectScenes.h"
    #include "viewportBlendScenes.h"
    #include "pointBlendScene.h"
    #include "lightNodeScenes.h"
    #include "sceneShadowScenes.h"
    void prepare() {
        // The earlier ImGui scene's window marker must not overlay these probes.
        if (is("projectorSquareAspect") || is("projectorWideAspect")) afterUi_.disconnect();
        // Earlier UI fixtures leave an onRender marker; isolate the new geometry scenes.
        if (is("roundedRectDepth") || is("roundedRect2D")) afterUi_.disconnect();
        if (is("viewportBlend") || is("viewportNodeBaseline")) {
            // The earlier ImGui fixture's after-render marker must not cover probes.
            afterUi_.disconnect();
        }
        if (is("pointBlendModes")) afterUi_.disconnect();
        if (is("pushShaderPrimitives")) afterUi_.disconnect();
        if (is("imguiWindowFbo")) {
            screenUi_.setup(); fboUi_.setupOffscreen();
            afterUi_ = events().onRender.listen([this] {
                rect(64,64,48,48,Color(1,1,0));
            },2000);
        }
        phase_ = 0; settleFrames_ = 0;
        setDefaultScreenFov((is("defaultDepth") || (is("viewportBlend") && variant_ >= 2)) ? TAU / 8 : 0);
        if (is("defaultDepth")) { disableDepthTest(); resetBlendMode(); }
        const bool resize = is("resizePixelPerfect");
        // Four captures in this scene: both sizes with both coordinate modes.
        logicalW_ = resize && variant_ >= 2 ? 320 : 256;
        logicalH_ = resize && variant_ >= 2 ? 224 : 192;
        internal::pixelPerfectMode() = resize && (variant_ % 2 == 1);
        if (getFramebufferWidth() != int(logicalW_*getDpiScale()) ||
            getFramebufferHeight() != int(logicalH_*getDpiScale())) {
#if defined(__linux__) && !defined(__ANDROID__)
            // Main-window setWindowSizeLogical is still a Linux stub. Drive
            // its native X11 window in the harness, without changing that API.
            auto* display = static_cast<Display*>(const_cast<void*>(sapp_x11_get_display()));
            const auto window = static_cast<::Window>(reinterpret_cast<uintptr_t>(sapp_x11_get_window()));
            XResizeWindow(display,window,unsigned(logicalW_*getDpiScale()),unsigned(logicalH_*getDpiScale()));
            XSync(display,False);
#else
            setWindowSizeLogical(logicalW_, logicalH_);
#endif
        }
    }
    void allocateTarget() {
        int w = getFramebufferWidth(), h = getFramebufferHeight();
        // Keep these two baseline fixtures fixed in attachment pixels, even on
        // Retina. Native framebuffer-sized RectNode coverage lives in
        // renderTargetState --gpu-check (also registered for --msaa4).
        if (is("easyCamFbo")) { w = 160; h = 96; }
        if (is("scissorFbo")) { w = 320; h = 224; }
        const int count = (is("msaaResolve") || is("msaaInterrupted")) ? 4 : 1;
        const auto format = is("userShaderOtherFormat") ? TextureFormat::RGBA16F : TextureFormat::RGBA8;
        if (target_.getWidth() != w || target_.getHeight() != h ||
            target_.getSampleCount() != count || target_.getTextureFormat() != format)
            target_.allocate(w, h, count, format);
    }
    void shadowPass(bool /*offscreen*/) {
        beginShadowPass(light_);
        pushMatrix(); translate(128,96,24); shadowDraw(triangle_); popMatrix();
        endShadowPass();
    }
    Shader fixed_;
    void drawScene(float w, float h, bool offscreen) {
        if (drawSceneShadowScene()) return;
        if (drawLightNodeScene()) return;
        if (is("fontLineHeightEm")) {
            setColor(1, 1, 1);
            for (int i = 0; i < 3; ++i)
                lineHeightFonts_[i].drawString("A\nA", 24.f + 72.f * i, 32,
                                              Direction::Left, Direction::Baseline);
            return;
        }
        if (is("viewportBlend")) { drawViewportBlendScene(w,h,offscreen); return; }
        if (is("viewportNodeBaseline")) { drawViewportNodeBaseline(); return; }
        if (is("pointBlendModes")) { drawPointBlendScene(w,h); return; }
        if (is("pushShaderPrimitives")) {
            const float size[] = {w,h,0,0};
            fixed_.setUniform(1, size, sizeof(size));
            setColor(1,0,0); // The shader must override this red with green.
            pushShader(fixed_);
            fill(); drawRect(16,16,32,32);
            noFill(); drawRect(64.5f,16.5f,32,32); fill();
            setStrokeWeight(9);
            drawLine(112.5f,32.5f,144.5f,32.5f);
            drawPoint(176.5f,32.5f);
            drawBezier(Vec3(16.5f,80.5f,0), Vec3(32.5f,80.5f,0), Vec3(48.5f,80.5f,0));
            noFill(); drawTriangle(64.5f,64.5f,96.5f,64.5f,80.5f,96.5f); fill();
            popShader();
            setStrokeWeight(1);
            setColor(0,0,1); drawRect(112,64,32,32);
            return;
        } else if (is("pushShaderDraws")) {
            // Small #1825 sketch: identical probes on the window and an Fbo.
            setColor(1,1,1);
            const float size[] = {w,h,0,0};
            drawUv_.setUniform(1, size, sizeof(size));
            pushShader(drawUv_);
            premult_.draw(16,16,32,32);
            shaderImage_.draw(64,16,32,32);
            shaderSource_.draw(112,16,32,32);
            premult_.drawSubsection(160,16,32,32,0,0,0.5f,1);
            premult_.drawFlippedY(208,16,32,32);
            for (int i=0; i<4; ++i) {
                Mesh mesh; mesh.setMode(i < 2 ? PrimitiveMode::Triangles : PrimitiveMode::TriangleFan);
                const float x = 16.0f + i*48;
                mesh.addVertex(x,64,0).addVertex(x+32,64,0).addVertex(x+32,96,0).addVertex(x,96,0);
                for (int j=0; j<4; ++j) mesh.addTexCoord(0.75f,0.25f);
                if (i < 2) mesh.addIndex(0).addIndex(1).addIndex(2).addIndex(0).addIndex(2).addIndex(3);
                if (i % 2) mesh.draw(premult_); else mesh.draw();
            }
            // Missing UVs must reset to zero after a UV-carrying draw.
            Mesh noUv; noUv.addVertex(208,64,0).addVertex(240,64,0).addVertex(224,96,0); noUv.draw();
            popShader();
            rect(16,112,32,32,Color(0,0,1));
            return;
        }
        if (is("imguiWindowFbo")) {
            // Both independent contexts render before the same sg_commit.
            // Different colors expose any shared-buffer overwrite.
            rect(16,16,64,64,Color(0,0,1));
            auto& manager = offscreen ? fboUi_ : screenUi_;
            {
                auto ui = manager.scoped();
                check(name()+" target UI accepted", bool(ui));
                if (ui) {
                    auto* list = ImGui::GetForegroundDrawList();
                    list->AddRectFilled({32,32},{96,96},offscreen ? IM_COL32(0,255,0,255) : IM_COL32(255,0,0,255));
                }
            }
            if (offscreen) rect(64,64,48,48,Color(1,1,0));
            // The window manager submits onRender; its following marker is
            // emitted by the later onRender listener installed in setup().
            return;
        }
        if (drawRoundedRectScene(w, h)) return;
        if (drawCameraNodeScene()) return;
        if (drawStrokeScene()) return;
        if (drawNormalScene(w, h)) return;
        if (drawLightScene()) return;
        if (drawProjectorScene()) return;
        if (drawDefaultLightScene(w, h)) return;
        if (drawFollowupScene(w, h)) return;
        if (is("defaultDepth")) {
            // Exercise entry before any blend/depth/camera call replaces it.
            const auto selected = internal::currentTarget().selectedPipeline;
            check(name()+" starts depth-tested with logical depth disabled",
                selected == internal::ImmediateSelection{internal::PipelineRole::Geometry3D, BlendMode::Alpha, true} &&
                !isDepthTestEnabled());
            if (variant_ == 1) disableDepthTest();
            if (variant_ == 2) enableDepthTest();
            if (variant_ == 3) setBlendMode(BlendMode::Alpha);
            pushMatrix(); scale(w/256, h/192, h/192);
            setColor(1, 0, 0); drawBox(100, 90, 0, 120, 100, 10);
            setColor(0, 0, 1); drawBox(160, 110, -100, 120, 100, 10);
            popMatrix();
        } else if (is("blendModes")) {
            constexpr BlendMode blends[] = {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply,
                BlendMode::Screen, BlendMode::Subtract, BlendMode::Disabled};
            for (int i = 0; i < 6; ++i) {
                setBlendMode(BlendMode::Disabled);
                rect(8 + i*40, 16, 32, 64, Color(0.25f, 0.5f, 0.75f));
                setBlendMode(blends[i]);
                rect(8 + i*40, 16, 32, 32, Color(1, 0.25f, 0, 0.5f));
                // The R stem uses the same source/destination as the rect.
                // Add, Multiply and Screen used to silently select Alpha here.
                setColor(1, 0.25f, 0, 0.5f);
                drawBitmapString("R", 16 + i*40, 56);
                setColor(0.25f,0.75f,1,0.5f);
                drawCircle(24+i*40,108,14);
                drawTriangle(10+i*40,160,38+i*40,160,24+i*40,130);
                drawLine(10+i*40,176,38+i*40,168);
            }
            setBlendMode(BlendMode::Alpha);
        } else if (is("text")) {
            setColor(1, 1, 1); setTextAlign(Direction::Left, Direction::Top);
            drawBitmapString("Render 821\nAa 0123", 16, 16);
            // The embedded bitmap glyph atlas is also rendered through the R8
            // coverage pipeline used by Font; no platform font substitution.
            internal::loadPipeline(internal::activeCoverage2D());
            sgl_enable_texture(); sgl_texture(coverage_.getView(), coverage_.getSampler());
            sgl_begin_quads();
            sgl_v2f_t2f(16, 64, 0, 0); sgl_v2f_t2f(32, 64, 1, 0);
            sgl_v2f_t2f(32, 96, 1, 1); sgl_v2f_t2f(16, 96, 0, 1);
            sgl_end(); sgl_disable_texture(); internal::restoreCurrentPipeline();
        } else if (is("premultImage")) {
            rect(0, 0, w, h, Color(0, 0, 1));
            setColor(1, 1, 1); premult_.draw(16, 16, 64, 64);
        } else if (is("fboTintAlpha")) {
            rect(0, 0, w, h, Color(0.5f));
            constexpr float alphas[] = {0, 0.5f, 1, 0.5f};
            for (int i = 0; i < 4; ++i) {
                setColor(i == 3 ? 0.5f : 1.0f, 1, 1, alphas[i]);
                tintSource_.draw(16+i*56, 16, 32, 32);
                tintImage_.draw(16+i*56, 64, 32, 32);
            }
        } else if (is("fboCopyStraightAlpha")) {
            rect(0, 0, w, h, Color(0.5f));
            setColor(1, 1, 1);
            copySource_.draw(16, 16);
            copiedImage_.draw(16, 64);
            setColor(1, 1, 1, 0.5f);
            copySource_.draw(128, 16);
            copiedImage_.draw(128, 64);
        } else if (is("fboClearLoad")) {
            rect(16, 16, 48, 48, Color(1, 0, 0, 0.5f));
        } else if (is("msaaResolve")) {
            rect(16, 16, 48, 48, Color(1, 0, 0));
            setColor(0, 1, 0); drawTriangle(96, 16, 155, 77, 83, 81);
        } else if (is("transformPbr")) {
            pushMatrix(); translate(24, 16); rotate(0.2f); scale(1.2f, 0.8f);
            rect(0, 0, 48, 48, Color(0, 1, 0)); pbr(100, 64); popMatrix();
        } else if (is("easyCamFbo")) {
            camera_.begin(); pbr(0, 0); camera_.end();
        } else if (is("scissorFbo")) {
            // pushScissor takes the target's logical coordinates (like drawRect);
            // the target stores attachment pixels, so the clip scales with the
            // swapchain's pixel scale and equals the logical values in an Fbo.
            const float scale = internal::targetPixelScale();
            auto& target = internal::currentTarget();
            const bool fresh = !target.currentScissor.active && target.scissorStack.empty();
            pushScissor(16, 16, 32, 32);
            const auto clip = target.currentScissor;
            const bool pushed = clip.active && clip.x == 16*scale && clip.y == 16*scale &&
                clip.w == 32*scale && clip.h == 32*scale && target.scissorStack.size() == 1;
            rect(0, 0, 96, 96, Color(1, 0, 0)); popScissor();
            const bool popped = !target.currentScissor.active && target.scissorStack.empty();
            scissorEvidence_[offscreen ? "fbo" : "screen"] = {
                {"reached", true}, {"fresh", fresh}, {"pushed", pushed}, {"popped", popped},
                {"hostDpi", getDpiScale()}, {"pixelPerfect", internal::pixelPerfectMode()},
                {"coordinateToPixelScale", scale}, {"target", {target.width, target.height}},
                {"clip", {clip.x, clip.y, clip.w, clip.h}},
                {"resetExtent", {target.width, target.height}},
                {"legacyWindowResetExtent", {getFramebufferWidth(), getFramebufferHeight()}}};
            rect(w-32, h-32, 16, 16, Color(0, 1, 0));
        } else if (is("fullscreenShader")) {
            fullscreen_.draw();
        } else if (is("tweenRotationZ")) {
            setupScreenOrtho();
            auto& ctx = internal::currentWindowContext();
            const double savedDelta = ctx.updateDeltaTime;
            ctx.updateDeltaTime = 0.5;
            auto driver = std::make_shared<TreeDriver>();
            for (int method = 0; method < 3; ++method) {
                auto card = std::make_shared<TweenCard>();
                card->setPos(w * (method + 1) / 4, h / 2);
                card->setEuler(TAU / 6, 0.3f, 0);
                auto tween = card->addMod<StepTween>();
                if (method == 0) tween->rotateTo(0);
                if (method == 1) tween->rotateZTo(0);
                if (method == 2) tween->rotateBy(0);
                tween->duration(1).start();
                tween->earlyUpdate();
                driver->addChild(card);
            }
            driver->drawChildren();
            ctx.updateDeltaTime = savedDelta;
        } else if (is("indexedVertices")) {
            // Two instances, each drawn from a UInt16 (even cells) and a UInt32 (odd cells) buffer.
            grid_.drawVertices(gridEven_, 2);
            grid_.drawVertices(gridOdd_, 2);
        } else if (is("pbrShadowFbo")) {
            light_.setDiffuse(1,1,1); light_.setSpecular(1,1,1); light_.setDirectional(0.6f,0,-1);
            shadowPass(offscreen);
            Material surface; surface.setBaseColor(0.5f,0.5f,0.5f).setRoughness(1);
            setMaterial(surface);
            pushMatrix(); translate(128,96,0); receiver_.draw(); popMatrix(); clearMaterial();
            light_.setDiffuse(0,0,0); light_.setSpecular(0,0,0);
            pbr(w/2, h/2);
            light_.setDiffuse(0,0,0); light_.setDirectional(0,0,-1);
        } else if (is("pointMeshTransform")) {
            setPointStyle(PointStyle::Square); setPointSize(12);
            pushMatrix(); translate(48, 32); rotate(0.2f); scale(1.3f);
            points_.draw(); popMatrix();
        } else if (is("resizePixelPerfect") || is("readbackRoundTrip")) {
            pattern(w, h);
            if (is("resizePixelPerfect")) {
                rect(w-2, 0, 1, h, Color(1, 0, 1));
                rect(0, h-2, w, 1, Color(0, 1, 1));
            }
        } else if (is("userShaderOtherFormat")) {
            const ShaderVertex quad[] = {{-0.75f,-0.75f,0,0,0,0,1,0,1}, {0.75f,-0.75f,0,0,0,0,1,0,1},
                {0.75f,0.75f,0,0,0,0,1,0,1}, {-0.75f,0.75f,0,0,0,0,1,0,1}};
            user_.begin(); user_.submitVertices(quad, 4, PrimitiveType::Quads); user_.end();
        } else if (is("midPassClear")) {
            // Exercise clear() in an active pass on both targets, including
            // commands queued since the last flush. They must never replay.
            discard_.draw();
            rect(16, 16, 32, 32, Color(1, 0, 0, 0.5f));
            rect(64, 16, 32, 32, Color(1, 0, 0));
            clear(0, 0, 1, 1);
            rect(112, 16, 32, 32, Color(0, 1, 0));
        } else if (is("midFrameFlush")) {
            rect(16, 16, 32, 32, Color(1, 0, 0, 0.5f));
            pbr(140,156); // deferred layer 0, followed by nonzero sgl layers
            const float x0 = 2*16/w-1, x1 = 2*48/w-1;
            const float y0 = 1-2*144/h, y1 = 1-2*168/h;
            const ShaderVertex quad[] = {{x0,y0,0,0,0,0,1,0,1}, {x1,y0,0,0,0,0,1,0,1},
                {x1,y1,0,0,0,0,1,0,1}, {x0,y1,0,0,0,0,1,0,1}};
            user_.begin(); user_.submitVertices(quad,4,PrimitiveType::Quads); user_.end();
            // Exercise the FullscreenShader flush and the shadow-pass flush
            // independently: probes before, between and after the two sites.
            discard_.draw();
            rect(64, 16, 32, 32, Color(1, 0, 0, 0.5f));
            shadowPass(offscreen);
            pbr(160, 110);
            rect(112, 16, 32, 32, Color(1, 0, 0, 0.5f));
        }
    }
    Rgba at(const Pixels& px, float x, float y, float scaleFactor) const {
        return pixel(px, int(x * scaleFactor), int(y * scaleFactor));
    }
    void expect(const Pixels& px, bool offscreen, const std::string& label, float x, float y,
                Rgba expected, float scaleFactor, int allowance = 1) {
        const auto got = at(px, x, y, scaleFactor);
        int difference = 0;
        // Swapchain alpha varies by backend/format; only Fbo probes assert alpha.
        for (int c = 0; c < (offscreen ? 4 : 3); ++c) difference = std::max(difference, std::abs(got[c]-expected[c]));
        std::printf("  %s (%g,%g) rgba=[%d,%d,%d,%d] expected=[%d,%d,%d,%d]\n", label.c_str(), x, y,
            got[0], got[1], got[2], got[3], expected[0], expected[1], expected[2], expected[3]);
        check(label, difference <= allowance);
    }
    void assertions(const Pixels& px, bool offscreen) {
        const std::string label = name() + (offscreen ? ".fbo" : ".screen");
        const float s = probeScale(offscreen);
        const float w = px.getWidth()/s, h = px.getHeight()/s;
        assertSceneShadowScene(px, offscreen, s);
        assertLightNodeScene(px, offscreen, s);
        if (is("fontLineHeightEm")) {
            for (int i = 0; i < 3; ++i) {
                const float x = 27.f + 72.f * i;
                const float pitch = i == 2 ? 72.f : 36.f;
                expect(px, offscreen, label+" first baseline "+std::to_string(i), x, 29,
                       {255,255,255,255}, s, 0);
                expect(px, offscreen, label+" em second baseline "+std::to_string(i), x, 26+pitch,
                       {255,255,255,255}, s, 0);
                expect(px, offscreen, label+" default spacing absent "+std::to_string(i), x, 29+pitch/2,
                       {0,0,0,255}, s, 0);
            }
        }
        if (is("viewportBlend")) assertViewportBlendScene(px,offscreen,label,s);
        if (is("viewportNodeBaseline")) for (int x : {16,96}) {
            expect(px,offscreen,label+" node interior",float(x+8),24,{255,0,0,255},s,0);
            expect(px,offscreen,label+" node exterior",float(x+48),24,{0,0,0,255},s,0);
        }
        assertFollowupScene(px, offscreen, label, s);
        assertLightScene(px, offscreen, label, s);
        assertProjectorScene(px, label, s);
        if (is("defaultDepth")) {
            const bool depth = variant_ == 0 || variant_ == 2;
            expect(px, offscreen, label+" overlap respects startup or explicit depth", w/2, h/2,
                depth ? Rgba{255,0,0,255} : Rgba{0,0,255,255}, s, 0);
            expect(px, offscreen, label+" far blue remains visible", w*180/256, h*110/192,
                {0,0,255,255}, s, 0);
        }
        assertRoundedRectScene(px, offscreen, label, s);
        assertCameraNodeScene(px, offscreen, label, s);
        if (is("imguiWindowFbo")) {
            expect(px,offscreen,label+" before UI retained",24,24,{0,0,255,255},s,0);
            expect(px,offscreen,label+" independent context",48,48,
                offscreen ? Rgba{0,255,0,255} : Rgba{255,0,0,255},s,0);
            expect(px,offscreen,label+" after UI stays above",72,72,{255,255,0,255},s,0);
            expect(px,offscreen,label+" exterior",120,120,{0,0,0,255},s,0);
        }
        if (is("resizePixelPerfect")) {
            check(label+" framebuffer size", px.getWidth() == int(logicalW_*getDpiScale()) &&
                px.getHeight() == int(logicalH_*getDpiScale()));
            expect(px, offscreen, label+" pixel column", w-1.5f, h/4, {255,0,255,255}, s);
            expect(px, offscreen, label+" pixel row", w/4, h-1.5f, {0,255,255,255}, s);
        }
        const Rgba strokeInk{20,51,89,255}, paper{255,255,255,255};
        if (is("strokeRoundStartSquareEnd")) {
            expect(px, offscreen, label+" round start", 37, 86, paper, s, 1);
            expect(px, offscreen, label+" square end", 219, 86, strokeInk, s, 1);
        } else if (is("strokeMidCapChangeEndOnly")) {
            expect(px, offscreen, label+" butt start preserved", 40, 96, paper, s, 1);
            expect(px, offscreen, label+" last cap applied", 215, 96, strokeInk, s, 1);
        } else if (is("strokeAlternatingMiterRoundBevel")) {
            expect(px, offscreen, label+" first miter tip", 78, 28, strokeInk, s, 1);
            expect(px, offscreen, label+" round corner", 128, 154, strokeInk, s, 1);
            expect(px, offscreen, label+" bevel tip absent", 178, 28, paper, s, 1);
        } else if (is("strokeClosedMixedJoins")) {
            expect(px, offscreen, label+" first round corner outside", 46, 38, paper, s, 1);
            expect(px, offscreen, label+" first round corner inside", 48, 40, strokeInk, s, 1);
            expect(px, offscreen, label+" miter corner", 210, 38, strokeInk, s, 1);
            expect(px, offscreen, label+" bevel corner", 210, 154, paper, s, 1);
        }
        if (is("pushShaderPrimitives")) {
            for (auto xy : {std::array<int,2>{32,32}, {80,16}, {128,32}, {176,32}, {32,80}, {80,64}})
                expect(px,offscreen,label+" custom green",float(xy[0]),float(xy[1]),{0,255,0,255},s,0);
            expect(px,offscreen,label+" outline interior",80,32,{0,0,0,255},s,0);
            expect(px,offscreen,label+" line stays one pixel",128,34,{0,0,0,255},s,0);
            expect(px,offscreen,label+" post shader",128,80,{0,0,255,255},s,0);
        } else if (is("pushShaderDraws")) {
            for (int x : {16,64,112}) {
                const bool flippedSource = x == 112 && !internal::fboStorageCanonical();
                expect(px, offscreen, label+" UV upper left", float(x+8), 24,
                    flippedSource ? Rgba{255,0,0,255} : Rgba{255,255,0,255}, s, 0);
                expect(px, offscreen, label+" UV lower right", float(x+24), 40,
                    flippedSource ? Rgba{0,255,0,255} : Rgba{0,0,0,255}, s, 0);
            }
            expect(px, offscreen, label+" subsection UV", 184,24,{255,255,0,255},s,0);
            expect(px, offscreen, label+" flipped UV", 216,24,{255,0,0,255},s,0);
            for (int x : {32,80,128,176}) expect(px,offscreen,label+" mesh UV",float(x),80,{0,255,0,255},s,0);
            expect(px,offscreen,label+" missing UV",224,72,{255,255,0,255},s,0);
            expect(px,offscreen,label+" post shader",32,128,{0,0,255,255},s,0);
        } else if (is("blendModes")) {
            constexpr Rgba expected[] = {{160,96,95,255}, {192,160,191,255},
                {64,80,95,255}, {160,144,191,255}, {0,96,191,255}, {255,64,0,128}};
            for (int i=0;i<6;++i)
                expect(px, offscreen,label+" blend "+std::to_string(i),24.0f+i*40,32,expected[i],s);
            for (int i=0;i<6;++i)
                expect(px, offscreen,label+" bitmap blend "+std::to_string(i),18.0f+i*40,60,expected[i],s);
            expect(px, offscreen, label+" background strip", 24, 64, {64,128,191,255}, s);
        } else if (is("text")) {
            // R glyph's vertical stem in the embedded bitmap font.
            expect(px, offscreen, label+" glyph", 18, 20, {255,255,255,255}, s);
            expect(px, offscreen, label+" R8 coverage glyph", 21, 73, {255,255,255,255}, s);
        } else if (is("premultImage")) {
            expect(px, offscreen, label+" premult", 32, 32, Rgba{128,0,127,255}, s);
        } else if (is("fboTintAlpha")) {
            constexpr Rgba expected[] = {{128,128,128,255}, {192,64,64,255},
                {255,0,0,255}, {128,64,64,255}};
            for (int i = 0; i < 4; ++i) {
                expect(px, offscreen, label+" Fbo tint "+std::to_string(i), 24+i*56, 24, expected[i], s);
                expect(px, offscreen, label+" Image tint "+std::to_string(i), 24+i*56, 72, expected[i], s);
                const auto fboPixel = at(px, 24+i*56, 24, s);
                const auto imagePixel = at(px, 24+i*56, 72, s);
                check(label+" Fbo/Image tint equality "+std::to_string(i), fboPixel == imagePixel);
            }
        } else if (is("fboCopyStraightAlpha")) {
            constexpr Rgba expected[] = {{192,64,64,255}, {0,255,0,255}, {128,128,128,255}};
            constexpr Rgba faded[] = {{160,96,96,255}, {64,192,64,255}, {128,128,128,255}};
            for (int i = 0; i < 3; ++i) {
                for (int row = 0; row < 2; ++row) {
                    expect(px, offscreen, label+" copy "+std::to_string(i)+" row "+std::to_string(row),
                        24+i*32, 24+row*48, expected[i], s);
                    expect(px, offscreen, label+" faded copy "+std::to_string(i)+" row "+std::to_string(row),
                        136+i*32, 24+row*48, faded[i], s);
                }
            }
        } else if (is("fboClearLoad")) {
            Rgba red{128,0,0,128}, green{0,255,0,255};
            int allowance = 1;
            expect(px, offscreen, label+" loaded red", 32, 32, red, s, allowance);
            expect(px, offscreen, label+" second pass", 96, 32, green, s, allowance);
        } else if (is("msaaResolve") || is("scissorFbo")) {
            expect(px, offscreen, label+" red interior", 32, 32, {255,0,0,255}, s);
            expect(px, offscreen, label+" exterior", 8, 8, {0,0,0,255}, s);
            if (is("scissorFbo")) {
                const auto& evidence = scissorEvidence_.at(offscreen ? "fbo" : "screen");
                check(label+" push/draw/pop reached", evidence.at("reached").get<bool>() &&
                    evidence.at("fresh").get<bool>() && evidence.at("pushed").get<bool>() && evidence.at("popped").get<bool>());
                std::printf("SCISSOR %s %s\n", label.c_str(), evidence.dump().c_str());
                expect(px, offscreen, label+" right clip boundary", 49, 32, {0,0,0,255}, s, 0);
                expect(px, offscreen, label+" post-pop marker", w-24, h-24, {0,255,0,255}, s, 0);
                if (offscreen) expect(px, true, label+" reset covers larger target", 296, 200, {0,255,0,255}, 1, 0);
            }
        } else if (is("transformPbr")) {
            expect(px, offscreen, label+" transformed primitive", 40, 32, {0,255,0,255}, s);
            expect(px, offscreen, label+" transformed PBR", 132.0f, 90.0f, {232,0,0,255}, s, 2);
            if (offscreen) expect(px, true, label+" isolated PBR edge", 149, 99, {0,0,0,255}, 1, 2);
        } else if (is("easyCamFbo")) {
            expect(px, offscreen, label+" PBR emissive", w/2, h/2, {232,0,0,255}, s, 2);
            if (offscreen) {
                expect(px, true, label+" corrected left edge", 71, 48, {0,0,0,255}, 1, 2);
                expect(px, true, label+" corrected interior", 72, 48, {232,0,0,255}, 1, 2);
            }
        } else if (is("tweenRotationZ")) {
            for (int method = 0; method < 3; ++method) {
                const float x = w * (method + 1) / 4;
                // Avoid the earlier ImGui scene's persistent window overlay at (64,64).
                expect(px, offscreen, label+" card interior", x-8, h/2, {255,0,0,255}, s, 0);
                expect(px, offscreen, label+" preserved tilt", x, h/2+30, {0,0,0,255}, s, 0);
            }
        } else if (is("indexedVertices")) {
            // Cell centers of 4x3 grids at x 1/16..7/16 and 9/16..15/16, y 1/8..7/8 of the target.
            const auto cell = [&](int instance, int column, int row) {
                return std::array<float,2>{w*(1.75f+8*instance+1.5f*column)/16, h*(2.0f+2*row)/8};
            };
            const struct { int instance, column, row; Rgba color; const char* what; } cells[] = {
                {0,0,0,{255,0,0,255},"UInt16 cell"}, {0,1,0,{255,0,255,255},"UInt32 cell"},
                {0,3,2,{255,0,255,255},"last UInt32 cell"}, {0,2,2,{255,0,0,255},"last UInt16 cell"},
                {1,0,1,{0,255,255,255},"second instance UInt32 cell"}, {1,1,1,{0,255,0,255},"second instance UInt16 cell"},
                {1,3,2,{0,255,255,255},"second instance last cell"}};
            for (const auto& c : cells) {
                const auto xy = cell(c.instance, c.column, c.row);
                expect(px, offscreen, label+" "+c.what, xy[0], xy[1], c.color, s, 0);
            }
            expect(px, offscreen, label+" exterior", w/32, h/16, {0,0,0,255}, s, 0);
            expect(px, offscreen, label+" gap between instances", w/2, h/2, {0,0,0,255}, s, 0);
        } else if (is("fullscreenShader")) {
            expect(px, offscreen, label+" upper left", w/4, h/4, {255,255,0,255}, s);
            expect(px, offscreen, label+" lower right", w*3/4, h*3/4, {0,0,0,255}, s);
        } else if (is("pbrShadowFbo")) {
            expect(px, offscreen, label+" PBR", w/2, h/2, {231,0,0,255}, s, 2);
            expect(px, offscreen,label+" lit receiver",80,80,{128,128,128,255},s,2);
            expect(px, offscreen,label+" shadow receiver",140,104,{42,42,42,255},s,2);
        } else if (is("pointBlendModes")) {
            assertPointBlendScene(px,offscreen,label,s);
        } else if (is("pointMeshTransform")) {
            expect(px, offscreen, label+" old GPU point origin", 24, 24, {0,0,0,255}, s);
            expect(px, offscreen, label+" transformed green point", 67, 69, {0,255,0,255}, s);
            expect(px, offscreen, label+" transformed magenta point", 133, 134, {255,0,255,255}, s);
            if (offscreen) {
                // Runs on the Air too: each square is 12x12 attachment pixels,
                // including a DPI-2 host with pixelPerfect disabled.
                for (int channel : {0, 1}) {
                    int count = 0, xFirst = px.getWidth(), xLast = -1, yFirst = px.getHeight(), yLast = -1;
                    for (int y = 0; y < px.getHeight(); ++y) for (int x = 0; x < px.getWidth(); ++x) {
                        const auto c = pixel(px, x, y);
                        if (c[channel] < 250) continue;
                        ++count; xFirst = std::min(xFirst, x); xLast = std::max(xLast, x);
                        yFirst = std::min(yFirst, y); yLast = std::max(yLast, y);
                    }
                    check(label+" 12x12 attachment point mask", count == 144 && xLast-xFirst+1 == 12 && yLast-yFirst+1 == 12);
                }
            }
        } else if (is("resizePixelPerfect") || is("readbackRoundTrip")) {
            expect(px, offscreen, label+" top left", w/4, h/4, {255,0,0,255}, s);
            expect(px, offscreen, label+" top right", w*3/4, h/4, {0,255,0,255}, s);
            expect(px, offscreen, label+" bottom left", w/4, h*3/4, {0,0,255,255}, s);
            expect(px, offscreen, label+" bottom right", w*3/4, h*3/4, {255,255,0,255}, s);
        } else if (is("userShaderOtherFormat")) {
            expect(px, offscreen, label+" user shader", w/2, h/2, {0,255,0,255}, s);
        } else if (is("midPassClear")) {
            expect(px, offscreen,label+" erased alpha",32,32,{0,0,255,255},s,0);
            expect(px, offscreen,label+" erased opaque",80,32,{0,0,255,255},s,0);
            expect(px, offscreen,label+" post-clear",128,32,{0,255,0,255},s,0);
        } else if (is("midFrameFlush")) {
            for (int x : {32,80,128}) expect(px, offscreen, label+" ONE blend", float(x), 32, {128,0,0,255}, s);
            expect(px, offscreen,label+" pre-flush PBR layer",140,156,{231,0,0,255},s,2);
            expect(px, offscreen,label+" pre-flush user layer",32,156,{0,255,0,255},s);
        }
    }
    void capture(Pixels& px, const std::string& target, bool offscreen) {
        assertions(px, offscreen);
        std::string key = name();
        if (is("resizePixelPerfect")) key += "." + std::to_string(logicalW_) + "x" +
            std::to_string(logicalH_) + (internal::pixelPerfectMode() ? ".pixel" : ".logical");
        if (is("defaultDepth") || is("viewportBlend")) key += "." + std::to_string(variant_);
        key += "." + target;
        captured_.insert(key);
        Json sampled = Json::array();
        for (auto xy : {std::array<int,2>{8,8}, {24,24}, {32,32}, {80,32}, {128,32}, {132,90}, {149,99}, {128,96}, {18,20}, {21,73},
                        {80,48}, {64,48}, {71,48}, {72,48}, {99,48}, {296,200}, {80,80}, {140,104}, {32,156}, {140,156},
                        {40,96}, {80,96}, {120,96}, {160,96}, {200,96}, {240,96}}) {
            const float s = probeScale(offscreen);
            if (int(xy[0]*s) < px.getWidth() && int(xy[1]*s) < px.getHeight())
                sampled.push_back({{"xy", {int(xy[0]*s),int(xy[1]*s)}}, {"rgba", at(px,xy[0],xy[1],s)}});
        }
        samples_[key] = {{"size", {px.getWidth(), px.getHeight()}}, {"backend", GraphicsBackend::name()},
            {"gpu", gpu_}, {"tolerance", scenes[scene_].tolerance}, {"pixels", sampled},
            {"sampleCount", offscreen ? target_.getSampleCount() : internal::currentWindowContext().swapchainTarget.sampleCount}};
        if (is("scissorFbo")) samples_[key]["scissor"] = scissorEvidence_.at(offscreen ? "fbo" : "screen");
        if (mode == "--self-check") return;
        check(key+" saved", px.save(output / (key+".png")).ok());
        if (mode != "--compare") return;
        if (!baselineScenes.count(name())) {
            std::printf("NEW %s: no baseline in base recording (self-check only)\n", key.c_str());
            return;
        }
        Pixels reference;
        const bool loaded = reference.load(baseline / (key+".png")).ok();
        const bool sameSize = loaded && reference.getWidth() == px.getWidth() && reference.getHeight() == px.getHeight();
        Pixels diff; diff.allocate(px.getWidth(), px.getHeight(), 4);
        size_t red = 0;
        for (int y = 0; y < px.getHeight(); ++y) for (int x = 0; x < px.getWidth(); ++x) {
            const auto actual = pixel(px,x,y);
            bool changed = !sameSize;
            if (sameSize) {
                const auto before = pixel(reference,x,y);
                for (int c = 0; c < 4; ++c) changed |= std::abs(before[c]-actual[c]) > scenes[scene_].tolerance;
            }
            auto* p = diff.getData() + (size_t(y)*px.getWidth()+x)*4;
            p[0] = changed ? 255 : actual[0]/4; p[1] = changed ? 0 : actual[1]/4;
            p[2] = changed ? 0 : actual[2]/4; p[3] = 255;
            red += changed;
        }
        const fs::path diffPath = output / (key+".diff.png");
        check(key+" diff saved", diff.save(diffPath).ok());
        std::printf("COMPARE %s: %zu pixels over tolerance %d%s; diff=%s\n", key.c_str(), red,
            scenes[scene_].tolerance, sameSize ? "" : " (missing/unreadable/size mismatch)", diffPath.string().c_str());
        bool acceptedDiff = false;
        if (sameSize && red > 0 && accepted.contains(key)) {
            const auto limit = accepted[key]["maxPixels"].get<uint64_t>();
            if (red <= limit) {
                std::printf("ACCEPTED %s: %zu pixels over tolerance %d (maxPixels %llu): %s\n",
                    key.c_str(), red, scenes[scene_].tolerance,
                    static_cast<unsigned long long>(limit), accepted[key]["reason"].get<std::string>().c_str());
                acceptedDiff = true;
            }
        }
        check(key+" baseline", red == 0 || acceptedDiff);
    }
    void afterFrame() {
        if (completed) return;
        if (phase_ == 0) {
            const int requestedW = int(logicalW_*getDpiScale());
            const int requestedH = int(logicalH_*getDpiScale());
            if (getFramebufferWidth() != requestedW || getFramebufferHeight() != requestedH) {
                if (++settleFrames_ >= 60) {
                    std::printf("FAIL %s resize did not settle after 60 frames: requested %dx%d, got %dx%d\n",
                        name().c_str(), requestedW, requestedH, getFramebufferWidth(), getFramebufferHeight());
                    ++failures; exitApp(1);
                }
                return;
            }
            phase_ = 1;
            return; // Render the settled size before capturing it.
        }
        if (++phase_ != 3) return;
        assertCameraNodeAlpha();
        Pixels screen;
        if (grabScreen(screen) && screen.isAllocated()) capture(screen, "screen", false);
        else check(name()+" grabScreen", false);
        Pixels pixels; pixels.allocate(target_.getWidth(),target_.getHeight(),4);
        bool read = false;
        if (target_.getTextureFormat() == TextureFormat::RGBA16F) {
            std::vector<float> floats(size_t(pixels.getWidth())*pixels.getHeight()*4);
            read = target_.readPixelsFloat(floats.data());
            for (size_t i = 0; i < floats.size(); ++i)
                pixels.getData()[i] = static_cast<unsigned char>(std::lround(std::clamp(floats[i],0.0f,1.0f)*255));
        } else read = target_.readPixels(pixels.getData());
        if (read) capture(pixels, "fbo", true);
        else check(name()+" readPixels", false);
        if (is("readbackRoundTrip") && screen.isAllocated() && read) {
            // At DPI 2, screen uses logical w/h with a w*2/h*2 viewport;
            // Fbo uses framebuffer w/h with a matching projection/viewport.
            // pattern() divides each target into the same exact half rectangles,
            // so all pixels must match even before #821 PR 2 matrices (no model/camera).
            bool identical = screen.getWidth() == pixels.getWidth() && screen.getHeight() == pixels.getHeight();
            if (identical) for (size_t i = 0; i < size_t(pixels.getWidth())*pixels.getHeight(); ++i)
                for (int c = 0; c < 3; ++c)
                    identical &= screen.getData()[i*4+c] == pixels.getData()[i*4+c];
            check("grabScreen/readPixels identical RGB pattern", identical);
        }
        phase_ = 0;
        if ((is("resizePixelPerfect") || is("defaultDepth") || is("viewportBlend")) && ++variant_ < 4) { prepare(); return; }
        variant_ = 0;
        if (++scene_ < std::size(scenes)) { prepare(); return; }
        if (mode != "--self-check") {
            std::ofstream file(output/"samples.json"); file << samples_.dump(2) << '\n';
            check("samples.json written", file.good());
        }
        // Detect a scene removed from the head, too (not just a missing base).
        if (mode == "--compare") for (const auto& entry : fs::directory_iterator(baseline)) {
            const auto file = entry.path().filename();
            if (file.extension() == ".png" && !file.string().ends_with(".diff.png") && !captured_.count(file.stem().string())) {
                Pixels reference;
                const bool loaded = reference.load(entry.path()).ok();
                Pixels missing;
                missing.allocate(loaded ? reference.getWidth() : 1, loaded ? reference.getHeight() : 1, 4);
                const size_t count = size_t(missing.getWidth())*missing.getHeight();
                for (size_t i=0;i<count;++i) {
                    auto* rgba = missing.getData()+i*4;
                    rgba[0]=255; rgba[1]=0; rgba[2]=0; rgba[3]=255;
                }
                const fs::path diffPath = output/(file.stem().string()+".diff.png");
                check("missing scene diff saved", missing.save(diffPath).ok());
                std::printf("COMPARE %s: %zu pixels over tolerance 0 (missing in head); diff=%s\n",
                    file.stem().string().c_str(),count,diffPath.string().c_str());
                check("unrendered baseline scene "+file.string(), false);
            }
        }
        completed = true; exitApp(failures ? 1 : 0);
    }
public:
    void setup() override {
        randomSeed(821); setDefaultScreenFov(0); gpu_ = gpuName();
        check("fixed color shader loaded", fixed_.load(regression_fixed_shader_desc));
        check("draw UV shader loaded", drawUv_.load(regression_draw_uv_shader_desc));
        shaderImage_.allocate(1,1); shaderImage_.setColor(0,0,Color(1,1,1)); shaderImage_.update();
        shaderSource_.allocate(4,4); shaderSource_.begin(1,1,1,1); shaderSource_.end();
        check("user shader loaded", user_.load(regression_mesh_shader_desc));
        check("fullscreen shader loaded", fullscreen_.load(regression_full_shader_desc));
        check("discard shader loaded", discard_.load(regression_discard_shader_desc));
        check("grid shader loaded", grid_.load(regression_grid_shader_desc));
        // Checkerboard halves of a row-major 4x3 quad grid over 5x4 points.
        std::vector<uint16_t> even; std::vector<uint32_t> odd;
        for (int y = 0; y < 3; ++y) for (int x = 0; x < 4; ++x) {
            const int p = y*5+x;
            for (int corner : {p, p+1, p+6, p, p+6, p+5}) {
                if ((x+y) % 2 == 0) even.push_back(uint16_t(corner));
                else odd.push_back(uint32_t(corner) + 65536u);
            }
        }
        check("grid index buffers allocated", gridEven_.allocate(even) && gridOdd_.allocate(odd));
        const unsigned char texel[] = {128,0,0,128};
        Pixels image; image.allocate(1,1,4); std::memcpy(image.getData(),texel,sizeof(texel));
        premult_.allocate(image); premult_.setPremultipliedAlpha(true);
        tintSource_.allocate(32, 32);
        tintSource_.begin(1, 0, 0, 1); tintSource_.end();
        tintImage_.allocate(1, 1, 4);
        const unsigned char redTexel[] = {255, 0, 0, 255};
        std::memcpy(tintImage_.getPixelsData(), redTexel, sizeof redTexel);
        tintImage_.setDirty(); tintImage_.update();
        copySource_.allocate(96, 32);
        copySource_.begin(0, 0, 0, 0);
        setBlendMode(BlendMode::Alpha);
        rect(0, 0, 32, 32, Color(1, 0, 0, 0.5f));
        rect(32, 0, 32, 32, Color(0, 1, 0, 1));
        copySource_.end();
        copiedImage_.getTexture().setPremultipliedAlpha(true);
        check("Fbo copyTo succeeds", copySource_.copyTo(copiedImage_));
        check("copyTo resets reused destination alpha flag", !copiedImage_.getTexture().isPremultipliedAlpha());
        if (copiedImage_.isAllocated()) {
            const auto& copied = copiedImage_.getPixels();
            check("copyTo straight translucent red", pixel(copied, 16, 16) == Rgba{255,0,0,128});
            check("copyTo opaque green unchanged", pixel(copied, 48, 16) == Rgba{0,255,0,255});
            check("copyTo transparent black", pixel(copied, 80, 16) == Rgba{0,0,0,0});
        }
        Pixels raw;
        check("Fbo raw readPixels succeeds", copySource_.readPixels(raw));
        if (raw.isAllocated()) check("readPixels stays premultiplied", pixel(raw, 16, 16) == Rgba{128,0,0,128});
        // Exercise explicitly straight storage on the display backend too.
        Fbo straight, comparison;
        straight.allocate(32, 16); comparison.allocate(64, 16);
        straight.begin(0.25f, 0, 0, 0.5f); straight.end();
        straight.getTexture().setPremultipliedAlpha(false);
        Image straightCopy;
        straightCopy.getTexture().setPremultipliedAlpha(true);
        check("straight Fbo copy succeeds", straight.copyTo(straightCopy));
        check("straight copy destination flag", !straightCopy.getTexture().isPremultipliedAlpha());
        if (straightCopy.isAllocated())
            check("straight copy bytes unchanged", pixel(straightCopy.getPixels(), 8, 8) == Rgba{64,0,0,128});
        comparison.begin(0.5f, 0.5f, 0.5f, 1);
        setColor(1, 1, 1); straight.draw(0, 0); straightCopy.draw(32, 0);
        comparison.end();
        Pixels compared;
        check("straight copy draw readback", comparison.readPixels(compared));
        if (compared.isAllocated()) {
            check("straight source draw", pixel(compared, 8, 8) == Rgba{96,64,64,255});
            check("straight copy draw matches source", pixel(compared, 40, 8) == pixel(compared, 8, 8));
        }
        setColor(1, 1, 1);
        // Embedded default bitmap font, 'R', copied into an R8 coverage page.
        auto* atlas = bitmapfont::generateAtlasPixels(1);
        std::vector<unsigned char> glyph(8*16);
        // Atlas addressing uses the same cell layout as drawBitmapString.
        const int cell = int('R') - 0x20;
        for (int y=0;y<16;++y) for(int x=0;x<8;++x)
            glyph[y*8+x] = atlas[((cell/bitmapfont::CELLS_PER_ROW*bitmapfont::CELL_H+y)*bitmapfont::ATLAS_WIDTH+
                cell%bitmapfont::CELLS_PER_ROW*bitmapfont::CELL_W+x)*4+3];
        delete[] atlas;
        Pixels glyphPixels; glyphPixels.allocate(8,16,1);
        std::memcpy(glyphPixels.getData(),glyph.data(),glyph.size());
        coverage_.setFilter(TextureFilter::Nearest); coverage_.allocate(glyphPixels);
        triangle_.setMode(PrimitiveMode::Triangles);
        triangle_.addVertex(-24,-24,0).addVertex(24,-24,0).addVertex(0,24,0);
        for (int i=0;i<3;++i) triangle_.addNormal(0,0,1);
        points_.setMode(PrimitiveMode::Points); points_.addVertex(24,24,0).addColor(Color(0,1,0));
        points_.addVertex(80,64,0).addColor(Color(1,0,1));
        emissive_.setBaseColor(0,0,0).setEmissive(1,0,0).setEmissiveStrength(1);
        light_.setDirectional(0,0,-1); light_.setDiffuse(0,0,0); light_.setAmbient(0,0,0); light_.setSpecular(0,0,0);
        light_.enableShadow(64); addLight(light_);
        receiver_ = createPlane(160,112);
        light_.setShadowArea(Vec3(128,96,0),128);
        camera_.setDistance(180);
        // CI compiles with relative source paths, so __FILE__ alone does not
        // locate the font there; fall back to walking up from the executable.
        auto lineHeightFixture = fs::path(__FILE__).parent_path() / "../../renderTargetState/src/fixture.ttf";
        for (auto dir = getExecutableDir(); !fs::exists(lineHeightFixture) && dir.has_relative_path(); dir = dir.parent_path()) {
            if (fs::exists(dir / "renderTargetState/src/fixture.ttf")) lineHeightFixture = dir / "renderTargetState/src/fixture.ttf";
        }
        lineHeightFonts_[0].setLineHeightEm(2.f);
        for (auto& font : lineHeightFonts_) {
            font.setGridFit(false);
            check("line height fixture loads", bool(font.load(lineHeightFixture, 18)));
        }
        lineHeightFonts_[1].setLineHeightEm(2.f);
        lineHeightFonts_[2].setLineHeightEm(2.f);
        check("line height fixture reloads", bool(lineHeightFonts_[2].load(lineHeightFixture, 36)));
        setupFollowupScenes();
        setupNormalScenes();
        setupProjectorScenes();
        prepare();
        after_ = events().afterFrame.listen([this] { afterFrame(); });
    }
    void draw() override {
        if (completed) return;
        if (phase_ == 0) return; // All platforms wait for the requested framebuffer size.
        if (is("pushShaderPrimitives") && std::getenv("TC_RENDER_REGRESSION_LINE_BENCH")) {
            const auto started = std::chrono::steady_clock::now();
            for (int i=0; i<10000; ++i) drawLine(0,0,200,100);
            const double elapsed = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now()-started).count();
            std::printf("LINE_BENCH 10000 plain drawLine submissions: %.6f ms\n", elapsed);
        }
        allocateTarget();
        // Explicit setBlendMode would replace the frame's startup selection.
        if (!is("defaultDepth")) setBlendMode(BlendMode::Alpha);
        fill(); resetScissor();
        clear(0,0,0,1);
        // Run this window path before any Fbo can open its lazy recording.
        if (is("textureImmediate") || is("defaultDepth")) {
            drawScene(float(getWindowWidth()), float(getWindowHeight()), false);
            if (is("defaultDepth")) disableDepthTest(); // Independent Fbo entry baseline.
        }
        // Put an outer transform across begin() to verify FBO model
        // isolation, without changing the independent screen scene.
        const bool transform = is("transformPbr");
        if (transform) { pushMatrix(); translate(17, 9, 0); }
        const bool transparent = is("fboClearLoad");
        target_.begin(0,0,0,transparent ? 0.0f : 1.0f);
        drawScene(float(target_.getWidth()),float(target_.getHeight()),true);
        target_.end();
        if (is("defaultDepth")) disableDepthTest(); // Next frame starts with the same logical flag.
        if (transform) popMatrix();
        if (transparent) {
            target_.begin(); rect(80,16,32,48,Color(0,1,0)); target_.end();
            // Copy the loaded Fbo without blending; screen probes check RGB only.
            setBlendMode(BlendMode::Disabled); setColor(1,1,1);
            target_.draw(0,0,getWindowWidth(),getWindowHeight()); setBlendMode(BlendMode::Alpha);
        } else if (!is("textureImmediate") && !is("defaultDepth")) {
            // pixelPerfect is toggled internally between same-size captures;
            // App's RectNode size changes only on a native resize event. Query
            // the current coordinate size (framebuffer / screenScale) instead.
            drawScene(float(getWindowWidth()),float(getWindowHeight()),false);
        }
    }
    void exit() override {
        clearLights();
        // AppKit terminates inside runApp(), so the verdict must be set during
        // the lifecycle. This also makes an early native-window close fail.
        check("all "+std::to_string(std::size(scenes))+" scenes completed", completed);
        exitApp(failures ? 1 : 0);
    }
};
#include "pointBenchmark.h"
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc == 1) {
        std::printf("SKIP: renderRegression needs a GPU/window; use --self-check, --record <dir>, or --compare <dir>\n");
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--point-benchmark") {
        WindowSettings settings; settings.setSize(256,192); settings.setSwapInterval(0);
        return tcCoreTest::runDisplayTest<PointBenchmarkApp>(settings, failures);
    }
    mode = argv[1];
    if (!((mode == "--self-check" && argc == 2) ||
          ((mode == "--record" || mode == "--compare") && argc == 3) ||
          (mode == "--compare" && argc == 5 && std::string(argv[3]) == "--accepted"))) {
        std::fprintf(stderr,"Usage: renderRegression [--self-check | --record <dir> | --compare <dir> [--accepted <file>]]\n"); return 2;
    }
#if defined(__EMSCRIPTEN__)
    std::printf("SKIP: renderRegression excludes Web\n"); return 0;
#else
    try {
        if (argc == 5) accepted = loadAccepted(argv[4]);
        if (mode != "--self-check") {
            baseline = fs::absolute(argv[2]).lexically_normal();
            if (baseline.filename().empty()) baseline = baseline.parent_path();
            if (mode == "--compare" && !fs::is_directory(baseline)) {
                std::fprintf(stderr,"Baseline directory missing: %s\n",baseline.string().c_str()); return 1;
            }
            if (mode == "--compare") baselineScenes = loadBaselineScenes(baseline);
            output = mode == "--record" ? baseline : fs::path(baseline.string()+".compare");
            // Refuse stale outputs: every successful recording is a full run.
            if (fs::exists(output) && !fs::is_empty(output)) {
                std::fprintf(stderr,"Output must be empty: %s\n",output.string().c_str()); return 2;
            }
            fs::create_directories(output);
        }
        WindowSettings settings;
        settings.setSize(256,192); settings.setSwapInterval(0); settings.sampleCount = std::getenv("TC_RENDER_REGRESSION_MSAA") ? 4 : 1;
        // The verdict leaves through the app (macOS never returns from runApp);
        // a startup failure keeps runApp's non-zero result.
        return tcCoreTest::runDisplayTest<RegressionApp>(settings, failures);
    } catch (const std::exception& e) { check(e.what(),false); }
    return failures ? 1 : 0;
#endif
}

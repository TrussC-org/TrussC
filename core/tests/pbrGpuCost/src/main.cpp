#include <TrussC.h>
#include "pbrReplay.glsl.h"
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
using namespace tc;
namespace {
int failures = 0;
bool completed = false;
void check(const char* label, bool passed) {
    if (!passed) { std::printf("FAIL: %s\n", label); ++failures; }
}
Mesh panel(bool colored, bool lines = false) {
    Mesh mesh;
    for (const auto& position : {Vec3(-20,-20,0), Vec3(20,-20,0), Vec3(20,20,0), Vec3(-20,20,0)}) {
        mesh.addVertex(position).addNormal(0,0,1);
        if (colored) mesh.addColor(0.4f,0.7f,0.9f,0.75f);
    }
    mesh.addTexCoord(0,0).addTexCoord(1,0).addTexCoord(1,1).addTexCoord(0,1);
    if (lines) { mesh.setMode(PrimitiveMode::Lines); mesh.addIndices({0,1,1,2,2,3,3,0}); }
    else mesh.addIndices({0,1,2,0,2,3});
    return mesh;
}
// Eight small recordings isolate replay barriers using enabled sokol stats.
// TC_PBR_BASELINE disables the new expectations when recording the old framework.
class Probe : public App {
    Fbo target, multisampled;
    Texture straight, premultiplied;
    Environment environment;
    IesProfile ies;
    std::array<Light,8> lights;
    std::array<Mesh,2> panels, linePanels;
    Mesh receiver, points;
    Shader shader;
    std::ofstream recording;
    int scene = 0;
    static constexpr int colorCases = 1296;
    static constexpr int shadowCases = 72;
    static constexpr int stateCases = 8;
    void stateCase(int kind) {
        clearLights(); clearEnvironment();
        lights[0].setDirectional(0,0,-1); lights[0].setAmbient(0.1f,0.2f,0.3f);
        addLight(lights[0]);
        target.begin(0.04f,0.07f,0.1f,1);
        Material material; material.setBaseColor(0.6f,0.4f,0.3f,0.8f);
        setMaterial(material);
        if (kind==0 || kind==4) setStencilDesc({1,StencilTest::Always,true});
        pushMatrix(); translate(24,32,0); panels[0].draw(); popMatrix();
        if (kind==1) { clearMaterial(); drawRect(1,1,5,5); setMaterial(material); }
        if (kind==2) { clearMaterial(); points.draw(); setMaterial(material); }
        if (kind==3) {
            ShaderVertex v[] = {{-1,-1,0,0,0,0,1,0,1}, {0,-1,0,0,0,0,1,0,1}, {-1,0,0,0,0,0,1,0,1}};
            shader.submitVertices(v,3,PrimitiveType::Triangles);
        }
        if (kind==4) setStencilDesc({7,StencilTest::Always,true});
        if (kind==5) { material.setAlphaMode(AlphaMode::Blend); setMaterial(material); }
        if (kind==6) lights[0].setAmbient(0.3f,0.1f,0.2f);
        if (kind==7) { material.setBaseColor(0.2f,0.7f,0.4f,1); setMaterial(material); }
        pushMatrix(); translate(42,32,0); scale(0.4f); panels[0].draw(); popMatrix();
        clearMaterial(); resetStencilDesc();
        const auto before = sg_query_stats().cur_frame;
        internal::currentTarget().flushLayers();
        const auto after = sg_query_stats().cur_frame;
        if (!std::getenv("TC_PBR_BASELINE")) {
            const unsigned middle = kind>=1 && kind<=3;
            const unsigned pipelines = (kind==0 || kind==6 || kind==7 ? 1 : 2) + middle;
            const unsigned uniforms = (kind==0 || kind==7 ? 5 : 6) + (kind==1 || kind==2 ? 1 : 0);
            std::printf("stats case %d: draws=%u pipelines=%u uniforms=%u bindings=%u bytes=%u\n",kind,
                after.num_draw-before.num_draw, after.num_apply_pipeline-before.num_apply_pipeline,
                after.num_apply_uniforms-before.num_apply_uniforms, after.num_apply_bindings-before.num_apply_bindings,
                after.size_apply_uniforms-before.size_apply_uniforms);
            check("replay draw count",after.num_draw-before.num_draw==2+middle);
            check("replay pipeline applies",after.num_apply_pipeline-before.num_apply_pipeline==pipelines);
            check("replay uniform updates",after.num_apply_uniforms-before.num_apply_uniforms==uniforms);
            check("bindings always applied",after.num_apply_bindings-before.num_apply_bindings==2+middle);
            if (kind==0 || kind==4)
                check("stencil reference updates",after.num_set_stencil_ref-before.num_set_stencil_ref==(kind==0 ? 1u : 2u));
        }
        target.end();
        record(target);
        if (kind==7 && !std::getenv("TC_PBR_BASELINE")) {
            Light shadowLight; shadowLight.setDirectional(0,0,-1); shadowLight.enableShadow(64);
            clearLights(); addLight(shadowLight);
            const auto beforeShadow = sg_query_stats().cur_frame;
            beginShadowPass(shadowLight);
            for (auto mode : {AlphaMode::Opaque, AlphaMode::Opaque, AlphaMode::Cutout,
                              AlphaMode::Cutout, AlphaMode::Opaque, AlphaMode::Opaque}) {
                material.setAlphaMode(mode); setMaterial(material); shadowDraw(panels[0]);
            }
            endShadowPass(); clearMaterial(); clearLights();
            const auto afterShadow = sg_query_stats().cur_frame;
            std::printf("shadow stats: draws=%u pipelines=%u uniforms=%u\n",
                afterShadow.num_draw-beforeShadow.num_draw,
                afterShadow.num_apply_pipeline-beforeShadow.num_apply_pipeline,
                afterShadow.num_apply_uniforms-beforeShadow.num_apply_uniforms);
            check("shadow draws",afterShadow.num_draw-beforeShadow.num_draw==6);
            check("shadow switches only on variant change",afterShadow.num_apply_pipeline-beforeShadow.num_apply_pipeline==3);
            check("shadow uniform updates",afterShadow.num_apply_uniforms-beforeShadow.num_apply_uniforms==8);

            // Two uncolored meshes reuse the pipeline/shared block. Switching
            // to color and back must reapply both, without a new replay rule.
            target.begin(0,0,0,1);
            setMaterial(material);
            for (int colored : {0,0,1,0}) panels[colored].draw();
            clearMaterial();
            const auto beforeColor = sg_query_stats().cur_frame;
            internal::currentTarget().flushLayers();
            const auto afterColor = sg_query_stats().cur_frame;
            std::printf("color switch stats: draws=%u pipelines=%u uniforms=%u\n",
                afterColor.num_draw-beforeColor.num_draw,
                afterColor.num_apply_pipeline-beforeColor.num_apply_pipeline,
                afterColor.num_apply_uniforms-beforeColor.num_apply_uniforms);
            check("color switch draws",afterColor.num_draw-beforeColor.num_draw==4);
            check("color switch pipeline applies",afterColor.num_apply_pipeline-beforeColor.num_apply_pipeline==3);
            check("color switch shared block reapplied",afterColor.num_apply_uniforms-beforeColor.num_apply_uniforms==11);
            target.end();
        }
    }
    void record(Fbo& output) {
        std::array<unsigned char,64*64*4> bytes{};
        check("raw RGBA readback",output.readPixels(bytes.data()));
        if (recording.is_open()) { recording.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()); check("write recording",bool(recording)); }
    }
    void advance() {
        if (++scene == colorCases+shadowCases+stateCases) {
            clearLights(); clearEnvironment(); recording.close(); completed=true;
            std::printf("PASS: %d raw RGBA cases\n",scene); exitApp();
        }
    }
public:
    void setup() override {
        setDefaultScreenFov(0);
        if (std::getenv("TC_PBR_STATE_ONLY")) scene = colorCases+shadowCases;
        sg_enable_stats();
        check("user shader",shader.load(tc_pbr_replay_interleaved_shader_desc));
        points.setMode(PrimitiveMode::Points); points.addVertex(5,5,0);
        target.allocate(64,64); multisampled.allocate(64,64,4);
        panels = {panel(false), panel(true)};
        linePanels = {panel(false,true), panel(true,true)};
        receiver = panel(false);
        auto& pipeline = internal::getPbrPipeline();
        check("no PBR program before the first draw", pipeline.programCount()==0);
        // Time just the helper, excluding uploads, fallback resources and replay.
        auto timeProgram = [&](bool cutout, bool colored) {
            if (!std::getenv("TC_PBR_INIT_TIMING")) return;
            const int before = pipeline.programCount();
            const auto start = std::chrono::steady_clock::now();
            check("PBR program ready", pipeline.ensureProgram(cutout, colored));
            const auto elapsed = std::chrono::steady_clock::now() - start;
            if (pipeline.programCount() != before)
                std::printf("PBR program cutout=%d vertexColors=%d: %.3f ms\n", cutout, colored,
                    std::chrono::duration<double, std::milli>(elapsed).count());
        };
        target.begin(0,0,0,1);
        Material probeMaterial;
        timeProgram(false, false);
        setMaterial(probeMaterial);
        panels[0].draw(); panels[0].draw();
        check("uncolored Opaque creates one PBR program", pipeline.programCount()==1);
        probeMaterial.setAlphaMode(AlphaMode::Blend); setMaterial(probeMaterial);
        linePanels[0].draw();
        check("uncolored Blend reuses plain program", pipeline.programCount()==1);
        probeMaterial.setAlphaMode(AlphaMode::Opaque); setMaterial(probeMaterial);
        timeProgram(false, true);
        panels[1].draw();
        check("colored Opaque adds one PBR program", pipeline.programCount()==2);
        probeMaterial.setAlphaMode(AlphaMode::Cutout); setMaterial(probeMaterial);
        timeProgram(true, false);
        panels[0].draw();
        check("uncolored Cutout adds one PBR program", pipeline.programCount()==3);
        timeProgram(true, true);
        panels[1].draw();
        check("colored Cutout adds final PBR program", pipeline.programCount()==4);
        clearMaterial(); target.end();

        Pixels pixels; pixels.allocate(4,4,4);
        for (int y=0;y<4;++y) for (int x=0;x<4;++x)
            pixels.setColor(x,y,Color(0.8f,0.6f,0.4f,x<2 ? 0.25f : 0.9f));
        straight.setFilter(TextureFilter::Nearest); straight.allocate(pixels);
        for (int y=0;y<4;++y) for (int x=0;x<4;++x) {
            auto c=pixels.getColor(x,y); pixels.setColor(x,y,Color(c.r*c.a,c.g*c.a,c.b*c.a,c.a));
        }
        premultiplied.setFilter(TextureFilter::Nearest); premultiplied.allocate(pixels);
        premultiplied.setPremultipliedAlpha(true);
        check("procedural IBL",environment.loadProcedural());
        check("IES fixture",ies.loadFromString("TILT=NONE\n1 1 1 2 1 1 1 1 1 1 1 1 1\n0 180\n0\n1 0.3\n"));
        if (const char* path = std::getenv("TC_PBR_RECORD")) {
            recording.open(path,std::ios::binary); check("open raw recording",recording.is_open());
        }
    }
    void draw() override {
        if (scene >= colorCases+shadowCases) {
            stateCase(scene-colorCases-shadowCases); advance(); return;
        }
        int choice = scene;
        const bool shadow = scene >= colorCases;
        if (shadow) choice -= colorCases;
        const int mode = choice%3; choice/=3;
        const int texture = choice%3; choice/=3;
        const int colored = choice%2; choice/=2;
        const bool ibl = choice%2; choice/=2;
        const int geometry = shadow ? 0 : choice%3;
        if (!shadow) choice/=3;
        const int counts[] = {0,1,4,8};
        const int count = shadow ? (choice%2 ? 4 : 1) : counts[choice%4];
        const int type = shadow ? 0 : choice/4;
        clearLights();
        for (int i=0;i<count;++i) {
            auto& light=lights[i];
            if (type==0) light.setDirectional(0.1f*float(i),0,-1);
            if (type==1) light.setPoint(28+float(i),30,80);
            if (type==2) light.setSpot(32,32,80,0,0,-1);
            light.setAmbient(0.03f*float(i+1),0.02f,0.01f);
            light.setDiffuse(0.2f,0.3f,0.4f); light.setSpecular(0.7f,0.4f,0.2f);
            light.setIntensity(0.6f); light.setAttenuation(1,0,0.0001f);
            light.setProjectionTexture(type==2 && i==0 ? &straight : nullptr);
            light.setIesProfile(type==1 && i==0 ? &ies : nullptr);
            if (shadow) { light.enableShadow(64); light.setShadowArea(Vec3(32,32,0),50); }
            else light.disableShadow();
            addLight(light);
        }
        if (ibl) setEnvironment(environment); else clearEnvironment();
        Material material;
        material.setBaseColor(0.6f,0.4f,0.3f,0.8f).setRoughness(0.4f).setMetallic(0.2f);
        material.setAlphaMode(static_cast<AlphaMode>(mode));
        material.setBaseColorTexture(texture==0 ? nullptr : texture==1 ? &straight : &premultiplied);
        // Alternate attachment sample counts without changing the case inventory.
        Fbo& output = scene%2 ? multisampled : target;
        output.begin(0.04f,0.07f,0.1f,1);
        if (shadow) {
            setMaterial(material);
            for (int i=0;i<count;++i) {
                beginShadowPass(lights[i]);
                pushMatrix(); translate(32,32,12); shadowDraw(panels[colored]); popMatrix();
                endShadowPass();
            }
        }
        setMaterial(material);
        pushMatrix(); translate(24,32,shadow ? 12 : 0);
        if (geometry==1) panels[colored].drawWireframe();
        else if (geometry==2) linePanels[colored].draw(); else panels[colored].draw();
        popMatrix(); clearMaterial();
        setColor(0.2f,0.1f,0.3f,0.3f); drawRect(1,1,5,5); setColor(1);
        // Mutate a shared value after capture, before replay, in the same frame.
        if (count) lights[0].setAmbient(0.01f,0.09f,0.03f);
        setMaterial(material); pushMatrix(); translate(42,32,0); scale(0.4f);
        panels[colored].draw(); popMatrix(); clearMaterial();
        if (shadow) {
            Material floor; floor.setBaseColor(0.5f,0.5f,0.5f).setRoughness(1);
            setMaterial(floor); pushMatrix(); translate(32,32,-8); scale(1.5f); receiver.draw();
            popMatrix(); clearMaterial();
        }
        output.end();
        record(output);
        advance();
    }
};
}
TC_CORE_TEST_MAIN(int argc,char** argv) {
    if (argc<2 || std::strcmp(argv[1],"--gpu-check")!=0) return 0;
    WindowSettings settings; settings.setSize(64,64); settings.setHighDpi(false); settings.setSwapInterval(0);
    return tcCoreTest::runDisplayTest<Probe>(settings,failures,[]{check("all cases completed",completed);});
}

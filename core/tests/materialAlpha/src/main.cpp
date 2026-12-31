#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
using namespace tc;
namespace {
int failures = 0;
bool completed = false;
void check(const char* name, bool ok) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}
Mesh quad(float extent) {
    Mesh mesh;
    for (const auto& v : {Vec3(-extent,-extent,0), Vec3(extent,-extent,0),
                          Vec3(extent,extent,0), Vec3(-extent,extent,0)})
        mesh.addVertex(v).addNormal(0,0,1);
    mesh.addTexCoord(0,0).addTexCoord(1,0).addTexCoord(1,1).addTexCoord(0,1);
    mesh.addIndices({0,1,2,0,2,3});
    return mesh;
}
class AlphaApp : public App {
    Fbo target;
    Texture mask;
    Mesh panel, floor;
    Light light;
    Material material;
    int shadowStage = -1;
    Pixels opaqueShadow, cutoutShadow;
    void save(const Pixels& pixels, const std::string& name) {
        if (const char* directory = std::getenv("TC_MATERIAL_ALPHA_OUTPUT")) {
            fs::create_directories(directory);
            check("capture saved", pixels.save(fs::path(directory) / (name + ".png")).ok());
        }
    }
    Pixels capture(AlphaMode mode, bool sphere = false) {
        material.setAlphaMode(mode);
        target.begin(0,0,1,1);
        setMaterial(material);
        pushMatrix(); translate(64,64,0);
        if (sphere) drawSphere(28); else panel.draw();
        popMatrix(); clearMaterial(); target.end();
        Pixels px; px.allocate(128,128,4); check("Fbo readback", target.readPixels(px.getData()));
        save(px, "color-" + std::to_string(static_cast<int>(mode)));
        return px;
    }
    Pixels shadow(AlphaMode mode, float alpha = 1) {
        material.setAlphaMode(mode).setBaseColor(1,1,1,alpha);
        target.begin(0,0,0,1);
        setMaterial(material);
        beginShadowPass(light);
        pushMatrix(); translate(64,64,24); shadowDraw(panel); popMatrix();
        endShadowPass();
        Material surface; surface.setBaseColor(0.6f,0.6f,0.6f).setRoughness(1);
        setMaterial(surface);
        pushMatrix(); translate(64,64,0); floor.draw(); popMatrix();
        clearMaterial(); target.end();
        Pixels px; px.allocate(128,128,4); check("Fbo readback", target.readPixels(px.getData()));
        save(px, "shadow-" + std::to_string(static_cast<int>(mode)) + "-" + std::to_string(alpha));
        return px;
    }
public:
    void setup() override {
        setDefaultScreenFov(0);
        target.allocate(128,128);
        panel = quad(28); floor = quad(60);
        Pixels px; px.allocate(8,8,4);
        for (int y=0;y<8;++y) for (int x=0;x<8;++x)
            px.setColor(x,y,Color(1,1,1,(x>=2 && x<6 && y>=2 && y<6) ? 0 : 1));
        mask.setFilter(TextureFilter::Nearest); mask.allocate(px);
        material.setBaseColor(0,0,0,0.25f).setEmissive(1,0,0).setEmissiveStrength(1);
        light.setDirectional(0,0,-1); light.setAmbient(0,0,0);
        light.setDiffuse(1,1,1); light.setSpecular(0,0,0);
        light.enableShadow(256); light.setShadowArea(Vec3(64,64,0),80);
    }
    void draw() override {
        // Each comparison uses a separate frame: shadow slots are per-frame,
        // and rendering several passes for one light would combine those slots.
        if (shadowStage >= 0) {
            if (shadowStage == 0) opaqueShadow = shadow(AlphaMode::Opaque);
            if (shadowStage == 1) {
                cutoutShadow = shadow(AlphaMode::Cutout);
                check("cutout shadow hole lights floor", cutoutShadow.getColor(64,64).r > opaqueShadow.getColor(64,64).r+0.1f);
                check("cutout solid texel shadows floor", cutoutShadow.getColor(40,64).r < cutoutShadow.getColor(64,64).r-0.1f);
            }
            if (shadowStage == 2) {
                const auto blendShadow = shadow(AlphaMode::Blend,0.1f);
                check("blend casts same opaque shadow", blendShadow.getColor(64,64)==opaqueShadow.getColor(64,64) &&
                      blendShadow.getColor(40,64)==opaqueShadow.getColor(40,64));
            }
            if (shadowStage == 3) {
                const auto removedShadow = shadow(AlphaMode::Cutout,0.49f);
                check("shadow multiplies base alpha and texture", removedShadow.getColor(40,64).r>cutoutShadow.getColor(40,64).r+0.1f);
                clearLights(); completed=true; exitApp();
            }
            ++shadowStage;
            return;
        }
        const auto opaque = capture(AlphaMode::Opaque,true).getColor(64,64);
        const auto blend = capture(AlphaMode::Blend,true).getColor(64,64);
        check("opaque sphere ignores base alpha", opaque.r>0.5f && opaque.b<0.01f);
        check("blend sphere shows blue background", blend.b>0.4f && blend.r>0.05f && blend.r<opaque.r);
        // Inspect fixed state and deferred uniform capture on both primitive recipes.
        for (bool vertexColors : {false,true}) {
            for (auto mode : {AlphaMode::Opaque, AlphaMode::Cutout, AlphaMode::Blend}) {
                for (bool lines : {false,true}) {
                    auto selection = internal::getPbrPipeline().getPipeline(lines,mode,false,vertexColors);
                    const auto pd = sg_query_pipeline_desc(selection.raw);
                    check("PBR vertex stride", pd.layout.buffers[0].stride==64);
                    check("PBR color attribute",
                        pd.layout.attrs[ATTR_tc_pbr_pbr_mesh_color0].format ==
                            (vertexColors ? SG_VERTEXFORMAT_FLOAT4 : SG_VERTEXFORMAT_INVALID));
                    check("mode depth/blend state", pd.depth.compare==SG_COMPAREFUNC_LESS_EQUAL &&
                        pd.depth.write_enabled==(mode!=AlphaMode::Blend) &&
                        pd.colors[0].blend.enabled==(mode==AlphaMode::Blend));
                }
            }
            auto& pipeline = internal::getPbrPipeline();
            const auto plainShader = sg_query_pipeline_desc(pipeline.getPipeline(false,AlphaMode::Opaque,false,vertexColors).raw).shader;
            const auto cutoutShader = sg_query_pipeline_desc(pipeline.getPipeline(false,AlphaMode::Cutout,false,vertexColors).raw).shader;
            check("cutout uses a separate shader", plainShader.id != cutoutShader.id);
            for (bool lines : {false,true}) for (bool premultiplied : {false,true}) {
                const auto blend = pipeline.getPipeline(lines,AlphaMode::Blend,premultiplied,vertexColors);
                check("blend and premultiplied recipes use opaque shader",
                      sg_query_pipeline_desc(blend.raw).shader.id == plainShader.id);
                check("cutout line recipe uses cutout shader",
                      sg_query_pipeline_desc(pipeline.getPipeline(lines,AlphaMode::Cutout,false,vertexColors).raw).shader.id == cutoutShader.id);
            }
        }
        material.setBaseColor(0,0,0,1).setBaseColorTexture(&mask);
        const auto cutout = capture(AlphaMode::Cutout);
        check("cutout texture hole retains background", cutout.getColor(64,64).b>0.99f);
        check("cutout solid texel survives", cutout.getColor(40,64).r>0.5f);
        material.setBaseColor(0,0,0,0.49f);
        const auto below = capture(AlphaMode::Cutout);
        check("base alpha multiplies texture alpha", below.getColor(40,64).b>0.99f);
        material.setBaseColor(0,0,0,0.5f);
        check("cutoff equality survives", capture(AlphaMode::Cutout).getColor(40,64).r>0.5f);
        addLight(light);
        shadowStage = 0;
    }
};
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    Material m;
    check("default opaque and cutoff", m.getAlphaMode()==AlphaMode::Opaque && m.getAlphaCutoff()==0.5f);
    check("chainable alpha setters", &m.setAlphaMode(AlphaMode::Cutout).setAlphaCutoff(-1)==&m && m.getAlphaCutoff()==0);
    m.setAlphaCutoff(2); check("cutoff clamps upper bound", m.getAlphaCutoff()==1);
    Material copy=m; check("copy retains alpha state", copy.getAlphaMode()==AlphaMode::Cutout && copy.getAlphaCutoff()==1);
    if (argc>1 && std::strcmp(argv[1],"--gpu-check")==0) {
        WindowSettings settings; settings.setSize(128,128); settings.setHighDpi(false);
        return tcCoreTest::runDisplayTest<AlphaApp>(settings,failures,[]{check("GPU checks completed",completed);});
    }
    return failures ? 1 : 0;
}

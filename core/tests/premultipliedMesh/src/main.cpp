// #1999/#2000: premultiplied textured meshes and Fbo pool sampler settings.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace tc;
namespace {
int failures = 0;
bool completed = false;
void check(const char* label, bool ok) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
Mesh quad(PrimitiveMode mode, bool indexed, bool colors, const Color& tint) {
    Mesh m; m.setMode(mode);
    const int order[] = {0,1,2,0,2,3};
    const Vec3 vertices[] = {{0,0,0},{64,0,0},{64,64,0},{0,64,0}};
    const Vec2 uv[] = {{0,0},{1,0},{1,1},{0,1}};
    for (int i=0; i<(indexed || mode==PrimitiveMode::TriangleFan ? 4 : 6); ++i) {
        int j = indexed || mode==PrimitiveMode::TriangleFan ? i : order[i];
        m.addVertex(vertices[j]).addTexCoord(uv[j]);
        if (colors) m.addColor(tint);
    }
    if (indexed) m.addIndices({0,1,2,0,2,3});
    return m;
}
class Probe : public App {
    Fbo source, destination;
    Image straight;
    Pixels capture(const Mesh* mesh, const Color& tint, float backdrop, BlendMode blend) {
        destination.begin(backdrop,backdrop,backdrop,1);
        setBlendMode(blend); setColor(tint);
        if (mesh) mesh->draw(source.getTexture());
        else source.getTexture().draw(0,0);
        destination.end();
        Pixels px; px.allocate(64,64,4);
        check("read capture", destination.readPixels(px.getData()));
        return px;
    }
    void save(const Pixels& px, const std::string& name) {
        if (const char* dir = std::getenv("TC_PREMULT_OUTPUT")) {
            fs::create_directories(dir);
            check("save capture", px.save(fs::path(dir)/(name+".png")).ok());
        }
    }
    void compare(const Pixels& a, const Pixels& b, const std::string& name) {
        int maximum=0; long total=0;
        for (int i=0;i<64*64*4;++i) {
            int error=std::abs(int(a.getData()[i])-int(b.getData()[i]));
            maximum=std::max(maximum,error); total+=error;
        }
        std::printf("%s mean=%.6f max=%d\n",name.c_str(),double(total)/(64*64*4),maximum);
        check(name.c_str(),maximum<=1);
    }
    Fbo pool;
    int poolStage = 0;
    void poolChecks() {
        auto advance = [&] { pool.draw(0,0); pool.begin(0,0,0,0); pool.end(); };
        HasTexture& sampled = pool;
        std::vector<uint32_t> images;
        // A new frame promotes the current version to slot 0. Walking the
        // cursor again observes every pooled texture without retaining pointers
        // into the pool vector across allocation.
        for (int i=0; i<poolStage+3; ++i) {
            if (i) advance();
            const Texture& tex = pool.getTexture();
            check("version cursor advances", std::find(images.begin(),images.end(),tex.getImage().id)==images.end());
            images.push_back(tex.getImage().id);
            if (poolStage==0) check("default pool sampler unchanged",
                tex.getMinFilter()==TextureFilter::Linear && tex.getMagFilter()==TextureFilter::Linear &&
                tex.getWrapU()==TextureWrap::ClampToEdge && tex.getWrapV()==TextureWrap::ClampToEdge);
            else if (poolStage==1) check("all existing and later pool samplers updated",
                tex.getMinFilter()==TextureFilter::Nearest && tex.getMagFilter()==TextureFilter::Nearest &&
                tex.getWrapU()==TextureWrap::Repeat && tex.getWrapV()==TextureWrap::Repeat);
            else check("individual setters update all pool samplers",
                tex.getMinFilter()==TextureFilter::Linear && tex.getMagFilter()==TextureFilter::Linear &&
                tex.getWrapU()==TextureWrap::MirroredRepeat && tex.getWrapV()==TextureWrap::ClampToEdge);
        }
        if (poolStage==0) {
            sampled.setFilter(TextureFilter::Nearest); sampled.setWrap(TextureWrap::Repeat);
        } else if (poolStage==1) {
            sampled.setMinFilter(TextureFilter::Linear); sampled.setMagFilter(TextureFilter::Linear);
            sampled.setWrapU(TextureWrap::MirroredRepeat); sampled.setWrapV(TextureWrap::ClampToEdge);
        }
        if (++poolStage==3) { completed=true; exitApp(); }
    }

public:
    void setup() override {
        setDefaultScreenFov(0);
        source.allocate(64,64); destination.allocate(64,64); pool.allocate(8,8);
        source.begin(0,0,0,0);
        for (int y=0;y<64;++y) for(int x=0;x<64;++x) {
            float radius=std::sqrt(float((x-32)*(x-32)+(y-32)*(y-32)));
            setColor(1,1,1,std::clamp((28-radius)/12,0.0f,1.0f)); drawRect(x,y,1,1);
        }
        source.end();
        check("copy straight reference", source.copyTo(straight));
    }
    void draw() override {
        if (poolStage>0) { poolChecks(); return; }
        for (float backdrop : {0.08f,0.85f}) for (float alpha : {1.0f,0.5f}) {
            Color tint(0.7f,0.9f,0.6f,alpha);
            auto reference=capture(nullptr,tint,backdrop,BlendMode::Alpha);
            std::string name=(backdrop<0.5f ? "dark" : "bright")+std::string(alpha==1 ? "-opaque" : "-tint");
            save(reference,name+"-texture");
            for (bool indexed : {false,true}) {
                auto mesh=quad(PrimitiveMode::Triangles,indexed,false,tint);
                auto result=capture(&mesh,tint,backdrop,BlendMode::Alpha);
                save(result,name+(indexed ? "-indexed" : "-mesh"));
                compare(reference,result,name+(indexed ? " indexed" : " mesh"));
            }
            auto fan=quad(PrimitiveMode::TriangleFan,false,true,tint);
            compare(reference,capture(&fan,Color(1),backdrop,BlendMode::Alpha),name+" vertex fan");
            for (auto blend : {BlendMode::Add,BlendMode::Disabled}) {
                auto mesh=quad(PrimitiveMode::Triangles,true,false,tint);
                compare(capture(nullptr,tint,backdrop,blend),capture(&mesh,tint,backdrop,blend),name+" explicit blend");
            }
        }
        // Expanded fan/loop helpers and points share the same texture rule.
        for (auto mode : {PrimitiveMode::TriangleStrip,PrimitiveMode::Lines,
                          PrimitiveMode::LineStrip,PrimitiveMode::LineLoop,PrimitiveMode::Points}) {
            Mesh mesh; mesh.setMode(mode);
            const Vec3 positions[]={{16,16,0},{16,48,0},{48,16,0},{48,48,0}};
            for (const auto& v : positions)
                mesh.addVertex(v).addTexCoord(v.x/64,v.y/64).addColor(1,0.7f,0.9f,0.5f);
            Pixels images[2];
            for (int i=0;i<2;++i) {
                destination.begin(0.85f,0.85f,0.85f,1); setBlendMode(BlendMode::Alpha); setColor(1);
                if (i==1 && !internal::fboStorageCanonical())
                    for (auto& uv : mesh.getTexCoords()) uv.y=1-uv.y;
                mesh.draw(i==0 ? straight.getTexture() : source.getTexture()); destination.end();
                images[i].allocate(64,64,4); check("topology readback",destination.readPixels(images[i].getData()));
            }
            compare(images[0],images[1],"topology "+std::to_string(static_cast<int>(mode)));
        }
        // PBR uses nonlinear lighting, so compare equivalent straight and
        // premultiplied inputs through the same material rather than to 2D.
        Material material; material.setAlphaMode(AlphaMode::Blend).setBaseColor(0.7f,0.9f,0.6f,0.5f);
        auto panel=quad(PrimitiveMode::Triangles,true,false,Color(1));
        for (int i=0;i<4;++i) panel.addNormal(0,0,1);
        Pixels pbr[2];
        for (int i=0;i<2;++i) {
            destination.begin(0.85f,0.85f,0.85f,1);
            setBlendMode(BlendMode::Alpha); setColor(1); setMaterial(material);
            if (i==1 && !internal::fboStorageCanonical())
                for (auto& uv : panel.getTexCoords()) uv.y=1-uv.y;
            panel.draw(i==0 ? straight.getTexture() : source.getTexture());
            clearMaterial(); destination.end();
            pbr[i].allocate(64,64,4); check("PBR readback",destination.readPixels(pbr[i].getData()));
            save(pbr[i],i==0 ? "pbr-straight" : "pbr-premult");
        }
        compare(pbr[0],pbr[1],"PBR equivalent input encodings");
        Pixels cpu[2];
        for (int i=0;i<2;++i) {
            auto fallback=quad(PrimitiveMode::Triangles,true,true,Color(0.8f,0.7f,0.9f,0.5f));
            for (int j=0;j<4;++j) fallback.addNormal(0,0,1);
            if (i==1 && !internal::fboStorageCanonical())
                for (auto& uv : fallback.getTexCoords()) uv.y=1-uv.y;
            destination.begin(0.85f,0.85f,0.85f,1);
            setBlendMode(BlendMode::Alpha); setMaterial(material);
            // The existing meshVertexColorMaterial fixture uses the same
            // resource seam to force the production CPU lighting fallback.
            std::vector<sg_buffer> held;
            for (;;) {
                const auto buffer=sg_alloc_buffer();
                if (!buffer.id) break;
                held.push_back(buffer);
            }
            fallback.draw(i==0 ? straight.getTexture() : source.getTexture());
            check("forced CPU lighting fallback",internal::currentTarget().deferredPbrDraws.empty());
            for (auto buffer : held) sg_dealloc_buffer(buffer);
            clearMaterial(); destination.end();
            cpu[i].allocate(64,64,4); check("CPU readback",destination.readPixels(cpu[i].getData()));
            save(cpu[i],i==0 ? "cpu-straight" : "cpu-premult");
        }
        compare(cpu[0],cpu[1],"CPU lighting equivalent input encodings");
        poolChecks();
    }
};
}
TC_CORE_TEST_MAIN(int argc,char** argv) {
    if (argc!=2 || std::strcmp(argv[1],"--gpu-check")!=0) {
        std::puts("SKIP: premultipliedMesh needs --gpu-check and a display"); return 0;
    }
    WindowSettings settings; settings.setSize(64,64); settings.setHighDpi(false); settings.setSwapInterval(0);
    return tcCoreTest::runDisplayTest<Probe>(settings,failures,[]{check("completed",completed);});
}

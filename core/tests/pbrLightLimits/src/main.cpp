// =============================================================================
// core/tests/pbrLightLimits — regression test for the PBR light limits (#333).
//
// Headless, console, exit code = pass/fail (build_all.py runs it in CI).
//
// Guards the invariants:
//   - addLight() registers up to internal::maxLights (8) lights; a further
//     light is not registered and logs exactly one warning, however many
//     more are added. Adding an already registered light on a full list
//     changes nothing and logs nothing.
//   - internal::selectPbrSpecialLightSlots() gives the single projector slot
//     to the first Spot light with a projection texture and the single IES
//     slot to the first light with an IES profile, among the first maxLights
//     lights, and reports when a further light of either kind gets no slot.
//     The PBR draw warns once from those flags (GPU path; not run here).
//
// The Texture / IesProfile objects are default-constructed and only used as
// non-null pointers: nothing is uploaded, no GPU is needed.
// =============================================================================

#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace std;
using namespace tc;

namespace {

static int g_fail = 0;
static void check(const char* name, bool ok) {
    printf("%-70s %s\n", name, ok ? "PASS" : "FAIL");
    fflush(stdout);
    if (!ok) ++g_fail;
}

static vector<string> g_warnings;

static int countWarnings(const string& needle) {
    int n = 0;
    for (auto& m : g_warnings) {
        if (m.find(needle) != string::npos) ++n;
    }
    return n;
}

} // namespace

TC_CORE_TEST_MAIN() {
    EventListener logSub = getLogger().onLog.listen([](LogEventArgs& e) {
        if (e.level == LogLevel::Warning) g_warnings.push_back(e.message);
    });

    // --- addLight(): 8-light cap ------------------------------------------------
    {
        clearLights();
        vector<Light> lights(12);
        for (int i = 0; i < internal::maxLights; ++i) addLight(lights[i]);
        check("addLight: 8 lights are registered", getNumLights() == internal::maxLights);
        check("addLight: no warning up to the limit", countWarnings("addLight") == 0);

        addLight(lights[8]);
        check("addLight: the 9th light is not registered", getNumLights() == internal::maxLights);
        check("addLight: the 9th light logs one warning", countWarnings("addLight") == 1);

        addLight(lights[9]);
        addLight(lights[10]);
        addLight(lights[11]);
        check("addLight: further lights log no more warnings", countWarnings("addLight") == 1);

        addLight(lights[0]);
        addLight(lights[7]);
        check("addLight: re-adding a registered light on a full list is silent",
              countWarnings("addLight") == 1 && getNumLights() == internal::maxLights);

        removeLight(lights[3]);
        addLight(lights[3]);
        check("addLight: a freed slot can be used again", getNumLights() == internal::maxLights);
        clearLights();
    }

    // --- projector / IES slot selection -----------------------------------------
    Texture texA, texB;        // used only as non-null pointers
    IesProfile iesA, iesB;     // used only as non-null pointers
    using internal::selectPbrSpecialLightSlots;
    {
        vector<Light*> none;
        auto s = selectPbrSpecialLightSlots(none);
        check("slots: empty list -> no slots, no overflow",
              s.projectorIndex == -1 && s.iesIndex == -1 &&
              !s.projectorOverflow && !s.iesOverflow);
    }
    {
        Light plain, spot;
        plain.setPoint(0, 0, 0);
        spot.setSpot(0, 0, 0, 0, -1, 0);
        vector<Light*> v{&plain, &spot};
        auto s = selectPbrSpecialLightSlots(v);
        check("slots: lights without texture/profile -> no slots",
              s.projectorIndex == -1 && s.iesIndex == -1 &&
              !s.projectorOverflow && !s.iesOverflow);
    }
    {
        Light plain, proj, ies;
        plain.setPoint(0, 0, 0);
        proj.setSpot(0, 0, 0, 0, -1, 0);
        proj.setProjectionTexture(&texA);
        ies.setPoint(1, 0, 0);
        ies.setIesProfile(&iesA);
        vector<Light*> v{&plain, &proj, &ies};
        auto s = selectPbrSpecialLightSlots(v);
        check("slots: one projector and one IES light get their slots",
              s.projectorIndex == 1 && s.iesIndex == 2 &&
              !s.projectorOverflow && !s.iesOverflow);
    }
    {
        // A projection texture on a non-Spot light is not a projector.
        Light pointWithTex;
        pointWithTex.setPoint(0, 0, 0);
        pointWithTex.setProjectionTexture(&texA);
        vector<Light*> v{&pointWithTex};
        auto s = selectPbrSpecialLightSlots(v);
        check("slots: a Point light with a texture is not a projector",
              s.projectorIndex == -1 && !s.projectorOverflow);
    }
    {
        Light p1, p2, i1, i2;
        p1.setSpot(0, 0, 0, 0, -1, 0);
        p1.setProjectionTexture(&texA);
        p2.setSpot(1, 0, 0, 0, -1, 0);
        p2.setProjectionTexture(&texB);
        i1.setPoint(0, 1, 0);
        i1.setIesProfile(&iesA);
        i2.setPoint(0, 2, 0);
        i2.setIesProfile(&iesB);
        vector<Light*> v{&i1, &p1, &i2, &p2};
        auto s = selectPbrSpecialLightSlots(v);
        check("slots: two projectors -> first gets the slot, overflow set",
              s.projectorIndex == 1 && s.projectorOverflow);
        check("slots: two IES lights -> first gets the slot, overflow set",
              s.iesIndex == 0 && s.iesOverflow);
    }
    {
        // A projector Spot light that also has an IES profile takes both slots.
        Light both;
        both.setSpot(0, 0, 0, 0, -1, 0);
        both.setProjectionTexture(&texA);
        both.setIesProfile(&iesA);
        vector<Light*> v{&both};
        auto s = selectPbrSpecialLightSlots(v);
        check("slots: one light with texture and profile takes both slots",
              s.projectorIndex == 0 && s.iesIndex == 0 &&
              !s.projectorOverflow && !s.iesOverflow);
    }
    {
        // Only the first maxLights entries reach the shader.
        vector<Light> plain(internal::maxLights);
        Light proj;
        proj.setSpot(0, 0, 0, 0, -1, 0);
        proj.setProjectionTexture(&texA);
        vector<Light*> v;
        for (auto& l : plain) v.push_back(&l);
        v.push_back(&proj);
        auto s = selectPbrSpecialLightSlots(v);
        check("slots: lights past maxLights are not considered",
              s.projectorIndex == -1 && !s.projectorOverflow);
    }

    {
        // Exercise the shader capacity independently of the public registration cap.
        vector<Light> lights(internal::maxLights + 3);
        vector<Light*> input{nullptr};
        lights.front().disable();
        for (auto& light : lights) input.push_back(&light);
        auto enabled = internal::enabledPbrLights(input);
        check("GPU light list skips null/disabled entries and fits shader capacity",
              enabled.size() == internal::maxLights &&
              enabled.front() == &lights[1] && enabled.back() == &lights[internal::maxLights]);
    }

    {
        Light light;
        check("default ambient is zero; default specular is white",
              light.getAmbient() == Color(0, 0, 0, 1) && light.getSpecular() == Color(1, 1, 1, 1));
        light.setDiffuse(0.1f, 0.2f, 0.3f, 0.4f);
        light.setAmbient(0.5f, 0.6f, 0.7f, 0.8f);
        light.setSpecular(0.9f, 0.8f, 0.7f, 0.6f);
        light.setIntensity(2.0f);
        tc_pbr_fs_shared_t packed{};
        internal::packPbrLightColors(packed, 2, light);
        check("GPU folds intensity into diffuse RGB, retaining raw intensity and ignoring alpha",
              packed.lightColorIntensity[2][0] == 0.2f &&
              packed.lightColorIntensity[2][1] == 0.4f &&
              packed.lightColorIntensity[2][2] == 0.6f &&
              packed.lightColorIntensity[2][3] == 2.0f);
        check("GPU keeps ambient unscaled and folds intensity into independent specular RGB",
              packed.lightAmbientSum[0] == 0.5f && packed.lightAmbientSum[1] == 0.6f &&
              packed.lightAmbientSum[2] == 0.7f && packed.lightAmbientSum[3] == 0.0f &&
              packed.lightSpecular[2][0] == 1.8f && packed.lightSpecular[2][1] == 1.6f &&
              packed.lightSpecular[2][2] == 1.4f && packed.lightSpecular[2][3] == 0.0f);
        light.setIntensity(0.5f);
        internal::packPbrLightColors(packed, 2, light);
        check("GPU scales both colors by fractional intensity",
              packed.lightColorIntensity[2][0] == 0.05f &&
              packed.lightColorIntensity[2][1] == 0.1f &&
              packed.lightColorIntensity[2][2] == 0.15f &&
              packed.lightColorIntensity[2][3] == 0.5f &&
              packed.lightSpecular[2][0] == 0.45f && packed.lightSpecular[2][1] == 0.4f &&
              packed.lightSpecular[2][2] == 0.35f);
        light.setIntensity(0);
        internal::packPbrLightColors(packed, 2, light);
        check("GPU zero intensity clears both direct-light colors",
              packed.lightColorIntensity[2][0] == 0 && packed.lightColorIntensity[2][1] == 0 &&
              packed.lightColorIntensity[2][2] == 0 && packed.lightColorIntensity[2][3] == 0 &&
              packed.lightSpecular[2][0] == 0 && packed.lightSpecular[2][1] == 0 &&
              packed.lightSpecular[2][2] == 0);
        check("packing leaves public diffuse/specular colors unchanged",
              light.getDiffuse() == Color(0.1f, 0.2f, 0.3f, 0.4f) &&
              light.getSpecular() == Color(0.9f, 0.8f, 0.7f, 0.6f));
    }

    {
        Light disabled, first, second;
        disabled.disable(); disabled.setAmbient(9,9,9);
        first.setAmbient(0.25f,0.5f,0.75f); first.setIntensity(0);
        second.setSpot(0,0,0,0,-1,0); second.setAmbient(0.5f,0.25f,0.125f);
        second.setAttenuation(9,8,7); second.setIntensity(10);
        const auto enabled = internal::enabledPbrLights({&disabled,&first,&second});
        tc_pbr_fs_shared_t packed{};
        for (int i=0;i<static_cast<int>(enabled.size());++i)
            internal::packPbrLightColors(packed,i,*enabled[i]);
        check("GPU ambient sum excludes disabled lights, ignores intensity/cone/attenuation",
              packed.lightAmbientSum[0]==0.75f && packed.lightAmbientSum[1]==0.75f &&
              packed.lightAmbientSum[2]==0.875f && packed.lightAmbientSum[3]==0);
    }

    {
        Light off, first, last;
        off.disable();
        off.setSpot(0, 0, 0, 0, -1, 0);
        off.setProjectionTexture(&texA);
        off.setIesProfile(&iesA);
        first.setSpot(0, 0, 0, 0, -1, 0);
        first.setProjectionTexture(&texB);
        first.setIesProfile(&iesB);
        first.enableShadow(); last.enableShadow();
        vector<Light*> registered{&off, &first, &last};
        auto enabled = internal::enabledPbrLights(registered);
        auto slots = selectPbrSpecialLightSlots(enabled);
        check("disabled light is excluded; enabled order is preserved",
              enabled.size() == 2 && enabled[0] == &first && enabled[1] == &last);
        check("disabled projector/IES does not consume slots or warn",
              slots.projectorIndex == 0 && slots.iesIndex == 0 &&
              !slots.projectorOverflow && !slots.iesOverflow);
        check("shadow owner is remapped to compact GPU index",
              internal::pbrShadowLightIndex(registered, enabled, 1) == 0 &&
              internal::pbrShadowLightIndex(registered, enabled, 2) == 1);
        check("disabled shadow owner cannot shadow GPU light zero",
              internal::pbrShadowLightIndex(registered, enabled, 0) == -1);
        first.disableShadow();
        check("disableShadow suppresses an already captured slot",
              internal::pbrShadowLightIndex(registered, enabled, 1) == -1);
        off.enable();
        enabled = internal::enabledPbrLights(registered);
        check("enable restores original order without registration changes",
              enabled.size() == registered.size() && enabled[0] == &off && enabled[1] == &first && enabled[2] == &last);
        slots = selectPbrSpecialLightSlots(enabled);
        check("re-enabled first attachment owns both slots and reports overflow",
              slots.projectorIndex == 0 && slots.iesIndex == 0 &&
              slots.projectorOverflow && slots.iesOverflow);
        for (auto* light : registered) light->disable();
        check("all disabled produces an empty GPU list",
              internal::enabledPbrLights(registered).empty());
        // These must be safe no-ops even without GPU initialization.
        clearLights();
        Light unregistered;
        beginShadowPass(unregistered); endShadowPass();
        check("unregistered light does not warn", countWarnings("light.enableShadow()") == 0);
        addLight(first);
        beginShadowPass(first); shadowDraw(Mesh{}); endShadowPass();
        check("disabled light begins no shadow pass",
              !internal::currentWindowContext().shadow.inPass);
        check("disabled light does not warn about enableShadow", countWarnings("light.enableShadow()") == 0);
        first.enable();
        beginShadowPass(first); endShadowPass();
        beginShadowPass(first); endShadowPass();
        addLight(unregistered); beginShadowPass(unregistered); endShadowPass();
        check("missing enableShadow warns once in a frame", countWarnings("light.enableShadow()") == 1);
        auto& ctx = internal::currentWindowContext();
        ++ctx.updateCount; ++ctx.resourceTickCount;
        beginShadowPass(first); endShadowPass();
        check("missing enableShadow warns again next frame", countWarnings("light.enableShadow()") == 2);
        first.disable();
        ++ctx.updateCount; ++ctx.resourceTickCount;
        beginShadowPass(first); endShadowPass();
        check("disabled light stays silent next frame", countWarnings("light.enableShadow()") == 2);
        check("disabled shadow flag begins no shadow pass",
              !internal::currentWindowContext().shadow.inPass);
        clearLights();
    }

    printf("%s\n", g_fail == 0 ? "pbrLightLimits: all passed" : "pbrLightLimits: FAILED");
    return g_fail ? 1 : 0;
}

// CPU Light color equations, independent of the GPU PBR implementation.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cmath>
#include <cstdio>
using namespace tc;

TC_CORE_TEST_MAIN() {
    int failures = 0;
    auto check = [&](const char* name, const Color& actual, const Color& expected) {
        const bool ok = std::abs(actual.r - expected.r) < 1e-6f &&
                        std::abs(actual.g - expected.g) < 1e-6f &&
                        std::abs(actual.b - expected.b) < 1e-6f;
        std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
        failures += !ok;
    };
    Light light;
    Material material;
    material.setBaseColor(0.5f, 0.5f, 0.5f).setRoughness(0.5f);
    light.setDirectional(0, 0, -1);
    light.setAmbient(0, 0, 0); light.setDiffuse(1, 0, 0); light.setSpecular(0, 1, 0);
    auto calculate = [&] { return light.calculate(Vec3(0, 0, 0), Vec3(0, 0, 1), material, Vec3(0, 0, 10)); };
    check("CPU independent diffuse and specular", calculate(), Color(0.5f, 0.04f, 0));
    light.setIntensity(2);
    check("CPU intensity scales direct lighting", calculate(), Color(1, 0.08f, 0));
    light.setPoint(0, 0, 10); light.setAttenuation(2, 0, 0);
    check("CPU point attenuation", calculate(), Color(0.5f, 0.04f, 0));
    light.setDiffuse(0, 0, 0); light.setSpecular(0, 0, 0);
    light.setAmbient(0.1f, 0.2f, 0.3f); light.setIntensity(0);
    check("CPU ambient ignores intensity and attenuation", calculate(), Color(0.01f, 0.02f, 0.03f));
    light.disable();
    check("CPU disabled light contributes zero", calculate(), Color(0, 0, 0));
    return failures ? 1 : 0;
}

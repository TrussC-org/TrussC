// #1823: public light state captured by deferred PBR draws on screen and Fbo.
Light stateLight_, skippedLight_;
Material stateMaterial_;

bool drawLightScene() {
    if (is("pbrLightAmbientAo")) {
        clearLights();
        stateLight_.enable(); stateLight_.setDiffuse(0, 0, 0);
        stateLight_.setSpecular(0, 0, 0); stateLight_.setAmbient(1, 1, 1);
        addLight(stateLight_);
        stateMaterial_.setBaseColor(1, 1, 1).setRoughness(1);
        setMaterial(stateMaterial_); setColor(1, 1, 1);
        for (int i = 0; i < 3; ++i) {
            stateMaterial_.setAo(i * 0.5f);
            pushMatrix(); translate(64 + 64 * i, 96); triangle_.draw(); popMatrix();
        }
        stateMaterial_.setAo(1);
        clearMaterial(); clearLights(); addLight(light_);
        return true;
    }
    if (is("pbrLightStates")) {
        clearLights();
        stateLight_.enable();
        stateLight_.setDirectional(0, 0, -1);
        stateLight_.setAmbient(0, 0, 0);
        stateLight_.setDiffuse(1, 0, 0);
        stateLight_.setSpecular(0, 0, 0);
        stateMaterial_.setBaseColor(1, 1, 1).setRoughness(1);
        setMaterial(stateMaterial_);
        setColor(1, 1, 1);
        auto panel = [&](float x) {
            pushMatrix(); translate(x, 96); scale(0.6f, 0.6f, 0.6f);
            triangle_.draw(); popMatrix();
        };
        addLight(stateLight_); panel(40); // red diffuse
        stateLight_.disable(); panel(80);
        removeLight(stateLight_); panel(120); // same as disabled
        stateLight_.enable(); addLight(stateLight_);
        stateLight_.setDiffuse(0, 0, 0);
        stateLight_.setAmbient(0, 0, 1); panel(160); // blue ambient
        stateLight_.setAmbient(0, 0, 0);
        stateLight_.setSpecular(0, 1, 0); panel(200); // green specular, zero diffuse
        stateLight_.setSpecular(0, 0, 0);
        stateLight_.setDiffuse(1, 0, 0);
        stateLight_.setAmbient(0, 0, 1);
        // Point away from the receiver: direct projector lighting is clipped,
        // while per-light ambient still contributes outside its frustum.
        stateLight_.setSpot(0, 0, 100, 0, 0, 1);
        stateLight_.setProjectionTexture(&normalMap_); panel(240);
        stateLight_.setProjectionTexture(nullptr);
        clearMaterial(); clearLights(); addLight(light_);
        return true;
    }
    if (!is("pbrShadowEnabledState") && !is("pbrShadowDisabledState")) return false;
    clearLights();
    skippedLight_.disable(); addLight(skippedLight_);
    addLight(light_); // shadow's registered index 1 must become GPU index 0
    light_.setDiffuse(1, 1, 1); light_.setSpecular(1, 1, 1); light_.setDirectional(0.6f, 0, -1);
    light_.enableShadow(64);
    shadowPass(false);
    if (is("pbrShadowDisabledState")) {
        light_.disableShadow(); // also suppress the slot already rendered above
        beginShadowPass(light_);
        check(name()+" disabled shadow pass skipped", !internal::currentWindowContext().shadow.inPass);
        shadowDraw(triangle_); endShadowPass();
    }
    Material surface; surface.setBaseColor(0.5f, 0.5f, 0.5f).setRoughness(1);
    setMaterial(surface);
    pushMatrix(); translate(128, 96, 0); receiver_.draw(); popMatrix();
    clearMaterial();
    light_.enableShadow(64); light_.setDiffuse(0, 0, 0); light_.setSpecular(0, 0, 0); light_.setDirectional(0, 0, -1);
    clearLights(); addLight(light_);
    return true;
}

void assertLightScene(const Pixels& px, bool offscreen, const std::string& label, float s) {
    auto rgb = [&](float x, float y) {
        const Color c = px.getColor(int(x*s), int(y*s));
        return c;
    };
    if (is("pbrLightAmbientAo")) {
        check(label+" AO zero removes all ambient", rgb(64, 96).r == 0);
        check(label+" AO scales ambient", rgb(128, 96).r > 0 && rgb(192, 96).r > rgb(128, 96).r);
    } else if (is("pbrDefaultLight")) {
        check(label+" default light illuminates sphere", rgb(128, 125).r > rgb(8, 8).r + 0.05f);
    } else if (is("pbrLightStates")) {
        const Color diffuse = rgb(40, 96), disabled = rgb(80, 96), removed = rgb(120, 96);
        const Color ambient = rgb(160, 96), specular = rgb(200, 96);
        check(label+" diffuse is red", diffuse.r > diffuse.g + 0.1f);
        check(label+" disabled equals removed", disabled == removed);
        check(label+" enabled exceeds disabled", diffuse.r > disabled.r + 0.1f);
        check(label+" ambient is blue", ambient.b > ambient.r + 0.1f);
        check(label+" specular is green with zero diffuse", specular.g > specular.r + 0.01f);
        const Color outsideProjector = rgb(240, 96);
        check(label+" projector ambient survives outside direct-light frustum",
              outsideProjector.r == removed.r && outsideProjector.g == removed.g &&
              outsideProjector.b > removed.b + 0.1f);
    } else if (is("pbrShadowEnabledState") || is("pbrShadowDisabledState")) {
        const Color lit = rgb(80, 80), shadowed = rgb(140, 104);
        if (is("pbrShadowEnabledState"))
            check(label+" remapped light casts shadow", lit.r > shadowed.r + 0.1f);
        else
            check(label+" disabled shadow leaves receiver lit", shadowed.r > 0.35f);
    }
    (void)offscreen;
}

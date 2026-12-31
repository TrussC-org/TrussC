// #1823: untouched Light defaults on the GPU PBR path, screen and Fbo.
bool drawDefaultLightScene(float w, float h) {
    if (!is("pbrDefaultLight")) return false;
    Light light;
    Material material;
    material.setBaseColor(0.6f, 0.7f, 0.8f).setRoughness(0.45f);
    clearLights(); addLight(light);
    setMaterial(material); setColor(1, 1, 1);
    enableDepthTest();
    pushMatrix(); translate(w / 2, h / 2, 0); scale(2, 2, 2);
    normalSphere_.draw();
    popMatrix(); disableDepthTest();
    clearMaterial(); clearLights(); addLight(light_);
    return true;
}

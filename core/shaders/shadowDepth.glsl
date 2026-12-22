@module tc_shadow
// =============================================================================
// shadowDepth.glsl - Shadow map depth-only shader
// =============================================================================
// Stores clip.w (= -z_eye = distance from light) into R32F.
// Linear depth gives uniform precision across the entire range, unlike
// NDC z which clusters near 1.0 for far objects.
// =============================================================================

@block shadow_vertex
layout(binding=0) uniform shadow_vs_params {
    mat4 model;
    mat4 lightViewProj;
    // xyz = light direction (normalized), w = mode (0=perspective, 1=ortho)
    vec4 depthParams;
    // x = refDot = dot(eye, lightDir) for ortho; yzw unused
    vec4 depthParams2;
};

in vec3 position;
#ifdef TC_SHADOW_CUTOUT
in vec2 texcoord0;
in vec4 color0;
out vec2 v_uv;
out float v_alpha;
#endif
out float v_linearDepth;

void main() {
#ifdef TC_SHADOW_CUTOUT
    v_uv = texcoord0;
    v_alpha = color0.a;
#endif
    vec4 worldPos = model * vec4(position, 1.0);
    vec4 clipPos = lightViewProj * worldPos;
    gl_Position = clipPos;
    // Store LINEAR depth in WORLD units, independent of the NDC z convention.
    // Perspective: clip.w = -z_eye (distance from light).
    // Ortho: clip.w == 1, so instead project the world position onto the light
    // direction and subtract the eye's projection (refDot) -> signed distance
    // from the near plane, still linear in world units.
    if (depthParams.w > 0.5) {
        v_linearDepth = dot(worldPos.xyz, depthParams.xyz) - depthParams2.x;
    } else {
        v_linearDepth = clipPos.w;
    }
}
@end

@block shadow_fragment
#ifdef TC_SHADOW_CUTOUT
layout(binding=1) uniform shadow_fs_params {
    vec4 alphaParams; // y=cutoff, z=base color alpha; x/w unused
};
layout(binding=0) uniform texture2D shadowBaseColorTex;
layout(binding=0) uniform sampler shadowBaseColorSmp;
in vec2 v_uv;
in float v_alpha;
#endif
in float v_linearDepth;
out vec4 frag_color;

void main() {
#ifdef TC_SHADOW_CUTOUT
    {
        float alpha = alphaParams.z * v_alpha * texture(sampler2D(shadowBaseColorTex, shadowBaseColorSmp), v_uv).a;
        if (alpha < alphaParams.y) discard;
    }
#endif
    frag_color = vec4(v_linearDepth, 0.0, 0.0, 1.0);
}
@end

@vs vs_shadow
@include_block shadow_vertex
@end
@vs vs_shadow_cutout
#define TC_SHADOW_CUTOUT
@include_block shadow_vertex
@end
@fs fs_shadow
@include_block shadow_fragment
@end
@fs fs_shadow_cutout
#define TC_SHADOW_CUTOUT
@include_block shadow_fragment
@end
@program shadow_depth vs_shadow fs_shadow
@program shadow_depth_cutout vs_shadow_cutout fs_shadow_cutout

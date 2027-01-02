@module tc_shadowcopy
// Preserve occupied array layers when a later shadow request grows storage.
@vs vs
out vec2 uv;
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
@end
@fs fs
@image_sample_type sourceMap unfilterable_float
@sampler_type sourceSampler nonfiltering
layout(binding=0) uniform texture2DArray sourceMap;
layout(binding=0) uniform sampler sourceSampler;
layout(binding=0) uniform copy_params { vec4 layerFlip; };
in vec2 uv;
out vec4 frag_color;
void main() {
    vec2 sourceUV = vec2(uv.x, mix(uv.y, 1.0 - uv.y, layerFlip.y));
    frag_color = vec4(textureLod(sampler2DArray(sourceMap, sourceSampler), vec3(sourceUV, layerFlip.x), 0.0).r, 0.0, 0.0, 1.0);
}
@end
@program copy vs fs

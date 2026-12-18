@vs alpha_vs
layout(location=0) in vec3 position;
layout(location=1) in vec2 texcoord0;
layout(location=2) in vec4 color0;
out vec4 tint;
void main() {
    gl_Position = vec4(position, 1.0);
    tint = color0 + vec4(texcoord0, 0.0, 0.0) * 0.001;
}
@end
@fs alpha_fs
in vec4 tint;
out vec4 frag_color;
void main() { frag_color = tint; }
@end
@program alpha alpha_vs alpha_fs

// Attribute-less covering triangle, also used by the documented overlay recipe.
@vs overlay_vs
out vec2 uv;
void main() {
    vec2 position = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(position * 2.0 - 1.0, 0.0, 1.0);
    uv = position;
}
@end
@fs overlay_fs
in vec2 uv;
out vec4 frag_color;
void main() {
    float glow = 1.0 - smoothstep(0.4, 0.9, length(uv * 2.0 - 1.0));
    frag_color = vec4(0.8, 0.4, 0.2, 0.25 * glow);
}
@end
@program overlay overlay_vs overlay_fs

@vs fullscreen_vs
layout(location=0) in vec2 position;
layout(location=1) in vec2 texcoord0;
out vec2 uv;
void main() { gl_Position = vec4(position, 0.0, 1.0); uv = texcoord0; }
@end
@fs fullscreen_fs
in vec2 uv;
out vec4 frag_color;
void main() { frag_color = vec4(0.2, 0.1, 0.05, 0.25) + vec4(uv, 0.0, 0.0) * 0.00001; }
@end
@program fullscreen fullscreen_vs fullscreen_fs

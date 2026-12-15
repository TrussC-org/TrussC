@module regression
@vs mesh_vs
in vec3 position;
in vec2 texcoord0;
in vec4 color0;
out vec4 tint;
void main() {
    gl_Position = vec4(position, 1.0);
    tint = color0 + vec4(texcoord0, 0.0, 0.0) * 0.001;
}
@end
@fs mesh_fs
in vec4 tint;
out vec4 frag_color;
void main() { frag_color = tint; }
@end
@program mesh mesh_vs mesh_fs

@vs full_vs
in vec2 position;
in vec2 texcoord0;
out vec2 uv;
void main() { gl_Position = vec4(position, 0.0, 1.0); uv = texcoord0; }
@end
@fs full_fs
in vec2 uv;
out vec4 frag_color;
void main() {
    // Asymmetric quadrants catch flips and stale readbacks.
    frag_color = vec4(uv.x < 0.5 ? 1.0 : 0.0, uv.y < 0.5 ? 1.0 : 0.0, 0.0, 1.0);
}
@end
@program full full_vs full_fs

// A user fullscreen shader which leaves the alpha-quad probe untouched.
@fs discard_fs
in vec2 uv;
out vec4 frag_color;
void main() {
    if (uv.x < 0.75) discard;
    frag_color = vec4(0.0, 1.0, 0.0, 1.0);
}
@end
@program discard full_vs discard_fs

// #1825 reproduction: UV quadrants expose both shader routing and UV delivery.
@vs draw_uv_vs
layout(binding=1) uniform draw_size { vec4 target_size; };
in vec3 position;
in vec2 texcoord0;
in vec4 color0;
out vec2 uv;
out vec4 tint;
void main() {
    gl_Position = vec4(position.xy / target_size.xy * vec2(2.0, -2.0) + vec2(-1.0, 1.0), 0.0, 1.0);
    uv = texcoord0;
    tint = color0;
}
@end
@fs draw_uv_fs
in vec2 uv;
in vec4 tint;
out vec4 frag_color;
void main() {
    frag_color = vec4(uv.x < 0.5 ? 1.0 : 0.0, uv.y < 0.5 ? 1.0 : 0.0, 0.0, 1.0) * tint;
}
@end
@program draw_uv draw_uv_vs draw_uv_fs

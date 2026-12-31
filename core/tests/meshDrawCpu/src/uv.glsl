@vs mesh_cpu_vs
layout(location=0) in vec3 position;
layout(location=1) in vec2 texcoord0;
layout(location=2) in vec4 color0;
out vec4 tint;
void main() {
    gl_Position = vec4(position.xy / 32.0 - 1.0, position.z, 1.0);
    tint = vec4(color0.rgb * 0.5 + vec3(texcoord0, 0.0) * 0.5, color0.a);
}
@end
@fs mesh_cpu_fs
in vec4 tint;
out vec4 frag_color;
void main() { frag_color = tint; }
@end
@program mesh_cpu mesh_cpu_vs mesh_cpu_fs

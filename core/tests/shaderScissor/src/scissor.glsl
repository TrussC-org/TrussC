@vs mesh_vs
layout(location=0) in vec3 position;
layout(location=1) in vec2 texcoord0;
layout(location=2) in vec4 color0;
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
@program scissor_mesh mesh_vs mesh_fs

@vs generated_vs
void main() {
    vec2 position = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(position * 2.0 - 1.0, 0.0, 1.0);
}
@end
@fs generated_fs
out vec4 frag_color;
void main() { frag_color = vec4(1.0, 0.0, 0.0, 1.0); }
@end
@program scissor_generated generated_vs generated_fs

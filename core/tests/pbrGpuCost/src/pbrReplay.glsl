@module tc_pbr_replay
@vs vs
in vec3 position;
in vec2 texcoord0;
in vec4 color0;
out vec4 color;
void main() {
    gl_Position = vec4(position, 1.0);
    color = color0 + vec4(texcoord0, 0.0, 0.0) * 0.01;
}
@end
@fs fs
in vec4 color;
out vec4 frag_color;
void main() { frag_color = color; }
@end
@program interleaved vs fs

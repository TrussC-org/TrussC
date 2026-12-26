@vs exit_vs
layout(location=0) in vec3 position;
void main() { gl_Position = vec4(position, 1.0); }
@end
@fs exit_fs
out vec4 frag_color;
void main() { frag_color = vec4(1.0); }
@end
@program exit_gpu exit_vs exit_fs

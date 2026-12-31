@module indexgrid

// An 8x6-quad grid over 9x7 points; gl_InstanceIndex selects the left or right
// half of the target. Points are interpolated colors, so a wrong vertex shows.
@vs indexed_vs
layout(location=0) out vec4 tint;
void emit_point(int point) {
    int column = point % 9;
    int row = point / 9;
    float x = (float(gl_InstanceIndex) + float(column) / 8.0) * 0.5;
    float y = float(row) / 6.0;
    gl_Position = vec4(x * 2.0 - 1.0, 1.0 - y * 2.0, 0.0, 1.0);
    tint = vec4(float(column) / 8.0, float(row) / 6.0, 0.25 + 0.5 * float(gl_InstanceIndex), 1.0);
}
void main() {
    // gl_VertexIndex is the fetched index; the UInt32 buffer adds 65536.
    emit_point(gl_VertexIndex % 65536);
}
@end

@vs expanded_vs
layout(location=0) out vec4 tint;
void emit_point(int point) {
    int column = point % 9;
    int row = point / 9;
    float x = (float(gl_InstanceIndex) + float(column) / 8.0) * 0.5;
    float y = float(row) / 6.0;
    gl_Position = vec4(x * 2.0 - 1.0, 1.0 - y * 2.0, 0.0, 1.0);
    tint = vec4(float(column) / 8.0, float(row) / 6.0, 0.25 + 0.5 * float(gl_InstanceIndex), 1.0);
}
void main() {
    // The same triangles without indices: six corners per quad, row-major.
    int corner = gl_VertexIndex % 6;
    int quad = gl_VertexIndex / 6;
    int dx = (corner == 1 || corner == 2 || corner == 4) ? 1 : 0;
    int dy = (corner == 2 || corner == 4 || corner == 5) ? 1 : 0;
    emit_point((quad / 8 + dy) * 9 + quad % 8 + dx);
}
@end

@fs grid_fs
layout(location=0) in vec4 tint;
layout(location=0) out vec4 frag_color;
void main() { frag_color = tint; }
@end

@program indexed indexed_vs grid_fs
@program expanded expanded_vs grid_fs

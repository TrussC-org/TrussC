# Bitmap line alignment (#1832, #1938)

`allCoreTests bitmapLineAlign` checks CPU metrics, UTF-8, controls, tabs and
Font agreement. The emitted-vertex regression runs automatically as part of
`shaderScopeDummy`, which CI builds through `build_all --core-tests-only`.
It can also be run alone after building that test:

```sh
core/tests/shaderScopeDummy/build-linux/shaderScopeDummy --bitmap-line-vertices
```

The Linux dummy GPU fixture calls the real bitmap drawing implementations and
inspects Sokol's recorded glyph cells. It needs no X server and makes no
assumptions about the selected pipeline. CPU helper checks alone cannot detect
a missing per-line offset in a drawing loop.

Ten API cases cover fixed and transformed 2D, scale 2, both explicit-alignment
2D branches, Vec3 billboard overloads (fixed/world scale, scale 2 and explicit
alignment), and highlighted text. Each checks glyph origins and opposite
corners for every horizontal and vertical alignment, unequal line lengths in
both orders, and leading, interior and trailing empty lines. Explicit alignment
uses conflicting ambient alignment. Highlight cases also check the single
background rectangle spanning the block.

For GPU pixels, run the existing `bitmapStringBounds --gpu-check` and
`renderRegression --self-check` display tests under a private Xvfb on Linux.

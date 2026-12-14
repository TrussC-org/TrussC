# Bitmap line alignment (#1832)

The combined `allCoreTests bitmapLineAlign` fixture checks CPU metrics, UTF-8,
controls, tabs and Font agreement. Also run the Linux emitted-vertex test below:
the CPU helper checks alone cannot detect missing integration in a drawing loop.

```sh
cmake -S core/tests/bitmapLineAlign -B .build/bitmap-line-vertices -DCMAKE_BUILD_TYPE=Release
cmake --build .build/bitmap-line-vertices
ctest --test-dir .build/bitmap-line-vertices --output-on-failure
```

Use the repository's build wrapper where required. This standalone target uses
Sokol's dummy GPU backend, following `shaderScopeDummy`; it requires no X server.
It calls the real bitmap drawing implementations from the core archive and
inspects the vertices recorded by Sokol, without mocking glyph emission.

Ten API cases cover all seven modified drawing loops: fixed and transformed 2D,
scale 2, both explicit-alignment 2D branches, the Vec3 billboard overloads
(fixed/world scale, scale 2 and explicit alignment), and highlighted text. Each
case checks all glyph cell origins and opposite corners, every horizontal and
vertical alignment, short/long lines in both orders, and leading, interior and
trailing empty lines. Explicit alignment is tested against conflicting ambient
alignment. Highlight cases also assert one background quad spanning the block.

`evidence/comparison.csv` preserves before/after emitted cell coordinates, including
Center and Right short lines for every case. The before binary used exactly the
same test with `origin/main`'s drawing implementations and highlight wrapper,
retaining the new helper. It must fail. Full run logs and the temporary baseline
build script are listed in REPORT.md. These are vertex comparisons, not GPU
pixel captures. The existing `bitmapStringBounds --gpu-check` and
`renderRegression --self-check` remain separate display tests.

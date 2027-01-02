# Render regression (#821, PR 0)

`allCoreTests renderRegression` skips without opening a window. The display-test
lane runs `allCoreTests renderRegression --self-check` under Xvfb/Mesa. A standalone
project generated with trusscli accepts the same arguments.

- `--self-check`: assertions against known pixel values in the registered scenes.
- `--record <dir>`: assertions, PNGs and `samples.json` into an empty directory.
- `--compare <dir> [--accepted <file>]`: assertions, PNGs, `samples.json` and red difference overlays
  into `<dir>.compare`. A missing image for an existing scene, different size,
  removed scene, or pixel exceeding its tolerance fails. All four channels are compared.

Against an older base, scenes absent from both the base recording's `samples.json`
and its baseline PNGs (across all targets and variants, ignoring `.diff.png`)
are reported as `NEW`: their self-check assertions still run and head images are
saved, without a pixel comparison. Missing, empty or invalid base `samples.json`
fails, as does a baseline PNG whose scene is absent from the manifest;
missing, unreadable, or size-mismatched images for existing scenes still fail.

Screen-capture self-checks assert RGB only because swapchain alpha varies across backends; alpha is asserted only for Fbo captures, while same-machine record/compare keeps full RGBA.

Use the same machine, backend and DPI for a before/after pair. Linux invocation:

```sh
export LIBGL_ALWAYS_SOFTWARE=1
export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json
xvfb-run -a python3 .github/scripts/render_regression.py <base-ref> <head-ref>
```

The driver creates two temporary detached worktrees, records on their merge-base,
compares on head, and self-checks head. Build `tools/trusscli/bin/trusscli` first. Set
`TC_BUILD_WRAPPER` when local builds require a build guard. Outputs remain in
`render-regression-output`; the worktrees are removed even if a comparison fails.
The initial batch, whose base lacks the harness, self-checks head only.
Set `CMAKE_C_COMPILER_LAUNCHER=ccache` and
`CMAKE_CXX_COMPILER_LAUNCHER=ccache` to cache both builds; the driver normalizes
source paths per worktree so base and head share entries.

Scenes wait until the framebuffer matches the requested size (at most 60
frames on every platform), then render and capture, with fixed geometry and a
fixed seed. There is one 256x192 logical window with the default VSync interval (`0` is treated as `1`). The resize scene
captures 256x192 and 320x224 with pixelPerfect both off and on, so a run produces
128 images. Captures and JSON sizes are framebuffer pixels. Screen assertions
use DPI-scaled logical coordinates with pixelPerfect off and framebuffer coordinates with it on; FBO assertions use framebuffer pixels.
The text scene uses the embedded default bitmap glyphs and an R8 coverage page.

The `blendModes` scene also draws a bitmap R over each background strip, using
the same color as the rectangle above it. Exact stem probes cover Alpha, Add,
Multiply, Screen, Subtract and Disabled on the window and Fbo (#1824). With the
same fixture on the old renderer, 216 pixels change per capture when bitmap
text starts following the current blend mode. Adding the probes to the original
blank strips changes 238 pixels per capture; `accepted.json` records that bound.
All other captures and the Alpha bitmap pictures remain byte-identical on the
same Linux/Mesa host.

| Maximum RGBA8 channel difference | Scenes |
| --- | --- |
| 0 | blendModes, text, premultImage, fboTintAlpha, fboCopyStraightAlpha, fboClearLoad, scissorFbo, fullscreenShader, resizePixelPerfect, userShaderOtherFormat, readbackRoundTrip, midFrameFlush, midPassClear, sglFboInterrupt, textureImmediate, depthStencil, imguiWindowFbo, indexedVertices, roundedRectDepth, roundedRect2D |
| 2 | msaaResolve, transformPbr, easyCamFbo, pbrShadowFbo, pointMeshTransform, msaaInterrupted |

Tolerances live in the source table. A change to a tolerance needs an explanation
in its PR. Intentionally changed scenes need before/after images and sampled
values in the PR; every other changed pixel is a regression.

When a PR intentionally changes pixels of an existing capture, add its printed
capture key to `accepted.json`, e.g. `{"msaaResolve.fbo": {"maxPixels": 38,
"reason": "Intentional sample pattern change"}}`. Only entries added or changed
by the PR take effect. The PR body must show before/after images and sampled
pixel values for each accepted capture. The log prints an `ACCEPTED` line with
the reason for each one; scene tolerances remain unchanged.

The PR 0 baselines intentionally include the existing FBO blend/premult, camera,
model and GPU-point behavior that PRs 2/4 will correct. Self-checks sample stable
known interiors alongside those features. The shadow scene keeps an Fbo active across the public shadow API. Target-stack
interruption preserves its original color and depth attachments. Additional
nesting and MSAA-interruption pixels live in `renderPassStack --gpu-check`,
separate from this unchanged baseline manifest.
Web is excluded. Windows/D3D11, macOS/Metal (including Retina) and Pi/GL comparisons
must run on those machines; Linux software rendering cannot verify them.

The #713 follow-up scenes cover four repeated sgl/Fbo interruptions per frame,
immediate texture uploads on a lazy window and in an active Fbo (including
mipmapped textures), interrupted 4x MSAA Fbo resolve, and depth/stencil on both
swapchain and Fbo attachments. `depthStencil` checks near/far occlusion and a
stencil masks written before a child Fbo pass and before a public texture upload,
tested after each interruption. Each child Fbo interruption explicitly opens the
parent pass and asserts its suspension/resumption using the target stack, on
both the swapchain and Fbo. Set `TC_RENDER_REGRESSION_MSAA=1` before
launch to request a 4x MSAA window for all scenes; the default request is single
sample. `sampleCount` in `samples.json` records the actual count, including a
platform fallback. Keep separate recording directories for each request.
`textureImmediate` intentionally differs from the old once-per-frame upload
behavior; record its old pixels as evidence even when its self-check fails.

`imguiWindowFbo` (#713 Q3) draws two independent ImGui contexts in the same GPU
frame, one on the window and one inside an Fbo. Exact pixels check preceding
blue geometry, distinct red/green UI, subsequent yellow geometry and black
exteriors. The same scene uses the public addon API on the old and new backend.

Stroke fixtures (#1381) use a white background and thick dark strokes: round start /
square end, alternating miter / round / bevel corners, a closed loop with mixed
joins, and a cap change that affects only the end; `strokeConstantStyles` covers
all nine constant cap/join combinations.

Light-state fixtures (#1823) compare enabled, disabled and removed lights in one
frame, isolate blue ambient and green specular reflection with zero diffuse,
check additive ambient outside a projector's direct-light frustum,
and render enabled/disabled shadows after a disabled registered light. Both
screen and Fbo captures exercise deferred state capture and shadow-index remapping.

`fboTintAlpha` (#1819) compares opaque red Fbo and Image draws with tint alpha
0, 0.5 and 1, plus a colored translucent tint. `fboCopyStraightAlpha` (#1820)
compares a translucent red / opaque green / transparent Fbo with its copied
Image at full and half tint alpha. CPU probes also check straight Image pixels
and unchanged premultiplied `readPixels()` bytes. The copied Image starts with
a premultiplied texture flag to test destination reuse. Setup also checks a raw
straight-alpha source: its bytes stay unchanged and its copied Image draws the
same pixels over gray. Both scenes capture screen and Fbo destinations.

The `shaderAlpha` test repeats the Fbo/Image checks using surfaceless EGL on
Linux. Set `TC_FBO_ALPHA_OUTPUT` to an output directory to save the seven
original headless PNG captures plus a straight-source capture for a same-machine
base/head pixel comparison.

`defaultDepth` (#1834) draws a near red box before an overlapping far blue box
on both the window and an Fbo, using the default perspective screen setup.
Variant 0 checks that red stays above blue without a depth setter. Variants
1–3 check explicit disable, enable, and Alpha blend selection respectively;
the overlap must be blue, red, and blue. Each variant also probes visible blue
outside the red box, with zero channel tolerance. The window and Fbo assertions
use the same expected colors, with DPI-scaled coordinates on the window.

The `pushShaderDraws` scene is the small #1825 reproduction sketch. It probes
Texture, Image, Fbo, subsection and flipped draws under `pushShader()`, Mesh UVs
with and without a texture (indexed triangles and non-indexed fans), missing
UVs, and drawing after `popShader()`. UV quadrants have exact pixel assertions
on both the main window and an offscreen target. Before the fix, texture draws
bypass the shader and Mesh UV probes stay yellow instead of green.

The source Fbo in `pushShaderDraws` supplies flipped V coordinates when
`internal::fboStorageCanonical()` is false. The assertions check that orientation
on both destinations. To exercise that native GL fallback on Mesa under an
already-running private Xvfb (use a high display number), run the display fixture
with these additional environment settings:

```sh
MESA_GL_VERSION_OVERRIDE=4.3 \
MESA_EXTENSION_OVERRIDE='-GL_MESA_framebuffer_flip_y -GL_ARB_clip_control' \
core/tests/allCoreTests/bin/allCoreTests renderRegression --self-check
```

The #1825 before/after pair uses the same reproduction fixture with only the
Mesh and Texture draw headers taken from `origin/main`. Only
`pushShaderDraws.screen` and `pushShaderDraws.fbo` change (9216 pixels each on
Linux Mesa); `accepted.json` records these intended shader-routing changes.
Review corrections alone leave all 82 captured images unchanged.

CameraNode scenes (#1881) cover a pass on the current destination with an
inherited viewport, one borrowed-Fbo camera, two cameras sharing one Fbo, a
moving/scaled parent, expired-Fbo skip/warning, direct GL matrices, and viewport
color/depth clearing. The depth scene preserves earlier near geometry when
clearing is disabled and admits farther geometry after a region clear. Existing
EasyCam scenes remain in the baseline comparison. All CameraNode probes have
zero channel tolerance. The tiles scene checks every pixel of a 127×65 4x MSAA
Fbo partitioned into thirds horizontally and halves vertically, including shared
boundaries and the right/bottom edges.

`indexedVertices` (#1884) draws a vertex-attribute-free grid with
`Shader::drawVertices(IndexBuffer, 2)`: a 4x3-quad grid per instance, split into a
checkerboard of a UInt16 buffer and a UInt32 buffer whose indices carry +65536.
Exact pixels check each instance's color, the UInt32 cells' blue marker and the
black gaps. It is the last scene, so it is reported as `NEW` against bases
recorded before it and leaves the existing captures unchanged.

`fontLineHeightEm` (#1925) draws the synthetic triangle font with a multiplier
set before loading, after loading, and before reloading at twice the size.
Exact white and black probes check both baselines and the absence of default
spacing on the screen and Fbo. It adds two captures; existing scenes are unchanged.

`tweenRotationZ` (#1830) draws three tilted cards after a deterministic half-step
of `rotateTo(float)`, `rotateZTo`, and `rotateBy`. Exact red interior and black
exterior probes on the window and Fbo verify that X/Y tilt survives the Z tween.
The scene fails before the fix because the cards become flat. It is appended to
the scene list; existing scenes and their baseline allowances stay unchanged.

Projector fixtures (#1916) illuminate a wall facing the Spot light with solid
white square and 16:9 textures. `projectorSquareAspect` measures an 80×80
footprint; `projectorWideAspect` measures 142×80, preserving the previous 16:9
projection. Both screen and Fbo paths measure the lit extent independently of
the saved baseline. Setup also checks setter precedence, null and unallocated
textures, portrait dimensions, and refreshing the captured ratio after Fbo
reallocation. Existing scenes and tolerances are unchanged.

`roundedRectDepth` (#1921) uses a depth-tested orthographic camera with rounded
rectangles at z = -50 partially hidden by boxes at z = -25. Squircle and
radius-zero rectangles provide adjacent controls. Four rows cover fill and
outline with positive and negative dimensions, on both screen and Fbo.
`roundedRect2D` keeps z = 0 and covers ordinary, zero, negative, and clamped
radii with adaptive and fixed tessellation. Both scenes use zero channel
tolerance. The fixtures disconnect the earlier UI scene's render marker before
starting. No existing scene is intentionally changed; the 2D captures must stay
byte-identical before and after the z fix. Only the new depth captures change.

`viewportBlend` (#1835) checks two overlapping gray rectangles before, inside,
and after viewport changes on the window and an Fbo. Every overlap must be
204 rather than 102 in RGB. Four variants combine orthographic/perspective
screen defaults with explicit depth disabled/enabled. The rows exercise set,
normalized set, reset, push/pop (with and without rectangles), normalized push,
all scoped forms, ViewportNode and a normalized CameraNode. CameraNode keeps
its explicit depth-enable behavior. Selection assertions also cover all six
built-in blend modes. `viewportNodeBaseline` captures ordinary Alpha-blended
ViewportNode and LayerNode children for byte-identical before/after comparison.
Set `TC_VIEWPORT_TIMING=1` to print CPU recording time for 2000 viewport switches
with draws per sample; these measurements are diagnostic, never pass criteria.

`pointBlendModes` (#1913) checks Round, Square, and Pixel points over gray in
Alpha, Add, Multiply, Screen, Subtract, Disabled, and Custom blends with straight and premultiplied output. Point alpha and draw-color alpha are both 0.5 in blended columns. The
last column retains partial-alpha Alpha rendering for byte comparisons. Pipeline
checks also cover depth writes and alpha-to-coverage. Run with both the default
window and `TC_RENDER_REGRESSION_MSAA=1`; every run captures the window and Fbo.
Existing scenes retain their pixels. The new scene fails on the old point
pipeline because blend state is ignored.

`--point-benchmark` measures an unchanged 1,000,000-point Square mesh in Alpha
and Add, with five warmup frames and 30 samples per mode. It prints median CPU
submission time and draw-through-readback time (including GPU completion) for a
256x192 Fbo. This is a measurement, without timing assertions. Compare the same
host, build type, and renderer; software rendering does not replace a device
benchmark.

`pushShaderPrimitives` (#1918) draws a filled rectangle, rectangle and triangle
outlines, a line, a Bezier curve and a point in one fixed-green shader scope,
then a blue rectangle after pop. Window and Fbo probes verify shader routing,
one-pixel line width despite stroke weight 9, and scope restoration. It is a
new scene; all previous scenes must remain byte-identical on the same backend.
Set `TC_RENDER_REGRESSION_LINE_BENCH=1` to print CPU submission time for 10,000
plain `drawLine()` calls per frame of this scene (no timing assertion).

LightNode fixtures (#2172) show automatic lighting beside its manual-Light
counterpart. `lightNodePose` covers a directional light and a point light on a
moved parent, with the mesh before both lights. `lightNodeNested` checks inherited
lighting across independent scene origins, and `lightNodeSplit` checks two
cameras. Every displayed pixel of the paired views must match on
both the window and an Fbo. Existing scenes keep their original captures.

Scene3D shadow fixtures (#2177) pair automatic and manual directional, spot and
Cutout maps, subtree opt-out, split cameras, nested and sibling worlds, manual
passes before/after, five-light overflow, storage growth, disable/removal, and a
next-frame caster change, and explicit filled Mesh draws under noFill(). Every displayed pair is exact; an unshadowed control
also verifies that the enabled cases contain visible shadows. Cutout combines a
Mesh texture override, base alpha, UVs and vertex alpha. All previous captures
must remain byte-identical on the same host. `scene3DShadows --gpu-check` adds
callback, picking-stamp, replay-filter, admission, scope-unwind and steady-storage
counters; `perWindowShadows --gpu-check` checks one scene used by two windows.

MCP screenshot readback

The default allCoreTests entry exercises the production MCP queue with a
controlled native adapter. It checks coalescing, requested dimensions, full-size
requests, buffer reuse and ownership, timeout admission, hidden/closed windows,
and App unload. No elapsed-time assertion or display is needed.

Status-image checks publish through `mcp::statusImage()` and call
`tc_get_status_image` without a window argument with one and two windows.
They verify main-thread getter execution, the unchanged tool schema, and
byte-identical JPEG replies. Run `allCoreTests mcpScreenshot --status-image`
for the same one-to-two-window transition with native windows.

Crop checks cover the optional numeric-array schema at ReadOnly, point-to-pixel
conversion, outward rounding, clipping and empty intersections, invalid/huge
inputs, distinct and identical regions in one transfer, CPU fallback pixels,
PNG/JPEG output, crop-only JPEG quality overrides and clamping (ignored for PNG),
separate whole/crop buffer pool reuse and cleanup, and switching back to the unchanged two-block plain reply.

Run `allCoreTests mcpScreenshot --screen` with a display for real GPU scaling,
PNG replies, shared capture buffers, oversized width clamping, and window-close
cancellation. The close case submits the real readback but holds delivery in a
test adapter, so it does not depend on GPU completion speed. Add `--msaa4` for
a multisampled source.

The screen test changes the background color every frame. Crops must exactly
match the same region of the full-resolution reference, including a distinct
region clipped on two edges, and agree with the whole thumbnail's frame color.

`--benchmark-sync` and `--benchmark-async` print 100 samples for a 1920x1080
window. The synchronous baseline calls the unchanged captureWindow path used
by tc_get_screenshot before this change. The asynchronous variant requests 512
pixels and sums issue plus later poll/copy time on main. Neither includes HTTP
encoding, and neither imposes a timing threshold. These are rough software-GPU
comparisons; the Decision's speed judgment still requires a real GPU.

`allCoreTests mcpScreenshot --rate-continuous` keeps three production MCP
screenshot requests in flight, replenishing each batch as soon as its replies
arrive, with `setFps(30)` for four seconds. A native adapter
holds completion for twelve polls to exercise an in-flight transfer even on
software GPUs. It prints drawn frames and checks the scheduled frame budget
with only startup rounding, and checks every reply. Reply latency p50/max is
printed after all measured requests finish.
`--rate-continuous --msaa4` covers multisampled capture. Both modes run in the
display lane, then check a final real capture completes in EVENT_DRIVEN mode
with only its pending frame. `--rate` and `--rate --msaa4` pace the same batches
at 400 ms intervals for reproducible before/after measurements.
The unit mode also exercises completion on skipped, hidden, occluded and
zero-width native-gated ticks, with no subsequent draw, plus close and reload cancellation.
Pending captures wait for fixed-rate draws (including independent updates and
1 Hz drawing); EVENT_DRIVEN pending captures still request one frame.

`--screen-quality [evidence-directory]` tests a 1600x900 window with 1 px
vertical/horizontal grid lines every 7 px, small default bitmap text, and a
smooth gradient, at widths 1280, 960, 640 and 320. It saves full captures,
requested captures and one-pass CPU `downscaleImage` references, and reports
mean/max absolute RGBA byte error. `--baseline` records the pre-fix path
without asserting its quality. Add `--msaa4` to check the same cases with MSAA.
Mip-zero results must match the one-pass reference exactly. Smaller results
must match the specified mip-plus-CPU box stages within two byte values;
the integer box boundaries differ from a single CPU pass, whose error is
reported separately and bounded for these scenes.

`--capture-cost` runs 30 sequential production MCP PNG requests per width
(1280, 960, 320), reporting median native capture start and complete reply
latency (including PNG encoding and decoding). No timing threshold affects
the verdict. Run base and head on the same display/renderer for comparison.

`--unit` also compares the CPU box downscale with the original implementation
using seed 2017: 600 random dimensions (widths 1–4000, ratios 1–20, channels
1–4), single-row sources, constant pixels, identity/upscale boundaries, and
boxes at and beyond the reciprocal bound. Quotient-boundary checks cover all
reciprocal divisors through 4096.

`--benchmark-box` prints old/new CPU box-filter medians for 30 samples at
1924x1125 → 1723, 1280 and 963 pixels wide, and 1600x900 → 960. Build with
`-O2` for comparison; timings are informational and never decide test success.

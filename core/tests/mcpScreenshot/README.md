MCP screenshot readback

The default allCoreTests entry exercises the production MCP queue with a
controlled native adapter. It checks coalescing, requested dimensions, full-size
requests, buffer reuse and ownership, timeout admission, hidden/closed windows,
and App unload. No elapsed-time assertion or display is needed.

Run `allCoreTests mcpScreenshot --screen` with a display for real GPU scaling,
PNG replies, shared capture buffers, oversized width clamping, and window-close
cancellation. The close case submits the real readback but holds delivery in a
test adapter, so it does not depend on GPU completion speed. Add `--msaa4` for
a multisampled source.

`--benchmark-sync` and `--benchmark-async` print 100 samples for a 1920x1080
window. The synchronous baseline calls the unchanged captureWindow path used
by tc_get_screenshot before this change. The asynchronous variant requests 512
pixels and sums issue plus later poll/copy time on main. Neither includes HTTP
encoding, and neither imposes a timing threshold. These are rough software-GPU
comparisons; the Decision's speed judgment still requires a real GPU.

# TrussC Modifications to Sokol Headers

This ledger records the fork features, their reasons, current code and planned
maintenance. The owner decisions relayed on 2026-11-11 supersede the audit's
rollback proposals: R1, R2, R4, synchronized application-frame drawing, iOS BC,
iOS orientation/immersive, Android density and 32 touches stay. This ledger-only
slice changes no behavior. A planned move, revert or deletion below describes
future work; that code is still present and must survive an upstream update
until its implementation slice lands.

## Provenance and classification

**Upstream base:** https://github.com/floooh/sokol commit `ca779ed` (2026-12-12).

This machine-readable base record applies to the patched copies `sokol_gfx.h`,
`sokol_glue.h` and `util/sokol_gl_tc.h` (upstream `util/sokol_gl.h`).
The latter two, `sokol_log.h` and `sokol_imgui.h` are unchanged upstream
between e7a48ed6 and 93aa187b, between 93aa187b and 55481695, and
between 55481695 and ca779ed;
their local patches remain unchanged. Only `sokol_gfx.h` changed in this update.
`sokol_app_tc.h` has original `sokol_app.h` lineage, graduated into the standalone
TrussC fork in P0–P6 (`6d73d9a2`, `6686f275`, `30da93d1`, `7a1347e2`,
`2bfaf1a5`, `f3ac1c8f`, `0295b8e3`); `e7a48ed6` is its **compatibility sync**
revision, not a whole-implementation rebase. Preserve the zlib license and
`tettou771` attribution. Absorbed upstream documentation is historical where
it disagrees with the current code/feature contracts below; the fork does not
implement every newer upstream enum, diagnostic, swapchain option or backend.

Shader compiler: `2428a421bb4c2d765c43cb77167b6e1d6e0d498f` (2026-11-10T18:18:51Z), the
owner-selected update including sokol-tools #225 (14 sampler slots). The host hashes are recorded in
`core/cmake/trussc_shaders.cmake`; update the commit and all five hashes together
and check the generated shaders against these vendored headers. This compiler
preserves the `metal_sim` and `wgsl` outputs required by TrussC.

Search for `tettou771`, `Modified by` or `[TrussC` to locate existing blocks.
Feature locations below use symbols or comment markers, never drifting line
numbers. Some entire native sections were rewritten; marker counts alone do
not establish complete preservation. Event step 3a completed fork API renames
to `sapp_tc_*`, private names to
`_sapp_tc_*`, and surviving app struct markers. Upstream names and local guard
types are exempt. The fork's `sapp_*`/`sapp_tc_*` surface is not public TrussC API
(owner decision, 2026-11-16), including declarations exposed by TrussC headers.
The four held names were renamed without aliases: `sapp_window` to
`sapp_tc_window`, `sapp_window_desc` to `sapp_tc_window_desc`,
`sapp_destroy_window` to `sapp_tc_destroy_window`, and
`sapp_window_request_close` to `sapp_tc_window_request_close`. These old spellings
are history only. R5 width/height/sample-count wrappers retain their names until
retirement.
Every member added to an upstream app struct has its own `[TrussC]`; wholly
TrussC-owned app structs have a block marker. Existing attribution is retained.
`Bound` annotations (`64b7ada0`) belong to the affected input, allocator, cache
and device-buffer features below; retain representation/security/device limits
with their code, without adding an allocator or recovery framework.

- **KEEP essential:** multiwindow (案2), RGB10A2, ordinary target/Metal multi-flush
  lifetime, device loss and required input/common-path safety; upstream-equivalent
  fixes remain with their owning feature.
- **KEEP decided by owner:** deliberate product behavior, including R1/R2/R4.
- **MOVE to TrussC (planned):** preserve behavior at the framework boundary.
- **REVERT (planned):** use the specified native/upstream behavior in a later slice.
- **DELETE unused (planned):** remove the listed surface and all reachable stubs,
  without aliases. Conditional probes are labeled explicitly; they are not
  permission to remove safety before verification.

The planned slice names below follow the owner decision's execution order:
ledger → independent singleton deduplication → event 1 (native context) → event 2
(Runtime injection/MCP) → event 3a (names/markers) → event 4–5 (#1404 A/B),
then R3 X11 one-day portability probe, R5 unused API retirement, R6 one-day Mac
quit probe, and separate R7 platform moves/reverts. Shared singleton API wrappers
follow the settled event boundary. R1/R2/R4 rollback slices and iOS BC removal
are canceled. V3D has only the conditional future removal stated below.
Each implementation slice must fit 1–2 days; stop if it needs a new engine.

## Linux Vulkan host (step 2a, 2026-11-17)

`sokol_app_tc.h` ports the Vulkan device, Xlib surface, swapchain, depth/MSAA,
acquire and present code from upstream `93aa187b`. The existing Vulkan gfx
backend submits rendering; `sapp_get_environment()` and `sapp_acquire_swapchain()`
provide its real device, images, views and semaphores through sokol glue.

TrussC shares its X11 window/event loop and native metadata with GL. Vulkan
surface operations replace only the GL context/drawable operations; the Runtime
uses glue for the launch window. Acquisition is cached within a frame, and
resize/out-of-date/suboptimal results recreate the swapchain. Shutdown waits
for the device before releasing swapchain resources. Bound images are destroyed
before their memory is freed. The step 2b host enables `VK_EXT_debug_utils` in
debug builds, as required by sokol-gfx's object naming function lookup. Validation
layers can be enabled with `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`.

Limits: one native window. The production Runtime smoke now links and passes
16 frames on lavapipe/Xvfb at 1 sample and 4x MSAA, including second-window
refusal; emptyExample presents for three seconds and exits cleanly on a
scripted close.
The Linux X11 adapter and class metadata guards include Vulkan, with matching
adapter/stub selection. GL readback includes remain selected only for GL/GLES.

Not supported on Vulkan yet (step 4): StorageBuffer readback, byte/float
Fbo readback and screenshot/window capture, including dependent MCP capture,
recording and image analysis. No API enables these features yet. StorageBuffer
retains its synchronous failure and deferred asynchronous failure. Linux Fbo
readback and window capture warn on every call and return false; recording
stops at the first readback failure. Default GL/GLES paths are retained.

The existing #1543 guard refuses additional windows. Step 2b adds a test-only
Vulkan loader observer and extends `vulkanSingleWindow` with 24 resizes, stable
sokol resource counts, stencil references 1/73/255, and WM_DELETE/exitApp close.
The observer forwards real calls and can inject acquire OUT_OF_DATE/SUBOPTIMAL
and present SUBOPTIMAL; it checks native references and object teardown through
device destruction. Pixel-level stencil verification still needs Vulkan readback
(step 4). Real GPUs/displays use the step 2b run sheet; multiwindow is deferred.

## Windows Vulkan host (step 3, 2026-11-22)

- `sokol_app_tc.h` shares the step 2a/2b Vulkan lifecycle through the internal
  `util/sokol_app_vulkan.h` (types, device, depth/MSAA, swapchain, cached
  acquisition, WSI recreation and teardown). The extracted X11 implementation
  retains its existing behavior and markers; its extension-property allocation
  remains malloc/free. The helper retains upstream `93aa187b` lineage/license.
- The Win32 surface uses upstream's `VkWin32SurfaceCreateInfoKHR`, with the
  fork's main HWND and module instance. Initialization follows native window
  publication. The existing Win32 message loop and timer fallback pace Vulkan;
  D3D11 device/swapchain operations and occlusion probes are excluded. Resize
  recreates at the admitted tick, and every acquired frame finishes presentation,
  including a frame hidden inside draw. WM_CLOSE and exitApp keep the Runtime's
  existing close/cleanup sequence; the main HWND stays alive when Runtime
  releases its Window backing, with client callbacks detached, until gfx cleanup
  and Vulkan teardown finish.
  Vulkan waits idle and releases the swapchain, device, surface and instance
  after client cleanup, then Win32 destroys the retained HWND. Secondary native windows
  remain refused, matching X11 and the common Runtime warning.
- Environment/swapchain glue returns Vulkan device, queue, native images, views
  and semaphores; metadata is sampled after acquisition. Debug enables
  `VK_EXT_debug_utils`, as in 2b. Win32 host logs identify the chosen GPU, each
  completed swapchain creation, non-success acquire/present results and completed
  teardown for device verification. The shared host also logs the chosen GPU
  on X11, using the same startup line as Win32 (#1981).
  These logs do not claim native object leak counts; Khronos validation observes
  device destruction. D3D11 stays the default; the explicit Vulkan build switch
  selects Windows sources and links the installed Vulkan loader. No gfx change.
- Win32 Vulkan normalizes `no_high_dpi` to false at window creation, with one
  Warning when requested. Surface extents and dimension polling then both use
  client pixels, preventing repeated recreation on scaled displays. X11 already
  polls framebuffer dimensions in window pixels and needs no normalization.
- Windows StorageBuffer/Fbo/window readback explicitly returns unsupported,
  matching Linux; implementations remain deferred to step 4. The Windows smoke
  posts real WM_CLOSE after resize completion and logs stencil draw references.
  Its validator checks app live-resource counts and host recreations, with
  native object counts, WSI injection and native stencil observation Linux-only.
  A plain-main mock fixture executes the production destroy-window body and
  sapp_run cleanup sequence to check callback detachment and HWND lifetime.
  Real Windows Intel/NVIDIA verification uses the step 3 device run sheet.

## TrussC app backend relocation (2026-12-10)

On 12/10, these TrussC-owned files moved from this directory to
`core/include/tc/app/backend/`; historical locations below refer to their former names.

| Former location | Current filename in `tc/app/backend/` |
|---|---|
| `sokol_app_tc.h` | `tc_app.h` |
| `util/sokol_window_creation.h` | `tc_app_window_creation.h` |
| `util/sokol_window_event.h` | `tc_app_window_event.h` |
| `util/sokol_window_fullscreen.h` | `tc_app_window_fullscreen.h` |
| `util/sokol_window_native.h` | `tc_app_window_native.h` |
| `util/sokol_window_size.h` | `tc_app_window_size.h` |
| `util/sokol_app_vulkan.h` | `tc_app_vulkan.h` |
| `util/sokol_d3d11_device_loss.h` | `tc_app_d3d11_device_loss.h` |
| `util/sokol_ime.h` | `tc_app_ime.h` |
| `util/sokol_win32_ime.h` | `tc_app_win32_ime.h` |

The `sapp_*`, `_sapp_*`, and `sapp_tc_*` identifiers and implementation switches
are unchanged. `util/sokol_gl_tc.h` remains here because it extends sokol_gl.

## Files and platform scope

| File | Ownership |
|---|---|
| `../tc/app/backend/tc_app.h` | Permanent standalone fork replacing `sokol_app.h` (graduated 2026-07); selectively cherry-pick upstream improvements. |
| `sokol_gfx.h` | Patched upstream GL/GLES, Metal, WebGPU rendering. |
| `sokol_glue.h` | One local RGB10A2 translation patch. |
| `sokol_log.h` | Unmodified upstream. |
| `util/sokol_gl_tc.h` | Renamed fork of `util/sokol_gl.h`; no other sokol header depends on it; local public API uses `sgl_tc_`. |
| `addons/tcxImGui/src/sokol_imgui.h` | ca779ed/#713 Q3/Q4 with `[TrussC]` `simgui_tc_*` multi-context patches; update alongside core, following its [ledger](../../../addons/tcxImGui/src/imgui/TRUSSC_MODIFICATIONS.md). |

Core/util layout matches upstream. Audio uses miniaudio instead of
`sokol_audio.h` (rationale: `tc/sound/tcAudio_impl.cpp`). App's supported `sapp_*` API
and multiwindow implementation are self-contained, retaining zlib licensing:
macOS NSWindow/CAMetalLayer/CADisplayLink; Win32 HWND/D3D11/DXGI waitable;
X11 GLX and Pi GLES3/EGL. Single-window backends: Web rAF/WebGPU/WebGL2,
iOS UIWindowScene/Metal, Android NativeActivity/EGL/Choreographer.
The inherited contracts below and the cherry-pick map under “How to Update Sokol”
are self-contained; feature entries record subsequent TrussC changes.

### Inherited platform contracts

Current implementation rules retained from the graduation notes, checked against
`sokol_app_tc.h` and its callers. Symbols identify the implementation to preserve;
the feature entries take precedence over historical upstream behavior.

| Scope / source anchor | Rule |
|---|---|
| Integration: `buildWindowDescriptor`, `tcWindowRuntime.cpp` | Runtime owns loop modes, update/draw decisions, WindowContext switching and App/Node lifecycle; native backends provide ticks/events/handles. |
| Integration: `sglue_environment`, `sglue_swapchain` | Translate defaults plus Metal device/drawable/depth/MSAA, D3D11 device/context/render/resolve/depth views, WebGPU device/views or GL default framebuffer; unused backend fields stay zero. |
| Native handles: `sapp_*_get_*` / `sapp_tc_window_*` | Keep native handles for platform window operations and IME; desktop resize uses native APIs, iOS document pickers use `sapp_ios_get_window`, Android JNI consumers use `sapp_android_get_native_activity`. |
| Keyboard: `_sapp_tc_translate_key`, `_sapp_tc_emsc_keymap` | Desktop key identities follow physical positions (macOS virtual keycodes, Win32 scancodes, XKB names, browser `code`); layout-dependent text uses separate CHAR events. |
| Desktop modifiers: `_sapp_tc_mods`, `_sapp_tc_win32_mods`, `_sapp_tc_x11_mods` | SHIFT/CTRL/ALT/SUPER masks combine left/right; sided identity belongs to `key_code`. |
| Desktop paste: `keyEvt:pressed:`, `_sapp_tc_win32_key_event`, `_sapp_tc_x11_key_event` | Enabled clipboard emits CLIPBOARD_PASTED on exact Cmd+V (macOS) or Ctrl+V (Win32/X11); the handler reads the clipboard. |
| Desktop clipboard: `sapp_set_clipboard_string`, `sapp_get_clipboard_string` | macOS uses NSPasteboardTypeString, Win32 CF_UNICODETEXT (OS takes the allocation on successful SetClipboardData), X11 CLIPBOARD/UTF8_STRING rather than PRIMARY. |
| Singleton lifecycle: `_sapp_tc_frame`, `_sapp_tc_events_enabled` | iOS/Android/Web call init once before the first frame callback, increment frame_count afterward and gate ordinary events on init plus an installed event callback. |
| Singleton timing: `_sapp_tc_timing_*` | Seed 1/60 s; clamp deltas to 1 µs–100 ms; reset EMA beyond 4 ms error, otherwise smooth with alpha 0.025. |
| macOS: `sapp_run`, `applicationDidFinishLaunching:` | AppKit owns the loop; set Regular activation policy before creating windows, and run user cleanup before releasing native/GPU state. |
| macOS: `keyup_monitor` | Forward Command-modified key-up to the key window to avoid Cocoa swallowing it; remove the local monitor during teardown. |
| macOS: `_sapp_tc_view::performKeyEquivalent:` (#1857) | Forward Cmd+. and Ctrl-Tab to the receiving view's `keyDown:` and return YES, following upstream's forwarding shape; return NO for other equivalents so AppKit retains menu and text-editing shortcuts. |
| macOS: `_sapp_tc_mac_scale`, `_sapp_tc_mac_update_dimensions` | Backing scale (or 1 for no_high_dpi) sizes framebuffer and mouse coordinates; reapply contentsScale during resize and retain last dimensions for zero-area views. |
| macOS: `_sapp_tc_mac_update_frame_rate` | Display-link preferred rate follows the window's current screen maximum / swap_interval, with a 60 Hz fallback. |
| macOS: `_sapp_tc_view` | Mouse positions are view points × render DPI; cursorUpdate reapplies custom/hidden cursors on reentry. |
| macOS: `_sapp_tc_main_next_drawable` | Main-window acquisition reuses the lazy drawable inside its tick; outside a tick each call may acquire a fresh drawable. Do not apply the old unconditional “exactly once” claim to in-tick getters. |
| Win32: `_sapp_tc_wndproc_impl` | KEY/SYSKEY use the 9-bit scancode including extended bit; WM_CHAR assembles UTF-16 pairs per window and filters control characters. |
| Win32: `_sapp_tc_win32_init_dpi`, `_sapp_tc_win32_update_scale` | Set process awareness once (prefer per-monitor v2); window DPI/96 sizes the client, high_dpi selects framebuffer scale, and low-DPI mouse coordinates divide by window scale. |
| Win32: WM_DPICHANGED / `_sapp_tc_win32_tick` | Apply the OS-proposed rectangle, then coalesce dimension/render-target resize into the tick; WM_SIZE tracks iconify/restore without calling ResizeBuffers. |
| Win32: `_sapp_tc_d3d11_create_swapchain` | Flip-discard backbuffers are single-sampled; use a separate MSAA render target, per-window maximum frame latency (default 2) when waitables are available, and disable DXGI Alt+Enter. |
| Win32: `_sapp_tc_d3d11_resize` | Release backbuffer views, unbind render targets and Flush before ResizeBuffers; carry creation flags through resize so the waitable remains valid. |
| Win32: `_sapp_tc_win32_set_fullscreen` | Fullscreen swaps window styles and saves/restores the windowed rectangle; it is borderless window fullscreen, not exclusive DXGI mode. |
| Win32: `_sapp_tc_win32_apply_cursor`, WM_SETCURSOR | Apply/hide cursors only in the client area with SetCursor (NULL hides), avoiding the ShowCursor counter. |
| Win32: `_sapp_tc_win32_capture_mouse`, `_sapp_tc_win32_release_mouse` | Capture lasts until the last held button releases; wheel deltas divide by WHEEL_DELTA, with horizontal sign negated. |
| X11: `sapp_run` | XInitThreads precedes other Xlib calls; share one Display, atoms and GL context, with a drawable/surface and colormap per window. |
| X11: `_sapp_tc_x11_query_system_dpi`, `_sapp_tc_x11_update_dimensions` | Read display-wide Xft.dpi (96 fallback); framebuffer matches X window pixels, logical dimensions divide by render scale, and XGetWindowAttributes remains the tick's size authority. |
| X11: `_sapp_tc_x11_init_keytable`, `_sapp_tc_x11_keypress_repeat` | Prefer XKB physical names with keysym fallback; enable XkbSetDetectableAutoRepeat and track repeat per window/keycode. |
| X11: `_sapp_tc_x11_process_event` | CHAR uses XLookupString plus keysym→Unicode; no XIM/XIC, compose or dead-key composition is supplied by sapp (IME stays in TrussC/addons). |
| X11: `_sapp_tc_x11_mods`, `_sapp_tc_x11_process_event` | Correct modifier/button bits on the transition event; buttons 4/5 give vertical +1/−1 wheel steps, 6/7 horizontal +1/−1. |
| X11: `_sapp_tc_x11_set_fullscreen` | EWMH fullscreen requests require a mapped window; requested/observed reconciliation is owned by the visibility/fullscreen feature below. |
| X11: `_sapp_tc_x11_create_standard_cursor`, `_sapp_tc_x11_update_window_title` | Prefer themed Xcursor images with font-cursor fallback; retain UTF-8 WM_NAME/ICON_NAME and EWMH title properties. |
| X11: `_sapp_tc_x11_on_clientmessage`, `_sapp_tc_x11_parse_dropped_files_list` | Advertise XDND v5, negotiate text/uri-list, decode file:// paths and reply XdndFinished after the transfer. |
| X11: `_sapp_tc_x11_create_window`, `sapp_tc_create_window` | GLX/EGL secondaries inherit the app sample count/compatible visual; GL swapchains report RGBA8 and the default framebuffer, not RGB10A2. |
| iOS: `_sapp_tc_ios_run`, `_sapp_tc_scene_delegate` | UIApplicationMain owns the loop; programmatic UISceneConfiguration selects the delegate without an Info.plist scene manifest; create Metal/window state only on scene connection. |
| iOS: `scene:willConnectToSession:` | Size from the scene screen, ignoring descriptor width/height; high_dpi selects nativeScale, otherwise 1. |
| iOS: `sceneWillResignActive:` / `sceneDidBecomeActive:` | Pause/unpause CADisplayLink and emit SUSPENDED/RESUMED; do no background drawable rendering. Native termination cleanup is best effort (SIGKILL commonly bypasses it). |
| iOS: `_sapp_tc_ios_mtl_timing_update`, `_sapp_tc_ios_mtl_start_display_link` | Preferred rate is screen maximum / swap_interval; frame_duration uses clamped display-link timestamp differences (first sample keeps the refresh seed), not the EMA. |
| iOS: `_sapp_tc_ios_touch_event` | Enumerate allTouches with UITouch pointer identity, framebuffer positions = view points × DPI and changed-set membership; retain changed points on overflow. |
| iOS: `_sapp_tc_textfield_dlg`, `_sapp_tc_ios_show_keyboard` | Hidden UITextField emits nonsurrogate CHAR and Enter/Space/Backspace key pairs; notifications track keyboard visibility, and keyboard_resizes_canvas alone enables view shrinking. |
| Android: `ANativeActivity_onCreate`, `sokol_main`, `g_androidDesc` | UI-thread entry calls user main/runApp to store the descriptor, then starts the app pthread; SOKOL_NO_ENTRY is forbidden and sapp_run is unsupported. |
| Android: `_sapp_tc_android_loop`, `_sapp_tc_android_main_cb` | App thread owns EGL, input and init/frame/cleanup callbacks; UI callbacks use pipe + mutex/condition handshakes for lifecycle/window/input changes. |
| Android: `_sapp_tc_android_should_update` | Require resumed + focused + live EGL surface; recreate the surface independently of the context and call init only on the first admitted frame. |
| Android: `_sapp_tc_android_loop`, `_sapp_tc_android_frame_callback` | Keep API≥29 Choreographer timestamps and the poll fallback; fallback blocks when inactive and renders/polls when active (stock android-26 builds use it). |
| Android: `_sapp_tc_android_update_dimensions` | Poll native/EGL size each frame and force RESIZED after surface recreation (except first frame); high_dpi=false requests half-size buffers. |
| Android: `_sapp_tc_android_touch_event` | Use pointer IDs/tooltype and framebuffer/window coordinate ratios; POINTER_DOWN/UP marks the indexed pointer changed and retains it on overflow. |
| Android: `sapp_android_get_native_activity`, `ANativeActivity_onCreate` | Activity is available during sokol_main without a valid-state assertion; restore its pointer after init_state clears shared state. JNI callers attach their thread as needed. |
| Android: `_sapp_tc_android_show_keyboard` | NativeActivity soft-input show/hide remains limited; no general key/CHAR bridge or keyboard-shown tracking exists. Orientation/immersive policy stays in TrussC JNI. |
| Android: `_sapp_tc_android_cleanup`, `_sapp_tc_android_on_destroy` | Call user cleanup only with a bound surface; destroy EGL, acknowledge app-thread stop, release UI bridge resources, then exit(0) for a clean restart. |
| Mobile: `sapp_get_clipboard_string` / `sapp_set_clipboard_string` | iOS/Android keep internal clipboard text only; no OS clipboard or native file-drop path is provided by sapp. |
| Web: `_sapp_tc_emsc_run`, `_sapp_tc_emsc_frame_animation_loop` | Register rAF then return; quit cancels reads/unregisters handlers, discards WGPU, calls cleanup and stops callbacks; the tab/module remain alive. |
| Web: `_sapp_tc_emsc_frame_animation_loop`, `_sapp_tc_emsc_frame_main_loop` | Feed rAF milliseconds / 1000 or performance.now() into timing; the internal timestamp_now path is unused/asserting. |
| Web: `_sapp_tc_wgpu_frame`, `_sapp_tc_wgpu_request_device_cb` | Pump wgpuInstanceProcessEvents and gate init/frame on init_done; modern Dawn webgpu.h requires emdawnwebgpu, including at link time. |
| Web: `_sapp_tc_emsc_webgl_init`, `_sapp_tc_emsc_webgl_context_cb` | WebGL2 antialias toggles with sample_count>1 (actual samples are browser-chosen); context lost/restored emits SUSPENDED/RESUMED without rebuilding resources. |
| Web: `_sapp_tc_emsc_run`, `_sapp_tc_emsc_size_changed` | canvas_resize owns descriptor/default 640×480 size; otherwise track CSS size on window resize; high_dpi multiplies by DPR and updates backing storage plus WGPU size-dependent surfaces. |
| Web: `_sapp_tc_emsc_register_eventhandlers` | Canvas receives mouse/wheel/key/touch; window receives focus/blur/paste, document receives pointer-lock changes; unregister the matching listeners on quit. |
| Web: `_sapp_tc_emsc_key_cb` | Prefer browser code strings, fall back to localized key's small supported subset; keep character keys bubbling for keypress/CHAR and synthetic Cmd-modified key-up to prevent stuck keys. |
| Web: `_sapp_tc_emsc_mouse_cb`, `_sapp_tc_emsc_touch_cb` | Scale CSS positions by DPI; preserve touch identifier/isChanged and changed points on overflow; browser button bits use L/R/M order, unlike the button enum's L/M/R. |
| Web: `_sapp_tc_emsc_wheel_cb` | Scale deltaMode pixel/line/page/unknown by −0.01/−1.33/−10/−0.1; bubble flags plus sapp_consume_event determine preventDefault. |
| Web: `_sapp_tc_emsc_update_mouse_lock_state`, `_sapp_tc_js_toggle_fullscreen` | Pointer lock is deferred to a mouse-button/wheel/key gesture; fullscreen starts false, requires a gesture and reconciles promise rejection/Esc. |
| Web: `_sapp_tc_js_add_clipboard_listener`, `_sapp_tc_js_write_clipboard` | Paste asynchronously fills internal text before CLIPBOARD_PASTED; copy uses a temporary textarea/execCommand inside a gesture. |
| Web: `_sapp_tc_emsc_drop`, `_sapp_tc_js_fetch_dropped_file` | Drops expose filenames, not native paths; FileReader fetch is asynchronous, retaining the fetch response/error surface and the bounds/ownership below. |
| Web: `_sapp_tc_js_init`, `_sapp_tc_js_make_custom_mouse_cursor` | Honor Module.canvas via specialHTMLTargets; retain JS Module state, KEEPALIVE bridges and EM_JS_DEPS; custom cursor Blob URLs must be revoked on unbind. |
| Web: `_sapp_tc_js_add_beforeunload_listener` | html5_ask_leave_site controls the browser leave prompt independently of stopping rAF. |
| Web: `_sapp_tc_emsc_set_icon`, `_sapp_tc_js_set_favicon` | Real images update a favicon; sokol_default icon generation is a no-op, and show_keyboard has no Web implementation. |

## sokol_app_tc.h (replaces sokol_app.h)

### Native window identity, creation and per-window input (#239, #1006)

**Classification:** KEEP essential.

**Code locations:** `SOKOL_APP_TC_INCLUDED`, `SOKOL_APP_INCLUDED`, `SOKOL_APP_TC_IMPL_INCLUDED`, `SOKOL_APP_TC_IMPL_DONE`; `sapp_tc_window`, `sapp_tc_window_desc`, `sapp_tc_create_window`, `sapp_tc_destroy_window`, `sapp_tc_window_request_close`, `sapp_tc_window_read_metadata`, `sapp_tc_window_close_recorded`; `util/sokol_window_native.h` (`_sapp_tc_next_window_id`, `_sapp_tc_normalize_main_window`, `_sapp_tc_normalize_window`), `util/sokol_window_creation.h` (`_sapp_tc_creation_transaction`).

**Completed slice:** event 3a fork names and surviving app markers, including the
four owner-approved follow-up renames without aliases. Removed three unreachable
Vulkan swapchain-acquisition blocks copied into iOS/Android/Web; their helper had
no definition and these platforms support only Metal, GLES3 or WebGPU. No
ownership rollback.

Fork/include/implementation guards and SOKOL_APP_INCLUDED compatibility keep
C++/Objective-C++ and third-party glue usable. Desktop IDs are never reused;
one native constructor/record per backend publishes ready/bind metadata only
after transactional creation/unwind. macOS owns window/layer/source records;
Win32 shares D3D11 with per-window flip swapchains; X11 GLX/EGL share a GL context
and per-window surfaces (#1019 `5a7d5c36`). Native key/button/lock/cursor state
belongs to its receiver; app-wide/custom cursor routing uses it. iOS/Android/Web
reject secondaries with reachable stubs. Upstream e7a48ed6 has no released
multiwindow equivalent (#437/#229).

### GLES3 window registry growth

**Classification:** REVERT (planned).

**Code locations:** `_sapp_tc_x11_reserve_slot`, `_sapp_tc.windows` in the GLES3 branch.

**Planned slice:** R7 GLES3 registry reversion.

GLES3 currently grows its registry; R7 restores a fixed cap like macOS, Win32
and GLCORE. This registry choice is separate from retained R2 render/context growth.

### Native source admission, pacing and host turns (#239, #997, #1012, #1263)

**Classification:** KEEP essential (ownership/admission); KEEP decided by owner (R3 cadence).

**Code locations:** `_sapp_tc_mac_select_source`, `_sapp_tc_mac_source_tick`, `_sapp_tc_mac_tick_body`, `_sapp_tc_mac_host_turn`, `applicationDidFinishLaunching:`; `_sapp_tc_win32_tick`, `_sapp_tc_win32_modal_tick`, `sapp_run`; `_sapp_tc_x11_update_pacer`, `_sapp_tc_x11_tick`, `_sapp_tc_x11_window_due`, `_sapp_tc_x11_run_loop`, `last_tick_presented`; singleton `_sapp_tc_call_init` / `_sapp_tc_call_event`; `sapp_tc_skip_present`, `sapp_tc_window_skip_present`.

**Planned slice:** R3 X11 one-day portability probe after event 1–5; move processing to TrussC with only a trigger in sokol where useful; leave it if savings are small; no cadence rollback.

Native sources admit safe window work and host turns even without drawing.
R3 keeps all windows drawing the same application frame on the same tick;
“as little drift as possible” is the last resort when Mosaic cannot be used.
Visible pacer progress, no hidden swaps, responsive OS input, one-use waitable
credits and lazy drawable acquisition belong to this single admission feature.

| Backend/history | Contract and reason |
|---|---|
| macOS #239 a2/checkpoint 4 (`eff4fbe5`, `416d0ecd`, `47f88f8e`, `c2c1870d`, `8607cde2`) | Per-window CADisplayLink, fallback timer, per-screen refresh and late drawables; native visibility/source selection, callback containment and deferred visibility/key processing protect live records. No generalized queue or extra rare nested-loop guards. |
| macOS host-turn observer #239 | Seed observer nesting depth from `CFRunLoopCopyCurrentMode`, releasing the sampled mode: `applicationDidFinishLaunching:` can precede run-loop entry, so assuming depth one suppressed all outer-loop reload/process/MCP work. Installation within a running loop still starts at one; native tick/init and nested arbitration are unchanged. |
| macOS test entry | `_sapp_tc_mac_tick` stays until tests exercise real source admission; retarget/removal requires a separate native check. |
| Win32 P1 `30da93d1`, double-wait `cb28ad56`, #481 `068bda0a`, #239 `f81532b5`/`f7156155` | Shared-device flip swapchains use frame-latency waitable credits, high-resolution fallback and modal resize ticks. Consumed signals differ from held credits; skipped presents must neither spin nor starve. |
| Win32 input #1012 | Positive-interval windows enable shared input wake; clear delivery flags before draining messages, reset only receiving windows' skipped-present deadlines, then apply the existing credit admission. |
| X11 intervals #1263 | GLX/EGL followers share the context and native interval 0; store requested N (nonpositive means 1), admitting every Nth pacer presentation/fallback-refresh credit. Default/interval-1 cadence stays; partial counts survive fallback takeover, without a new thread/timer. |
| X11 skipped ticks #998/#1212 | Feed `_sapp_tc.refresh_period` only when `last_tick_presented` is true: `skip_present` gaps under nonblocking compositors otherwise teach a false 30 Hz display and slow interval-zero followers. |
| X11 input #1012 | Clear delivery flags and reset the affected `earliest_next` after GLX/EGL event delivery, admitting input in the same skipped-present wait turn. Shared due-check/EGL behavior stays. |
| Movable X11 pacer #997, Q31 D | Earliest-created ready/drawable/effectively visible window owns native vsync at N and runs first. Demote the surviving old drawable to 0, promote once, reset presentation history/deadline. Creation records the role without reapplying interval; surface renewal reapplies it. GLX EXT is per-drawable; MESA makes the intended drawable current and retains the multiwindow interval-0 timer fallback. |
| Covered X11 pacer, known issue #1367 | Comment only at `_sapp_tc_x11_update_pacer`: on compositors that throttle covered windows (labwc/Xwayland), a covered pacer drops every window to ~1 Hz; the block is in eglMakeCurrent re-binding the pacer surface (DRI3 buffer starvation), and an interval change on that surface blocks ~3 s, so no hand-off is attempted. Behavior unchanged. |
| X11 hidden work | Never swap hidden windows. Draw-while-hidden ON retains draw/GPU submission, OFF retains updates; both use the periodic base-refresh timer. `is_main` only selects client init. Win32/macOS and covered-window detection are unchanged. |
| Host bridges #239 C4 (`b8e542af`, `6bb9ee00`, `df87610f`) | Desktop host turns and singleton init/event bridges keep Runtime progressing without drawing. Event 2 relocates injection/MCP with existing scheduling/dev-tool wake limits; no immediate injected-input deadline-cancel wake protocol. |
| Skip present, historical D3D11 flicker fix | Suppress event-driven presentation without dropping owner completion. Explicit checks: D3D11, X11 GLX/EGL, Android EGL. macOS consumes the one-shot at tick boundary; gfx owns Metal presentation. iOS flag is inert; Web stores it for parity but rAF auto-presents (non-Web WebGPU present branch excluded). No WGL/Vulkan app backend. |

Verification anchors: `windowTick/x11-pacing-test` (both backends, input,
throttled-main and frozen N=1/N=2 seams), `win32-pacing-test`, `egl-wait-test`,
`native-gates-test`, `native-admission.py`, `test_x11_movable_pacer.py`,
`test_host_turn_hooks.py`, `test_window_event_gates.py`. Later restructuring
requires device cadence checks (including gdm GLX/Pi EGL interval 2 at ~30/60 Hz).

### Native close, quit and async dialog preflight (#239, #266, #1117)

**Classification:** KEEP essential (close/teardown); REVERT (planned, conditional R6 preflight removal only).

**Code locations:** `_sapp_tc_mac_close`, `_sapp_tc_mac_closed`, `_sapp_tc_mac_process_deferred`, `_sapp_tc_application` (`terminate:`), `handleQuitAppleEvent:withReplyEvent:`, `applicationShouldTerminate:`, `applicationWillFinishLaunching:`; `_sapp_tc_win32_close`, `_sapp_tc_x11_close`; `tcExit.h` and Runtime session-ending bridge.

**Planned slice:** R6 one-day Mac quit preflight feasibility probe; remove only if safe, otherwise keep.

Close/quit ends targets before sg/sgl shutdown, preserves ordinary vetoes and
separates OS session ending from ordinary quit. #239 C2/C3 (`b55258f2`,
`dab378aa`, simplification `020692e4`) defer native close/terminate while records
are live, without a second backend session state machine/deferred-state engine.

| History | Contract and reason |
|---|---|
| macOS host-turn quit #1445 | `sapp_quit` and `sapp_request_quit` schedule `_sapp_tc_mac_schedule_deferred` after setting their flags (`[TrussC #1445]`). Async completion/host-turn teardown can destroy the last window and its display link before another tick; the existing coalesced run-loop block still reaches `_sapp_tc_mac_process_deferred` and `[NSApp terminate:nil]`. |
| macOS async preflight #1117, PR #1254 | `sapp_run` creates `_sapp_tc_application`; its `terminate:` calls `applicationShouldTerminate:` before AppKit can dismiss/refuse async confirm/save sheets. Menu Quit/Cmd+Q/SIGTERM use deferred sokol quit; ordinary Dock/Apple-event quit calls `[NSApp terminate:nil]`. |
| Apple-event installation | `applicationWillFinishLaunching:` replaces `kCoreEventClass` / `kAEQuitApplication` after default installation, only for `_sapp_tc_application`. Runtime veto precedes AppKit; accepted-quit cancellation/shutdown is idempotent, so AppKit's second query repeats neither veto nor cancellation. |
| Apple-event replies/session end | Synchronous handling keeps the event as `currentAppleEvent` for its quit reason and existing query/commit policy. On veto/deferral set requested reply `keyErrorNumber` to `userCanceledErr` (also tells loginwindow); leave `typeNull` untouched. Last-window-close policy stays. |
| Pre-created application limitation | `sharedApplication` leaves an existing plain NSApplication unchanged, losing preflight. TrussC creates none earlier; apps should not either. |
| Accepted rare interleaving | Ignore nested `terminate:` including sheet animations; reset the guard on veto. Session end inside an exit-handler loop is ignored and lost if that ordinary quit is vetoed; documented, not guarded. |
| OS exit #266/#239 C3 | Runtime owns query/commit and reverse-attachment ending. Win32 user windows acknowledge broadcasts without exiting; Runtime's hidden top-level HWND (`tcPlatform_win.cpp`) receives them. macOS `applicationShouldTerminate:` forwards session queries/commits, `NSWorkspaceWillPowerOff` commits directly, busy ordinary quit defers. Accepted ordinary quit shuts Runtime down before `NSTerminateNow`, protecting target lifetime. |
| Busy/idle session commit | Busy main-stack commit calls no App exit/arms no watchdog: Win32 returns to WM_ENDSESSION, macOS `_exit(0)` precedes NSTerminateNow. Idle runs synchronous normal ending/termination under one OS-only 3-second default deadline; no session freeze/second notification runner. Idle closes Logger and flushes stdout/stderr; busy does not flush. See [EXIT_PROTOCOL.md](../../../docs/architecture/EXIT_PROTOCOL.md) for signals, Logger markers and MCP drain. |
| Failed startup #239 | Cleanup supplies NSApplicationWillTerminateNotification with NSApp as object, matching AppKit's nonnull contract and avoiding clang 21 `-Wnonnull`; normal order is unchanged. |

R6 probes only special macOS preflight removal: normal quit, open async sheets
and logout must still tear down safely, otherwise keep it. Common close,
callback lifetime, dialog veto and target teardown safety remain.
Anchors: `test_mac_dialog_quit.py`, `test_window_lifecycle_regressions.py`,
`sessionEndBusy/native-test.py`, `windowTick/native-gates-test`; R6 needs AppKit.

### Upstream environment/swapchain compatibility (#713, Q5/Q6/Q7)

**Classification:** KEEP essential.

**Code locations:** `sapp_acquire_swapchain`, `sapp_get_environment`, `sapp_swapchain.invalid`, `SAPP_PIXELFORMAT_RGBA16F`, `SAPP_PIXELFORMAT_SBGR8A8`; `_sapp_tc_d3d11_create_render_targets` depth texture creation.

**Planned slice:** singleton API deduplication after event 1–2; no new backend/options.

Compatibility sync replaces `sapp_get_swapchain` with `sapp_acquire_swapchain`
(no alias), propagates unavailable drawables via `sapp_swapchain.invalid`, adds
RGBA16F and renames SBGRA8→SBGR8A8 for glue. Main/secondary D3D11 depth uses
`D32_FLOAT_S8X24_UINT` to match gfx; iOS already links CoreGraphics.
Supported getters/reachable stubs stay; newer FORCE_U32 sentinels, Android
native-window getter, options/diagnostics and Vulkan/WGL backends are not imported.
Local device-loss/drop-type/touch and obsolete fixed-buffer diagnostics are
history, not enum-import/renumbering instructions. Color/multiwindow/present
contracts belong to their entries.

### Creation sizes in pixelPerfect mode (#1018/#1031)

**Classification:** KEEP essential.

**Code locations:** `sapp_desc._tc_pixel_width`, `_tc_pixel_height`; `_sapp_tc_mac_create_window_ex`, `_sapp_tc_win32_create_window`, `_sapp_tc_x11_initialize_dimensions`; `util/sokol_window_size.h` (`_sapp_tc_window_points`, `_sapp_tc_window_pixels_representable`).

**Planned slice:** none; retain the current behavior.

The internal `_tc_pixel_width` / `_tc_pixel_height` descriptor fields preserve
positive framebuffer requests until the native target's render DPI is known.
Zero keeps the existing logical/default path. Win32 folds conversion into its
existing single DPI resize; X11 GLX and GLES3/EGL convert before XCreateWindow;
macOS uses one setContentSize before showing the window. The pure C/C++ helper
in `util/sokol_window_size.h` is also used by TrussC's resize dispatcher, so
macOS main and secondary retain the same double point sizes. Normal and
hot-reload launchers share descriptor construction; creation keeps the existing
handling of invalid sizes. Native pixel conversion checks the same logical-size
representability limit as the resize dispatcher before applying the request.

### Requested/native visibility, fullscreen and resize (#1262/#1273)

**Classification:** KEEP essential.

**Code locations:** `sapp_tc_window_set_visible`, `sapp_tc_window_visible`, `sapp_tc_window_map_complete`, `sapp_tc_window_fullscreen_phase`; `_sapp_tc_x11_sync_visibility`, `_sapp_tc_x11_process_event`, `_sapp_tc_x11_set_fullscreen`, `_sapp_tc_x11_observe_fullscreen`; `util/sokol_window_native.h`.

**Planned slice:** none for ordinary visibility/resize; parent-specific handling leaves with R7 parenting.

Requested hiding differs from OS occlusion; constructors, decoration/fullscreen,
Runtime accounting and native presentation respect it. Two internal TC redraw
notices preserve EVENT_DRIVEN map/resize drawing. Parent policy is separate (R7).

| Stage | Behavior and reason |
|---|---|
| Hidden startup | `sapp_query_desc()` added on macOS (already on Win32/X11) exposes `_tc_start_hidden`. Main/secondary constructors skip show; macOS selects fallback ticks and defers fullscreen until shown. `applicationShouldTerminateAfterLastWindowClosed:` returns NO; Runtime owns quit-on-close. |
| Native visibility | `orderOut:`/`orderFront:`, `ShowWindow(SW_HIDE/SW_SHOWNA)`, `XWithdrawWindow`/`XMapWindow`; metadata/drawable admission honors explicit hide even when OS signals are disabled. Hidden children attach only while shown; X11 parent hint precedes return. Unsupported seams do nothing; public API logs Notice. |
| Follow-up 1 | Skip launch activation/synthetic focus for hidden macOS; decoration and Windows fullscreen entry/restore retain hiding (clear WS_VISIBLE); bringToFront ignores hidden windows. Runtime's post-draw checks and OnceGate Notices were superseded below. |
| Follow-ups 2–4 | Notices on every unsupported call; Win32/X11 recheck at native swap, Metal cancels immediately before present authorization/commit, covering afterFrame. Runtime accounts after present, replacing post-draw checks. macOS trust opt-out preserves OS-only suspension reset; explicit hides retain recovery notification. |
| Follow-up 7 (superseded map algorithm) | Withdraw late requested-hidden MapNotify; visible mapping requests one coalesced Runtime redraw without app events, preserving EVENT_DRIVEN content across asynchronous WM presentation. |
| Follow-up 8 | Explicit-show flag limits fullscreen replay to that show; ordinary remaps retain user fullscreen and request redraw. Withdrawal can lose Always on Top/workspace state; only requested fullscreen is restored, as documented in the public reference. |
| Follow-up 9 (current) | One operation state serializes map/withdraw; matching MapNotify/UnmapNotify completes it and reconciles latest intent, including initial visible creation. Native loop turns check a 500 ms acknowledgment bound, sample server map state and retry latest intent even without ticks. Ordinary WM minimization never remaps. Replaces late-map special case; explicit-show fullscreen replay/redraw stay. |
| Follow-up 10 (current) | MapNotify also reconciles requested hiding after map timeout, withdrawing late maps without changing unsolicited UnmapNotify handling for requested-visible windows. |
| #1273 map completion | `sapp_tc_window_map_complete()` requires X11 `native_visible`, no pending operation and no requested hide; TrussC retains hidden frame-position snapshot until then. Other platforms return existing requested visibility. |

### Z-order parent relationships

**Classification:** REVERT (planned).

**Code locations:** `sapp_tc_window_desc.parent`; `_sapp_tc_mac_create_window_ex` / parent-child detach; `_sapp_tc_win32_create_native_window` / owner detach; `_sapp_tc_x11_create_native_window` (`WM_TRANSIENT_FOR`).

**Planned slice:** R7 parenting reversion.

The parent addition (`b51133b0`) keeps a window above its parent without
sharing geometry ownership. AppKit detaches children before ordering out or
closing a parent; Win32 clears owners before DestroyWindow can destroy children;
X11 sets the transient hint before hidden creation returns. Hidden children
attach only when shown. The owner chose independent top-level windows: remove
descriptor, native hints and corresponding teardown/visibility handling together,
while preserving ordinary multiwindow lifetimes and hidden startup.

### Native event context and retained TC notifications (#239, #258, #1262, #1398)

**Classification:** MOVE to TrussC (event steps 1 and 2 complete for target
context and private input provenance); KEEP essential for device loss and
redraw kinds.

**Code locations:** `sapp_event.device_lost_reason`;
`sapp_tc_window_metadata`, `sapp_tc_window_read_metadata`;
`util/sokol_window_event.h`; Runtime `WindowEventContext` and `enterWindowEvent`;
`SAPP_EVENTTYPE_TC_DEVICE_LOST`, `SAPP_EVENTTYPE_TC_REDRAW_REQUESTED`,
`SAPP_EVENTTYPE_TC_RESIZE_REDRAW_REQUESTED`.

**Completed slice:** event 1 removes `window_id`, `dpi_scale`, `pointer_locked`
and `reliable_button_bits` from raw `sapp_event` and their native stampers.
Routing uses the callback's `sapp_tc_window` and existing Window binding, without
another identity field. Runtime snapshots target DPI, pointer-lock ownership
and button-bit reliability through the private metadata boundary before any
App/resize/visibility/raw callback, and passes that local context to conversion.
Nested delivery cannot replace an outer event's coordinate/lock basis.

Desktop metadata reads the addressed native record; EGL lock ownership checks
both the lock flag and `lock_owner == w`. Button-bit reliability is the same
platform capability formerly stamped on events (Win32/X11/Web true,
AppKit/iOS/Android false); the frozen lock flag suppresses lost-release recovery
on EGL/Web. The single-window query now accepts only handle zero and reports
native DPI/dimensions and Web's actual lock state, with no DPI-1/unlocked Web
fallback. Injected input passes through the same native send gate and Runtime
snapshot, preserving private provenance, drag state, order and input wakes.

The original six extra fields duplicated binding context or TrussC injection
state. Completed event 2 removes the remaining `source`/`button_snapshot` and
native injection hook from sokol; TrussC Runtime owns input validation and
private provenance, with a TrussC platform adapter to the existing send gate.
Event 3a marked surviving members. Keep `device_lost_reason`
and all three TC kinds: do not pursue byte-identical upstream events by removing
required loss/resize/map notifications. The source and snapshot relocation is
described by the injection feature below, not a second native event
implementation. Later #1404 A/B restores the approved Window-owned injection
surface and typed text/drop/ImGui coverage.

### Injected input provenance and private MCP drag snapshot

**Classification:** MOVE to TrussC (completed event 2 and event 4 #1404 A/B).

**Historical code locations (removed in event 2):** `sapp_event_source`, `sapp_window_inject_event`, `sapp_event.source`, `sapp_event.button_snapshot`; `util/sokol_window_event.h` and Runtime converters.

**Current code locations:** Runtime `injectWindowEvent` and `WindowEventContext`;
`core/platform/tcNativeWindowEvent.h`; MCP `InputTarget` in `tcStandardTools.cpp`;
public `tc/events/tcInputEvent.h`, `tc/events/tcEventArgs.h` and
`Window::injectInput` in `tc/app/tcWindowRuntime.cpp`.

**Completed slice:** event 2 Runtime injection/MCP. Runtime validates input,
copies the raw event and carries an internal injected flag and MCP held-button
snapshot into the event 1 `WindowEventContext`. The TrussC platform adapter uses
the existing native send gate, including admission, busy state and input wakes.
Raw notification still precedes typed notification, so simgui receives the same
DOWN/MOVE/UP. Raw `sapp_event` listeners no longer see source or snapshot fields.

Event 4 completes the #1404 A/B Window injection surface on the TrussC side.
`InputEvent` builders feed `Window::injectInput` through the same Runtime gate.
Typed key, mouse, scroll and touch arguments carry `injected` and `sourceTag`;
native events keep false/empty defaults, public injection sets the supplied tag,
and MCP sets `"mcp"`. Sokol carries no injection code or source markers. The private MCP `tc_mouse_move(button)` drag-only
held-button snapshot remains available; full gestures still use
press/move/release. Current scheduling stays, including the dev-tool wake
limitation recorded with source admission. The event 4 API follows the owner
approved usage proposal; drag/drop, clipboard, Back and console args stay unchanged.

### Touch capacity

**Classification:** KEEP decided by owner (32 touches).

**Code locations:** `SAPP_MAX_TOUCHPOINTS`, `sapp_event.touches` and native touch converters.

**Planned slice:** none; retain the current behavior.

Keep 32 touch points (`675b946a`) through native event cleanup and later work.
The audit's optional eight-touch rollback is canceled. Overflow/changed-finger
validation remains part of native input conversion, not a new arbitrary cap.

### Logger routing and startup/exit diagnostics (#265, #266)

**Classification:** KEEP essential.

**Code locations:** `_sapp_tc_log`, per-platform `_SAPP_*` log macros, `sapp_desc.logger`, `sapp_run` error/unwind paths and Android `ANativeActivity_onCreate`.

**Planned slice:** none authorized; retain diagnostic routing while singleton helpers are shared.

Fork diagnostics use the installed sokol logger so startup errors and their
exit results reach TrussC's log file (`6ff926e7`, `7a981f98`, `c9b009a1`,
`212fcde2`, startup `e9e4ef71`). Without a callback they retain stderr fallback;
Android uses logcat before/without the descriptor because stderr is unavailable.
The audit's logger-policy simplification is not an approved behavior rollback.
Prefer shared upstream-shaped helpers only when those failure routes remain.

### RGB10A2 surfaces and glue translation

**Classification:** KEEP essential.

**Code locations:** `SAPP_PIXELFORMAT_RGB10A2`, `sapp_color_format`, Metal layer/MSAA texture creation, Win32 swapchain creation/resize; `sokol_glue.h` (`_sglue_to_sgpixelformat` RGB10A2 case, `Modified by tettou771`).

**Planned slice:** none; retain the current behavior.

RGB10A2 reduces 10-bit-display banding at BGRA8's 32-bit bandwidth. Metal
(macOS/iOS layer and MSAA) uses `MTLPixelFormatRGB10A2Unorm`; D3D11 swapchain,
MSAA and resize use `DXGI_FORMAT_R10G10B10A2_UNORM`. `sapp_color_format()`
returns the added `sapp_pixel_format` value `SAPP_PIXELFORMAT_RGB10A2`; WebGL stays unchanged. Glue's sole local
patch maps it to `SG_PIXELFORMAT_RGB10A2`. Historical tettou771/core-import
`f7810df0`, graduation and #713 `3961fa0f`; output precision and R4 vertex
precision address different problems.

### Growable drop/clipboard storage and native transfer ownership (#239, #1023, #866, #878)

**Classification:** KEEP decided by owner (R1 growth); KEEP essential (protocol/input bounds and async ownership).

**Code locations:** `_sapp_tc_clipboard_text`, `_sapp_tc_dropped_paths`, `_sapp_tc_x11_serve_selection_request`, `_sapp_tc_x11_receive_incr`, `_sapp_tc_x11_parse_dropped_files_list`; `_sapp_tc_js_add_clipboard_listener`, `_sapp_tc_emsc_free`, `sapp_tc_html5_get_dropped_file_size64`, `_SAPP_TC_MAX_DROP_CONTENT_SIZE`, `_SAPP_TC_MAX_DROP_READERS`; `_sapp_tc_mac_create_window_ex` file-drop registration.

**Planned slice:** none; retain the current behavior.

R1 replaces `sapp_desc::max_dropped_files`, `max_dropped_file_path_length` and
`clipboard_size` with `std::string`/`vector` growth, without replacement caps,
settings API, preallocated slots or OOM recovery/retry machinery.

| Path/history | Contract and reason |
|---|---|
| Desktop/Web drops | Retain all paths; Win32 queries UTF-16 length (`DragQueryFileW`) then UTF-8 conversion size; X11 chunks URI properties and grows decoded paths, including INCR. |
| Clipboard | Actual-content growth on desktop/Web paste/copy and internal iOS/Android clipboard. Win32 queries conversion lengths; X11 supports full properties/INCR both ways. Web uses heap UTF-8 instead of fixed WASM stack. |
| Boundary follow-up 1 | Normal C++ allocation failure applies. Win32 window-procedure boundary logs `bad_alloc` drop/event/clipboard Errors; direct clipboard calls propagate it. Web catches/returns allocation status, then JS raises OOM Error after C++ unwinds and frees text in `finally`. Win32 `GlobalAlloc` failure logs Error/returns instead of throwing from C API. |
| Heap export follow-up 2 | Web frees paste/drop text via exported `_sapp_tc_emsc_free`, avoiding `_free` abort when free is not exported (no ASYNCIFY/FETCH, e.g. `webDropSize`). |
| X11 TARGETS #1023 | Advertise `{TARGETS, UTF8_STRING}` per ICCCM; not TIMESTAMP (would require acquisition-time tracking). Shared GLX/EGL code. |
| macOS #239 D-min | Register file URLs on every content view, including secondaries; existing handler routes to its own receiver, with unchanged rejection behavior. |
| Web #866/#878 security bounds | Check full 64-bit file size before allocation: four readers × 256 MiB = at most 1 GiB pending content. Cancel readers and owned callbacks/heap bridges on teardown; validate size/type/UTF conversion. Separate from uncapped paths/clipboard. |

Anchor: `test_drop_clipboard_unbounded.py` (production X11/Xvfb and Win32/Web seams).

### Pre-run DPI queries (#841)

**Classification:** REVERT (planned).

**Code locations:** `sapp_dpi_scale` in all six platform sections (macOS, Win32, shared X11 GLX/EGL, iOS, Android, Web).

**Planned slice:** R7 DPI reversion at all six sites, together with TrussC getDpiScale/windowDimensions.

Current code returns native screen DPI on macOS and 1.0 fallback on Win32,
shared X11, iOS, Android and Web before initialization. #841 added the singleton
fallback (`58290fff`) because headless DPI 0 made every font size share a cache
key. The old note described X11/EGL as a separate implementation; GLX/EGL now
share one site. The owner chose the #841 “one rule” at the TrussC source:
headless (no window) DPI = 1.0; a windowed app before its window exists returns 0.
Remove the sokol pre-run overrides together, without losing the headless font fix.

### macOS borderless key/main windows

**Classification:** KEEP essential.

**Code locations:** `_sapp_tc_window` (`canBecomeKeyWindow`, `canBecomeMainWindow`).

**Planned slice:** none; retain the current behavior.

A borderless NSWindow answers NO to `canBecomeKeyWindow`, so it never got
keyboard input (ESC in a clicked borderless window closed another window).
Every window is now created as `_sapp_tc_window`, an NSWindow subclass that
returns YES from `canBecomeKeyWindow` and `canBecomeMainWindow`. Titled windows
already returned YES, so decorated windows behave as before.

### macOS first activating click

**Classification:** KEEP essential.

**Code locations:** `_sapp_tc_view` (`acceptsFirstMouse:`).

**Planned slice:** none; retain the current behavior.

`_sapp_tc_view` answers YES to `acceptsFirstMouse:`, so the click that activates
a window also reaches the app, as on Windows and Linux (upstream sokol_app and
GLFW do the same). This covers clicks between the app's own windows (a palette
click picks a color at once) and the click that brings the app back from
another app.

### macOS readable secondary drawables (#879)

**Classification:** KEEP essential.

**Code locations:** `_sapp_tc_mac_create_window_ex` (`framebufferOnly = NO`, `[TrussC] captureWindow()` marker).

**Planned slice:** none; retain the current behavior.

- Secondary-window `CAMetalLayer`s now set `framebufferOnly = NO`, like the
  main window and iOS. Window capture blits from the drawable texture, which
  Metal does not allow for a framebuffer-only texture (validation aborts with
  "sourceTexture must not be a framebufferOnly texture").

### macOS file-open requests (#1061)

**Classification:** MOVE to TrussC (planned).

**Code locations:** `application:openURLs:`, `application:openFiles:`; `tcFilesOpened.h` include (`[TrussC #1061]`).

**Planned slice:** R7 macOS file-open move, leaving a minimal delegate-to-TrussC callback.

Delegate URL/legacy file callbacks forward file URLs to Runtime's process-level
filesOpened delivery: queue launch requests through launch-App setup, then
deliver to all listeners. OS/memory/container path bounds match file drops;
no shell or content reads. R7 moves filtering/processing and the framework-header
dependency behind a minimal callback, preserving delivery (audit rollback canceled).

### Win32 executable window icons (#1387)

**Classification:** MOVE to TrussC (planned).

**Code locations:** `_sapp_tc_win32_create_native_window`, `class_icon`, `class_icon_small`, `[TrussC] Match the exe resource` and owned-icon cleanup markers.

**Planned slice:** R7 Win32 icon move: WM_SETICON in the TrussC bind step, identical behavior.

The shared main/secondary window class uses `WNDCLASSEXW` and loads `IDI_ICON1`,
matching the icon resource generated by core CMake. Big and small icons are
loaded separately with `LoadImageW` at their system metrics, without the shared
resource-name cache. Owned images are destroyed after window/class teardown.
Each falls back to `IDI_WINLOGO` when the executable has no icon resource.

### Win32 console UTF-8 input/output (#754)

**Classification:** MOVE to TrussC (planned).

**Code locations:** `_sapp_tc_win32_init_console`, `_sapp_tc_win32_restore_console`, `console_utf8`; TrussC.h `ConsoleCPCtrlGuard`.

**Planned slice:** R7 Win32 console move, identical behavior including independent restoration.

Save `orig_output_codepage`/`orig_input_codepage`, set output then input to UTF-8,
and restore each independently only if its set succeeded; descriptor comments
carry this contract. Host-only `TrussC.h` `ConsoleCPCtrlGuard` also saves both
for Ctrl+C/Ctrl+Break/console close and one `atexit` hook. Its destructor restores
before disarming fallback: redundant after normal sokol restore, essential when
an escaping `sapp_run()` exception is caught. `abort()`, `TerminateProcess` and
external kills cannot restore. Input remains `std::getline(std::cin)`.

### Win32 keep-screen-on power commands (#1041)

**Classification:** MOVE to TrussC (planned).

**Code locations:** `sapp_tc_win32_set_keep_screen_on`, `_sapp_tc_win32_keep_screen_on`, WM_SYSCOMMAND (`[TrussC #1041]`).

**Planned slice:** R7 Win32 power move: TrussC already calls SetThreadExecutionState; drop the sokol flag, retain upstream fullscreen screensaver block.

The Windows-only `sapp_tc_win32_set_keep_screen_on` seam stores one process-wide
flag, updated on the host main thread alongside `SetThreadExecutionState` and
cleared by the existing disable/normal-cleanup path. The `WM_SYSCOMMAND` handler
refuses `SC_SCREENSAVE` and `SC_MONITORPOWER` when that flag is set or any app
window is fullscreen. This applies to every TrussC HWND. Windows does not ask
TrussC when another app is in front, so screen-saver suppression has that limit.
The existing fullscreen policy is unchanged.

### D3D11 maximum frame latency (#1447)

**Classification:** KEEP decided by owner (2026-11-12).

**Code locations:** `sapp_desc::max_frame_latency`, `sapp_tc_window_desc::max_frame_latency`, `_sapp_tc_win32_create_main_window`, `_sapp_tc_d3d11_create_swapchain`, `_sapp_tc_d3d11_resize`.

**Planned slice:** None; preserve this per-window setting on fork updates.

Both descriptors carry the Windows D3D11 maximum frame latency. Zero selects
2; 1–16 is accepted, other values warn on each creation and use 2. TrussC's
`WindowSettings::setMaxFrameLatency` warns on each invalid call and stores 2.
Each waitable swapchain applies its own value with `SetMaximumFrameLatency`.
Creation validates the latency before allocating `clamp(latency + 1, 2, 16)`
back buffers, including the non-waitable fallback. The extra buffer avoids
blocking Present when the latency waitable signals with queued frames still
in flight. `ResizeBuffers(0, ...)` preserves that count on resize.
The default permits CPU/GPU overlap; 1 minimizes input latency. Other backends
ignore the field. Held-credit deadlines stay unchanged. After MsgWait, the
Windows loop polls the other admitted waitables once (never the signal already
consumed), so a first swapchain with spare capacity cannot starve another ready
display. Every tick still requires that window's own signal or held-credit deadline.

Verification: production-body swapchain fixture, Win32 pacing harness,
Windows cross-target syntax check; real 60/120 Hz and two-display checks required.

### D3D11 borrowed views (#910)

**Classification:** KEEP essential.

**Code locations:** `sapp_tc_window_d3d11_render_view`, `sapp_tc_window_d3d11_resolve_view`, `sapp_tc_window_d3d11_depth_stencil_view`.

**Planned slice:** none; retain the current behavior.

The three accessors return borrowed existing views outside native ticks too;
valid until that window resizes/dies, without acquire/retain. This enables lazy
secondary capture during foreign-window execution. Metal secondary drawable
acquisition still requires its native tick.

### D3D11 device loss (#258)

**Classification:** KEEP essential.

**Code locations:** `util/sokol_d3d11_device_loss.h`, `SAPP_EVENTTYPE_TC_DEVICE_LOST`, `sapp_event.device_lost_reason`, `_sapp_tc_win32_tick` and Present/ResizeBuffers classification.

**Planned slice:** none; retain the current behavior.

Main/secondary/occlusion-test Present and ResizeBuffers classify only
DEVICE_REMOVED/DEVICE_RESET, not other errors/statuses. First shared-device loss
latches before callbacks, logs HRESULT/GetDeviceRemovedReason, and delivers
SAPP_EVENTTYPE_TC_DEVICE_LOST plus reason to the main callback once.
`events().deviceLost` cancellation continues callbacks; default logs Error/exits 1.
After loss use timer pacing, no dead waitables, present, resize or resource recreation.
First tick still sizes/resizes before init. Pre-init loss logs/latches its reason,
then dispatches immediately after init and before first frame (default exit skips
it), clearing pending state before dispatch to prevent reentrant duplication.

### X11 shared/idle GL context (#239, #821, #910)

**Classification:** KEEP essential.

**Code locations:** `_sapp_tc_x11_make_current`, `sapp_tc_gl_activate_idle`, `sapp_tc_gl_ensure_context`, `sapp_tc_gl_save`, `sapp_tc_gl_restore`, `sapp_tc_gl_make_current`.

**Planned slice:** none; retain the current behavior.

`sapp_tc_gl_activate_idle()` reuses the drawable created with the hidden X11
window; creating a second EGL surface for that window fails with EGL_BAD_ALLOC.
`_sapp_tc_x11_make_current(nullptr)` selects this idle drawable. Native close
selects the closing window before callbacks. Host-turn and cleanup entry, plus
shared queue and maintenance work, ensure a context is current before GL work,
selecting idle only when EGL/GLX reports no current context. This avoids idle
surface switches every frame. Window teardown and runtime shutdown still force
idle activation at disposal boundaries. Other backends keep the
internal ensure-context seam as a no-op, like idle activation.

### iOS orientation, immersive view and drawable dimensions

**Classification:** KEEP decided by owner (orientation/immersive); KEEP essential (actual dimensions).

**Code locations:** `_sapp_tc_ios_view_ctrl`, `_sapp_tc_ios_immersive_mode`, `sapp_tc_ios_set_supported_orientations`, `_sapp_tc_ios_update_dimensions`, `_sapp_tc_ios_mtl_update_framebuffer_dimensions`.

**Planned slice:** none; retain the current behavior.

| Feature | Contract and reason |
|---|---|
| Runtime orientation | `_sapp_tc_ios_view_ctrl` replaces UIViewController; `supportedInterfaceOrientations` reads iOS state's `supported_orientations` (default `UIInterfaceOrientationMaskAll`). `sapp_tc_ios_set_supported_orientations()` updates it, calling `setNeedsUpdateOfSupportedInterfaceOrientations` on iOS 16+. |
| Immersive | Non-static `_sapp_tc_ios_immersive_mode` remains accessible to `tcPlatform_ios.mm`; view-controller `prefersStatusBarHidden`/`prefersHomeIndicatorAutoHidden` hide status bar/home indicator. |
| Dimensions | `_sapp_tc_ios_update_dimensions()` uses `_sapp_tc.ios.view.bounds` (screen fallback below 1.0), passing `view_rect` instead of `screen_rect`; screen bounds can lag layout. `_sapp_tc_ios_mtl_update_framebuffer_dimensions()` reads `layer.drawableSize` into `framebuffer_width`/`framebuffer_height` so `sapp_width()`/`sapp_height()` match the pass and scissors cannot exceed it. |

Retain single-window UIWindowScene/CADisplayLink, P4 `f3ac1c8f` Metal swapchain
factoring and 10-bit/capture adjustments; orientation/immersive rollback canceled.

### iOS accepted process exit (#1304)

**Classification:** REVERT (planned).

**Code locations:** `_sapp_tc_ios_frame` (`[TrussC #1304] Finish the accepted quit`).

**Planned slice:** R7 iOS exitApp move/reversion.

[TrussC #1304] After a frame returns with an accepted quit, run the existing
cleanup callback before releasing iOS native state and shared backend state,
matching `applicationWillTerminate`. Then call `exit` with the requested process
code, so programmatic quitting completes instead of leaving the process alive.

This is the current patch, not the intended future iOS policy. Remove it in
R7; TrussC `exitApp` on iOS must log “iOS apps cannot quit themselves” on every
call and do nothing else. Normal native termination cleanup remains.

### Android BACK consumption (removed; R7 hook completed early)

**Classification:** REMOVED by owner decision B (2026-11-15); upstream b633722
Back and programmatic quit ported into the standalone fork.

**Code locations:** `_sapp_tc_android_key_event`, `_sapp_tc_android_app_event`,
`_sapp_tc_android_loop`, `_sapp_tc_android_should_update`; Runtime's window event
translation, `CoreEvents::backPressed`, `BackPressedEventArgs`.

**Planned slice:** none; R7 Back hook completed early with the approved API.

The former `[TrussC tettou771]` patch consumed every Back key to avoid destroying
EGL when screen pinning blocks Activity finish. It is removed: non-canceled Back
key-up now sends `SAPP_EVENTTYPE_ANDROID_BACK`. Unconsumed Back posts through a
reverse pipe to the UI looper, which calls `Activity.moveTaskToBack(true)` via JNI.
The native key is handled in either case so NativeActivity cannot finish the
Activity as its fallback. All supported Android versions background the task.
The main-thread TrussC listener consumes only when `BackPressedEventArgs::cancel`
is true. Home/Recents require Android kiosk configuration, not this hook.

Android quit flags are now active: `sapp_request_quit` delivers cancellable
QUIT_REQUESTED; `sapp_quit` orders shutdown without another query. Runtime's
`exitApp` already sets the request and resolves `exitRequested` at its safe point,
then orders native quit. Both Choreographer and fallback loops process the flags,
stop frame delivery after ordering, and call shutdown once while waiting for
Activity destruction. DESTROY uses the existing app-thread message/condition
handshake and orders cleanup without a cancellable quit query. After window loss,
a 1×1 pbuffer binds the existing EGL context for cleanup before UI-thread exit;
the EGL config supports both window and pbuffer surfaces. Cleanup-called gating
prevents duplicate cleanup on destruction. The API 36 predictive-Back manifest requirement and the current
API 35 template are documented in the en/ja/ko reference source.

### Android default framebuffer stencil (2026-11-17)

**Classification:** KEEP decided by owner (Android screen stencil).

**Code locations:** `_sapp_tc_android_init_egl`, Android `sapp_depth_format`
(`// [TrussC] Android screen stencil`, `// [TrussC] Report the chosen Android EGL attachment`).

**Planned slice:** none; retain the current behavior.

Deliberately diverge from upstream sokol_app's Android depth-16/stencil-0
request: prefer depth-24/stencil-8, then the closest available stencil >= 8
configuration, then the old depth-16/stencil-0 selection.
Keep window and pbuffer support for cleanup. Warn through the existing Android
sokol logger if the chosen config has no stencil. The Android depth-format
query reports DEPTH_STENCIL only when the selected EGL config has stencil,
otherwise DEPTH; existing environment/swapchain translation and screen
RenderTarget metadata consume that value without a new fork API.

### Android display density

**Classification:** KEEP decided by owner (density/160).

**Code locations:** `<android/configuration.h>`, `_sapp_tc_android_update_dimensions` (`[TrussC] Use actual display density`).

**Planned slice:** none; retain the current behavior.

Use `AConfiguration_getDensity()` (`<android/configuration.h>`) / 160 mdpi
for `sapp_dpi_scale()`, matching macOS/Windows; fall back to framebuffer/window
ratio if unavailable. The audit's DPI-ratio rollback is canceled. This post-init
rule is separate from pre-run DPI. Retain NativeActivity/Choreographer poll
fallback and app-thread lifecycle (P5, logging #265 `f615e9f2`).

### Web canvas keyboard focus

**Classification:** MOVE to TrussC (planned).

**Code locations:** `_sapp_tc_emsc_register_eventhandlers`, `_sapp_tc_emsc_unregister_eventhandlers` (`Modified by tettou771` keyboard markers).

**Planned slice:** R7 Web canvas key filtering move, identical behavior.

Register/unregister keydown/up/press on `_sapp_tc.html5_canvas_selector` instead
of `EMSCRIPTEN_EVENT_TARGET_WINDOW`, letting neighboring page controls (e.g.
TrussSketch's Monaco editor) handle their keys independently. Canvas needs
`tabindex` for focus; R7 moves filtering to the TrussC/Web host.

### Web tab resume rebase (#996)

**Classification:** MOVE to TrussC (planned).

**Code locations:** `_sapp_tc_emsc_visibility_cb`, visibilitychange registration/unregistration, `SAPP_EVENTTYPE_SUSPENDED` / `SAPP_EVENTTYPE_RESUMED` delivery.

**Planned slice:** R7 Web tab-resume timing move, identical behavior.

Visibility changes arrive while rAF is paused and rebase the shared scheduler
before the next tick (`e312f473`). Move that processing to TrussC without losing
resume behavior or inventing a browser event framework. WebGPU async device and
surface initialization, WebGL context setup and inherited lifecycle remain with
the upstream-shaped backend; skip-present belongs to source admission.

### Singleton support/API duplication

**Classification:** KEEP essential.

**Code locations:** copies of `_sapp_tc_timing_update` / other timing helpers, `_sapp_tc_desc_defaults`, `_sapp_tc_init_state`, `_sapp_tc_call_init`, `_sapp_tc_call_event`, `sapp_get_environment`, `sapp_acquire_swapchain` in iOS/Android/Web; unsupported-platform API stubs.

**Planned slice:** independent singleton timing/default/allocation deduplication first; shared API/bridge wrappers after event 1–2.

P3/P4/P5 copied the singleton support and public layer into three mutually
exclusive native sections. Restore one upstream-shaped singleton layer while
keeping local native adapters, required state and compatibility semantics.
The audit's whole-header census found up to 1,608 normalized redundant lines;
this is a ceiling, not a promised deletion. Prune impossible branches/private
helpers only with reachability proof; exported JavaScript bridges are live.
Device gates belong to those later implementation slices: iOS, Android,
WebGL2/WebGPU, plus desktop compile/link isolation. This ledger changes no layer.

**Implemented helper slice (sokol cleanup):** iOS/Android/Web now follow upstream's
shared clock/timing/state/helper layout above the platform implementations,
guarded out of every desktop backend. One timing type and the five
`_sapp_tc_timing_*` functions, `_sapp_tc_desc_defaults`, `_sapp_tc_clear`,
`_sapp_tc_malloc`, `_sapp_tc_malloc_clear`, `_sapp_tc_free`,
`_sapp_tc_roundf_gzero`, `_sapp_tc_strcpy_range` and `_sapp_tc_strcpy` replace
three identical copies each. The identical `_sapp_tc_int64_muldiv` helper is
also shared by the two native singleton clocks (excluded on Web). Platform
clock adapters and state remain selected per platform; defaults retain their
existing backend conditionals. Public API, init/event/callback bridges and
desktop multiwindow code are unchanged.

### Unused window geometry/sample-count wrappers

**Classification:** DELETE unused (planned).

**Code locations:** `sapp_window_width`, `sapp_window_height`, `sapp_window_sample_count` declarations, desktop implementations and iOS/Android/Web/unsupported stubs.

**Planned slice:** R5 wrapper retirement; coordinate event 3a to avoid renaming retired symbols.

The owner approved deleting exactly these three unused wrappers without
aliases. Keep framebuffer/DPI/native handle and other live metadata accessors;
remove each retired declaration and every reachable definition together.

## sokol_gfx.h

Patched upstream ca779ed copy; use the three-way process below. The usage
comment's example include is back to upstream's `sokol_app.h` (owner 12/10, when the
app layer moved to `tc/app/backend/tc_app.h`), so it is no longer a carried change.

### Upstream update ca779ed (2026-12-13)

Three-way merge from 55481695 (2026-12-07) to ca779ed (2026-12-12).
All carried modifications in the previous update table remain. All apply cleanly
except the Metal helper relocation and empty-frame commit, reconciled manually:
move the fork's bounded/failure-aware acquire/ensure helper and upstream blit
helpers before setup/discard, retain transactional uniform growth in place,
and reuse ensure once before finishing blits and presenting managed drawables.
Every existing marker and attribution is retained; no carried feature is removed.

Upstream #1676 now acquires a frame permit before transient buffer/image writes
and submits pending work before shutdown waits. The fork uses its existing
ensure helper at those new call sites. #332/#599 already protected empty-frame
uniform rotation; that overlap is retained with #270's bounded acquisition and
#821/#864/#910 presentation semantics. No framework-side hazard workaround was
removed. sokol_glue.h, sokol_log.h, util/sokol_gl_tc.h's upstream base, and the
addon sokol_imgui.h base advance to ca779ed without content changes because
their upstream files are byte-identical. Shader descriptors and generated shader
interfaces are unchanged; sokol-shdc stays at 2428a421.

Small app follow-ups in `tc/app/backend/tc_app.h`: upstream e8cd2e0 maps Win32
scan code 0x056 to WORLD_1; 3b4a74d corrects Web Quote to APOSTROPHE and adds
IntlBackslash as WORLD_1. Linux
already maps LSGT to WORLD_1 (6092e31), and Win32's per-window CHAR decoder
already accepts low surrogate 0xDC00 (23e112b). macOS/iOS build with ARC;
non-ARC fixes are inapplicable. Existing display-link invalidation, single
EAGLContext creation, and cursor restore-before-destroy paths are retained.
Upstream 454507e moves
iOS valid state before makeKeyAndVisible so its synchronous callbacks see a
ready backend.
KEY_UP/DOWN char_code changes require an owner decision and are not ported.
Full candidate dispositions and device checks are in the update REPORT.md.

### Upstream update 55481695 (2026-12-10)

Three-way merge from 93aa187b (2026-11-10) to 55481695 (2026-12-07).
Every existing attribution and `[TrussC]` marker is retained. No carried
feature became unnecessary in this update; previously absorbed fixes below
remain absorbed. Other vendor files, including the standalone app fork and
Vulkan host helper, are unchanged.

| Carried modification | Merge status |
|---|---|
| Fork include spelling (`sokol_app_tc.h`) | Clean. Dropped later on 12/10: the comment is back to upstream. |
| Whole-attachment resolve/scissor #861/#870 | Clean; upstream-equivalent scissor fix stays upstream; shared local helper retained. |
| iOS BC textures #645 | Manual: keep new DEPTH16/DEPTH32F mappings and capability setup beside the existing BC availability guards. |
| Metal continuation store actions #191/#713 | Clean. |
| Metal synchronous mid-frame flush #270 | Clean. |
| Metal uniform growth #859/#946 | Clean; preserve per-slot skip-draw failure handling. |
| Metal upload-only synchronization #332/#599 | Clean. |
| Target completion, capture prefixes and managed presentation #821/#864/#910 | Clean. |
| Reserved GL swapchain destination #821/#864 | Clean; planned retirement remains separate. |
| Mesa V3D resolve flush/Notice #858 | Clean. |
| WebGPU checked uniform growth #859/#863/#1097/#1101 | Clean. |
| WebGPU bind-group failure handling #863/#1097/#713 | Clean; upstream valid-only cache insertion/discard remains absorbed. |
| Vulkan unsigned limit clamps | Clean; new upstream still casts before clamping, so retain all five clamps. |
| Dynamic stencil reference #1512 part 2a | Clean, including Vulkan pipeline dynamic state. |
| Per-draw stencil references #1512 part 2b | Manual: retain upstream's `base_instance` spelling and factor the existing draw assertion into `_sg_tc_check_stencil_ref`, called by both direct and new indirect draws. |

The pinned sokol-shdc remains at 2428a421: shader descriptors are source
compatible; generated headers are checked by the Linux builds. New depth
formats precede BC1 in the enum; TrussC uses symbolic formats, not serialized
ordinals. Its color-only Texture switches and pipeline/cache keys need no
new cases. Current TrussC callers use direct draw/dispatch, color clears use
normalized/float attachments, and texture-only binding validation is now fixed
upstream. Detailed compatibility and platform verification results are in the
update report.

Upstream also changes a default-action color clear from gray (RGB 0.5) to
black (RGB 0). TrussC's window, Fbo and fixed color passes select explicit
load actions and clear values; compute and depth-only passes have no color
clear. Raw Sokol callers leaving the color action at its default inherit the
new black clear.

Upstream sokol_app now enables supported `drawIndirectFirstInstance` during
Vulkan device creation. Our host does not enable it. Current direct draws use
base instance zero, so this update requires no host change. A future indirect
draw user must keep base instance zero unless the host enables the feature;
there is no TrussC API for enabling that Vulkan device feature yet. Gfx queries
physical support, not the host's enabled feature set, so its reported capability
alone is insufficient. Porting app changes is outside this update.

### Whole-attachment MSAA resolve and scissor (#861/#870)

**Classification:** KEEP essential.

**Code locations:** `_sg_gl_begin_resolve`, `_sg_gl_end_render_pass`, `_sg_gl_reset_state_cache`.

**Planned slice:** none; retain the current behavior.

`glBlitFramebuffer` obeys draw scissor, so resolving a clipped draw must disable
`GL_SCISSOR_TEST` for all full-extent color resolves, then restore enabled before
GLES invalidation, leaving the rectangle intact. No-resolve passes leave enable
state alone. `_sg_gl_cache_t` does not cache enable; `_sg_gl_reset_state_cache`
always enables it. V3D flush still precedes the first resolve. Readbacks use
unclipped `glReadPixels`; Fbo version copies/mips use full destination scissors.
Upstream `37e21167` absorbed the #861/#870 fix at e7a48ed6 (#713); the shared
helper still serves V3D and the reserved destination hook (R5).
Anchor: `allCoreTests msaaResolveScissor --gpu-check` (regression on `ca0568bd`).

### iOS BC texture support (#645)

**Classification:** KEEP decided by owner (iOS BC).

**Code locations:** `_sg_mtl_pixel_format`, `_sg_mtl_init_caps` (`[TrussC] BC` / `Enable BC on iOS` markers).

**Planned slice:** none; retain the current behavior.

Allow HAP on BC-capable iOS GPUs (trussc-mac #645 experiment): map BC1–BC7
under `@available(iOS 16.4, *)`, keeping 16.3 targets warning-free; register
sampling/filtering only when `supportsBCTextureCompression` is true. macOS BC
and iOS ETC/ASTC stay unchanged. trusscli's iOS preset defaults to 16.4; devices
without BC retain the existing HAP load failure. Local patch, no upstream PR planned.

### Metal swapchain continuation store actions (#191, #713)

**Classification:** KEEP essential.

**Code locations:** `_sg_mtl_begin_render_pass` (`Modified by tettou771`, depth/stencil store markers).

**Planned slice:** none; retain the current behavior.

Resumed swapchain passes use `SG_LOADACTION_LOAD` after Fbo/shadow/reflection work (#191);
upstream MSAA `MultisampleResolve` and depth/stencil `DontCare` lose that content.
In `_sg_mtl_begin_render_pass`, `RenderTarget::beginPass()` sets `action->depth.store_action == SG_STOREACTION_STORE`; this hint
selects `MTLStoreActionStoreAndMultisampleResolve` for MSAA color. Honor depth
and `action->stencil.store_action` via `_sg_mtl_store_action()` (#713 r2); resumable Fbo
and swapchain passes store/load stencil, initial passes keep configured clear.
This preserves masks across nested Fbo drawing and immediate `Texture::loadData()`.
Unhinted/default-DONTCARE passes retain upstream behavior. GL/WebGPU already
honor these actions; D3D11 only clears for CLEAR and retains storage at pass end.

### Metal synchronous mid-frame flush (#270)

**Classification:** KEEP essential.

**Code locations:** `sg_tc_mtl_flush`, `_sg_mtl_ensure_command_buffer`, `_sg_mtl_acquire_command_buffer`.

**Planned slice:** none; retain the current behavior.

Synchronous macOS/iOS Fbo readback must keep the frame, sgl recording and partial
swapchain unpresented. Between passes, `sg_tc_mtl_flush()` submits/waits for the
current buffer, clears it and lazily enqueues the next after the readback blit;
other backends provide a no-op with the same precondition.

- No commit listeners, `frame_index` advancement, deferred collection, uniform-slot
  rotation or offset/base reset; later uniforms append with normal growth/retirement.
- Reuse #599's ensure/acquire and unconditional final commit. Each sokol buffer
  acquires/releases one semaphore permit; flush waits for it and prior queue work,
  preventing later-frame uniform overwrite. Never signal manually; the separate
  synchronous readback blit is outside sokol's semaphore.
- Neither unmanaged pending drawables nor managed owner records present on flush;
  [managed presentation](#target-completion-capture-prefixes-and-managed-presentation-821864910)
  owns their completion contract.

`platform/metal/tcFboReadback.h` (#641) parks the swapchain and resumes LOAD/store
after its same-queue blit. Byte reads reject non-RGBA8 before touching render
state; `copyTo()`/`save()` stay synchronous. Anchors: `mtlFlush`, `fboReadback --gpu-check`;
Mac display/Metal validation and post-implementation review remain required.

### Metal uniform buffer growth (#859/#946)

**Classification:** KEEP decided by owner (R2).

**Code locations:** `_sg_mtl_resize_uniform_buffer`, `_sg_mtl_grow_uniform_buffer`, `_sg_mtl_apply_uniforms`, `_sg_mtl_begin_pass`, `METAL_UNIFORM_BUFFER_GROWN`.

**Planned slice:** none; retain the current behavior.

Upstream fixes `sg_desc.uniform_buffer_size` at `sg_setup()` (4 MiB, ~8k draws);
overflow `SOKOL_ASSERT` disappears in release, silently corrupting uniforms. R2 growth makes
`RuntimeSettings::reserveUniformBuffer` an optimization, not a correctness need.

- `_sg_mtl_grow_uniform_buffer()` doubles the current rotate slot, defers old
  storage release, resets `cur_ub_offset` and logs `METAL_UNIFORM_BUFFER_GROWN`
  (added to `_SG_LOGITEM_XMACRO`).
  `_sg_mtl_apply_uniforms()` checks before copying. First pass catches up smaller
  rotate slots to `ub_size` after acquiring their semaphore. `<stdio.h>` supplies log snprintf.
- Pending-draw correction #859 binds buffer/offset only to the uploaded vertex,
  fragment or compute block. No blanket zero bindings at pass start/growth:
  earlier blocks retain their generation through repeated growth/prefix submits,
  using existing deferred release without copying or a new pool policy.
- `_sg_mtl_resize_uniform_buffer()` allocates before retirement/replacement.
  Allocation/retirement-slot failure preserves storage/cursors and rejects the
  draw/catch-up pass with buffer-creation Error. Checked doubling/aligned int
  arithmetic (`<limits.h>`) rejects unrepresentable uploads before writes;
  successful growth is Info (TrussC Notice, #1473); upload statistics remain.
- 93aa187b scopes skip-draw state by pipeline, bindings and uniform slot (#1644).
  Both local size/allocation failure paths now call `_sg_skipdraw_set_ub(ub_slot)`: a
  draw stays suppressed until that slot uploads successfully or the pipeline is
  reapplied. Correcting a different slot cannot clear the failed slot. Successful
  growth still uploads/binds the requested block and does not suppress the draw.

Anchors: `metalUniformGrowth` (PBR raster replay, compute/rollback wrapper),
`test_backend.py` (production Objective-C mocks, not native pixels/lifetime).
Air `MTL_DEBUG_LAYER=1` and base/head render-regression checks remain required.
WebGPU owns its separate growth entry; Vulkan uniforms remain upstream.

### Metal upload-only synchronization (#332/#599)

**Classification:** KEEP essential.

**Code locations:** `_sg_mtl_acquire_command_buffer`, `_sg_mtl_ensure_command_buffer`, `_sg_mtl_commit` (`[TrussC modification]`).

**Planned slice:** none; retain the current behavior.

Offscreen/upload-only ticks still end frames (#332): commit must enter the
in-flight semaphore before rotating uniforms or collecting resources.
`_sg_mtl_ensure_command_buffer()` shares first-pass creation/wait/completion
signal with `_sg_mtl_commit()`, which unconditionally ensures/commits even
without a pass or after #270 flush. Existing pass buffers/permits are reused;
retained/unretained-reference settings stay respected. Present unmanaged
`pending_drawables` and ready managed drawables once between ensure/commit; unready owners survive
foreign commits, and acquisition never depends on either list. Only real commit
collects, rotates/resets uniforms and advances the frame; flush does none of them.

### Target completion, capture prefixes and managed presentation (#821/#864/#910)

**Classification:** KEEP essential.

**Code locations:** `sg_tc_submit_prefix`, `sg_tc_mtl_command_buffer`, `sg_tc_mtl_register_drawable`, `sg_tc_mtl_authorize_drawable`, `sg_tc_mtl_cancel_drawables`, `_sg_mtl_end_pass`, `_sg_mtl_commit`; `util/sokol_gl_tc.h` (`sgl_tc_context_target_owned`, `sgl_tc_context_complete`, `sgl_tc_context_dependencies`).

**Planned slice:** none; retain the current behavior.

These `[TrussC]` functions (plus `sapp_tc_gl_make_current`) are internal framework
seams, not app API or upstream replacements. Reapplied at e7a48ed6 with prefix
submission and synchronous flush; flush, prefix and capture-buffer access finish
any open upstream blit encoder, sharing timed acquisition/final commit.

- `sgl_tc_context_target_owned()` selects explicit CPU completion: device commits
  invalidate upload epoch/cache; `sgl_tc_context_complete()` rewinds only its
  argument. Pool return/teardown complete their own contexts; ordinary sokol-gl
  retains auto-rewind. `sgl_tc_context_dependencies()` visits unconsumed pipeline,
  view and sampler references for host retirement, including shader/image dependencies.
- Metal registration retains drawable/depth/MSAA generations with stable owner ID,
  generation and frame serial, preserving saved swapchains across resize/foreign
  commits. Parking/end-pass leaves records unready; only final owner completion
  authorizes that exact frame. Stale/duplicate authorization fails. Commit presents
  ready records once; unready survive; close/discard cancels owner records.
  Unmanaged drawables retain automatic end-pass/commit behavior.
- End-pass completion retains immutable attachments through native completion,
  even after cancellation with unretained-reference buffers. Completion threads
  never touch mutable owner records; registration/authorization/cancellation/
  scheduling stay on the renderer thread.
- `sg_tc_submit_prefix()` requires no open pass; no presentation, listeners,
  frame advancement or uniform/stream rotation. Metal preserves uniform slot/
  offset and next buffer takes its normal permit; GL uses `glFlush`, D3D11 Flush.
  Synchronous capture parks the pass then submits. Async Metal staging encodes
  its blit through `sg_tc_mtl_command_buffer()` and submits before source overwrite.
  `sg_tc_mtl_flush()` remains synchronous between-pass Fbo submission.
- #884 capture acquisition bounds the shared semaphore wait to ten seconds.
  macOS synchronous window capture also bounds completion to ten seconds, owns
  late results and leaves the pass parked on failure instead of retrying throttle.
- GLX nested-window execution restores the drawable with `sapp_tc_gl_make_current()`;
  the host parks outgoing passes and resumes incoming attachments with LOAD.

Part 1 installed no completed-frame snapshot/per-window shadow allocation.
`windowCaptureSource`/`finishWindowCaptureSource` and `shadowStorageForWindow`
remain host interfaces; owner retired Q2's snapshot reservation, so no future copy
is promised. Existing capture sources/presentation-time limits remain. Later
implementation checks require native Metal/API, Win32 debug-layer and Pi V3D pixels.

### Reserved GL swapchain destination hook (#821/#864)

**Classification:** DELETE unused (planned).

**Code locations:** `sg_tc_gl_resolve_swapchain`, `_sg_gl_end_render_pass` (`snapshot_source`, `snapshot_destination`), `_sg_gl_begin_resolve`.

**Planned slice:** R5 GL Q2 snapshot hook retirement.

`sg_tc_gl_resolve_swapchain()` supplies an explicit end-pass resolve destination,
sharing V3D detection/Notice/pre-first-resolve flush and full-extent scissor
handling. It restores READ/DRAW bindings and source read buffer; no separate
platform resolve/`glFinish`. No snapshot/shadow allocation was installed.
R5 deletes the unused function and Q2 destination branch, restoring upstream's
end-render-pass signature. Ordinary attachment/scissor/V3D resolves, prefix
submission, managed Metal drawables and live capture seams belong to their entries.

### Mesa V3D pre-resolve flush and activation Notice (#858)

**Classification:** KEEP decided by owner (V3D flush).

**Code locations:** `_sg_gl_setup_backend` (`Native Pi 5` renderer-prefix marker), `_sg_gl_begin_resolve`, `_sg_gl_backend_t.v3d_resolve_flush`, `_SG_GL_FUNCS`, `TRUSSC_GL_V3D_RESOLVE_FLUSH`; tcGlobal.cpp `internal::sokolLog`.

**Planned slice:** no current removal slice; conditional future V3D removal only at the stated Mesa baseline.

keep for now; remove once Mesa < 25.1.5 is legacy on supported Raspberry Pi OS

Owner-supplied Pi 5 / Raspberry Pi OS trixie evidence: Mesa 25.0.7-2+rpt4,
V3D 7.1.10.2 still needs the flush; this slice performed no version/device probe.
Exact `GL_RENDERER` prefix `V3D ` (space included) enables native `V3D 4.2` /
`V3D 7.1.10.2`, excluding wrapped names such as
`zink Vulkan 1.3(V3D 4.2.14.0 (MESA_V3DV))`. Each resolving raster pass calls
`glFlush()` once before its first resolve regardless of draws/load actions;
all blits execute, no-resolve passes add no flush.

Win32's desktop-GL loader adds `glGetString`/`glFlush` to `_SG_GL_FUNCS` and
`GL_RENDERER` (`0x1F01`); generated pointers use existing WGL/opengl32 lookup.
Other paths use platform headers. Historical #858 round-2 checks covered Win32,
GLX/EGL, both Android header branches and Emscripten; macOS GL was source/API only.
The activation log `SG_LOGITEM_TRUSSC_GL_V3D_RESOLVE_FLUSH` maps through
`internal::sokolLog` to one RenderTarget Notice per process, including reinit
(atomic in tcGlobal.cpp). The bridge supplies the exact release-build message;
other informational items stay Verbose. No query API, header-inline mutable
state or Mesa version check.

### WebGPU checked uniform growth (#859/#863, slimmed #1097/#1101)

**Classification:** KEEP decided by owner (R2).

**Code locations:** `_sg_wgpu_uniform_reserve`, `_sg_wgpu_uniform_retire_groups`, `_sg_wgpu_uniform_bindgroup`, `_sg_wgpu_uniform_fail`, `ub_generation`, `WGPU_UNIFORM_BUFFER_GROWN`, `WGPU_UNIFORM_UPLOAD_FAILED`.

**Planned slice:** none; retain the current behavior.

R2 retains transactional storage growth and generation-based uniform groups;
e7a48ed6 retains upstream `d556445a`'s compact `bgl_index` mapping for sparse
slots, while TrussC snapshots binding numbers for each generation.

- `_sg_wgpu_uniform_reserve()` checks wide arithmetic, device limit and uint32
  dynamic offsets before CPU/GPU allocation. Keep 64 KiB binding extent/device
  alignment (WebGPU 256 bytes); TrussC starts at 1 MiB, explicit reserves apply.
- Growth copies staging without moving block offsets, uploads the old recorded
  prefix, then releases its backend reference without destroying retired buffers.
  Encoders/commands/groups retain resources through queue completion. Retire
  old groups (idle shaders too), lazily replace by generation; split-stage draws
  retain valid offsets into copied data.
- Synchronous allocation failure leaves storage unchanged; one Error suppresses
  uploads/draws/dispatches until commit, with next-frame retry. One
  `WGPU_UNIFORM_BUFFER_GROWN` Info (TrussC Notice, #1473) per backend init; `WGPU_UNIFORM_UPLOAD_FAILED`
  is the other added `sg_log_item`. No Metal/Vulkan/API change.
- #1097/#1101, owner 2026-10-29: asynchronous OOM/validation uses WebGPU reporting;
  no error scopes, per-generation callbacks or last-good fallback. Non-null error
  buffers/groups can drop/corrupt a frame; current storage persists without recovery.

Anchor: `webgpuUniformGrowth` Release browser raster/compute pixels and console
verdict (`run.py --build`); native production mock uses installed emdawn headers
for growth/prefix/generation/retention and synchronous failure checks.

### WebGPU bind-group failure handling (#863/#1097/#713)

**Classification:** KEEP essential.

**Code locations:** `_sg_wgpu_create_bindgroup`, `_sg_wgpu_bindgroups_cache_t`, `_sg_wgpu_apply_bindings`, `bindgroup_error_logged`.

**Planned slice:** none; retain the current behavior.

Upstream `6a7d3ee7` absorbed valid-only insertion and FAILED-group discard;
residual local behavior is cache-disabled valid-only draw suppression and
once-only `bindgroup_error_logged`. Default direct-mapped cache is 1024 slots
(`Bound (cache)`): never cache null, release failed native pool slots, evict
normal collisions without Warning/loss counter. Representation/device arithmetic
bounds and `Bound` annotations remain with this feature.

### Vulkan unsigned limit clamps (2026-11-24)

**Classification:** KEEP until upstream; upstream fix candidate (upstream issue in progress).

**Code locations:** `_sg_vk_init_caps` (`[TrussC fork] Clamp in unsigned` marker).

**Planned slice:** drop when upstream clamps these limits in unsigned.

`_sg_vk_init_caps` cast five `VkPhysicalDeviceLimits` fields to `int` before
clamping them with `_sg_min`: maxVertexInputAttributes, maxFragmentOutputAttachments,
maxPerStageDescriptorSampledImages, maxPerStageDescriptorStorageBuffers and
maxPerStageDescriptorStorageImages. A driver that reports `UINT32_MAX` (AMD Radeon
iGPU on Windows reports it for the per-stage descriptor limits) turned into `-1`,
so every shader failed `SHADERDESC_TOO_MANY_*` and pipelines failed validation.
The fork clamps in `uint32_t` against the `SG_MAX_*` constant and casts the
result. Upstream 3833b018 still has the same three per-stage lines. The plain
image-size casts and the WebGPU init's equivalent lines are left as they are
(real values are far below `INT_MAX`; rare-case rule).
Anchor: Windows AMD iGPU run of `core/tests/vulkanSingleWindow` (8 modes).

### Core integration and pool configuration (not vendor patches)

Integration context, not vendor-header deltas: ShaderStream uploads each flush
before binding a dedicated transient buffer pair, then selects another pair.
Persistent Texture/atlas updates stage through `sg_copy_buffer_to_image`, parking/
resuming passes and consuming lazy window prefixes before copy. The once-per-frame
image update guard is removed; WebGPU GPU buffers/256-byte row padding order copies
between encoded draws (upstream CPU staging uses QueueWriteTexture before submit).
Check signed buffer-size/row/slice bounds before allocation; immutable mips are
contiguous mip-major data. Addon Q3/Q4 migration is complete (see its linked ledger).

`tcGlobal.cpp` `activeGraphicsPools`/`sg_desc` supply configurable fixed setup
budgets: default shader/pipeline 1024 each (upstream 32/64), buffer/image/view/
sampler 10000; no post-setup growth. Integration sgl context reserve 64 differs
from standalone initial 8.

## util/sokol_gl_tc.h (forked from upstream util/sokol_gl.h)

### Write-transient flush buffers and layer upload reuse (#713 Q1)

**Classification:** KEEP essential.

**Code locations:** `_sgl_prepare_flush_buffer`, `_sgl_draw`, `_sgl_release_gpu_buffers`, `flush_buffers`, `upload_*` cache (`[TrussC fork]`).

**Planned slice:** none; retain the current behavior.

Multiple flushes per device frame (Fbo suspend/resume, layers, rewind) need
separate write-transient storage for changed vertices. Per-context pools grow
and reuse after `sg_commit()`; sokol renames in-flight storage. Context reset
keeps the device-frame cursor; release/destruction frees the pool. Unchanged
layers share `upload_*` cache, avoiding N-layers × V-vertices allocation.
Buffers grow to CPU capacity at offset zero, bounded by `INT_MAX / sizeof(_sgl_vertex_t)`;
if doubling exceeds it, use the representable requested count. Prior flush contents
survive the device frame. Depth-NONE pipelines disable writes/compare ALWAYS for
upstream validation (core target pipelines do likewise).
Anchors: `sglLayerUpload`, `shaderStreamOverflow`, `textureUploadGuard --gpu-check`.

### CPU vertex/uniform/command growth

**Classification:** KEEP decided by owner (R2).

**Code locations:** `_sgl_checked_capacity`, `_sgl_next_vertex`, `_sgl_next_uniform`, `_sgl_next_command`, `_sgl_prepare_flush_buffer`, `_SGL_DEFAULT_MAX_VERTICES`, `_SGL_DEFAULT_MAX_COMMANDS`.

**Planned slice:** none; retain the current behavior.

Double CPU vertex/uniform/command capacity on overflow, preventing dropped
rendering. Resize an unused GPU flush-pool slot to CPU vertex capacity as needed;
sokol retains old backend storage through in-flight work. Metal starts at
128 vertices/64 commands; non-Metal at 64K/16K; all retain growth.

Allocation failure or a single flush over `INT_MAX` bytes drops the frame's
sokol_gl drawing. TrussC reports this at Warning once per window context until
a clean frame re-arms the warning. The former overflow-triggered ×4 initial
budget increase and deferred global context rebuild have been removed (#1473);
R2 buffer growth and initial context sizing remain unchanged.
Flush-slot replacement destroys the old buffer before allocating its replacement so a full sg buffer pool can still recover (#1473).

### Float vertex colors

**Classification:** KEEP decided by owner (R4).

**Code locations:** `_sgl_vertex_t.rgba`, `_sgl_context_t.rgba`, `_sgl_init_pipeline`, `sgl_c*` color setters.

**Planned slice:** none; retain the current behavior.

R4 uses `float[4]` in vertex/context rgba and `SG_VERTEXFORMAT_FLOAT4` instead
of `uint32_t`/`SG_VERTEXFORMAT_UBYTE4N`: 1/255 quantization prevented smooth trail/afterimage fade to zero.
Color setters (`sgl_c*f/c*b/c1i`) store floats directly; `_sgl_pack_rgbab()` /
`_sgl_pack_rgbaf()` were removed. Vertices grow 28→40 bytes (~1.4×), preserving
values above 1.0 for float Fbos. Packed-color rollback is canceled.

### Context pool growth and pipeline failure safety (#317, #1512)

**Classification:** KEEP decided by owner (R2 growth); KEEP essential (pipeline/invalid-ID safety).

**Code locations:** `_sgl_grow_context_pool`, `_sgl_try_malloc`, `_sgl_try_malloc_clear`, `_sgl_alloc_context`, `_sgl_make_pipeline`, `_sgl_init_pipeline`, `_sgl_draw`, `_SGL_DEFAULT_CONTEXT_POOL_SIZE`.

**Planned slice:** none; retain the current behavior.

Pool/allocation failure returns id 0 for existing caller handling; R2 doubles
contexts as it does buffers. The original all-or-nothing child creation was
replaced by the owner-approved lazy primitive creation below (#1512).
`_sgl_draw()` still skips id-0 commands
(recorded with invalid/destroyed pipeline) before `sg_apply_pipeline()`.

`_sgl_grow_context_pool()` doubles array/bookkeeping up to `_SGL_MAX_POOL_SIZE - 1`,
relooks up `_sgl.cur_ctx` (contexts are ID-referenced) and logs old/new sizes via
`SGL_LOGITEM_CONTEXT_POOL_GROWN` at Info (TrussC Notice, #1473), `_sgl_log_msg()`/snprintf (`<stdio.h>`).
Fallible temporary allocations roll back, preserving old pool/current context;
creation returns 0 so TrussC can warn once without retry. Initial reserve grew
4→8 for default/secondary/Fbo contexts. The adjacent fixed ~13 KB matrix-stack /
~100 KB pool estimate is historical: #331 made stacks dynamic, not fixed budgets.
Anchor: `core/tests/sglPoolLimits`.

### Growable matrix stacks (#331)

**Classification:** KEEP decided by owner (R2).

**Code locations:** `sgl_push_matrix`, `_sgl_context_t.matrix_stack`, `_sgl_destroy_context`, `sgl_tc_reset_matrix_stacks`.

**Planned slice:** none; retain the current behavior.

Each context owns a heap array per matrix mode, starting with only the base
identity matrix. `sgl_push_matrix()` doubles its mode's capacity as needed,
copies the live matrices through the configured allocator; growth is silent.
Context destruction frees all three arrays. No fixed nesting limit
remains; underflow is unchanged. Allocation/representable-capacity failure
keeps the existing stack and reports out of memory plus `stack_overflow`.
The fixed pipeline stack still uses `stack_overflow`, so that public flag stays.
The shared screen/Fbo warning now describes dropped draws and these remaining
causes; target completion already reports and clears Fbo context errors.

### Explicit custom shader layouts (#869)

**Classification:** KEEP decided by owner (R4).

**Code locations:** `_sgl_init_pipeline` (`[TrussC] Custom shaders` marker), `_sgl_vertex_t`.

**Planned slice:** none; retain the current behavior.

Preserve caller `sg_pipeline_desc.layout` when a custom shader supplies valid
`layout.attrs[0].format`; no new field/API. Built-in shader/context defaults and
custom shaders without explicit layout retain pos/uv/float-color/psize layout.
Explicit layouts describe the existing sgl buffer; TrussC premult/coverage use
attributes 0–2, stride 40, omitting unused point-size declarations on every backend
to avoid GL warnings. Anchor: `sglVertexLayout`; native GLCORE/GLES3 warning/pixel
and render-regression checks cover rendering.

### sgl rewind/reset/release/ensure seams

**Classification:** KEEP essential (live context seams); DELETE unused (planned) for sgl_tc_draw_rewind only.

**Code locations:** `sgl_tc_draw_rewind`, `sgl_tc_context_draw_rewind`, `sgl_tc_context_has_pending_draws`, `sgl_tc_context_reset`, `sgl_tc_context_release_buffers`, `sgl_tc_context_ensure_buffers`, `sgl_tc_reset_matrix_stacks`, `_sgl_draw_rewind`, `_sgl_reset_buffers`.

**Planned slice:** R5 deletes only the unused all-layer wrapper; other seams remain.

TrussC additions, absent upstream:

| Function | Purpose |
|---|---|
| `sgl_tc_draw_rewind()` | R5 unused all-layer wrapper. Historically flushed all layers and dirtied matrices/uniforms for same-frame Fbo suspend/resume; context-specific rewind now supplies that live use. |
| `sgl_tc_context_draw_rewind(ctx)` | Rewind that context only. |
| `sgl_tc_context_has_pending_draws(ctx)` | Query unconsumed recording. |
| `sgl_tc_context_reset(ctx)` | Reset counters; externally test-only but retained, outside R5. |
| `sgl_tc_context_release_buffers(ctx)` | Release idle CPU/GPU buffers, retaining context shell/pipelines. |
| `sgl_tc_context_ensure_buffers(ctx)` | Allocate after release before drawing; no-op if allocated. |
| `sgl_tc_reset_matrix_stacks()` | Reset current context stacks at `present()` (#232) and `Fbo::beginInternal()` (#327), preventing unpopped pushes carrying into the next frame/pass. |

Context rewind/completion/release/ensure are live target-management seams;
[managed presentation](#target-completion-capture-prefixes-and-managed-presentation-821864910)
owns completion/dependency visitation. Only the all-layer wrapper is retired.

## Superseded and moved history

Historical reasons/owners; use the introductory preservation policy.

- **CGBitmapInfo** (`d16a7231`): former `_sapp_macos_set_dock_tile` cast CGImageAlphaInfo/CGImageByteOrderInfo before OR, avoiding C++20 `-Wdeprecated-enum-enum-conversion`. Gone; current NSBitmapImageRep is `sapp_bind_mouse_cursor_image`, not Dock conversion.
- **SetForegroundWindow:** already moved to `tcPlatform.h`/macOS, Windows and Linux bringWindowToFront; historical `trussc::` is now `tc`.
- **Fixed clipboard/path/count slots:** [R1 growth](#growable-dropclipboard-storage-and-native-transfer-ownership-239-1023-866-878) owns removed capacities/obsolete diagnostics.
- **Session freeze/layered ending:** [native close/quit](#native-close-quit-and-async-dialog-preflight-239-266-1117) owns #239 C2/C3 / `020692e4` and retained reverse ending.
- **Append uploads (L10):** [Q1 flush pools](#write-transient-flush-buffers-and-layer-upload-reuse-713-q1) replace append storage, preserving changed-upload isolation/layer reuse.
- **GL scissor absorption:** [whole-attachment resolves](#whole-attachment-msaa-resolve-and-scissor-861870) owns upstream `37e21167` and residual helper users.
- **WebGPU valid-only/FAILED absorption:** [bind-group failure handling](#webgpu-bind-group-failure-handling-8631097713) owns upstream `6a7d3ee7` and residual behavior.
- **sapp_get_swapchain/SBGRA8:** [compatibility sync](#upstream-environmentswapchain-compatibility-713-q5q6q7) owns renamed APIs/formats/depth; [integration](#core-integration-and-pool-configuration-not-vendor-patches) owns completed core/addon write/copy migration.
- **sgl_tc_get_texture (#1386 1b):** owner-confirmed removal; TrussC texturing restoration is a separate product choice.
- G1–G11/K9/L10 label the descriptive entries above. #858 numerical validation belongs in its implementation PR, not this ledger slice's results.

## How to Update Sokol

For patched copies (`sokol_gfx.h`, `sokol_glue.h`, `util/sokol_gl_tc.h`,
`addons/tcxImGui/src/sokol_imgui.h`), use a three-way merge into scratch output.
Do not overwrite them and reconstruct local patches manually.

`sokol_app_tc.h` stays a permanent fork. Review upstream improvements selectively
against native equivalents and the feature invariants above. Singleton sharing
does not make it an automatic three-way target. Keep its original lineage and
compatibility-sync revision separate from each patched copy's upstream base.

### App cherry-pick map

The ranges below identify the **historical vendored `sokol_app.h`** used by the
graduation notes (14,602 lines, including then-current TC patches), retrievable
locally with `git show '7a1347e2^:core/include/sokol/sokol_app.h'`. They are search
coordinates, not ranges in e7a48ed6 or current upstream. Locate the same upstream
symbols in the intended revision, compare behavior, then apply to the current
TC anchors below; never transplant an entire rewritten desktop section.
All TC anchors are in `sokol_app_tc.h` unless a path is specified. Singleton
helpers/public APIs currently repeat in iOS/Android/Web: check each live copy.

| Historical source range / concern | Current TC section / anchors |
|---|---|
| 4–2269 public docs/types/declarations | `SOKOL_APP_INCLUDED` compatibility block plus fork declarations; actual supported enums/API and Q10 naming policy above override inherited prose. |
| 2314–2552 platform selection/includes | Native `__APPLE__`/`_WIN32`/Linux/Android/Emscripten sections; preserve ObjC++/Metal and GLES3/NO_ENTRY guards, backend header order and Linux GL_GLEXT_PROTOTYPES. |
| 2554–2711 clock/timing; 3298–3660 state/defaults/callbacks | iOS/Android/Web `_sapp_tc_timestamp_*`, `_sapp_tc_timing_*`, `_sapp_tc_desc_defaults`, `_sapp_tc_init_state`, `_sapp_tc_frame`; desktop native timing/init/send adapters. |
| 2790–2823 macOS state; 5056–5252 Metal layer/textures/timing | `_sapp_tc_window_t`, app device; `_sapp_tc_ensure_swapchain_textures`, `_sapp_tc_mac_drawable`, `_sapp_tc_mac_update_dimensions`, `_sapp_tc_mac_select_source`. |
| 5359–5551 macOS keytable/bootstrap; 5553–5945 helpers/app delegate | `_sapp_tc_translate_key`, `sapp_run`, `_sapp_tc_mods`, `_sapp_tc_apply_cursor`, `_sapp_tc_app_delegate`; current Runtime quit/session preflight replaces old sole-window termination. |
| 5947–6353 macOS window delegate/view input | `_sapp_tc_win_delegate`, `_sapp_tc_window`, `_sapp_tc_view`; per-window close, visibility/fullscreen and event conversion. |
| 8328–8470 Win32 UTF/keytable | `_sapp_tc_win32_utf8_to_wide`, `_sapp_tc_translate_key`, `_sapp_tc_win32_mods`; retain 9-bit physical scancode indexing. |
| 8477–8766 D3D11 setup/targets/present | `_sapp_tc_d3d11_create_device`, `_sapp_tc_d3d11_create_swapchain`, `_sapp_tc_d3d11_create_render_targets`, `_sapp_tc_d3d11_resize`, `_sapp_tc_win32_swap`; shared device/per-window flip targets replace old vtable/singleton model. |
| 9080–9570 Win32 dimensions/cursor/input/frame | `_sapp_tc_win32_update_dimensions`, `_sapp_tc_win32_apply_cursor`, `_sapp_tc_win32_*_event`, `_sapp_tc_win32_tick`; pacing is waitable-credit admission, not old Present-driven spin. |
| 9570–9853 WndProc/window creation | `_sapp_tc_wndproc_impl`, `_sapp_tc_win32_create_native_window`; keep tick-coalesced resize and current close/session ownership. |
| 9871–10304 Win32 console/DPI/clipboard/run | `_sapp_tc_win32_init_console`, `_sapp_tc_win32_init_dpi`, `sapp_set_clipboard_string`, `sapp_get_clipboard_string`, `sapp_run`; native per-window DPI and growable conversion replace old fixed storage. |
| 11050–11882 X11 keysym table; 11884–12317 extensions/keys/DPI | `_sapp_tc_x11_keysymtab`, `_sapp_tc_x11_init_extensions`, `_sapp_tc_x11_init_keytable`, `_sapp_tc_x11_query_system_dpi`. |
| 12319–12579 GLX renderer | `_sapp_tc_glx_choose_fbconfig`, `_sapp_tc_glx_create_context`, `_sapp_tc_x11_set_swapinterval`, `_sapp_tc_x11_make_current`; linked GLX core entry points replace dlopen; extensions still use glXGetProcAddressARB. |
| 12581–13685 X11 helpers/window/input/selection dispatch | `_sapp_tc_x11_create_window`, `_sapp_tc_x11_process_event`, `_sapp_tc_x11_*_event`, `_sapp_tc_x11_serve_selection_request`; shared GLX/EGL runtime, visibility reconciliation and growable INCR transfers. |
| 13687–13816 X11 EGL renderer | `_sapp_tc_egl_init`, `_sapp_tc_x11_create_surface`, `_sapp_tc_x11_resize_surface`; shared context plus per-window EGL surfaces replaces the former single-window Pi path. |
| 13818–13957 Linux frame/run | `_sapp_tc_x11_tick`, `_sapp_tc_x11_run_loop`, `sapp_run`; movable pacer/follower intervals and poll deadlines replace unconditional main-window blocking swap. |
| 2827–2879 iOS interfaces/state; 6367–6932 native body | `_sapp_tc_ios_t`, `_sapp_tc_ios_mtl_*`, `_sapp_tc_ios_frame`, `_sapp_tc_ios_touch_event`, `_sapp_tc_scene_delegate`, `_sapp_tc_textfield_dlg`, `_sapp_tc_ios_view_ctrl`; Metal branch only. |
| 3027–3074 Android state; 10319–11038 native body | `_sapp_tc_android_t`, `_sapp_tc_android_*`, exported `ANativeActivity_onCreate`; retain platform/android/sokol_impl.cpp's sokol_main bridge and both frame-loop paths. |
| 2720–2733 WGPU state; 3827–4271 device/surface/async chain | Web `_sapp_tc_wgpu_t`, `_sapp_tc_wgpu_*`; preserve async init_done gating and unavailable-swapchain propagation. |
| 2881–2887 Web state; 6945–7505 JS shims/C bridges | `_sapp_tc_emsc_t`, `_sapp_tc_js_*`, KEEPALIVE `_sapp_tc_emsc_*`, EM_JS_DEPS; names cross the JS/C boundary and cannot be treated as unused private helpers. |
| 7507–8110 Web resize/input/keymap/WebGL/run | `_sapp_tc_emsc_size_changed`, `_sapp_tc_emsc_*_cb`, `_sapp_tc_emsc_keymap`, `_sapp_tc_emsc_run`, `_sapp_tc_emsc_frame_animation_loop`; retain canvas keys and visibilitychange resume rebase. |
| 13941–14601 public implementations | Each native section's `sapp_*` definitions/reachable stubs, plus shared tail `sapp_tc_window_*` metadata/visibility; acquire_swapchain and current format names replace historical get_swapchain/SBGRA8. |

### Recommended: three-way merge for patched copies

Use local checkouts only. Stage BASE from the recorded upstream revision, OURS
from the current TrussC copy, THEIRS from the intended local upstream checkout:

```bash
# Run from TrussC; set the local upstream checkout and this file's base.
sokol_clone=/path/to/local/sokol
base_sha=ca779ed
merge_dir=$(mktemp -d)
git -C "$sokol_clone" show "${base_sha}:sokol_glue.h" > "$merge_dir/BASE.h"
cp "$sokol_clone/sokol_glue.h" "$merge_dir/THEIRS.h"
cp core/include/sokol/sokol_glue.h "$merge_dir/OURS.h"

# Conflicts appear as <<<<<<< / ======= / >>>>>>> in the scratch result.
# Plain merge-file works on Git 2.43 (which rejects --diff-algorithm).
# On newer Git, optionally add --diff-algorithm=histogram.
git merge-file -p "$merge_dir/OURS.h" "$merge_dir/BASE.h" "$merge_dir/THEIRS.h" > "$merge_dir/MERGED.h"

# Resolve and check every affected feature before copying back.
cp "$merge_dir/MERGED.h" core/include/sokol/sokol_glue.h
```

Repeat for `sokol_gfx.h`; for `util/sokol_gl_tc.h` use upstream
`util/sokol_gl.h` as BASE/THEIRS. The addon copy uses upstream
`util/sokol_imgui.h` and its own linked modification ledger.

Resolve complete marked feature blocks using the introductory preservation
policy and each entry's conditional gates. When a slice lands, update its entry
and retain its historical reason to prevent reapplication.

### Direct overwrite and post-merge checks

Only unmodified headers such as `sokol_log.h` may be overwritten directly.
After updating:

1. Record the upstream base separately for each file actually migrated; update
   app's compatibility revision only for a deliberate sync, preserving lineage.
2. Record absorbed upstream behavior and the residual local delta. Search
   `rg -n 'tettou771|Modified by|\[TrussC' core/include/sokol` to review complete
   affected blocks; preserve every existing attribution/marker.
3. Run affected feature tests, every tools test and the four native-window
   contract commands, comparing failures with origin/main. Recheck definitions
   for every new/renamed Runtime/TrussC.h sapp call on all reachable platforms.
4. Perform the implementation slice's native checks: macOS/Metal, Win32 D3D11,
   X11 GLX, Raspberry Pi EGL/V3D, iOS, Android and WebGL2/WebGPU as affected.
   Source/mocked tests do not substitute for required device/SDK verification.
5. Regenerate checked API outputs using the repository workflow; use strict
   reference validation if api-reference.toml changed.

## Author

All modifications by tettou771

## Pipeline pool usage diagnostics (#1512 part 0)

Owner-approved fork change: `sgl_tc_query_pipeline_pool()` returns occupied and
capacity counts from the existing free-slot queue (zeros outside sgl lifetime).
Upstream sgl exposes no pool usage query. TrussC samples this accessor and
upstream `sg_query_stats()` at its pipeline creation/destruction sites to report
the fuller pool. Part 0 adds no trace hooks, descriptor callbacks, per-platform
implementation changes, allocation, reclamation or frame polling. Part 1 below
adds the lazy child creation callback; the pool query semantics are unchanged.

## Extra flush buffer sizing (#1525)

[TrussC fork] `_sgl_prepare_flush_buffer()` sizes extra per-flush vertex
buffers to the upload's next power of two, capped at the existing full buffer
capacity (including the signed backend size limit). The initial slot retains
its existing capacity. An undersized slot is destroyed and recreated when
selected in a later device frame; every changed upload still selects a distinct
slot until `sg_commit()`, and unchanged layer draws retain their upload cache.
Uniforms use the existing command storage and need no extra buffer allocation.
Idle trimming is omitted to keep this change confined to allocation sizing;
extra slots retain their peak size until context release/destruction.

Regression coverage: `sglLayerUpload` checks capped allocation sizes, growth,
reuse and distinct slots; `sglFlushBuffers --gpu-check` checks pixels across
many growing flushes and subsequent device frames.

## Dynamic stencil reference (#1512, part 2a)

Owner-approved `[TrussC fork]` extension `sg_apply_stencil_ref(uint8_t)` in
`sokol_gfx.h`. Inside a render pass, after applying a valid pipeline, it overrides
that pipeline's stencil reference until the next `sg_apply_pipeline` or end of
pass. Stencil-disabled pipelines ignore it. Invalid calls report validation
errors in debug and do nothing in release. No TrussC public API or caller changes.

GL/GLES sets both faces using the bound pipeline's comparisons/read mask and
updates the actual cached reference; GL and Metal invalidate their pipeline
identity caches so reapplying the same pipeline restores its own reference.
Metal uses the current render encoder, D3D11 reuses the bound depth-stencil
state, WebGPU sets the render-pass reference, and dummy does nothing. Vulkan
adds dynamic stencil reference to every graphics pipeline and sets both faces
on override and pipeline application. Backend helpers and Vulkan integration
carry `[TrussC fork]` markers; remove this extension if upstream supplies an
equivalent. Coverage: `stencilRef` display readback and `stencilRefValidation`
debug/release dummy tests.

## Lazy sokol_gl primitive pipelines (#1512, part 1)

**Classification:** KEEP decided by owner (2026-11-16).

**Code locations:** `_sgl_pipeline_t.desc`, `_sgl_init_pipeline`,
`_sgl_get_pipeline`, `sgl_end`, `_sgl_destroy_pipeline` (`[TrussC]` markers),
`sgl_desc_t.pipeline_created` (`[TrussC fork]`); TrussC installs the callback
in `sglSetupDescriptor()`.

Store the patched descriptor (including an owned copy of its debug label) in
an sgl pipeline. Resolve each SG primitive child on first recording use; quads
resolve to the triangle child. A triangle-only pipeline uses one SG slot instead
of five. Unused children have invalid IDs and are never destroyed. A failed child
logs the existing `MAKE_PIPELINE_FAILED` error, frees any FAILED SG handle, and
skips only that draw; other children remain valid and the next use retries.
Recording, merging, replay and dependency visits retain concrete SG handles.
The optional `sgl_desc_t.pipeline_created` callback (`[TrussC fork]`) runs
once after each lazy child creation attempt, after failure logging and cleanup.
TrussC installs `samplePipelinePools` to observe successful allocations at the
50%/80% thresholds; cached children do not call it. Keeping the callback after
the SGL failure log preserves the single exhaustion Error.
The framework retains equal sg/sgl pool capacities and the public default 1024;
there is no eviction or upstream issue. Tests: `sglPoolLimits`, `sglVertexLayout`,
and the unchanged display suite / renderRegression pixel comparison.

## Borderless client size (#1639)

[TrussC] `sapp_desc._tc_borderless` and `_sapp_tc_normalize_main_window`
forward launch decorations to the shared desktop constructors before mapping.
Runtime decoration changes preserve the current client size: X11 queues one
`XResizeWindow` request after the Motif property change, Win32 adjusts the outer
rectangle for the new style at the current DPI, and macOS restores the content
size after changing the style mask. Existing fullscreen deferral is retained.
X11 snapshots the windowed client size at the decoration request and uses it on fullscreen exit, without sampling the WM's intermediate restore geometry.
Borderless macOS creation uses the runtime decoration helper before showing main and sub-windows, preserving native fullscreen resizing.
Tests: `runtimeSettings` and `.github/scripts/tests/test_window_decoration.py`.

## Per-draw stencil references (#1512, part 2b)

[TrussC fork] `sgl_tc_stencil_ref(uint8_t)` supplies CPU recording state per
context. Draw commands snapshot the enabled flag and reference from the lazy
parent descriptor/current override; changed references prevent merging. Replay
tracks references locally and reapplies after pipeline switches, including the
first command of every replay. Only `_tc_dynamic_ref` pipelines consume the
override. Opted-out sgl pipelines retain their baked references even after
framework loads and stack pops. Lazy primitive children remain unchanged.

[TrussC fork] `sg_stencil_state._tc_dynamic_ref` is an internal descriptor opt-in
for TrussC's cached pipelines: debug builds assert at the common draw submission
that a reference was explicitly applied since the last pipeline application.
Direct sokol users and fixed Fbo round-trip pipelines keep their baked contract.
`sg_apply_stencil_ref` acknowledges equal values for this check but avoids backend
dispatch; `sg_frame_stats.num_set_stencil_ref` counts actual dynamic changes.
Non-stencil calls return before this bookkeeping. TrussC's pipeline keys and
all selection shortcuts exclude the value; cached pipelines use reference zero.
Deferred Shader/glyph/PBR/point records retain the semantic value. Stencil clear
also shares a zero-ref pipeline and applies its value explicitly. The eight
fixed FboStencil writes/reads keep intentional baked refs (one bit / zero).
The LUT addon, Linux NV12 draw, and shared ImGui pipeline adapter apply the current
target's reference immediately after selecting their pipeline.

Tests: `sglStencilRef` checks splitting, capture, raw/replay/pass ordering,
redundant changes, direct caller compatibility and the omission assertion.
Mixed framework/user recording and replay in both orders preserve dynamic 17
and baked 61 through pipeline loads and pops.
`stencilDesc --gpu-check` adds 255-mask sgl/Shader readbacks and constant pipeline
counts; the existing path matrix covers all ordinary non-zero stencil draws.
That matrix includes LUT color grading, synthetic NV12 textures on Linux, and
independent ImGui contexts, with distinct nonzero refs for each submission path.

## Android update-only background ticks (#1594)

`_sapp_tc_android_t::background_tick` and Android-only
`sapp_tc_android_set_background_tick` store an optional app-thread callback.
`_sapp_tc_android_should_background_update` admits it only after initialization,
while visible frames are unavailable, before cleanup/quit.
`_sapp_tc_android_background_update` delivers one callback without EGL/GL.
`_sapp_tc_android_loop` uses a 16 ms timed looper poll in that state, including
handoff from the legacy fallback poll; a monotonic deadline also ticks when
sensor/input events prevent a timeout. Foreground Choreographer is unchanged.
Android `sapp_tc_window_occluded` also reports a missing EGL surface as hidden.
No pbuffer or GPU support is added to background updates. The TrussC callback
skips GPU queues/readbacks; app updates must avoid all GPU work while hidden.


## Transparent window creation (#1738, 2026-12-08)

`WindowSettings::setTransparent` feeds the existing `sapp_desc.alpha` and Web
`html5.premultiplied_alpha` inputs. The existing WebGL2 context attributes and
WebGPU premultiplied surface selection are unchanged. Opaque defaults remain.
`sapp_tc_window_desc.transparent` and `_sapp_tc_normalize_main_window` carry the
creation-time request independently for main and secondary macOS windows.
`_sapp_tc_mac_apply_decoration` sets a requested transparent NSWindow non-opaque
with a clear background after either decoration path; its Metal layer is also
non-opaque. Opaque borderless windows retain the Tahoe black-corner workaround.
The native corner clipping and shadow policy are unchanged (decorated shadow
on, borderless shadow off). `framebufferOnly = NO` remains for captureWindow.
No gfx/GL blend factors, capture paths, runtime transparency API or click-through
behavior change. Other platforms warn per requested window and stay opaque.
Transparent macOS main windows use BGRA8 for Metal alpha compositing; opaque main windows keep RGB10A2.

## Per-window Windows IME (#1742, step 1)

The TrussC-owned Windows record and wndproc handle IMM composition snapshots,
caret/candidate positioning in client pixels, and context association toggles.
`util/sokol_win32_ime.h` owns that boundary; `util/sokol_ime.h` validates UTF-16,
cursor, attributes and clauses without OS dependencies. Marked text uses a
synchronous private event payload. System commits retain WM_IME_CHAR → WM_CHAR;
Inline consumes STARTCOMPOSITION/COMPOSITION and reads GCS_RESULTSTR into the same
character delivery helper, suppressing WM_IME_CHAR forwarding to avoid duplicates.
Focus loss lets Windows commit without an IMM call during deactivation; disable
and teardown still cancel. Inline also clears ISC_SHOWUICOMPOSITIONWINDOW.
Context associations
are borrowed and restored with ImmAssociateContextEx; input mode is never changed.
Core links imm32. Other native backends and upstream sokol_app.h remain unchanged.

## Vulkan readback prototype (#1722, 2026-12-10)

- `sokol_gfx.h`: additive `sg_tc_vk_readback` records caller-owned transfers
  between passes, preparing/restoring a sokol image or buffer's tracked access;
  zero handles admit a native swapchain transfer. `sg_tc_vk_flush` submits and
  waits for the stream/render prefix without presenting, notifying listeners,
  advancing the frame, resetting ring offsets or rotating the frame slot.
  Restarted command buffers rebind the same descriptor buffer. These are
  framework seams; application code continues to use Fbo/StorageBuffer/capture.
- One backend flag records consumption of the binary acquire semaphore by a
  prefix. The ordinary submit skips that wait when consumed, still signals the
  presentation semaphore, and commit clears the flag. Backend discard submits
  any prefix reopened while dropping an async request before waiting idle.
- TrussC owns staging buffers/memory, mapping and noncoherent invalidation,
  image/buffer copy commands, swapchain layout restoration, format conversion,
  commit-listener fences and existing async-queue request lifetime. The host fork
  requests optional swapchain `TRANSFER_SRC`, exposing capability for graceful
  capture failure on surfaces that do not support it. Linux and Windows share
  the adapters; Windows execution and physical GPU checks remain necessary.
- Carry surface: declarations, `_sg_vk_backend_t`, regular submit, discard,
  commit, and one additive implementation block. Keep all #1722 BEGIN/END
  markers together; no other carried sections or markers are replaced.

- Integration on main (2026-12-18): the six marked `sokol_gfx.h` edits replay
  unchanged (+108/-3) on the ca779ed base from #1848. The shared Vulkan
  adapter also implements main's deferred `WindowCaptureBackend` contract,
  so screenshot/MCP requests use the same synchronous transfer as grabScreen.

## App optional Vulkan feature and Android density (#sokol-app-small)

[TrussC] Selectively follow upstream sokol_app from the locally supplied
55481695 snapshot: `tc_app_vulkan.h` requests `drawIndirectFirstInstance` only
when advertised by the physical device. `tc_app.h` excludes Android density
DEFAULT, ANY and NONE from physical-DPI conversion (upstream #1666), using
scale 1 for those values and configuration allocation failure. Ordinary density
continues to use density / MEDIUM; the no-activity framebuffer/window fallback
and TrussC's existing buffer geometry policy remain unchanged.

Regression coverage: `core/tests/vulkanSingleWindow/optional-features-test.py`
compiles the production selection statements with feature-present/absent and
Android configuration stubs. The window layer remains a permanent fork;
`sokol_gfx.h` is unchanged.

## sokol_filedialog.h (#1661)

**sokol_filedialog.h upstream:** floooh/sokol commit `b5b5fcb3ba8ab45157d283f0b7255d0065c11086`,
vendored byte for byte (zlib/libpng license).
Only `platform/web/tcFileDialog_web.cpp` compiles its implementation. Native
platforms continue to use the existing platform dialogs. The header has no
TrussC modifications.

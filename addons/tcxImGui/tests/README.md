# tcxImGui tests

The default run is a headless console test (no window, no GPU). It runs a real Dear ImGui context
with the bundled, patched imgui and the hooks from `src/tcImGuiHooksImpl.h`, and
checks what the MCP tools would report. The separate `--input-injection` mode
uses a live Window to test character delivery into an InputText widget.

`src/imguiHarness.h` is the driver, meant to be shared by every tcxImGui test:

- an ImGui context with no renderer: `DisplaySize` set, the font atlas built on
  the CPU (the "backend" claims `RendererHasTextures` and never uploads), no
  `imgui.ini`;
- `frame()` runs one frame the way tcxImGui does (`beginFrame()` → your UI →
  `swapFrames()` → `Render()`), with widget collection on; with
  `setImGuiWhen(pred)`, a frame where `pred()` is false runs no imgui and
  settles the queued values as tcxImGui's render listener does; with
  `setRenderWhen(pred)`, a frame where `pred()` is false renders nothing (a
  window that stopped rendering);
- `click(label)` clicks the center of a widget found by label in the last
  frame's registry, feeding mouse events through `ImGuiIO` one per frame;
- `touched(label)` / `touchedJson(label)` read the touched record, the latter
  in the JSON shape `tcx_imgui_get_touched` prints;
- `callTool(h, name, args)` calls an MCP tool as the server's frame-start
  queue does, and for a tool that defers its reply to after the next frame,
  runs frames and, after each, the main window's afterFrame work (tcxImGui's
  settling of overdue values, then the core's drain) until the reply is built.

Cases (`src/main.cpp`):

- entry/exit comparisons (#345): a color-payload drop records an untouched
  `ColorEdit4`; re-picking the current `Combo` / `ListBox` item records
  nothing; new picks are recorded without stale combo text, even if the
  combo is hidden immediately. Custom combo/list filters record themselves
  but not their owner, while Selectable picks still route to it. Nested
  value widgets do not spuriously touch plain combo/list owners. Snapshot
  storage is reused and stays paired when collection is disabled mid-call.
  Dragging the eighth component of a `DragScalarN` records all eight doubles.
  The menu tests also cover a null `p_selected`.
- touched record (#322): a toggle `MenuItem(bool*)` in a dropdown is recorded
  with its new value although the menu closes; `Selectable(bool*)` and
  `Checkbox` carry their value; `RadioButton(int*)` reports the variable under
  the pressed button; a `ListBox` pick is recorded under the list box label
  with the index, a custom `BeginListBox` list under its label; menu headers,
  action menu items, `MenuItem(bool selected)` toggles, plain `Selectable`s and
  `RadioButton(bool)` are not recorded; a `Checkbox` scrolled out of view still
  reports its variable; a custom list box inside a combo popup owns its picks.
- angle input (#325): values read from `tcx_imgui_get_widgets` and
  `tcx_imgui_get_touched` write back exactly unchanged; `TAU/4` sets the
  variable in radians and the widget logs `90 deg` with its default format;
  input replies carry `"unit": "rad"`; non-numeric, non-finite, overflow and
  trailing text return the error shape without changing the variable.
- setting values (#321): `tcx_imgui_input` writes a `DragFloat2` (whose
  center is the gap between its fields), `DragFloat3`, `ColorEdit4`,
  `SliderAngle`, `Checkbox`, `Combo`, `InputInt`, `RadioButton`, `ListBox`,
  `MenuItem(bool*)` and `Selectable(bool*)` through the value hook, and each
  variable is checked; wrong shapes and types, a widget not drawn in the next
  frame and a same-frame hand edit are errors; injected values stay out of the
  touched record; `tcx_imgui_click` on a composite is an error; text fields are
  still typed into. The widget returns true in the write frame: a getter/setter
  copy, `CheckboxFlags` and `ColorPicker3` take the value, `if (DragFloat(...))
  ++count;` counts once and `IsItemEdited()` stays false; a clipped `Checkbox`
  is written; a copy that ignores the return value gets the verify error;
  disabled and read-only widgets and items with no variable (an action
  `MenuItem`, `RadioButton(label, bool)`, a button) are refused, and not
  pressed.
- the return value of every settable widget: each one used as a copy applied
  only on `true` (`DragFloat3`, `SliderFloat(2)`, `SliderAngle`,
  `VSliderFloat`, `InputInt` with and without step, `EnterReturnsTrue`,
  `InputInt2`, `ColorEdit4`, `ColorPicker4`, `Combo` closed and open,
  `ListBox` visible and clipped, `RadioButton(int*)`, `Selectable(bool*)`,
  `MenuItem(bool*)`, a clipped `Checkbox`, a Drag / Slider in Ctrl+Click text
  mode) takes the value.
- refusals and what the app does next: a disabled `MenuItem(bool*)` /
  `Selectable(bool*)`, `ImGuiSliderFlags_ReadOnly`,
  `PushItemFlag(ImGuiItemFlags_ReadOnly)` and a `ColorPicker4` with the next
  item's ReadOnly flag are refused; a clamp or conversion after the return is
  `ok` with the value held, a clamp back to the old value is the revert error.
- frames without imgui: a value that hides the GUI is answered after two
  frames, a call while it is hidden after one, and the value it dropped is
  not written when the widget runs again; a widget that runs past the value's
  lifetime is not written; a window that renders no frame after the write is
  answered `ok` on the read-back at the check deadline (the clock is advanced
  through `detail::clockSkew`), not by the core's timeout.
- `RadioButton(int*)`: `tcx_imgui_get_widgets` lists each button's
  `buttonValue`; the button whose value it is takes the value and its handler
  runs once; another button's value is refused at once (and by the value hook
  when the button's value changed since it was listed), nothing written.
- the value the variable already holds: a toggle `MenuItem`, a drag and a
  selected radio button run no handler, and the reply is `ok`; a mixed
  `CheckboxFlags` still takes `false` (bits cleared) and `true`.
- tcxNodeInspector's `tcx::nodeinspector::Reflector` (a test dependency, see `addons.make`):
  an injected value is applied but not recorded as an edit; a click is.

CI (`examples/build_all.py --addon-tests-only`) builds and runs this on every
push/PR across macOS / Windows / Linux; a non-zero exit fails the job. Run it
locally with:

```bash
trusscli run -p .          # from this directory
# or from the repo root, run every addon test harness:
./examples/build_all.py --addon-tests-only --verbose
```

For the hot-reload host header regression (#371), run
`python3 addons/tcxImGui/tests/check_hook_header.py` from the repository root
with GCC, `nm` and `objdump` available. It compiles include-only TUs for `tcxImGui.h`,
`tcImGuiTools.h`, and `tcImGuiHooks.h`, both normally and with
`-fkeep-inline-functions`. Normal inclusion must emit no undefined ImGui
references. Forced emission must add no undefined ImGui references beyond
an upstream-only control (TrussC, sokol_imgui, and imgui_internal), and must
emit no hook/captureValue definitions. Relocations from addon-defined functions
are checked too, so the upstream control cannot hide an addon call to the
same ImGui symbol. `--include-dir` can overlay saved
pre-fix public headers to reproduce the failure. The
`hotReloadLifecycle` core test also includes `tcxImGui.h` from `tcApp.h`, so its
host link covers that layout on MSVC.

## Window input injection

Run `bin/tests --input-injection` under a private Xvfb display to exercise the
real ImGui manager with a live TrussC Window. The case focuses an InputText and
checks character queue order, UTF-8 text, key/text separation, modifier/control
filtering, and typed character capture before App delivery on explicit frames.
The default console run continues to use the CPU harness.

## Event-driven MCP input

The default CPU run uses an addressed Window and the core event-driven draw
predicate to verify that MCP label clicks, checkbox clicks, and text input
request their first frame and apply without external input. It also checks the
initial request for value injection and that an unrelated current Window stays
idle. Subsequent mouse/text frames follow the existing ImGui queue behavior.

`bin/tests --event-driven-click` runs the display counterpart: an app with
`setIndependentFps(VSYNC, EVENT_DRIVEN)` bootstraps its button, then sends one
in-process MCP label click. Independent updates observe the count with a bounded
poll loop; they request no redraws. The button must run exactly once without a
mouse tool or real input.

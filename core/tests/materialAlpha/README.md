# Material alpha modes (#1821, #1882 stage 1)

`allCoreTests materialAlpha` checks defaults, cutoff bounds and copying without a display.
`allCoreTests materialAlpha --gpu-check` checks pixels in an RGBA8 Fbo:
an opaque/translucent sphere over blue, a Cutout texture hole, cutoff equality,
base-color alpha multiplication, Cutout shadows on a floor, and the full opaque
shadow of a Blend material. Both line and triangle pipeline state are checked.

The fixture uses fixed geometry, a nearest-filtered generated texture, orthographic
projection and a directional shadow map. It has no external assets or timed assertions.

Set `TC_MATERIAL_ALPHA_OUTPUT` to retain the generated PNG captures.

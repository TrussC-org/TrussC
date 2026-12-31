# TextureNode

Run `allCoreTests textureNode`. On Linux with EGL development headers and
Mesa surfaceless support, the test creates an OpenGL context without X or a
window and compares Fbo readback pixels with explicit expected mappings.
Other platforms run source lifetime checks and report the EGL pixel suite
as unavailable (exit 77).

Covers all fit modes with/without a subsection, native-size clipping,
transparent margins, inverse hit coordinates, expired and moved sources,
warn-once behavior and warning reset after setSource, Image/Fbo/Texture
source switching, refreshed HasTexture results, reallocation, direct
Texture/Fbo equivalence, GL Fbo orientation, cropped Fbo orientation,
same-frame Fbo versions, and unchanged rendering of an existing scene.

NV12 uses the existing drawNV12ForTests seam, with all quarter-turn rotations
and horizontal reflections. HAP-Q uses the existing private HapBudgetTestAccess
friend to install synthetic encoded pixels. Both compare all crop/fit modes
against the player's own converted draw and check displayed-size mapping.
The test links tcxHap (including its pinned Hap/Snappy dependencies). Tiny
subsections that overflow fitting reject mapping without changing the output
and draw no pixels.

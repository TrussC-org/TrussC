# Direct exit with live GPU objects (#2087)

This own-binary display test holds an allocated Fbo, an Image texture and a
loaded Shader, then calls `::exit(7)` on its third update. Run it through:

```sh
python3 core/tests/directExitGpu/check-exit.py core/tests/directExitGpu/bin/directExitGpu
```

Use a private Xvfb on Linux without a display. The parent requires status 7.
Keep the window at 640x360 so its height leaves a partial 64x64 edge tile.
The runner sets `MESA_SHADER_CACHE_DISABLE=true`, preserving the other environment variables.
On the affected llvmpipe driver, reproducing the crash needs both a partial tile and a cold shader cache; compilation of another shader variant during exit is suspected.
A checker registered before Runtime's atexit handler verifies three updates,
App exit/cleanup and GPU owner destruction, and zero native context activations after the
internal atexit state is set. Linux linker wrappers count actual GLX or EGL
binds, including unbinding and saved-context restoration. The counter exists
only in this binary; `native-activations.h` is a private test header.
The no-argument mode skips the display test, as its neighbors do.

For a comparison build on main, copy this fixture into that checkout and
configure with `-DTC_DIRECT_EXIT_GPU_MAIN_COMPARISON=ON`. That builds the same
GPU owner and exit-code test without referencing the new internal state or
wrapping native binds. It still checks App exit/cleanup and GPU owner destruction if exit gets that
far. This mode is for the device comparison, not the regression verdict.

This test covers native binding during framework ending. It does not assert
that GPU deletes or arbitrary App cleanup rendering are suppressed.

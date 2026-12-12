# Resource soak tests

## Check resource growth across repeated operations

Use the resource soak tests when contributing to TrussC to check for resource growth across repeated operations. The tests measure the counters described below; run commands from the repository root.

Build the core tests and run the soak:

```sh
python3 examples/build_all.py --core-tests-only --include-daily
core/tests/allCoreTests/bin/allCoreTests soakTest --rounds 200
```

This runs each CPU case twice. The daily workflow also runs
`python3 .github/scripts/run_soak_tests.py`: on Linux it owns a private Xvfb
server and runs all eight cases; macOS and Windows run the CPU cases. To run
all cases on a Linux desktop, pass `--display` to `allCoreTests soakTest`.
The round count must be at least 3; the default is 200.

Cases cover asynchronous Image and SoundBuffer loading, video open/close with
the existing small HAP/PCM fixture, Fbo allocation/release, Font load/draw/unload,
Node tree creation/destruction, hidden secondary window creation/destruction,
and Mesh upload. Each `soak` result line reports `round2/roundN/delta` for Sokol
bytes/allocations, live Nodes/Textures/Fbos, process threads, shared font-cache
bytes, and resource-load workers/active/pending/retained bytes/outstanding requests. Fixed fixtures and
two warm-up rounds allow a zero-growth threshold: any positive delta fails.
Resource-load counters must also be zero at both endpoints, and every operation
must succeed. Workers are joined and completions delivered before sampling;
display cases are sampled after the previous frame has retired. Each case gets
its own baseline in both consecutive runs. `SKIP` identifies a case requiring
`--display`.

Font unload here means releasing the Font handle; there is no public Font unload
method. The shared atlas cache stays warm, and `fontCacheBytes` checks its growth.

Sokol counters do not measure general C++/decoder allocations or driver memory;
there is no stable cross-platform API here for total live heap bytes. Flat
results establish only the measured counters. Use the weekly ASan/LSan sweep
as well, and inspect longer real-device runs for other memory growth. RSS and
elapsed time are never pass/fail criteria. Headless macOS/Windows runs skip
video; the Linux FFmpeg backend is exercised without a display through its
existing test seam. No audio device is needed
for SoundBuffer decoding.

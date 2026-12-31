# Web user-data persistence

Run the deterministic storage tests from the repository root:

```sh
python3 .github/scripts/tests/test_web_userdata.py -v
```

These exercise the actual preRun script with filesystem, IndexedDB, event and timer
mocks and record serialization functions from Emscripten 6.0.1. Timer callbacks are advanced explicitly, with no timing assertions.

Build this test as a Web app (or select `webUserData` in `allCoreTests`). Serve its
`bin/` directory over localhost. With a new browser profile, setup logs `RUN 1`
and `PASS counter saved`. After the IndexedDB write finishes, reload using the
same profile: setup must log `RUN 2`. A separate, fresh profile must log `RUN 1`.
For `allCoreTests`, append `?arg=webUserData` to the page URL.

Persistence is asynchronous. Before reloading, have the browser rig inspect the
`FILE_DATA` object store in the `/userdata/<app-id>` database and wait for the
`counter.txt` contents to equal the logged value. The app ID is the hex-encoded
CMake project name. An arbitrary sleep is not evidence that saving completed.

The app remains open for the browser rig. Native allCoreTests runs print SKIP and
return successfully; the reload check requires a browser.

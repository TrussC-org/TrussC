# transparentWindow

Checks `WindowSettings::setTransparent`. It has four modes:

- No arguments: descriptor checks, part of the normal core test run.
- `--display` (Linux): creates real windows and checks that they stay opaque with one warning each.
- `--manual` (macOS device check): opens a transparent decorated main window plus transparent and opaque undecorated secondaries; `S` saves captures, `Q` quits.
- Web: `run.py` serves a WGPU or GLES3 build to headless Chrome and reads the composited page pixels. This is a browser test, so it is not a `web-test` (those run under node in CI). Run it locally:

```sh
python3 core/tests/transparentWindow/run.py --build-dir <web build dir> --output-dir <dir>
```

`--chrome <path>` selects the browser; `--adapter default` uses the hardware GPU.

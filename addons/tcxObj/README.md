# tcxObj

Public C++ names live in `tcx::obj`. Compatibility names are deprecated and will be removed in v1.0.0.

```cpp
void tcApp::setup() { tcx::obj::Loader loader; }
```
`tcx::obj::Loader::toMesh()` builds a merged copy of all groups on every call.

`tcx::obj::Loader` loads Wavefront OBJ geometry, MTL materials and diffuse textures.

```cpp
tcx::obj::Loader model;
auto result = model.load("model.obj");
if (result) {
    Mesh mesh = model.toMesh();
}
```

`LoadResult load(const fs::path& path)` resolves relative paths through `getDataPath()` and accepts absolute paths unchanged. A missing model returns `FileNotFound` with one Error (`file not found: <resolved path>`); a rejected model returns `DecodeFailed` with one Error. Neither the loader nor its groups record a load path. `if (model.load(path))` still works; use `.ok()` when assigning the result to a `bool`.

Pass a native `fs::path`, or use `utf8ToPath(text)` for UTF-8 text on Windows. The bundled tinyobjloader opens OBJ and MTL files through its wide-path Windows support, and textures use the core image loader's filesystem path support.

The [headless tests](tests/README.md) cover the load contract, Japanese model/material/texture paths and geometry handling. `tcx::obj::Exporter` retains its existing save API.

OOM recovery is supported in Release builds, or with iterator debugging off (`_ITERATOR_DEBUG_LEVEL=0` on MSVC). With iterator debugging enabled, constructing or moving even an empty `LoadResult` / `SaveResult` string or STL container can allocate a container proxy, so persistent allocation failure can terminate in a `noexcept` operation. Diagnostic text and logging remain best effort.

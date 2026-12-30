# tcxObj

Public C++ names live in `tcx::obj`. Compatibility names are deprecated and will be removed in v1.0.0.

```cpp
void tcApp::setup() { tcx::obj::Loader loader; }
```
`tcx::obj::Loader::toMesh()` builds a merged copy of all groups on every call.

`tcx::obj::Loader` loads Wavefront OBJ geometry, MTL materials and diffuse textures.

Missing normals are computed per position over the whole shape using area-weighted face normals, so shading stays smooth across material boundaries and UV seams. Normals supplied by the file keep their exact values.

```cpp
tcx::obj::Loader model;
auto result = model.load("model.obj");
if (result) {
    Mesh mesh = model.toMesh();
}
```

A shape is split into one `Group` per material, in file order of first use.
Each group keeps the original `o` / `g` `name`; `materialName` is the MTL name
(or empty for faces without a material). Repeated uses of the same material
within a shape share a group. `d` sets base color alpha and `Tr` sets `1 - Tr`;
when both appear, tinyobjloader gives `d` precedence. Alpha below 1 uses
`AlphaMode::Blend`, following the transparent glTF material convention; opaque
materials keep `AlphaMode::Opaque`.

Files without vertex colors now produce meshes without colors, so `setColor()`
works when drawing without a material. Authored `v x y z r g b` colors are kept
when every vertex has RGB values.

**Behavior change:** multi-material shapes increase `getNumGroups()` and shift
indices of later groups. `toMesh()` still merges all geometry and logs a warning
every call if material assignments differ (including unassigned faces). Cache
merged meshes during setup; draw groups to keep their materials:

```cpp
void tcApp::setup() {
    loader.load("chair.obj");
}

void tcApp::draw() {
    for (auto& g : loader.getGroups()) {
        setMaterial(g.material);
        g.mesh.draw();
        clearMaterial();
    }
}
```

Here `loader` is a `tcx::obj::Loader` member of `tcApp`.

日本語: 欠けている法線は形状全体の位置ごとに面積で重み付けした面法線から計算し、材質境界や UV の継ぎ目でも滑らかにつながります。ファイルに指定された法線はそのまま保持します。

形状内の材質ごとに初出順で `Group` を作り、`name` は元の `o` / `g` 名、
`materialName` は MTL 名（材質なしは空文字列）です。`d` / `Tr` はアルファに反映され、
1 未満では `AlphaMode::Blend` を使います。両方ある場合は `d` が優先されます。
頂点色なしのファイルでは色を補わないため、材質なしの描画で `setColor()` が効きます。
全頂点に指定された RGB は保持します。複数材質の形状ではグループ数が増え、後続の
インデックスが変わります。`toMesh()` は材質の割り当てが異なると毎回警告します。
材質を保持するには `tcx::obj::Loader` メンバーの `loader` を次のように描画します。

```cpp
void tcApp::setup() {
    loader.load("chair.obj");
}

void tcApp::draw() {
    for (auto& g : loader.getGroups()) {
        setMaterial(g.material);
        g.mesh.draw();
        clearMaterial();
    }
}
```

한국어: 누락된 법선은 형상 전체의 위치별로 면적 가중 면 법선에서 계산하므로 재질 경계와 UV 이음새에서도 부드럽게 이어집니다. 파일에 지정된 법선 값은 그대로 유지합니다.

한 형상을 재질별 첫 사용 순서대로 `Group`으로 나눕니다. `name`은 원래
`o` / `g` 이름이며 `materialName`은 MTL 이름입니다(재질이 없으면 빈 문자열).
`d` / `Tr`는 알파에 반영되며 1 미만이면 `AlphaMode::Blend`를 사용합니다.
둘 다 있으면 `d`가 우선합니다. 모든 정점에 지정된 RGB는 유지하고, 정점 색상이 없는
파일에는 색상을 추가하지 않아 재질 없이 그릴 때 `setColor()`가 적용됩니다.
여러 재질을 쓰는 형상은 그룹 수가 늘어 뒤쪽 인덱스가 바뀝니다. `toMesh()`는 재질
할당이 다르면 호출할 때마다 경고합니다. 재질을 유지하려면 `tcx::obj::Loader` 멤버
`loader`를 다음과 같이 그립니다.

```cpp
void tcApp::setup() {
    loader.load("chair.obj");
}

void tcApp::draw() {
    for (auto& g : loader.getGroups()) {
        setMaterial(g.material);
        g.mesh.draw();
        clearMaterial();
    }
}
```

Exporter accepts meshes and optional textures, not `Material` objects. Its MTL
output remains white `Kd` with `d 1.0` and a diffuse texture; these reload as
opaque named material groups. VertexRGB export retains authored RGB. There is
no API to export loaded material alpha or other PBR material properties.

`LoadResult load(const fs::path& path)` resolves relative paths through `getDataPath()` and accepts absolute paths unchanged. A missing model returns `FileNotFound` with one Error (`file not found: <resolved path>`); a rejected model returns `DecodeFailed` with one Error. Neither the loader nor its groups record a load path. `if (model.load(path))` still works; use `.ok()` when assigning the result to a `bool`.

Pass a native `fs::path`, or use `utf8ToPath(text)` for UTF-8 text on Windows. The bundled tinyobjloader opens OBJ and MTL files through its wide-path Windows support, and textures use the core image loader's filesystem path support.

The [headless tests](tests/README.md) cover the load contract, Japanese model/material/texture paths and geometry handling. `tcx::obj::Exporter` retains its existing save API.

OOM recovery is supported in Release builds, or with iterator debugging off (`_ITERATOR_DEBUG_LEVEL=0` on MSVC). With iterator debugging enabled, constructing or moving even an empty `LoadResult` / `SaveResult` string or STL container can allocate a container proxy, so persistent allocation failure can terminate in a `noexcept` operation. Diagnostic text and logging remain best effort.

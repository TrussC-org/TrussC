# License

## TrussC

TrussC is licensed under the MIT License.

```
MIT License

Copyright (c) 2024-2025 tettou771 <tettou771@gmail.com>

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## Third-Party Libraries

TrussC includes or depends on the following third-party libraries. All use permissive open-source licenses suitable for commercial use.

This is the one list of third-party code in TrussC and the version the build uses. Other docs link here instead of repeating versions. Per-library provenance (the exact upstream commit, TrussC patches, how to update) stays in the files linked from the Version column.

- **Version**: the release the build fetches or the vendored copy states. `commit` is the upstream commit for code without releases (or a fork branch). `branch ... (not pinned)` means the build fetches the tip of that branch. `not recorded` means the vendored copy carries no version and its upstream commit was not recorded.
- **Pinned / vendored in**: the CMake file with the `FetchContent_Declare` or shader compiler pin, or the vendored path in the repo.
- **Checked on every pull request**: `python3 .github/scripts/check_dependencies.py` (CI job `header-state-check`) compares each row with the `GIT_TAG` / `URL` of its `FetchContent_Declare`, the shader compiler commit and host binary SHA-256 values, the version line or macros of its vendored copy, and the provenance file. Recorded SHA-256 values must agree with the build; `URL_HASH` must be a valid SHA-256 when present. It fails when a `FetchContent_Declare` has no row, a version differs, or a path no longer exists. A pull request that changes a dependency updates its row here.
- **Checked every week**: `.github/workflows/upstream-check.yml` asks each upstream for its latest release (or, for a commit, whether the vendored files changed upstream) and comments on one tracking issue, "Third-party updates available", when the set of entries with something newer or the OSV results change. OSV.dev is queried by upstream git commit; unmatched entries have an explicit reason. Only library, shipped version/commit, and advisory ID/link are reported for a match. Incomplete checks appear in the run summary and preserve the last complete report. It never changes a version; a person reads the release notes and decides.

### Core Dependencies

| Library | Version | Pinned / vendored in | Upstream | License | Author/Organization |
|---------|---------|----------------------|----------|---------|---------------------|
| **sokol** | commit `ca779ed` (+ TrussC patches, see [TRUSSC_MODIFICATIONS.md](../core/include/sokol/TRUSSC_MODIFICATIONS.md)) | `core/include/sokol/` | https://github.com/floooh/sokol | zlib License | Andre Weissflog |
| **sokol_filedialog.h** | commit `b5b5fcb3ba8ab45157d283f0b7255d0065c11086` (unmodified, Web only) | `core/include/sokol/sokol_filedialog.h` | https://github.com/floooh/sokol | zlib/libpng License | Andre Weissflog |
| **stb_image** | 2.30, commit `1cafe0e` (fork, branch `nv/all-fixes`, + 4 TrussC patches, see [stb/README.md](../core/include/stb/README.md)) | `core/include/stb/stb_image.h` | https://github.com/nvpro-samples/stb | Public Domain or MIT | Sean Barrett |
| **stb_image_write** | 1.16, commit `1ee679c` (unmodified) | `core/include/stb/stb_image_write.h` | https://github.com/nothings/stb | Public Domain or MIT | Sean Barrett |
| **stb_perlin** | 0.5, commit `2bb4a0a` | `core/include/stb/stb_perlin.h` | https://github.com/nothings/stb | Public Domain or MIT | Sean Barrett |
| **stb_truetype** | 1.26, commit `6e9f34d` (+ TrussC patches, including compound-depth, vertex-count and allocation-failure checks; see [stb notes](../core/include/stb/README.md)) | `core/include/stb/stb_truetype.h` | https://github.com/nothings/stb | Public Domain or MIT | Sean Barrett |
| **stb_vorbis** | 1.22, commit `dd0c5ec` (unmodified fork, branch `stb_vorbis-sezero`, see [stb/README.md](../core/include/stb/README.md)) | `core/include/stb_vorbis.c` | https://github.com/sezero/stb | Public Domain or MIT | Sean Barrett |
| **miniaudio** | 0.11.26 (unmodified, see [MINIAUDIO_TRUSSC_MODIFICATIONS.md](../core/include/MINIAUDIO_TRUSSC_MODIFICATIONS.md)) | `core/include/miniaudio.h` | https://github.com/mackron/miniaudio | Public Domain or MIT-0 | David Reid |
| **dr_wav** | 0.14.6 (bundled in miniaudio.h) | `core/include/miniaudio.h` | https://github.com/mackron/dr_libs | Public Domain or MIT-0 | David Reid |
| **dr_mp3** | 0.7.4 (bundled in miniaudio.h) | `core/include/miniaudio.h` | https://github.com/mackron/dr_libs | Public Domain or MIT-0 | David Reid |
| **dr_flac** | 0.13.4 (bundled in miniaudio.h) | `core/include/miniaudio.h` | https://github.com/mackron/dr_libs | Public Domain or MIT-0 | David Reid |
| **nlohmann/json** | 3.12.0 | `core/include/nlohmann/json.hpp` | https://github.com/nlohmann/json | MIT | Niels Lohmann |
| **pugixml** | 1.16 | `core/include/pugixml/` | https://github.com/zeux/pugixml | MIT | Arseny Kapoulkine |
| **cpp-httplib** | 0.66.0 | `core/include/impl/httplib.h` ([upstream checksum](../core/include/impl/HTTPLIB_PATCHES.md)) | https://github.com/yhirose/cpp-httplib | MIT | Yuji Hirose |
| **LZ4** | 1.11.1 (see [PROVENANCE.md](../core/include/lz4/PROVENANCE.md)) | `core/include/lz4/` | https://github.com/lz4/lz4 | BSD 2-Clause | Yann Collet |
| **Highway** | 1.4.0, commit `2607d3b5b0113992fe84d3848859eae13b3b52c1` (unmodified subset, see [README](../core/3rdparty/highway/README.md)) | `core/3rdparty/highway/` | https://github.com/google/highway | Apache-2.0 / BSD-3-Clause | Google LLC and contributors |
| **earcut.hpp** | commit `365be263bfed498f9d3d3bf065bcb39b0d0e4ba6` (2026-04-30, "Remove use of infinity (#129)"; unmodified, untagged master: 16 commits after v2.2.4 and 16 before v3.2.3; no matching tag); used for Path fills in `tc/graphics/tcPath.h` | `core/include/earcut/earcut.hpp` | https://github.com/mapbox/earcut.hpp | ISC | Mapbox |
| **Bitmap ASCII glyph data** | version/commit not recorded; see [bitmap notice](#bitmap-font-data) for source and local changes | `core/include/tcBitmapFont.h` | https://github.com/freeglut/freeglut | See bitmap notice below; exact import notice not recorded | freeglut / X11 contributors |

### System JPEG dependency (Linux)

Linux links the distribution's libjpeg-turbo through its classic libjpeg API
(`pkg-config libjpeg`); TrussC does not bundle it. Its permissive license summary
is **IJG + Modified BSD + zlib**. The installed version and full license texts
come from the distribution package (`libjpeg-dev`). Applications distributing
libjpeg-turbo binaries should retain the applicable upstream notices.

> This software is based in part on the work of the Independent JPEG Group

### Build Tools

| Library | Version | Pinned / vendored in | Upstream | License | Author/Organization | SHA-256 |
|---------|---------|----------------------|----------|---------|---------------------|---------|
| **sokol-shdc (sokol-tools-bin)** | commit `2428a421bb4c2d765c43cb77167b6e1d6e0d498f` (2026-11-10T18:18:51Z) | `core/cmake/trussc_shaders.cmake` | https://github.com/floooh/sokol-tools-bin | zlib License | Andre Weissflog | osx: `b27a6cf91b95774829e72896bd824307efd1ad7c7ea92fd1a347f30c0f176d2e`<br>osx_arm64: `fb4491a0386db41944544075061e35f5dfdd960155f10ebd0a84059803ddb770`<br>linux: `f1a5b91e55696d4e4f615b5d1cf524ac2636fc9a052dac6d568d448e2af86b39`<br>linux_arm64: `df5241ba3140afc30e816e0bff1309eaa25b6e3e022166d3297d056770f6f686`<br>win32: `5faecfe8dd5efcc6e8453d2ae631aeb389e37fb0c4dcb70e5dc9178b8e20f5d9` |

Updates must change the shader compiler commit and all five host binary hashes together, preserving the `metal_sim` and `wgsl` outputs used by TrussC.

### TrussC Hub Fonts

The Hub app (`tools/trusscli/`) embeds these fonts in its binary. Apps built with TrussC do not include them. `trusscli --licenses` prints these notices.

| Library | Version | Pinned / vendored in | Upstream | License | Author/Organization |
|---------|---------|----------------------|----------|---------|---------------------|
| **Inter** | 4.1 (font version 4.001; Regular and SemiBold, Latin subset) | `tools/trusscli/fonts/` | https://github.com/rsms/inter | SIL Open Font License 1.1 | The Inter Project Authors |
| **JetBrains Mono** | 2.304 (Regular and Medium, Latin subset) | `tools/trusscli/fonts/` | https://github.com/JetBrains/JetBrainsMono | SIL Open Font License 1.1 | The JetBrains Mono Project Authors |

The subsets keep Latin, punctuation and the symbols the Hub draws. Japanese and other scripts come from the OS font at run time.

### Addon Dependencies (Optional)

These libraries are only included if you use the corresponding addon.

| Library | Version | Pinned / vendored in | Upstream | License | Author/Organization | Addon | SHA-256 |
|---------|---------|----------------------|----------|---------|---------------------|-------|--------|
| **Dear ImGui** | 1.93.0 (owned test engine configuration + TrussC widget value hooks, see [TRUSSC_MODIFICATIONS.md](../addons/tcxImGui/src/imgui/TRUSSC_MODIFICATIONS.md)) | `addons/tcxImGui/src/imgui/` | https://github.com/ocornut/imgui | MIT | Omar Cornut | tcxImGui | |
| **sokol_imgui.h** | commit `ca779ed` (+ TrussC multi-context and GPU buffer growth patches) | `addons/tcxImGui/src/sokol_imgui.h` | https://github.com/floooh/sokol | zlib License | Andre Weissflog | tcxImGui | |
| **mbedTLS** | 4.1.2 | `addons/tcxTls/CMakeLists.txt` | https://github.com/Mbed-TLS/mbedtls | Apache-2.0 or GPL-2.0-or-later (dual-licensed) | Arm Limited | tcxTls | `392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126` |
| **libcurl** | 8.23.0 (Windows; macOS/Linux use system libcurl; see [PROVENANCE.md](../addons/tcxCurl/PROVENANCE.md)) | `addons/tcxCurl/CMakeLists.txt` | https://github.com/curl/curl | curl License (MIT-style) | Daniel Stenberg and contributors | tcxCurl | |
| **libremidi** | 5.4.3 | `addons/tcxMidi/CMakeLists.txt` | https://github.com/celtera/libremidi | BSD 2-Clause (parts from RtMidi: MIT) | Jean-Michaël Celerier | tcxMidi | |
| **Box2D** | 2.4.2 | `addons/tcxBox2d/CMakeLists.txt` | https://github.com/erincatto/box2d | MIT | Erin Catto | tcxBox2d | |
| **Box2D v3** | 3.2.0 | `addons/tcxBox2d3/CMakeLists.txt` | https://github.com/erincatto/box2d | MIT | Erin Catto | tcxBox2d3 | |
| **cgltf** | 1.15 (two small parsing allocation-failure insertions, see [PROVENANCE.md](../addons/tcxGltf/PROVENANCE.md)) | `addons/tcxGltf/CMakeLists.txt` | https://github.com/jkuhlmann/cgltf | MIT | Johannes Kuhlmann | tcxGltf | |
| **tinyobjloader** | commit `45636bd` (branch `release`, + 2 TrussC patches; reader limit configured by the addon build, upstream tag handling, see [PROVENANCE.md](../addons/tcxObj/PROVENANCE.md)) | `addons/tcxObj/src/tiny_obj_loader.h` | https://github.com/tinyobjloader/tinyobjloader | MIT | Syoyo Fujita and contributors | tcxObj | |
| **Snappy** | 1.3.1 | `addons/tcxHap/CMakeLists.txt` | https://github.com/google/snappy | BSD 3-Clause | Google Inc. | tcxHap | |
| **HAP** | commit `d847f6bbd3be88575dd4ef33a877243780e3be76` (2024-07-25) | `addons/tcxHap/CMakeLists.txt` | https://github.com/Vidvox/hap | BSD 2-Clause | Tom Butterworth, Vidvox LLC | tcxHap | |
| **Lua** | 5.4.9 | `addons/tcxLua/lua/` | https://github.com/lua/lua | MIT | Lua.org, PUC-Rio | tcxLua | |
| **sol2** | 3.5.0 | `addons/tcxLua/include/sol/` | https://github.com/ThePhD/sol2 | MIT | ThePhD | tcxLua | |
| **LuaJIT** | 2.1 (rolling), commit not recorded (see [local changes](../addons/tcxLua/TRUSSC_MODIFICATIONS.md)) | `addons/tcxLua/LuaJIT/` | https://github.com/LuaJIT/LuaJIT | MIT | Mike Pall | tcxLua | |
| **luajit-cmake** | commit `f0f1650` | `addons/tcxLua/luajit-cmake/` | https://github.com/zhaozg/luajit-cmake | MIT | George Zhao (zhaozg) | tcxLua | |
| **ofxMidi helper ports** | version/commit not recorded (see [port history](../addons/tcxMidi/README.md#ofxmidi-helper-ports)) | `addons/tcxMidi/src/tcxMidiClock.h`, `addons/tcxMidi/src/tcxMidiTimecode.h` | https://github.com/danomatika/ofxMidi | BSD Simplified; [notice](../addons/tcxMidi/OFXMIDI_LICENSE.txt) | Dan Wilcox and contributors | tcxMidi | |
| **Mozilla/curl CA bundle** | snapshot 2026-02-11; source commit not recorded; payload unchanged since TrussC import `f59a10fd`; refresh via [update_ca_bundle.sh](../addons/tcxTls/scripts/update_ca_bundle.sh) | `addons/tcxTls/data/cacert.pem` | https://curl.se/ca/cacert.pem ([extraction/source](https://curl.se/docs/caextract.html)) | Mozilla source database: MPL-2.0; exact standalone redistribution terms not recorded; retain bundle notices | Mozilla / curl contributors | tcxTls | |

> **Note**: Box2D v2.3.x以前はzlib Licenseでした。TrussCはv2.4.0以降 (MIT) を使用しています。

---

## License Details

### zlib License (sokol)

```
zlib License

Copyright (c) 2017 Andre Weissflog

This software is provided 'as-is', without any express or implied warranty.
In no event will the authors be held liable for any damages arising from the
use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

    1. The origin of this software must not be misrepresented; you must not
    claim that you wrote the original software. If you use this software in a
    product, an acknowledgment in the product documentation would be
    appreciated but is not required.

    2. Altered source versions must be plainly marked as such, and must not
    be misrepresented as being the original software.

    3. This notice may not be removed or altered from any source distribution.
```

### zlib/libpng License (sokol_filedialog.h)

```
zlib/libpng license
Copyright (c) 2026 Andre Weissflog

This software is provided 'as-is', without any express or implied warranty.
In no event will the authors be held liable for any damages arising from the
use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

    1. The origin of this software must not be misrepresented; you must not
    claim that you wrote the original software. If you use this software in a
    product, an acknowledgment in the product documentation would be
    appreciated but is not required.

    2. Altered source versions must be plainly marked as such, and must not
    be misrepresented as being the original software.

    3. This notice may not be removed or altered from any source
    distribution.
```

### MIT License (Dear ImGui, nlohmann/json, pugixml, cpp-httplib, Box2D, cgltf, tinyobjloader, Lua, sol2, LuaJIT, luajit-cmake)

```
MIT License

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### Public Domain / MIT (stb)

stb ライブラリはPublic Domain（Unlicense）として公開されていますが、Public Domainを認めない法域のためにMITライセンスも選択可能です（dual-licensed）。

**Public Domain (Unlicense):**
```
This is free and unencumbered software released into the public domain.

Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non-commercial, and by any means.
```

**MIT License (alternative):**

MITライセンス（Copyright (c) 2017 Sean Barrett）と Public Domain の全文は [core/include/stb/LICENSE](../core/include/stb/LICENSE) にあります。各 stb ファイルの取り込み元・コミット・TrussC 側のパッチは [core/include/stb/README.md](../core/include/stb/README.md) にまとめています。

### Public Domain / MIT-0 (dr_libs, miniaudio)

dr_libs と miniaudio はPublic Domain（Unlicense）または MIT-0（MIT No Attribution）のいずれかを選択できます。

**MIT-0 (MIT No Attribution):**
```
MIT No Attribution

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### Apache-2.0 / BSD-3-Clause (Highway)

Highway's upstream combined license file is retained in
[LICENSE](../core/3rdparty/highway/LICENSE), including both Apache-2.0 and
BSD-3-Clause texts for the vendored subset.
See each source file's SPDX identifiers for the applicable license.

### Apache-2.0 / GPL-2.0-or-later (mbedTLS)

Mbed TLS is pinned to the official [mbedtls-4.1.2.tar.bz2 release tarball](https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-4.1.2/mbedtls-4.1.2.tar.bz2), with the SHA-256 recorded above. It includes generated sources and TF-PSA-Crypto v1.1.2 (commit `6315e1554bc28fddeb1d8ef7646fc06a5da6aa8e`). Both are dual-licensed. You may choose either Apache-2.0 or GPL-2.0-or-later.

For commercial projects, Apache-2.0 is typically preferred as it has fewer restrictions.

See the full license text at:
- Apache-2.0: https://www.apache.org/licenses/LICENSE-2.0
- GPL-2.0: https://www.gnu.org/licenses/old-licenses/gpl-2.0.html

### BSD 2-Clause License (LZ4, HAP, libremidi)

**LZ4:**
```
LZ4 Library
Copyright (c) 2011-2020, Yann Collet
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice, this
  list of conditions and the following disclaimer.

* Redistributions in binary form must reproduce the above copyright notice, this
  list of conditions and the following disclaimer in the documentation and/or
  other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

**HAP:**
```
Copyright (c) 2012-2013, Tom Butterworth and Vidvox LLC. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.

* Redistributions in binary form must reproduce the above copyright
notice, this list of conditions and the following disclaimer in the
documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### BSD 3-Clause License (Snappy)

```
Copyright 2011, Google Inc.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

    * Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above
copyright notice, this list of conditions and the following disclaimer
in the documentation and/or other materials provided with the
distribution.
    * Neither the name of Google Inc. nor the names of its
contributors may be used to endorse or promote products derived from
this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### Bitmap font data

The original glyph import (`51c74486`) is labeled [freeglut](https://github.com/freeglut/freeglut)/[X11 fixed 8x13](https://gitlab.freedesktop.org/xorg/font/misc-misc).
Its precise source file, version/commit and import-time notice were not recorded.
The 95 ASCII glyphs (1,235 bytes) are unchanged; table layout and registration/UTF-8
APIs in `core/include/tcBitmapFont.h` are local changes. X11 font-misc-misc's
notice is "Public domain font. Share and enjoy." Freeglut's MIT/X11 notice
below is reproduced from the locally installed freeglut copyright record;
it does not authenticate the origin of these particular glyph bytes.

```
Copyright (c) 1999-2000 Pawel W. Olszta. All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies or substantial portions of the Software.

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
PAWEL W. OLSZTA BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF
OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

Except as contained in this notice, the name of Pawel W. Olszta shall not
be used in advertising or otherwise to promote the sale, use or other
dealings in this Software without prior written authorization from Pawel
W. Olszta.
```

### ofxMidi helper ports (BSD Simplified)

The ports retain a [BSD notice](../addons/tcxMidi/OFXMIDI_LICENSE.txt) for
Dan Wilcox and ofxMidi contributors. The exact source revision and original
copyright years are not recorded; see the [port history](../addons/tcxMidi/README.md#ofxmidi-helper-ports).

### ISC License (earcut.hpp)

```
ISC License

Copyright (c) 2015, Mapbox

Permission to use, copy, modify, and/or distribute this software for any purpose
with or without fee is hereby granted, provided that the above copyright notice
and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF
THIS SOFTWARE.
```

### libremidi

libremidi's own code is under the BSD 2-Clause License (Copyright (c) 2017-2023, Jean-Michaël Celerier & the libremidi contributors). It is derived from RtMidi (MIT) and ModernMidi (BSD 2-Clause). Full text: [LICENSE.md](https://github.com/celtera/libremidi/blob/master/LICENSE.md).

TrussC applies a local patch to 5.4.3 for 256-byte ALSA output chunks with
bounded drain retries and synchronous SysEx pacing, and a one-line fix so the
CoreMIDI observer creates its MIDI client (port removal notifications);
see [LIBREMIDI_TRUSSC_MODIFICATIONS.md](../addons/tcxMidi/LIBREMIDI_TRUSSC_MODIFICATIONS.md)
for the changes and upgrade procedure.

### curl License (libcurl)

libcurl is under the curl License, an MIT-style license (Copyright (c) 1996-2026 Daniel Stenberg, and many contributors). Full text: [COPYING](https://github.com/curl/curl/blob/curl-8_23_0/COPYING).

---

### SIL Open Font License 1.1 (Inter, JetBrains Mono)

The full licence texts, with each project's copyright notice, ship next to the fonts:
- [Inter-LICENSE.txt](../tools/trusscli/fonts/Inter-LICENSE.txt): Copyright (c) 2016 The Inter Project Authors.
- [JetBrainsMono-OFL.txt](../tools/trusscli/fonts/JetBrainsMono-OFL.txt): Copyright 2020 The JetBrains Mono Project Authors.

---

## Summary

All dependencies use permissive open-source licenses that allow:
- Commercial use
- Modification
- Distribution
- Private use

The only requirement common to all is to include the copyright notice and license text when redistributing the source code.

For binary distributions, most of these licenses (MIT, zlib, Public Domain, MIT-0) do not require attribution in the binary itself, though it is appreciated.

If you use **mbedTLS** (tcxTls addon) and choose GPL-2.0, additional obligations apply to derivative works.

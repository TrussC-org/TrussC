# Web 빌드 설정

TrussC의 같은 소스 코드를 Emscripten으로 WebAssembly로 빌드하여 브라우저에서 실행할 수 있습니다.
SDK를 미리 설치할 필요가 없습니다. 렌더링에는 WebGPU 또는 WebGL을 사용합니다.

## Hub에서 빌드하기

프로젝트를 열고 렌치 메뉴에서 **WEB**을 활성화합니다. Web 타깃 표시는 SDK 설치 여부에 따라 달라지지 않습니다.
**RUN Web (WebGPU)**를 누르면 빌드를 시작합니다. WebGL을 선택한 경우 **RUN Web (WebGL)**로 표시합니다.
SDK를 찾을 수 없으면 다운로드 용량, 설치 후 예상 용량(약 2 GB), 저장 경로를 표시하는 확인 대화 상자를 엽니다.
**Download**를 선택하면 진행 상황을 표시하고 설치 후 빌드를 계속합니다.
**Cancel** 또는 다운로드 중 **STOP**으로 취소하면 일반 화면으로 돌아갑니다.
WEB을 활성화하는 것만으로는 다운로드 승인을 요청하지 않습니다.
빌드 후 표시된 localhost URL을 브라우저에서 엽니다. **STOP**으로 서버를 중지합니다.

## 터미널에서 빌드하기

```bash
trusscli update --web
trusscli build --web
trusscli run --web
```

첫 빌드에서 SDK가 없으면 용량과 저장 경로를 확인하고 다운로드를 승인합니다.
자동 실행 시 `trusscli build --web --yes`로 승인할 수 있습니다.
Linux에서는 `PATH`에 `python3`가 필요합니다. macOS와 Windows에서는 SDK에 포함된 Python을 사용합니다.
SDK를 설치하거나 선택하는 C++ API는 없습니다.

## API의 Web 지원 확인

`TC_PLATFORMS`는 API가 지원하는 플랫폼, `TC_BACKENDS`는 지원하는 렌더링 백엔드를 나타냅니다.
앱에서 호출한 API의 목록에 `web` 또는 선택한 WebGPU/WebGL2 백엔드가 없으면 Web 빌드에서
호출 위치에 경고가 표시됩니다. 이 주석은 레퍼런스 배지에도 사용됩니다. 네이티브 빌드에서는 이 경고가 나오지 않습니다.
정확한 경고 문구는 다음과 같습니다(목록 부분은 선언의 문자열로 바뀝니다).

```text
not available on Web (works on: macos, windows, linux)
not available with the WebGPU backend (works with: metal, d3d11, opengl, gles, vulkan, webgl2)
not available with the WebGL2 backend (works with: metal, d3d11, opengl, gles, vulkan, webgpu)
not available on Web without pthreads (works on: macos, windows, linux, android, ios)
```

선택적 힌트는 닫는 괄호 뒤에 붙습니다. pthreads가 없는 Web 빌드에서는 스레드 API에 경고가 나옵니다.
`tcApp::setup()` 안에서 네이티브 전용 호출을 가드하여 브라우저에서는 지원되는 경로를 사용하세요.

```cpp
#ifndef __EMSCRIPTEN__
tc::setWindowDecorated(false);
#endif
```

`trusscli build --web`은 마지막에 앱의 경고를 중복 없는 **Web API warnings** 목록으로 다시 표시합니다.
파일, 행, 열, API 이름과 경고 문구를 포함하며 원래 컴파일러 경고도 그대로 표시합니다.
네이티브 앱이나 Web 출력을 빌드하거나 링크하지 않고 확인하려면 다음을 실행하세요.

```bash
trusscli build --check-web
```

프로젝트의 `web` 프리셋을 `build-web/`에 구성하고 셰이더 헤더를 준비한 뒤 `compile_commands.json`의 컴파일러로
앱 자체 소스에만 `-fsyntax-only`를 실행합니다. include, define, 애드온, 저장된 Web 백엔드와
`__EMSCRIPTEN__` 분기는 Web 빌드와 같습니다. SDK 선택과 설치 승인도 `--web`과 같습니다.
먼저 위의 `trusscli update --web`으로 Web 타깃을 활성화하세요. 마지막에 같은 경고 목록을 표시하며,
발견된 항목이 없으면 `No Web-unavailable API is used.`를 표시합니다. 구문 검사가 성공하면 경고가
있어도 종료 코드는 0입니다. 컴파일 오류는 표시하고 0이 아닌 코드를 반환합니다.
`--check-web`은 단독으로 사용하세요. `--web`, `--android`, `--ios`와 함께 쓰면 오류입니다.
이것은 CLI 설정이며 검사를 실행하는 C++ API는 없습니다.

## 저장 경로와 기존 SDK

SDK는 `~/.trussc/emsdk/<version>`에 공유 저장합니다. Windows에서는 `%USERPROFILE%/.trussc/emsdk/<version>`을 사용합니다.
`TRUSSC_CACHE_DIR`로 `.trussc`에 해당하는 캐시 root를 변경할 수 있습니다. 다른 디스크로 연결한 symlink도 사용할 수 있습니다.
환경의 선택을 우선합니다. 유효한 `EMSDK`, `PATH`의 `emcc`로 찾은 SDK, 명시적으로 설정한 `TRUSSC_CACHE_DIR` 안에 설치가 완료된 고정 버전 SDK 순서입니다.
어느 것도 SDK를 선택하지 않으면 `build-web/CMakeCache.txt`에 기록된 기존 toolchain을 계속 사용합니다. 캐시에 기록이 없으면 저장된 프리셋의 기존 toolchain을 사용합니다. 저장된 프리셋이나 기본 홈 캐시만으로는 이미 구성한 프로젝트의 SDK를 전환하지 않습니다.
기록된 toolchain이 없으면 기존과 같이 `EMSDK`, `PATH`, 공유 캐시 순서로 검색하고, 필요하면 다운로드 승인을 요청합니다. 비어 있거나 설치가 완료되지 않은 캐시 root는 SDK를 선택하지 않습니다. `TRUSSC_CACHE_DIR` 값이 빈 문자열이면 오류가 발생합니다.
해결된 toolchain 경로가 다르면 이유를 표시하고 프로젝트와 공유 core를 함께 전환하며 core를 다시 빌드합니다(소형 노트북에서 약 5~7분). 서로 다른 SDK를 선택하는 환경을 오갈 때마다 이 비용이 발생합니다. 환경을 바꾸지 않고 다시 실행하면 증분 빌드를 유지합니다. symlink를 통해 같은 경로를 가리키면 전환하지 않습니다.
SDK를 선택하는 C++ API는 없습니다. 사용할 SDK를 활성화하거나 `TRUSSC_CACHE_DIR`를 설정한 후 평소처럼 빌드합니다(`--check-web`에도 같은 선택 규칙이 적용됩니다).

```bash
trusscli build --web
```

공유 캐시를 사용하면 `emsdk_env`를 실행할 필요가 없습니다.

특정 버전 또는 사용하지 않는 캐시를 삭제할 수 있습니다.

```bash
trusscli cache remove --emsdk <version>
trusscli cache autoremove
```

렌더링 백엔드, 수동 CMake 빌드, 배포 및 브라우저 지원에 관한 자세한 내용은 [Web Build](WEB_BUILD.md)에서 확인할 수 있습니다.

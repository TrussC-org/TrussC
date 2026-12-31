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

## 저장 경로와 기존 SDK

SDK는 `~/.trussc/emsdk/<version>`에 공유 저장합니다. Windows에서는 `%USERPROFILE%/.trussc/emsdk/<version>`을 사용합니다.
`TRUSSC_CACHE_DIR`로 `.trussc`에 해당하는 캐시 root를 변경할 수 있습니다. 다른 디스크로 연결한 symlink도 사용할 수 있습니다.
이미 구성한 프로젝트는 `build-web/CMakeCache.txt`에 기록된 toolchain 파일이 존재하는 동안 계속 사용합니다. 해당 기록이 없으면 저장된 프리셋의 기존 toolchain을 사용합니다.
그 외에는 `EMSDK`, 다음으로 `PATH`의 `emcc`, 마지막으로 공유 캐시 순서로 검색합니다.
이 프로젝트를 다른 SDK로 전환하려면 전환할 SDK를 셸에서 활성화한 후 toolchain 경로를 해당 SDK의 경로로 바꾸고 프로젝트 디렉터리에서 다음 명령을 실행합니다.

```bash
cmake -E rm -rf build-web
cmake --preset web -DCMAKE_TOOLCHAIN_FILE="/path/to/another/emsdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake"
```

공유 캐시를 사용하면 `emsdk_env`를 실행할 필요가 없습니다.

특정 버전 또는 사용하지 않는 캐시를 삭제할 수 있습니다.

```bash
trusscli cache remove --emsdk <version>
trusscli cache autoremove
```

렌더링 백엔드, 수동 CMake 빌드, 배포 및 브라우저 지원에 관한 자세한 내용은 [Web Build](WEB_BUILD.md)에서 확인할 수 있습니다.

#!/usr/bin/env bash
# Provisioning belongs to the dedicated runner user, never to a CI job.
set -euo pipefail
fail() {
    echo "::error::Air runner: $*; ask the owner to provision the dedicated runner user before enabling MACOS_RUNNER=air." >&2
    exit 1
}
for tool in cmake node npm python3 ccache clang++ git xcodebuild xcrun; do
    command -v "$tool" >/dev/null 2>&1 || fail "missing required tool '$tool'"
done
node_version="$(node --version)"
[[ "$node_version" =~ ^v([0-9]+)\. ]] && (( BASH_REMATCH[1] >= 24 )) || fail 'Node >= 24 is required'
python3 --version
python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 9) else 1)' || fail 'Python >= 3.9 is required'
xcodebuild -version >/dev/null || fail 'full Xcode is required; check DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer in the runner .env (xcode-select may stay on Command Line Tools)'
for sdk in macosx iphoneos iphonesimulator; do
    xcrun --sdk "$sdk" --show-sdk-path >/dev/null || fail "missing Xcode SDK '$sdk'"
done
# CMake performs the normal pinned download and verifies SHA-256 on every reuse.
# Checkout's git clean removes the workspace link, leaving its target intact.
shdc_cache="$HOME/Library/Caches/TrussC/sokol-shdc"
shdc_workspace="$GITHUB_WORKSPACE/core/tools/sokol-shdc"
mkdir -p "$shdc_cache" "$GITHUB_WORKSPACE/core/tools"
rm -rf "$shdc_workspace"
ln -s "$shdc_cache" "$shdc_workspace"
# Separate dependency revisions so disconnected updates cannot reuse an old pin.
python3 - <<'PYTHON'
import hashlib
import os
from pathlib import Path
root = Path(os.environ['GITHUB_WORKSPACE'])
recipes = sorted(set([root / 'core/CMakeLists.txt'] +
                     list((root / 'core/cmake').glob('*.cmake')) +
                     list((root / 'addons').rglob('CMakeLists.txt')) +
                     list((root / 'addons').rglob('*.cmake'))))
digest = hashlib.sha256()
for recipe in recipes:
    digest.update(str(recipe.relative_to(root)).encode())
    digest.update(b'\0' + recipe.read_bytes() + b'\0')
cache = Path.home() / 'Library/Caches/TrussC/fetchcontent' / digest.hexdigest()
hit = cache.is_dir()
cache.mkdir(parents=True, exist_ok=True)
with open(os.environ['GITHUB_ENV'], 'a', encoding='utf-8') as env:
    env.write(f'TRUSSC_FETCHCONTENT_DIR={cache}\n')
    env.write(f'TRUSSC_FETCHCONTENT_UPDATES_DISCONNECTED={"ON" if hit else "OFF"}\n')
PYTHON
# checkout cleans the workspace; keep compiler objects in the runner user's home.
# No GitHub cache restore/save and no hosted action's 2 GB cap on this cache.
export CCACHE_DIR="$HOME/Library/Caches/TrussC/ccache"
mkdir -p "$CCACHE_DIR"
ccache --max-size=10G
{
    echo "CCACHE_DIR=$CCACHE_DIR"
    echo 'CCACHE_COMPILERCHECK=content'
    for lang in C CXX OBJC OBJCXX; do
        echo "CMAKE_${lang}_COMPILER_LAUNCHER=ccache"
    done
} >> "$GITHUB_ENV"
ccache --show-config

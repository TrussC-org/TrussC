#!/usr/bin/env python3
"""Prepare isolated GCC RelWithDebInfo variants, without running timing rounds."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[3]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', required=True, help='pre-profiler commit')
    parser.add_argument('--tcbuild', type=Path, required=True)
    args = parser.parse_args()
    work = ROOT / '.build/profiling-cost'
    work.mkdir(parents=True, exist_ok=True)
    archive = work / 'base.tar'
    subprocess.run(['git', '-C', str(ROOT), 'archive', '--format=tar', '-o', str(archive), args.base, 'core'], check=True)
    for variant in ('base-fp-off', 'base-fp-on', 'head-fp-off', 'head-fp-on'):
        checkout = work / variant
        if checkout.exists():
            raise SystemExit(f'{checkout} already exists; use a fresh benchmark scratch directory')
        if variant.startswith('base'):
            checkout.mkdir()
            with tarfile.open(archive) as source:
                source.extractall(checkout, filter='data')
        else:
            shutil.copytree(ROOT / 'core', checkout / 'core', ignore=shutil.ignore_patterns('build-*', 'tests'))
        pinned = checkout / 'core/tools/sokol-shdc/sokol-shdc'
        if not pinned.exists():
            pinned.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / 'core/tools/sokol-shdc/sokol-shdc', pinned)
        # Keep the compiler policy fixed within each isolated source tree.
        cmake = checkout / 'core/CMakeLists.txt'
        text = cmake.read_text(encoding='utf-8').replace('    target_compile_options(TrussC PUBLIC "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-fno-omit-frame-pointer>")\n', '')
        flag = '-fno-omit-frame-pointer' if variant.endswith('on') else '-fomit-frame-pointer'
        text += f'\nif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")\n    target_compile_options(TrussC PUBLIC "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:{flag}>")\nendif()\n'
        cmake.write_text(text, encoding='utf-8')
        build = checkout / 'build'
        subprocess.run([str(args.tcbuild), 'cmake', '-S', str(Path(__file__).parent), '-B', str(build),
                        '-DCMAKE_C_COMPILER=gcc', '-DCMAKE_CXX_COMPILER=g++', '-DCMAKE_BUILD_TYPE=RelWithDebInfo',
                        '-DFETCHCONTENT_FULLY_DISCONNECTED=ON', f'-DTRUSSC_DIR={checkout}/core'], check=True)
        subprocess.run([str(args.tcbuild), 'cmake', '--build', str(build)], check=True)
    archive.unlink()
    print(f'Variants ready under {work}; run compare.py only on a quiet machine.')


if __name__ == '__main__':
    main()

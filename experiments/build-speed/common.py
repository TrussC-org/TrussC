"""Shared, stdlib-only helpers for the build-speed experiments."""
import argparse
import hashlib
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import platform
import re
import shutil
import statistics
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
NATIVE = {'Linux': 'linux', 'Darwin': 'macos', 'Windows': 'windows'}[platform.system()]


def positive(value):
    result = int(value)
    if result < 1:
        raise argparse.ArgumentTypeError('must be at least 1')
    return result


def parser(description):
    p = argparse.ArgumentParser(description=description)
    p.add_argument('--tc-root', type=Path, default=ROOT)
    p.add_argument('--runs', type=positive, default=3)
    p.add_argument('-j', '--jobs', type=positive, default=4)
    p.add_argument('--config', default='RelWithDebInfo')
    p.add_argument('--cool-down', type=float, default=0)
    p.add_argument('--compiler', help='C++ compiler path (fresh builds only)')
    p.add_argument('--results', type=Path, default=HERE / 'results')
    return p


def run(command, cwd=None, env=None):
    command = list(map(str, command))
    start = time.perf_counter()
    result = subprocess.run(command, cwd=cwd, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors='replace')
    elapsed = time.perf_counter() - start
    if result.returncode:
        raise RuntimeError(f'{subprocess.list2cmdline(command)}\n{result.stdout}')
    return elapsed, result.stdout


def output(command):
    return run(command)[1].strip()


def compiler_info(compiler):
    # cl can return failure for a version probe with no input file.
    name = Path(compiler).name.lower()
    if name in ('cl', 'cl.exe'):
        version = subprocess.run([compiler, '/Bv'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 text=True, errors='replace').stdout.strip()
    else:
        version = output([compiler, '--version'])
    identity = 'MSVC' if name in ('cl', 'cl.exe') else ('Clang' if 'clang' in version.lower() else 'GNU')
    return {'path': str(compiler), 'id': identity, 'version': version}


def cache_value(build, key):
    for line in (build / 'CMakeCache.txt').read_text(encoding='utf-8').splitlines():
        if line.startswith(key + ':'):
            return line.split('=', 1)[1]
    raise RuntimeError(f'{key} missing from {build}/CMakeCache.txt')


class Results:
    def __init__(self, args, script, compiler):
        self.args = args
        if args.cool_down < 0:
            raise ValueError('--cool-down must be nonnegative')
        cpu = platform.processor()
        if platform.system() == 'Linux':
            cpu = next((x.split(':', 1)[1].strip() for x in Path('/proc/cpuinfo').read_text().splitlines()
                        if x.startswith('model name')), cpu)
        elif platform.system() == 'Darwin':
            cpu = output(['sysctl', '-n', 'machdep.cpu.brand_string'])
        elif platform.system() == 'Windows':
            import winreg
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'HARDWARE\DESCRIPTION\System\CentralProcessor\0') as key:
                cpu = winreg.QueryValueEx(key, 'ProcessorNameString')[0].strip()
        stamp = datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
        machine = re.sub(r'[^A-Za-z0-9_.-]', '_', platform.node())
        args.results.mkdir(parents=True, exist_ok=True)
        self.path = args.results / f'{machine}-{script}-{stamp}.jsonl'
        self.write({'type': 'machine', 'os': platform.platform(), 'cpu': cpu,
                    'cores': os.cpu_count(), 'compiler': compiler_info(compiler),
                    'cmake': output(['cmake', '--version']),
                    'commit': output(['git', '-C', args.tc_root, 'rev-parse', 'HEAD']),
                    'jobs': args.jobs, 'config': args.config, 'cool_down': args.cool_down,
                    'ccache_disable': os.environ.get('CCACHE_DISABLE'),
                    'arguments': {k: str(v) if isinstance(v, Path) else v for k, v in vars(args).items()}})
        print(f'Results: {self.path}', flush=True)
        print('| Measurement | Median seconds | Bytes |\n|---|---:|---:|', flush=True)
        self.started = False

    def write(self, record):
        with self.path.open('a', encoding='utf-8') as stream:
            stream.write(json.dumps(record) + '\n')

    def pause(self):
        if self.started and self.args.cool_down:
            time.sleep(self.args.cool_down)
        self.started = True

    def measure(self, name, action, size=None, runs=None, **details):
        samples = []
        byte_samples = []
        for _ in range(runs or self.args.runs):
            self.pause()
            before = output(['uptime']) if shutil.which('uptime') else None
            started = datetime.now(timezone.utc).isoformat()
            seconds = action()
            samples.append(seconds)
            self.write({'type': 'sample', 'name': name, 'index': len(samples),
                        'started_utc': started, 'seconds': seconds, 'uptime_before': before,
                        'uptime_after': output(['uptime']) if before else None})
            if size:
                byte_samples.append(size.stat().st_size)
        byte_count = statistics.median(byte_samples) if byte_samples else None
        record = dict(type='measurement', name=name, seconds=samples,
                      median_seconds=statistics.median(samples), bytes=byte_count, byte_samples=byte_samples, **details)
        self.write(record)
        print(f'| {name} | {record["median_seconds"]:.3f} | {byte_count if byte_count is not None else ""} |', flush=True)
        return record


def clear_directory(path):
    """Preserve build-cache symlinks, deleting only their contents."""
    if path.exists():
        for item in path.iterdir():
            if item.is_dir() and not item.is_symlink():
                shutil.rmtree(item)
            else:
                item.unlink()


def require_shader_compiler(root):
    platform_key = {'Linux': 'linux', 'Darwin': 'osx', 'Windows': 'win32'}[platform.system()]
    if platform.system() != 'Windows' and platform.machine().lower() in ('arm64', 'aarch64'):
        platform_key += '_arm64'
    recipe = (root / 'core/cmake/trussc_shaders.cmake').read_text(encoding='utf-8')
    pin = re.search(r'set\(_TC_SOKOL_SHDC_SHA256_' + platform_key + r' \"([a-f0-9]+)\"\)', recipe)
    binary = root / 'core/tools/sokol-shdc' / ('sokol-shdc.exe' if os.name == 'nt' else 'sokol-shdc')
    if not pin or not binary.is_file() or hashlib.sha256(binary.read_bytes()).hexdigest() != pin[1]:
        raise RuntimeError('Prepopulate the pinned shader compiler before running; downloads are forbidden: ' + str(binary))


def configure(args, project, app_pch='off', core_pch='auto', extra=(), env=None):
    require_shader_compiler(args.tc_root.resolve())
    # Keep the native preset's generator, folder and toolchain.
    return run(['cmake', '--preset', NATIVE,
                f'-DCMAKE_BUILD_TYPE={args.config}', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
                '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
                f'-DTRUSSC_DIR={args.tc_root.resolve() / "core"}',
                f'-DTC_EXP_APP_PCH={app_pch.upper()}', f'-DTC_EXP_CORE_PCH={core_pch.upper()}',
                *([f'-DCMAKE_CXX_COMPILER={args.compiler}'] if args.compiler else []),
                *(['-DCMAKE_C_COMPILER_LAUNCHER=', '-DCMAKE_CXX_COMPILER_LAUNCHER=']
                  if (env or os.environ).get('CCACHE_DISABLE') == '1' else []),
                *extra], cwd=project, env=env)


def record_build(results, build):
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8')
    results.write({'type': 'build_configuration', 'core_build': str(core_directory(build)),
                   'cache': [line for line in cache.splitlines() if line.startswith(('CMAKE_CXX_', 'CMAKE_C_COMPILER', 'TC_EXP_', 'CMAKE_GENERATOR:'))]})


def build_command(args, build, target=None):
    return ['cmake', '--build', build, '--config', args.config, '--parallel', args.jobs,
            *(['--target', target] if target else [])]


def core_directory(build):
    targets = (build / 'CMakeFiles/TargetDirectories.txt').read_text(encoding='utf-8').splitlines()
    target = next((Path(p) for p in targets if p.replace('\\', '/').endswith('/CMakeFiles/TrussC.dir')), None)
    if target is None:
        raise RuntimeError('Cannot locate TrussC target in ' + str(build))
    return target.parent.parent


def core_snapshot(build):
    files = [p for p in core_directory(build).rglob('*')
             if p.suffix in ('.o', '.obj', '.a', '.lib', '.pch', '.gch')]
    if not files:
        raise RuntimeError('No core artifacts found in ' + str(core_directory(build)))
    return {str(p): (p.stat().st_mtime_ns, p.stat().st_size) for p in files}


def app_clean(build):
    # Ninja's clean target would also clean core. Remove only app objects/PCH
    # (and let their missing outputs force relinking).
    found = False
    for directory in (build / 'CMakeFiles').glob('*.dir'):
        for item in directory.rglob('*'):
            if item.is_file() and (item.suffix in ('.o', '.obj', '.pch', '.gch') or item.name.endswith('.d')):
                item.unlink()
                found = True
    if not found:
        raise RuntimeError('No app objects found to clean in ' + str(build))


def app_build(args, build, expected_core, env=None):
    seconds, text = run(build_command(args, build), env=env)
    # Check both output (a recompile that ccache satisfies still counts) and artifacts.
    if re.search(r'(Building|Generating).*TrussC\.dir.*(\.(cpp|c|mm|m)\.(o|obj)|cmake_pch)', text):
        raise RuntimeError('Core rebuilt during app-only measurement:\n' + text)
    if core_snapshot(build) != expected_core:
        raise RuntimeError('Core artifacts changed during app-only measurement:\n' + text)
    return seconds

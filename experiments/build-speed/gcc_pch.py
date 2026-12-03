"""Serial, uncached GCC app-PCH investigation (Linux, no downloads).

Run from the checkout: python3 experiments/build-speed/gcc_pch.py
The CLI bootstrap is deliberately separate; see GCC-PCH.md / GCC-PCH-RUN.md.
Every configure, build and compiler invocation goes through tcbuild.sh.
"""
from datetime import datetime, timezone
import argparse
import ctypes
import json
import mmap
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import time
from types import SimpleNamespace

from common import ROOT, HERE, app_clean, core_snapshot, build_command

GUARD = '/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh'
SCRATCH = ROOT / '.verification/bs'
EVIDENCE = HERE / 'results'
MANIFEST = EVIDENCE / 'gcc-pch.jsonl'
ENV = dict(os.environ, CCACHE_DISABLE='1', CMAKE_C_COMPILER_LAUNCHER='',
           CMAKE_CXX_COMPILER_LAUNCHER='')
COMPILERS = {'cc1plus', 'cc1', 'clang', 'clang++', 'clang++-18', 'ld', 'collect2', 'make', 'gmake'}


def record(row):
    with MANIFEST.open('a') as stream:
        stream.write(json.dumps(row) + '\n')


def disk_check():
    free = shutil.disk_usage('/').free
    size = sum(p.stat().st_size for p in (ROOT / '.verification').rglob('*') if p.is_file())
    if free < 15 * 1024**3 or size >= 5_000_000_000:
        raise RuntimeError(f'Disk limit reached: free={free}, verification={size}')
    return dict(free_root_bytes=free, verification_bytes=size)


def quiet():
    start = time.monotonic()
    while True:
        ps = subprocess.check_output(['ps', '-eo', 'pid,ppid,comm,args'], text=True)
        processes = [line for line in ps.splitlines()[1:]
                     if len(line.split(None, 3)) >= 3 and line.split(None, 3)[2] in COMPILERS]
        loads = os.getloadavg()
        forced = time.monotonic() - start >= 1200
        if (not processes and loads[0] < 2.0) or forced:
            state = Path.home() / '.local/state/tcbuild.log'
            return dict(timestamp=datetime.now(timezone.utc).isoformat(), loadavg=loads,
                        foreign_compiler_count=len(processes), visible_compilers=processes,
                        process_visibility='sandbox PID namespace; host foreign count unavailable',
                        quiet_timeout=forced, quiet_wait_seconds=time.monotonic() - start,
                        tcbuild_tail=state.read_text().splitlines()[-3:] if state.exists() else [],
                        **disk_check())
        print(f'Waiting for quiet: load={loads[0]:.2f}, visible compilers={len(processes)}', flush=True)
        time.sleep(30)


def execute(label, command, measured=False, cwd=ROOT, allow_failure=False, cache_file=None, cache_mode=None):
    """Inner timing excludes admission; metadata is captured immediately before exec."""
    log = EVIDENCE / f'gcc-pch-{label}.log'
    argv = [GUARD, 'env', 'CCACHE_DISABLE=1', 'CMAKE_C_COMPILER_LAUNCHER=',
            'CMAKE_CXX_COMPILER_LAUNCHER=', sys.executable, Path(__file__).resolve(),
            '--execute', label, '--cwd', cwd]
    if measured:
        argv += ['--measured']
    if cache_file:
        argv += ['--cache-file', cache_file, '--cache-mode', cache_mode]
    argv += ['--', *map(str, command)]
    print(label, flush=True)
    with log.open('w') as stream:
        rc = subprocess.run(list(map(str, argv)), env=ENV, stdout=stream, stderr=subprocess.STDOUT).returncode
    if rc and not allow_failure:
        raise RuntimeError(f'{label}: exit {rc}; see {log}')
    return log


def inner(a):
    before = quiet() if a.measured else dict(**disk_check())
    residency = None
    if a.cache_file:
        with open(a.cache_file, 'rb') as stream:
            if a.cache_mode == 'warm':
                while stream.read(1024 * 1024):
                    pass
            else:
                os.fsync(stream.fileno())
                os.posix_fadvise(stream.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)
        # fincore is optional. No drop_caches and no unrelated-file eviction.
        if shutil.which('fincore'):
            residency = subprocess.check_output(['fincore', a.cache_file], text=True)
        else:
            # mincore observes residency without faulting the mapped file pages in.
            with open(a.cache_file, 'rb') as stream:
                length = os.fstat(stream.fileno()).st_size
                with mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_COPY) as mapping:
                    pages = (length + mmap.PAGESIZE - 1) // mmap.PAGESIZE
                    vector = (ctypes.c_ubyte * pages)()
                    buffer = ctypes.c_char.from_buffer(mapping)
                    libc = ctypes.CDLL(None, use_errno=True)
                    rc = libc.mincore(ctypes.c_void_p(ctypes.addressof(buffer)),
                                      ctypes.c_size_t(length), vector)
                    if rc:
                        raise OSError(ctypes.get_errno(), 'mincore')
                    residency = dict(pages=pages, resident_pages=sum(v & 1 for v in vector))
                    del buffer
    command = a.command[1:] if a.command[:1] == ['--'] else a.command
    started = time.perf_counter()
    rc = subprocess.run(command, cwd=a.cwd, env=ENV).returncode
    elapsed = time.perf_counter()-started
    if rc == 0 and '-O0-' in a.execute and a.execute.endswith('-configure'):
        database = json.loads((a.cwd/'build-linux/compile_commands.json').read_text())
        groups = {'app': [], 'core': []}
        for entry in database:
            flags = [flag for flag in shlex.split(entry['command'])
                     if re.fullmatch(r'-O(?:[0-3sgz]|fast)', flag)]
            group = 'core' if 'CMakeFiles/TrussC.dir' in entry['command'] else 'app'
            groups[group].append(flags)
        assert groups['app'] and all(flags[-1:] == ['-O0'] for flags in groups['app']), groups['app']
        assert groups['core'] and all(flags[-1:] == ['-O2'] for flags in groups['core']), groups['core']
        record(dict(type='o0_scope', label=a.execute, optimization_flags=groups))
    record(dict(type='sample' if a.measured else 'command', label=a.execute,
                command=command, cwd=str(a.cwd), returncode=rc,
                seconds=elapsed, before=before, after=disk_check(), loadavg_after=os.getloadavg(),
                ccache_disable='1', cache_mode=a.cache_mode, fincore=residency))
    return rc


def options(compiler, config):
    return SimpleNamespace(tc_root=ROOT, config='RelWithDebInfo' if config == 'O0' else config,
                           compiler=compiler, jobs=8)


def cfg(a, project, state, label):
    # The guard exports launchers; explicitly clear them in both env and cache.
    extra = ['-DCMAKE_C_COMPILER_LAUNCHER=', '-DCMAKE_CXX_COMPILER_LAUNCHER=']
    if label.endswith('O0'):
        cmake = project/'CMakeLists.txt'
        marker = '\n# Measurement: append -O0 to the app only, like the guest.\n'
        if marker not in cmake.read_text():
            cmake.write_text(cmake.read_text()+marker+
                             'target_compile_options(${PROJECT_NAME} PRIVATE -O0)\n')
    command = ['cmake', '--preset', 'linux', f'-DCMAKE_BUILD_TYPE={a.config}',
               '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
               f'-DTRUSSC_DIR={ROOT / "core"}', f'-DTC_EXP_APP_PCH={state.upper()}',
               '-DTC_EXP_CORE_PCH=AUTO', f'-DCMAKE_CXX_COMPILER={a.compiler}', *extra]
    execute(label+'-'+state+'-configure', command, cwd=project)
    build = project / 'build-linux'
    cache = (build / 'CMakeCache.txt').read_text()
    launchers = [line for line in cache.splitlines() if re.match(r'CMAKE_C(XX)?_COMPILER_LAUNCHER:', line)]
    assert len(launchers) == 2 and all(line.endswith('=') for line in launchers), launchers
    record(dict(type='configuration', label=label, state=state, launchers=launchers,
                cache=cache, compile_commands=json.loads((build/'compile_commands.json').read_text())))
    return build


def check_build(a, build, snapshot, label):
    log = execute(label, build_command(a, build), measured=True)
    assert snapshot == core_snapshot(build), 'Core artifacts changed'
    assert not re.search(r'(Building|Generating).*TrussC\.dir.*(\.(cpp|c|mm|m)\.(o|obj)|cmake_pch)', log.read_text())
    record(dict(type='core_check', label=label, unchanged=True, artifact_count=len(snapshot)))


def profile(a, builds, label):
    for state, build in builds.items():
        database = json.loads((build / 'compile_commands.json').read_text())
        pch = next(iter(build.rglob('*.gch')), None) or next(iter(build.rglob('*.pch')), None)
        if pch:
            record(dict(type='pch_size', label=label, state=state, bytes=pch.stat().st_size))
        for source in ['Widget0.cpp', 'tcApp.cpp', 'cmake_pch.hxx.cxx']:
            entry = next((row for row in database if Path(row['file']).name == source), None)
            if entry is None:
                continue
            command = shlex.split(entry['command'])
            target = SCRATCH / 'profile.o'
            output_index = command.index('-o') + 1
            command[output_index] = str(target)
            # Preserve all other flags, including the CMake PCH include/validation flags.
            command += ['-ftime-report']
            if 'clang' in a.compiler:
                command += ['-ftime-trace']
            log_label = f'{label}-{state}-{source}-profile'
            saved = pch.with_name(pch.name+'.saved') if pch and source == 'cmake_pch.hxx.cxx' else None
            if saved:
                # Time a fresh producer, without allowing implicit reuse of the
                # already-built header beside -include (notably Clang chaining).
                pch.rename(saved)
            try:
                execute(log_label, ['/usr/bin/time', '-v', *command], measured=True, cwd=entry['directory'])
            finally:
                if saved:
                    saved.rename(pch)
            record(dict(type='profile_output', label=log_label, bytes=target.stat().st_size,
                        sections=subprocess.check_output(['size', '-A', target], text=True)
                        if source != 'cmake_pch.hxx.cxx' else None))
            trace = target.with_suffix('.json')
            if trace.exists():
                data = json.loads(trace.read_text())
                totals = {event['name']: event['dur']/1e6 for event in data['traceEvents']
                          if event['name'].startswith('Total ') and 'dur' in event}
                record(dict(type='clang_trace', label=log_label, seconds=totals))
                shutil.move(trace, EVIDENCE / (log_label+'.trace.json'))
            target.unlink(missing_ok=True)
            if source == 'Widget0.cpp' and state == 'on' and 'clang' not in a.compiler:
                for repeat in range(3):
                    for mode in ['warm', 'cold']:
                        execute(f'{log_label}-{mode}-{repeat+1}', ['/usr/bin/time', '-v', *command],
                                measured=True, cwd=entry['directory'], cache_file=pch, cache_mode=mode)
                        target.unlink(missing_ok=True)


def matrix(compiler, config, small=False):
    label = ('small' if small else ('clang' if 'clang' in compiler else 'gcc')) + '-' + config
    a = options(compiler, config)
    builds = {}
    for state in ['off', 'on']:
        project = SCRATCH / (label+'-'+state)
        if small:
            shutil.copytree(ROOT/'examples/templates/emptyExample', project,
                            ignore=shutil.ignore_patterns('build-*', 'bin', '.trussc', 'CMakePresets.json'))
            execute(label+'-'+state+'-generate', [SCRATCH/'bin/trusscli', 'update', '-p', project,
                                               '--tc-root', ROOT, '--ide', 'cmake'])
        else:
            execute(label+'-'+state+'-generate', [sys.executable, HERE/'gen_app.py',
                    '--classes', '30', '--trusscli', SCRATCH/'bin/trusscli',
                    '--tc-root', ROOT, project])
        build = cfg(a, project, state, label)
        builds[state] = build
    for repeat in range(1, 6):
        for state, build in builds.items():
            # Makefiles share core rules. Switching app trees reconfigures and
            # relinks the core archive; do that outside the timed app sample.
            execute(f'{label}-{state}-r{repeat}-core-prebuild',
                    build_command(a, build, 'TrussC'))
            snapshot = core_snapshot(build)
            if any(p.is_file() and p.suffix in ('.o', '.obj', '.gch', '.pch')
                   for p in (build/'CMakeFiles').rglob('*')):
                app_clean(build)
            check_build(a, build, snapshot, f'{label}-{state}-r{repeat}-clean')
            if not small:
                for source, action in [('Widget0.cpp', 'cpp'), ('Shared.h', 'header')]:
                    (build.parent/'src'/source).touch()
                    check_build(a, build, snapshot, f'{label}-{state}-r{repeat}-{action}')
    if not small:
        if config != 'Debug':
            profile(a, builds, label)
        else:
            record(dict(type='pch_size', label=label, state='on',
                        bytes=sum(p.stat().st_size for p in builds['on'].rglob('*.gch'))))
    for build in builds.values():
        shutil.rmtree(build.parent)
    record(dict(type='cleanup', projects=[str(build.parent) for build in builds.values()]))


def regressions():
    a = options('g++', 'RelWithDebInfo')
    for case, content in {
        'c': ('probe.c', 'int probe(void) { return 7; }\n'),
        'names': ('probe.cpp', 'namespace isolated { struct Color {}; }\nusing namespace isolated;\nusing namespace tc;\nColor probe;\n'),
        'stb': ('probe.cpp', '#define STB_IMAGE_WRITE_IMPLEMENTATION\n#define STBIW_STATIC\n#include "stb_copy.h"\nint probe() { return stbi_write_png("unused.png", 0, 0, 0, nullptr, 0); }\n'),
        'stb-image': ('probe.cpp', '#define STB_IMAGE_IMPLEMENTATION\n#define STB_IMAGE_STATIC\n#include "stb_copy.h"\nint probe() { return stbi_is_hdr("unused.hdr"); }\n'),
    }.items():
        for state in ['off', 'on']:
            project = SCRATCH / f'case-{case}-{state}'
            execute(f'case-{case}-{state}-generate', [sys.executable, HERE/'gen_app.py',
                    '--classes', '1', '--trusscli', SCRATCH/'bin/trusscli',
                    '--tc-root', ROOT, project])
            # tc namespace should only become visible from the forced PCH in this TU.
            source, text = content
            if case == 'names':
                text = 'namespace trussc {}\nnamespace tc = trussc;\n' + text
            (project/'src'/source).write_text(text)
            if case in ['stb', 'stb-image']:
                header = 'stb_image.h' if case == 'stb-image' else 'stb_image_write.h'
                shutil.copyfile(ROOT/'core/include/stb'/header, project/'src/stb_copy.h')
            build = cfg(a, project, state, f'case-{case}')
            execute(f'case-{case}-{state}-build', build_command(a, build), allow_failure=True)
            if case == 'c' and state == 'on':
                cmake = project/'CMakeLists.txt'
                cmake.write_text(cmake.read_text()+'\ntarget_precompile_headers(${PROJECT_NAME} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:<TrussC.h$<ANGLE-R>>")\n')
                # Reset the target property before applying the scoped replacement.
                cmake.write_text(cmake.read_text().replace('\ntarget_precompile_headers(', '\nset_property(TARGET ${PROJECT_NAME} PROPERTY PRECOMPILE_HEADERS "")\ntarget_precompile_headers('))
                # The experiment switch is OFF here so the scratch-only scoped line is the sole PCH.
                cfg(a, project, 'off', 'case-c-scoped')
                execute('case-c-scoped-build', build_command(a, build), allow_failure=True)
            shutil.rmtree(project)


def c_scoped_retry():
    project = SCRATCH / 'case-c-scoped-fixed'
    execute('case-c-scoped-fixed-generate', [sys.executable, HERE/'gen_app.py',
            '--classes', '1', '--trusscli', SCRATCH/'bin/trusscli', '--tc-root', ROOT, project])
    (project/'src/probe.c').write_text('int probe(void) { return 7; }\n')
    cmake = project/'CMakeLists.txt'
    cmake.write_text(cmake.read_text()+'\ntarget_precompile_headers(${PROJECT_NAME} PRIVATE '
                    '"$<$<COMPILE_LANGUAGE:CXX>:<TrussC.h$<ANGLE-R>>")\n')
    a = options('g++', 'RelWithDebInfo')
    build = cfg(a, project, 'off', 'case-c-scoped-fixed')
    execute('case-c-scoped-fixed-build', build_command(a, build))
    database = json.loads((build/'compile_commands.json').read_text())
    c_entry = next(entry for entry in database if entry['file'].endswith('/probe.c'))
    assert 'cmake_pch' not in c_entry['command'], c_entry
    assert any('cmake_pch.hxx' in entry['command'] for entry in database), 'Missing CXX PCH'
    record(dict(type='excluded_probe', label='case-c-scoped-build',
                reason='Driver genex used an unescaped closing angle; generated a literal include > for C. '
                       'Corrected with $<ANGLE-R>; case-c-scoped-fixed-build passed with CXX-only PCH.',
                c_command=c_entry['command']))
    shutil.rmtree(project)


def stb_private_retry():
    a = options('g++', 'RelWithDebInfo')
    for state in ['off', 'on']:
        project = SCRATCH / ('case-stb-image-'+state)
        execute('case-stb-image-'+state+'-generate', [sys.executable, HERE/'gen_app.py',
                '--classes', '1', '--trusscli', SCRATCH/'bin/trusscli', '--tc-root', ROOT, project])
        shutil.copyfile(ROOT/'core/include/stb/stb_image.h', project/'src/stb_copy.h')
        (project/'src/probe.cpp').write_text('#define STB_IMAGE_IMPLEMENTATION\n#define STB_IMAGE_STATIC\n'
                                           '#include "stb_copy.h"\nint probe() { return stbi_is_hdr("unused.hdr"); }\n')
        build = cfg(a, project, state, 'case-stb-image')
        execute('case-stb-image-'+state+'-build', build_command(a, build), allow_failure=True)
        shutil.rmtree(project)


def clang_debug_size():
    project = SCRATCH / 'clang-Debug-size'
    execute('clang-Debug-size-generate', [sys.executable, HERE/'gen_app.py',
            '--classes', '30', '--trusscli', SCRATCH/'bin/trusscli', '--tc-root', ROOT, project])
    build = cfg(options('clang++-18', 'Debug'), project, 'on', 'clang-Debug-size')
    entry = next(row for row in json.loads((build/'compile_commands.json').read_text())
                 if Path(row['file']).name == 'cmake_pch.hxx.cxx')
    execute('clang-Debug-size-compile', shlex.split(entry['command']), cwd=entry['directory'])
    record(dict(type='pch_size', label='clang-Debug', state='on',
                bytes=sum(p.stat().st_size for p in build.rglob('*.pch'))))
    shutil.rmtree(project)


def clang_o0_profile():
    a = options('clang++-18', 'O0')
    builds = {}
    for state in ['off', 'on']:
        project = SCRATCH / ('clang-O0-'+state)
        execute('clang-O0-'+state+'-generate', [sys.executable, HERE/'gen_app.py',
                '--classes', '30', '--trusscli', SCRATCH/'bin/trusscli', '--tc-root', ROOT, project])
        build = cfg(a, project, state, 'clang-O0')
        if state == 'on':
            entry = next(row for row in json.loads((build/'compile_commands.json').read_text())
                         if Path(row['file']).name == 'cmake_pch.hxx.cxx')
            execute('clang-O0-pch-prebuild', shlex.split(entry['command']), cwd=entry['directory'])
        builds[state] = build
    profile(a, builds, 'clang-O0')
    for build in builds.values():
        shutil.rmtree(build.parent)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--execute')
    p.add_argument('--cwd', type=Path, default=ROOT)
    p.add_argument('--measured', action='store_true')
    p.add_argument('--cache-file', type=Path)
    p.add_argument('--cache-mode', choices=['warm', 'cold'])
    p.add_argument('--phase', choices=['gcc-rel', 'gcc-debug', 'gcc-o0', 'clang', 'clang-debug-size', 'clang-o0-profile', 'regressions', 'c-scoped', 'stb-image', 'small', 'rest', 'all'], default='all')
    p.add_argument('command', nargs=argparse.REMAINDER)
    a = p.parse_args()
    EVIDENCE.mkdir(exist_ok=True)
    if a.execute:
        return inner(a)
    prefixes = {'gcc-rel': ['gcc-RelWithDebInfo-'], 'gcc-debug': ['gcc-Debug-'],
                'gcc-o0': ['gcc-O0-'], 'clang': ['clang-RelWithDebInfo-'],
                'clang-o0-profile': ['clang-O0-'], 'small': ['small-RelWithDebInfo-']}
    selected = (sum(prefixes.values(), []) if a.phase == 'all' else
                sum((v for k, v in prefixes.items() if k != 'gcc-rel'), [])
                if a.phase == 'rest' else prefixes.get(a.phase, []))
    if MANIFEST.exists():
        previous = [json.loads(line) for line in MANIFEST.read_text().splitlines()]
        if any(row['type'] == 'sample' and any(row['label'].startswith(prefix) for prefix in selected)
               for row in previous):
            raise RuntimeError('This phase already has samples. Archive its evidence before a new study; do not mix runs.')
    disk_check()
    plan = [('gcc-rel', 'g++', 'RelWithDebInfo'), ('gcc-debug', 'g++', 'Debug'),
            ('gcc-o0', 'g++', 'O0'), ('clang', 'clang++-18', 'RelWithDebInfo')]
    for phase, compiler, config in plan:
        if a.phase in [phase, 'all'] or (a.phase == 'rest' and phase != 'gcc-rel'):
            matrix(compiler, config)
    if a.phase in ['clang-debug-size', 'rest', 'all']:
        clang_debug_size()
    if a.phase in ['clang-o0-profile', 'rest', 'all']:
        clang_o0_profile()
    if a.phase in ['regressions', 'rest', 'all']:
        regressions()
    if a.phase == 'c-scoped':
        c_scoped_retry()
    if a.phase == 'stb-image':
        stb_private_retry()
    if a.phase in ['small', 'rest', 'all']:
        matrix('g++', 'RelWithDebInfo', small=True)
    record(dict(type='phase_complete', phase=a.phase))
    return 0


if __name__ == '__main__':
    sys.exit(main())

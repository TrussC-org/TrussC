"""Offline warm-ccache content-edit matrix; all compilation uses tcbuild.

Scratch-only extra header and icon SKIP_PRECOMPILE_HEADERS option. No product edits.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import uuid

import gcc_pch as old
import gcc_pch_followup as fu1
from common import ROOT, HERE, app_clean, core_snapshot
from m4 import parse_stats

BASE = ROOT/'.verification/bs'
WORK = BASE/'followup2'
OUT = HERE/'results'
DATA = OUT/'gcc-pch-followup2.jsonl'
PREFIX = 'gcc-pch-followup2'
STATES = ['off', 'on', 'on-skip']


def record(**row):
    with DATA.open('a') as stream:
        stream.write(json.dumps(row)+'\n')


def inner(a):
    if (WORK/'stop').exists():
        print('Research driver stop requested before command execution', flush=True)
        return 2
    # tcbuild exports the shared cache: override it only AFTER guard admission.
    env = dict(os.environ)
    env.pop('CCACHE_DISABLE', None)
    env.update(CCACHE_DIR=str(a.cache), CCACHE_CONFIGPATH=str(WORK/'ccache.conf'),
               CCACHE_SLOPPINESS='pch_defines,time_macros', CCACHE_MAXSIZE='400M',
               CCACHE_LOGFILE=str(OUT/(a.label+'.ccache.log')),
               SOURCE_DATE_EPOCH='1796256000')
    if a.disabled:
        env['CCACHE_DISABLE'] = '1'
    before = old.quiet() if a.timed else old.disk_check()
    stats0 = parse_stats(fu1.capture(['ccache', '--print-stats'], env))
    command = a.command[1:] if a.command[:1] == ['--'] else a.command
    start = time.perf_counter()
    rc = subprocess.run(command, cwd=a.cwd, env=env).returncode
    elapsed = time.perf_counter()-start
    stats1 = parse_stats(fu1.capture(['ccache', '--print-stats'], env))
    record(type='sample' if a.timed else 'command', label=a.label, command=command,
           cwd=str(a.cwd), seconds=elapsed, returncode=rc, before=before,
           after=old.disk_check(), loadavg_after=os.getloadavg(),
           private_cache=str(a.cache), sloppiness='pch_defines,time_macros',
           ccache_disabled=a.disabled, stats_before=stats0, stats_after=stats1,
           stats_delta={k: stats1.get(k, 0)-stats0.get(k, 0) for k in stats1})
    return rc


def execute(label, command, cwd=ROOT, cache=None, timed=False, disabled=False):
    old.disk_check()
    cache = cache or WORK/'unused-cache'
    cache.mkdir(exist_ok=True)
    argv = [old.GUARD, 'env', sys.executable, Path(__file__).resolve(), '--inner',
            '--label', label, '--cwd', cwd, '--cache', cache]
    if timed:
        argv += ['--timed']
    if disabled:
        argv += ['--disabled']
    argv += ['--', *map(str, command)]
    print(label, flush=True)
    log = OUT/(label+'.log')
    with log.open('w') as stream:
        rc = subprocess.run(list(map(str, argv)), stdout=stream, stderr=subprocess.STDOUT).returncode
    if rc:
        raise RuntimeError(f'{label}: {rc}; see {log}')
    return log


def configure(compiler, state):
    label = f'{PREFIX}-{compiler}-{state}'
    project = WORK/f'{compiler}-{state}'
    cache = WORK/(project.name+'-cache')
    execute(label+'-generate', [sys.executable, HERE/'gen_app.py', '--classes', '30',
            '--trusscli', ROOT/'tools/bin/trusscli', '--tc-root', ROOT, project], disabled=True)
    # Include only in implementation files: tcApp/main do not acquire this dependency.
    header = project/'src/EditGroup.h'
    header.write_text('#pragma once\ninline constexpr float edit_step = 0.02f;\n')
    for i in range(10):
        source = project/f'src/Widget{i}.cpp'
        text = source.read_text().replace(f'#include "Widget{i}.h"',
                                         f'#include "Widget{i}.h"\n#include "EditGroup.h"')
        text = text.replace('shared_.step' if i < 3 else '0.01f', 'edit_step')
        source.write_text(text)
    cmake = project/'CMakeLists.txt'
    cmake.write_text(cmake.read_text()+'''
# Research option, generated scratch app only.
option(BS_ICON_SKIP_PCH "Exclude generated icon from app PCH" OFF)
if(BS_ICON_SKIP_PCH)
  set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}_icon.cpp"
    PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
endif()
''')
    execute(label+'-configure', ['cmake', '--preset', 'linux',
            f'-DTRUSSC_DIR={WORK/"source/core"}', '-DCMAKE_BUILD_TYPE=RelWithDebInfo',
            f'-DCMAKE_CXX_COMPILER={compiler}', '-DCMAKE_C_COMPILER=gcc',
            '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
            '-DTC_EXP_APP_PCH='+('OFF' if state == 'off' else 'ON'),
            '-DTC_EXP_CORE_PCH=AUTO', '-DBS_ICON_SKIP_PCH='+('ON' if state == 'on-skip' else 'OFF'),
            '-DCMAKE_C_COMPILER_LAUNCHER=ccache', '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache',
            *(['-DCMAKE_CXX_FLAGS=-Xclang -fno-pch-timestamp'] if compiler == 'clang++-18' else [])],
            cwd=project, cache=cache)
    build = project/'build-linux'
    text = (build/'CMakeCache.txt').read_text()
    launchers = [s for s in text.splitlines() if re.match(r'CMAKE_C(XX)?_COMPILER_LAUNCHER:', s)]
    assert len(launchers) == 2 and all(s.endswith('=ccache') for s in launchers)
    assert 'CMAKE_GENERATOR:INTERNAL=Unix Makefiles' in text
    database = json.loads((build/'compile_commands.json').read_text())
    ordinary = [r for r in database if Path(r['file']).parent.resolve() == (project/'src').resolve()]
    icon = next(r for r in database if r['file'].endswith('_icon.cpp'))
    assert len(ordinary) == 32
    assert all(('cmake_pch.hxx' in r['command']) == (state != 'off') for r in ordinary)
    assert ('cmake_pch.hxx' in icon['command']) == (state == 'on')
    record(type='configuration', label=label, compiler=compiler, state=state,
           cache=text, launchers=launchers, compile_commands=database,
           ordinary_tus=len(ordinary), icon_pch=state == 'on', header_tus=10,
           scratch_cmake=cmake.read_text())
    baseline = {p: p.read_text() for p in [header, project/'src/Widget20.cpp']}
    return build, cache, label, baseline


def restore(baseline):
    for path, text in baseline.items():
        if path.read_text() != text:
            path.write_text(text)


def check_core(build, snapshot, log):
    assert snapshot == core_snapshot(build), 'core changed'
    assert not re.search(r'(Building|Generating).*TrussC\.dir.*(\.(cpp|c)\.o|cmake_pch)', log.read_text())


def measure(build, cache, label, action, state, edit=None):
    snapshot = core_snapshot(build)
    log = execute(label+'-'+action, fu1.buildcmd(build), cache=cache, timed=True)
    check_core(build, snapshot, log)
    sample = json.loads(DATA.read_text().splitlines()[-1])
    d = sample['stats_delta']
    expected = {'warm': (32+(state != 'off'), 0, 1), 'cpp': (0, 1, 0), 'header': (0, 10, 0)}[action]
    actual = (d['direct_cache_hit']+d['preprocessed_cache_hit'], d['cache_miss'], d['unsupported_code_directive'])
    # Explicitly flag mismatches without discarding inconvenient samples.
    ok = actual == expected
    record(type='sample_check', label=label+'-'+action, core_unchanged=True,
           expected_hits_misses_uncacheable=expected, actual_hits_misses_uncacheable=actual,
           counters_match=ok, flagged=not ok, edit=edit,
           core_artifacts=len(snapshot))
    print(f'  {sample["seconds"]:.3f}s counters={actual} expected={expected} match={ok}', flush=True)


def matrix(compiler):
    builds = {state: configure(compiler, state) for state in STATES}
    fingerprints = {}
    for repeat in range(1, 6):
        for state, (build, cache, label, baseline) in builds.items():
            tag = label+f'-r{repeat}'
            # Shared Makefile core ownership switches outside timing.
            execute(tag+'-core', fu1.buildcmd(build, 'TrussC'), cache=cache, disabled=True)
            restore(baseline)
            execute(tag+'-baseline', fu1.buildcmd(build), cache=cache)
            fingerprint = hashlib.sha256((build/'compile_commands.json').read_bytes()).hexdigest()
            fingerprints.setdefault(state, fingerprint)
            assert fingerprint == fingerprints[state], 'baseline compile commands changed across rounds'
            record(type='baseline_check', label=tag, compile_commands_sha256=fingerprint,
                   source_sha256={str(p.relative_to(build.parent)): hashlib.sha256(p.read_bytes()).hexdigest()
                                  for p in sorted((build.parent/'src').iterdir()) if p.is_file()},
                   source_date_epoch='1796256000')
            # Audit actual dependency files, not just generated include statements.
            dependencies = sorted(str(p.relative_to(build)) for p in (build/'CMakeFiles').rglob('*.o.d')
                                  if 'EditGroup.h' in p.read_text())
            assert len(dependencies) == 10, dependencies
            record(type='header_dependencies', label=tag, count=10, files=dependencies)
            app_clean(build)
            measure(build, cache, tag, 'warm', state)
            for action in ['cpp', 'header']:
                restore(baseline)
                execute(tag+'-'+action+'-baseline', fu1.buildcmd(build), cache=cache)
                # UUID-derived unique integer per sample/run; constant is used in function code.
                value = int(uuid.uuid4().hex[:12], 16)
                if action == 'cpp':
                    path = build.parent/'src/Widget20.cpp'
                    content = baseline[path].replace('0.01f', f'{value}.0f')
                else:
                    path = build.parent/'src/EditGroup.h'
                    content = f'#pragma once\ninline constexpr float edit_step = {value}.0f;\n'
                assert content != baseline[path]
                path.write_text(content)
                edit = dict(path=str(path), value=value, sha256=hashlib.sha256(content.encode()).hexdigest())
                measure(build, cache, tag, action, state, edit)
            # Keep all three private caches, but only one app's large outputs at a time.
            app_clean(build)
            for p in (build.parent/'bin').glob('*'):
                if p.is_file():
                    p.unlink()
            old.disk_check()
    for build, cache, label, baseline in builds.values():
        shutil.rmtree(build.parent)
        shutil.rmtree(cache)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--inner', action='store_true')
    p.add_argument('--label')
    p.add_argument('--cwd', type=Path, default=ROOT)
    p.add_argument('--cache', type=Path)
    p.add_argument('--timed', action='store_true')
    p.add_argument('--disabled', action='store_true')
    p.add_argument('command', nargs=argparse.REMAINDER)
    a = p.parse_args()
    if a.inner:
        return inner(a)
    if DATA.exists() or WORK.exists():
        raise RuntimeError('Existing study/scratch: archive evidence and clean owned scratch first')
    OUT.mkdir(exist_ok=True)
    # Reuse the proven read-only core facade setup with this study's paths/writer.
    fu1.WORK, fu1.DATA, fu1.record = WORK, DATA, record
    fu1.prepare()
    record(type='machine', hostname=os.uname().nodename,
           cpu=next(s.split(':', 1)[1].strip() for s in Path('/proc/cpuinfo').read_text().splitlines() if s.startswith('model name')),
           clang_pch_cache_flag='-Xclang -fno-pch-timestamp', source_date_epoch='1796256000')
    (WORK/'ccache.conf').write_text('max_size = 400M\nbase_dir =\nhash_dir = false\n')
    for compiler in ['g++', 'clang++-18']:
        matrix(compiler)
        shutil.rmtree(WORK/'source/core/build-linux')
        (WORK/'source/core/build-linux').mkdir()
    record(type='cleanup', removed=str(WORK), disk_before=old.disk_check())
    shutil.rmtree(WORK)
    if not any(BASE.iterdir()):
        BASE.rmdir()
    record(type='complete', disk_after=old.disk_check())
    return 0


if __name__ == '__main__':
    sys.exit(main())

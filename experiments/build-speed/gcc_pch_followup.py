"""Offline follow-up: private ccache matrix and linked ELF evidence. No product edits."""
import argparse
import collections
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import time

import gcc_pch as old
from common import ROOT, HERE, app_clean, core_snapshot, require_shader_compiler
from m4 import parse_stats

BASE = ROOT / '.verification/bs'
WORK = BASE / 'followup1'
OUT = HERE / 'results'
DATA = OUT / 'gcc-pch-followup1.jsonl'


def record(**row):
    with DATA.open('a') as f:
        f.write(json.dumps(row) + '\n')


def capture(argv, env=None):
    return subprocess.check_output(list(map(str, argv)), env=env, text=True)


def inner(a):
    env = dict(os.environ)
    env.pop('CCACHE_DISABLE', None)
    env.update(CCACHE_DIR=str(a.cache), CCACHE_CONFIGPATH=str(WORK/'ccache.conf'),
               CCACHE_SLOPPINESS=a.sloppiness, CCACHE_MAXSIZE='700M',
               CCACHE_LOGFILE=str(OUT/(a.label+'.ccache.log')))
    if '-binary' in a.label:
        env['SOURCE_DATE_EPOCH'] = '1796256000'
    if a.disabled:
        env['CCACHE_DISABLE'] = '1'
    before = old.quiet() if a.timed else old.disk_check()
    stats0 = parse_stats(capture(['ccache', '--print-stats'], env))
    command = a.command[1:] if a.command[:1] == ['--'] else a.command
    start = time.perf_counter()
    rc = subprocess.run(command, cwd=a.cwd, env=env).returncode
    elapsed = time.perf_counter()-start
    stats1 = parse_stats(capture(['ccache', '--print-stats'], env))
    record(type='sample' if a.timed else 'command', label=a.label,
           command=command, cwd=str(a.cwd), seconds=elapsed, returncode=rc,
           before=before, after=old.disk_check(), private_cache=str(a.cache),
           sloppiness=a.sloppiness, ccache_disabled=a.disabled,
           stats_delta={k: stats1.get(k, 0)-stats0.get(k, 0) for k in stats1},
           stats_before=stats0, stats_after=stats1)
    return rc


def execute(label, command, cwd=ROOT, cache=None, timed=False, disabled=False):
    cache = cache or WORK/'unused-cache'
    cache.mkdir(exist_ok=True)
    argv = [old.GUARD, 'env', sys.executable, Path(__file__).resolve(),
            '--inner', '--label', label, '--cwd', cwd, '--cache', cache]
    if timed:
        argv += ['--timed']
    if disabled:
        argv += ['--disabled']
    argv += ['--', *map(str, command)]
    print(label, flush=True)
    log = OUT/(label+'.log')
    with log.open('w') as f:
        rc = subprocess.run(list(map(str, argv)), stdout=f, stderr=subprocess.STDOUT).returncode
    if rc:
        raise RuntimeError(f'{label}: {rc}; {log}')
    return log


def prepare():
    require_shader_compiler(ROOT)
    WORK.mkdir(parents=True, exist_ok=False)
    (WORK/'ccache.conf').write_text('max_size = 700M\nbase_dir =\nhash_dir = false\n')
    # Read-only source facade keeps Makefiles' hard-coded core/build-linux in scratch.
    facade = WORK/'source'
    core = facade/'core'
    core.mkdir(parents=True)
    for item in (ROOT/'core').iterdir():
        if not item.name.startswith('build-'):
            (core/item.name).symlink_to(item)
    (core/'build-linux').mkdir()
    for name in ['addons', 'examples']:
        (facade/name).symlink_to(ROOT/name)
    version = capture(['git', 'describe', '--tags', '--always', '--dirty', '--match', 'v[0-9]*']).strip()
    (facade/'.git_archival.txt').write_text('describe: '+version+'\n')
    record(type='environment', commit=capture(['git', 'rev-parse', 'HEAD']).strip(),
           ccache=capture(['ccache', '--version']), core_facade=str(core),
           gcc=capture(['g++', '--version']), clang=capture(['clang++-18', '--version']),
           cmake=capture(['cmake', '--version']),
           trusscli_sha256=hashlib.sha256((ROOT/'tools/bin/trusscli.real').read_bytes()).hexdigest(),
           source_version=version, initial_disk=old.disk_check())


def configure(project, compiler, config, state, cached):
    label = f'fu1-{compiler}-{config}-{state}' + ('' if cached else '-binary')
    cache = WORK/(label+'-cache')
    if not project.exists():
        execute(label+'-generate', [sys.executable, HERE/'gen_app.py', '--classes', '30',
                '--trusscli', ROOT/'tools/bin/trusscli', '--tc-root', ROOT, project], disabled=True)
        if project.name == 'binary-app':
            cmake = project/'CMakeLists.txt'
            cmake.write_text(cmake.read_text()+'\ntarget_link_options(${PROJECT_NAME} PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/link.map")\n')
    launcher = 'ccache' if cached else ''
    execute(label+'-configure', ['cmake', '--preset', 'linux',
            f'-DTRUSSC_DIR={WORK/"source/core"}', f'-DCMAKE_BUILD_TYPE={config}',
            f'-DCMAKE_CXX_COMPILER={compiler}', '-DCMAKE_C_COMPILER=gcc',
            '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
            f'-DTC_EXP_APP_PCH={state.upper()}', '-DTC_EXP_CORE_PCH=AUTO',
            f'-DCMAKE_C_COMPILER_LAUNCHER={launcher}',
            f'-DCMAKE_CXX_COMPILER_LAUNCHER={launcher}'], cwd=project, cache=cache, disabled=not cached)
    build = project/'build-linux'
    text = (build/'CMakeCache.txt').read_text()
    launchers = [s for s in text.splitlines() if re.match(r'CMAKE_C(XX)?_COMPILER_LAUNCHER:', s)]
    assert len(launchers) == 2 and all(s.endswith('='+launcher) for s in launchers)
    record(type='configuration', label=label, cache=text, launchers=launchers,
           compile_commands=json.loads((build/'compile_commands.json').read_text()))
    return build, cache, label


def buildcmd(build, target=None):
    return ['cmake', '--build', build, '--parallel', '8', *(['--target', target] if target else [])]


def measure(build, cache, label, action):
    snapshot = core_snapshot(build)
    log = execute(label+'-'+action, buildcmd(build), cache=cache, timed=True)
    assert snapshot == core_snapshot(build), 'core changed'
    assert not re.search(r'(Building|Generating).*TrussC\.dir.*(\.(cpp|c)\.o|cmake_pch)', log.read_text())
    record(type='core_check', label=label+'-'+action, unchanged=True)


def size_evidence(build, label):
    link = next((build/'CMakeFiles').glob('*.dir/link.txt'))
    argv = shlex.split(link.read_text())
    exe = Path(argv[argv.index('-o')+1])
    if not exe.is_absolute():
        exe = build/exe
    objects = list(link.parent.rglob('*.o'))
    copy = WORK/'stripped-copy'
    shutil.copyfile(exe, copy)
    subprocess.run(['strip', '--strip-all', copy], check=True)
    symbols = capture(['nm', '-C', '--size-sort', '--print-size', exe])
    sections = capture(['readelf', '-SW', exe])
    (OUT/(label+'.nm.txt')).write_text(symbols)
    (OUT/(label+'.sections.txt')).write_text(sections)
    if (build/'link.map').exists():
        shutil.copyfile(build/'link.map', OUT/(label+'.link.map'))
    groups = {}
    signatures = collections.Counter()
    for obj in objects:
        text = capture(['readelf', '--section-groups', obj])
        names = re.findall(r"COMDAT group section \[\s*\d+\] `[^']+' \[([^\]]+)\]", text)
        groups[str(obj.relative_to(build))] = len(names)
        signatures.update(names)
    duplicate = [(k, v) for k, v in signatures.items() if v > 1]
    # Capture one actual duplicated function's copies in objects and linked binary.
    linked_symbols = capture(['nm', '--defined-only', '--print-size', exe]).splitlines()
    defined_names = {s.split()[-1] for s in linked_symbols if s.split()}
    probe = next((k for k, v in duplicate if k.startswith('_Z') and k in defined_names), None)
    probe_rows = {}
    if probe:
        for obj in objects:
            lines = capture(['nm', '--defined-only', '--print-size', obj]).splitlines()
            matches = [s for s in lines if s.split()[-1:] == [probe]]
            if matches:
                probe_rows[str(obj.relative_to(build))] = matches
    linked_probe = [s for s in linked_symbols
                    if s.split()[-1:] == [probe]]
    discarded_probe = None
    if (build/'link.map').exists() and probe:
        maptext = (build/'link.map').read_text()
        discarded = maptext.split('Discarded input sections', 1)[1].split('Memory Configuration', 1)[0]
        discarded_probe = discarded.count('.text.'+probe)
    record(type='binary', label=label, executable_bytes=exe.stat().st_size,
           link_command=argv,
           size=capture(['size', exe]), stripped_bytes=copy.stat().st_size,
           stripped_sha256=hashlib.sha256(copy.read_bytes()).hexdigest(),
           object_bytes=sum(p.stat().st_size for p in objects), object_count=len(objects),
           comdat_groups=groups, total_comdat=sum(groups.values()),
           unique_comdat=len(signatures), duplicated_comdat_signatures=len(duplicate),
           redundant_comdat_instances=sum(v-1 for k, v in duplicate),
           comdat_signature_counts=dict(signatures),
           probe=probe, probe_object_copies=probe_rows, probe_linked=linked_probe,
           discarded_probe_text_copies=discarded_probe)
    copy.unlink()


def matrix(config):
    builds = {}
    for state in ['off', 'on']:
        project = WORK/('cache-'+config+'-'+state)
        builds[state] = configure(project, 'g++', config, state, True)
    for repeat in range(1, 6):
        for state, (build, cache, label) in builds.items():
            tag = label+f'-r{repeat}'
            execute(tag+'-core', buildcmd(build, 'TrussC'), cache=cache)
            # Delete only this variant's private cache; configuration remains private too.
            shutil.rmtree(cache)
            cache.mkdir()
            if list((build/'CMakeFiles').rglob('*.o')):
                app_clean(build)
            measure(build, cache, tag, 'cold')
            app_clean(build)
            measure(build, cache, tag, 'warm')
            for filename, action in [('Widget0.cpp', 'cpp'), ('Shared.h', 'header')]:
                (build.parent/'src'/filename).touch()
                measure(build, cache, tag, action)
    for build, cache, label in builds.values():
        shutil.rmtree(build.parent)
        shutil.rmtree(cache)


def binary_sizes(compiler, config):
    project = WORK/'binary-app'
    snapshot = None
    for state in ['off', 'on']:
        build, cache, label = configure(project, compiler, config, state, False)
        if state == 'on':
            app_clean(build)
        execute(label+'-build', buildcmd(build), cache=cache, disabled=True)
        if snapshot is None:
            snapshot = core_snapshot(build)
        else:
            assert snapshot == core_snapshot(build), 'Core changed within binary pair'
            record(type='binary_core_check', label=label, unchanged=True)
        size_evidence(build, label)
        if compiler == 'g++':
            database = json.loads((build/'compile_commands.json').read_text())
            entry = next(r for r in database if r['file'].endswith('_icon.cpp'))
            command = shlex.split(entry['command'])
            obj = WORK/'icon-diagnostic.o'
            command[command.index('-o')+1] = str(obj)
            execute(label+'-icon-diagnostic', ['/usr/bin/time', '-v', *command],
                    cwd=entry['directory'], cache=cache, timed=True, disabled=True)
            obj.unlink()
        shutil.rmtree(cache)
    shutil.rmtree(project)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--inner', action='store_true')
    p.add_argument('--label')
    p.add_argument('--cwd', type=Path, default=ROOT)
    p.add_argument('--cache', type=Path)
    p.add_argument('--sloppiness', default='pch_defines,time_macros')
    p.add_argument('--timed', action='store_true')
    p.add_argument('--disabled', action='store_true')
    p.add_argument('--sizes-only', action='store_true')
    p.add_argument('command', nargs=argparse.REMAINDER)
    a = p.parse_args()
    if a.inner:
        return inner(a)
    if DATA.exists() and not a.sizes_only:
        raise RuntimeError('Evidence exists; do not mix studies')
    prepare()
    for config in ['RelWithDebInfo', 'Debug']:
        if not a.sizes_only:
            matrix(config)
        binary_sizes('g++', config)
        binary_sizes('clang++-18', config)
        # Core config/compiler will change: retain no previous core build artifacts.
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

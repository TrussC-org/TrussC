"""Reproduce the Linux follow-up serially; every configure/build is guarded."""
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
from common import ROOT, HERE, clear_directory

GUARD = '/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh'
SCRATCH = ROOT / '.verification/bs'
RESULTS = HERE / 'results'
STAMP = datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ')
MANIFEST = RESULTS / f'linux-followup-{STAMP}.jsonl'
DEADLINE = datetime(2026, 12, 2, 18, 20, tzinfo=timezone.utc).timestamp()


def record(row):
    with MANIFEST.open('a') as stream:
        stream.write(json.dumps(row) + '\n')


def uptime():
    return subprocess.check_output(['uptime'], text=True).strip()


def call(label, command, cache=False):
    if time.time() > DEADLINE:
        raise TimeoutError('03:20 JST cutoff: preserve time for reporting/cleanup')
    env_command = ['env', '-u', 'CCACHE_DISABLE'] if cache else [
        'env', 'CCACHE_DISABLE=1', 'CMAKE_C_COMPILER_LAUNCHER=', 'CMAKE_CXX_COMPILER_LAUNCHER=']
    timing = RESULTS / f'linux-{STAMP}-{label}.timing.json'
    wrapper = ('import json,subprocess,sys,time; '
               'before=subprocess.check_output(["uptime"],text=True).strip(); start=time.perf_counter(); '
               'r=subprocess.run(sys.argv[2:]); elapsed=time.perf_counter()-start; '
               'json.dump(dict(seconds=elapsed,uptime_before=before,'
               'uptime_after=subprocess.check_output(["uptime"],text=True).strip()),open(sys.argv[1],"w")); '
               'sys.exit(r.returncode)')
    argv = [GUARD, *env_command, sys.executable, '-c', wrapper, str(timing), *map(str, command)]
    log = RESULTS / f'linux-{STAMP}-{label}.log'
    before = uptime()
    started = time.time()
    print(datetime.now().isoformat(), label, flush=True)
    with log.open('w') as stream:
        result = subprocess.run(argv, cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT)
    row = dict(type='command', label=label, command=argv, log=str(log.relative_to(ROOT)),
               returncode=result.returncode, elapsed_seconds=time.time()-started,
               started_utc=datetime.fromtimestamp(started, timezone.utc).isoformat(),
               uptime_before=before, uptime_after=uptime(), ccache_disable=None if cache else '1')
    if timing.exists():
        row['inside_guard'] = json.loads(timing.read_text())
        timing.unlink()
    record(row)
    print('finished', label, result.returncode, round(row['elapsed_seconds'], 3), flush=True)
    return row


def runner(script, project, compiler, *extra):
    return [sys.executable, HERE / script, project, '--tc-root', ROOT, '--compiler', compiler,
            '--config', 'RelWithDebInfo', '-j', '8', '--runs', '1', *extra]


def main():
    RESULTS.mkdir(exist_ok=True)
    record(dict(type='plan', commit=subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip(),
                order='M2 GCC and M4 GCC; M2 Clang and M4 Clang; unity; optional M3',
                m2_order='3 rounds of (core off/app off, off/on, on/off, on/on)',
                unity_order='normal, default, batch16, normal, default, batch16; stop failed variant'))
    cli = SCRATCH / 'bin/trusscli'
    for compiler, short in [('g++', 'gcc'), ('clang++-18', 'clang')]:
        clear_directory(ROOT / 'core/build-linux')
        project = SCRATCH / f'app-{short}'
        if call(f'generate-{short}', [sys.executable, HERE / 'gen_app.py', '--classes', '30',
                '--trusscli', cli, '--tc-root', ROOT, project])['returncode']:
            continue
        for repeat in range(1, 4):
            for core, app in [('off', 'off'), ('off', 'on'), ('on', 'off'), ('on', 'on')]:
                call(f'm2-{short}-r{repeat}-c{core}-a{app}', runner('m2.py', project, compiler,
                     '--core-pch', core, '--app-pch', app))
        for relaxed in [False, True]:
            call(f'm4-{short}-relax{int(relaxed)}', runner('m4.py', project, compiler,
                 *(['--relax-include-times'] if relaxed else [])), cache=True)
        shutil.rmtree(project)
        clear_directory(ROOT / 'core/build-linux')
    failed = set()
    for repeat in range(1, 3):
        for variant, flags in [('normal', []), ('default', ['-DCMAKE_UNITY_BUILD=ON']),
                               ('batch16', ['-DCMAKE_UNITY_BUILD=ON', '-DCMAKE_UNITY_BUILD_BATCH_SIZE=16'])]:
            if variant in failed:
                continue
            build = SCRATCH / 'unity-build'
            shutil.rmtree(build, ignore_errors=True)
            cfg = call(f'unity-{variant}-r{repeat}-configure', ['cmake', '-S', ROOT / 'core', '-B', build,
                       '-G', 'Unix Makefiles', '-DCMAKE_BUILD_TYPE=RelWithDebInfo',
                       '-DCMAKE_C_COMPILER=gcc', '-DCMAKE_CXX_COMPILER=g++',
                       '-DCMAKE_C_COMPILER_LAUNCHER=', '-DCMAKE_CXX_COMPILER_LAUNCHER=',
                       '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DFETCHCONTENT_FULLY_DISCONNECTED=ON', *flags])
            if not cfg['returncode']:
                commands = json.loads((build / 'compile_commands.json').read_text())
                record(dict(type='unity_configuration', variant=variant, repeat=repeat,
                            compile_commands=commands, cache=(build / 'CMakeCache.txt').read_text()))
                row = call(f'unity-{variant}-r{repeat}-build', ['cmake', '--build', build,
                           '--target', 'TrussC', '--parallel', '8'])
                if row['returncode']:
                    failed.add(variant)
            else:
                failed.add(variant)
            shutil.rmtree(build, ignore_errors=True)
    empty = SCRATCH / 'empty'
    call('generate-empty', [cli, 'new', empty, '--tc-root', ROOT, '--ide', 'cmake'])
    for compiler, short in [('g++', 'gcc'), ('clang++-18', 'clang')]:
        clear_directory(ROOT / 'core/build-linux')
        call(f'm3-{short}', [*runner('m3.py', empty, compiler), '--runs', '3'])
    shutil.rmtree(empty, ignore_errors=True)
    clear_directory(ROOT / 'core/build-linux')


if __name__ == '__main__':
    main()

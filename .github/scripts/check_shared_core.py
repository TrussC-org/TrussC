#!/usr/bin/env python3
"""Linux integration check: real core reuse, hot reload and concurrent apps.

No downloads. Every configure/build uses the unmodified supplied tcbuild wrapper.
Example: python3 .github/scripts/check_shared_core.py --generator 'Unix Makefiles'
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import threading
import time

from offline_shdc import preflight_shdc

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--generator', choices=['Ninja', 'Unix Makefiles'], required=True)
    parser.add_argument('--config', default='RelWithDebInfo')
    parser.add_argument('--wrapper', type=Path, default=Path.home() / 'TrussC-dev/trussc-ai-tools/tcbuild.sh')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.generator == 'Ninja' and not shutil.which('ninja'):
        parser.error('Ninja is unavailable; install/provide it separately (no downloads here)')
    try:
        preflight_shdc(ROOT)
    except RuntimeError as error:
        parser.error(str(error))
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    entry = ROOT / f'core/build-core/linux-glcore-{args.generator.lower().replace(" ", "-")}/{args.config}'
    rows = []

    def objects():
        return {str(p): p.stat().st_mtime_ns for p in entry.rglob('*.o')}

    def run(label, command):
        lines, events = [], {}
        start = time.monotonic()
        with (args.output / f'{label}.log').open('w', encoding='utf-8') as log:
            process = subprocess.Popen([str(args.wrapper), *map(str, command)], stdout=subprocess.PIPE,
                                       stderr=subprocess.STDOUT, text=True, encoding='utf-8')
            for line in process.stdout:
                log.write(line)
                log.flush()
                lines.append(line)
                for event in ('Waiting for', 'Acquired'):
                    if f'[TrussC core] {event}' in line:
                        events[event] = time.monotonic()
            rc = process.wait()
        output = ''.join(lines)
        row = dict(label=label, rc=rc, seconds=round(time.monotonic() - start, 3),
                   core_tus=len(re.findall(r'(?:Building (?:CXX|C) object |Building (?:CXX|C) object .*?)CMakeFiles/TrussC.dir/.*?\.(?:cpp|c)\.o', output)),
                   shader_runs=output.count('[TrussC] Compiling shader:'),
                   app_tus=len(re.findall(r'Building CXX object CMakeFiles/app[AB]\.dir/', output)),
                   reconfigures=output.count('-- Configuring done'))
        if 'Acquired' in events and 'Waiting for' in events:
            row['lock_wait_seconds'] = round(events['Acquired'] - events['Waiting for'], 3)
        rows.append(row)
        print(json.dumps(row), flush=True)
        if rc:
            raise RuntimeError(f'{label} failed; see {args.output}')
        return row

    with tempfile.TemporaryDirectory(dir=ROOT, prefix='build-core-integration-') as directory:
        scratch = Path(directory)
        apps = [scratch / name for name in ('appA', 'appB')]
        builds = [app / 'build' for app in apps]
        for app, example in zip(apps, ('templates/emptyExample', 'graphics/polylinesExample')):
            shutil.copytree(ROOT / 'examples' / example / 'src', app / 'src')
            (app / 'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.20)
project({app.name} LANGUAGES C CXX)
set(TRUSSC_DIR "{ROOT.as_posix()}/core")
include("${{TRUSSC_DIR}}/cmake/trussc_app.cmake")
trussc_app()
''', encoding='utf-8')

        def configure(index, label):
            return run(label, ['cmake', '-S', apps[index], '-B', builds[index], '-G', args.generator,
                               f'-DCMAKE_BUILD_TYPE={args.config}'])

        def build(index, label):
            return run(label, ['cmake', '--build', builds[index]])

        configure(0, 'configure-A')
        build(0, 'first-A')
        before = objects()
        assert before, 'No core objects found'
        configure(1, 'configure-B')
        assert build(1, 'first-B')['core_tus'] == 0
        assert objects() == before, 'App B rebuilt core'
        for index in (0, 1, 0):
            row = build(index, f'alternate-{index}-{len(rows)}')
            assert row['core_tus'] == row['app_tus'] == row['shader_runs'] == row['reconfigures'] == 0, row
            assert objects() == before
        settings = (entry / 'tc_app_settings.cmake').read_bytes()
        source = apps[0] / 'src/tcApp.cpp'
        original = source.read_text(encoding='utf-8')
        for hot in ('on', 'off', 'on'):
            source.write_text(original + ('\nTC_HOT_RELOAD(tcApp)\n' if hot == 'on' else ''), encoding='utf-8')
            configure(0, f'hot-{hot}-configure-{len(rows)}')
            row = build(0, f'hot-{hot}-build-{len(rows)}')
            assert row['core_tus'] == row['shader_runs'] == 0, row
            assert objects() == before
            assert (entry / 'tc_app_settings.cmake').read_bytes() == settings
        source.write_text(original, encoding='utf-8')
        configure(0, 'normal-configure')
        build(0, 'normal-build')
        # Invalidate one real TU; the runner lock must compile it exactly once.
        core_source = ROOT / 'core/include/tc/app/tcGlobal.cpp'
        stat = core_source.stat()
        try:
            os.utime(core_source, None)
            errors = []

            def worker(index):
                try:
                    build(index, f'concurrent-{index}')
                except Exception as error:
                    errors.append(error)

            threads = [threading.Thread(target=worker, args=(i,)) for i in (0, 1)]
            for thread in threads:
                thread.start()
            for thread in threads:
                thread.join()
            assert not errors, errors
            concurrent = [r for r in rows if r['label'].startswith('concurrent-')]
            assert sum(r['core_tus'] for r in concurrent) == 1, concurrent
            assert max(r.get('lock_wait_seconds', 0) for r in concurrent) > 0.1, concurrent
        finally:
            os.utime(core_source, ns=(stat.st_atime_ns, stat.st_mtime_ns))
        row = build(0, 'final-no-change')
        assert row['core_tus'] == row['app_tus'] == row['shader_runs'] == 0, row
        members = subprocess.check_output(['ar', 't', str(entry / 'libTrussC.a')], text=True, encoding='utf-8').splitlines()
        assert members and len(members) == len(set(members)), members
        row['archive_members'] = len(members)
    (args.output / 'results.json').write_text(json.dumps(rows, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()

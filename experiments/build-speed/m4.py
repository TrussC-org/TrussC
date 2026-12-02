"""Measure two clean app-only PCH builds with a private ccache (Linux/macOS)."""
import os
from pathlib import Path
import platform
import shutil
import tempfile
from common import (NATIVE, Results, app_build, app_clean, build_command, cache_value,
                    compiler_info, configure, clear_directory, core_snapshot, parser, record_build, run)


def parse_stats(text):
    counters = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[1].isdigit():
            counters[parts[0]] = int(parts[1])
    return counters


def main():
    p = parser(__doc__)
    p.add_argument('project', type=Path)
    p.add_argument('--core-pch', choices=('auto', 'on', 'off'), default='auto')
    p.add_argument('--relax-include-times', action='store_true')
    a = p.parse_args()
    if platform.system() == 'Windows':
        p.error('M4 supports Linux/macOS only')
    if not shutil.which('ccache'):
        p.error('ccache is not installed; no packages will be downloaded')
    project = a.project.resolve()
    if not (project / 'build-speed.json').exists():
        p.error('project must be created by gen_app.py')
    build = project / f'build-{NATIVE}'
    clear_directory(build)
    with tempfile.TemporaryDirectory(prefix='.build-speed-ccache-', dir=project) as cache:
        env = dict(os.environ, CCACHE_DIR=cache,
                   CCACHE_SLOPPINESS='pch_defines,time_macros' +
                   (',include_file_mtime,include_file_ctime' if a.relax_include_times else ''))
        configure(a, project, 'on', a.core_pch, ['-DCMAKE_CXX_COMPILER_LAUNCHER=ccache'], env)
        compiler = cache_value(build, 'CMAKE_CXX_COMPILER')
        if compiler_info(compiler)['id'] == 'Clang':
            flags = cache_value(build, 'CMAKE_CXX_FLAGS')
            configure(a, project, 'on', a.core_pch,
                      ['-DCMAKE_CXX_COMPILER_LAUNCHER=ccache', f'-DCMAKE_CXX_FLAGS={flags} -Xclang -fno-pch-timestamp'], env)
        results = Results(a, 'm4', compiler)
        env['CCACHE_LOGFILE'] = str(results.path.with_suffix('.ccache.log').resolve())
        record_build(results, build)
        results.write({'type': 'cache', 'private_cache': cache, 'sloppiness': env['CCACHE_SLOPPINESS'],
                       'diagnostic_log': env['CCACHE_LOGFILE']})
        run(build_command(a, build), env=env)
        snapshot = core_snapshot(build)
        results.started = True  # Cool down after the unmeasured warmup build too.
        run(['ccache', '--clear'], env=env)
        run(['ccache', '--zero-stats'], env=env)
        Path(env['CCACHE_LOGFILE']).write_text('')  # Keep only the measured cold/second builds.

        def clean():
            app_clean(build)
            return app_build(a, build, snapshot, env)

        results.measure('ccache cold app PCH', clean, runs=1)
        cold_stats = run(['ccache', '--print-stats'], env=env)[1]
        results.write({'type': 'ccache_stats_cold', 'counters': parse_stats(cold_stats), 'text': cold_stats})
        run(['ccache', '--zero-stats'], env=env)
        results.measure('ccache warm app PCH', clean, runs=1)
        warm_stats = run(['ccache', '--print-stats'], env=env)[1]
        results.write({'type': 'ccache_stats_after_second', 'scope': 'second build only', 'counters': parse_stats(warm_stats), 'text': warm_stats})
        print(run(['ccache', '-s'], env=env)[1], flush=True)


if __name__ == '__main__':
    main()

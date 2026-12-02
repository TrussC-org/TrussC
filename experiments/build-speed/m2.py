"""Measure clean app-only and two incremental builds of a gen_app project."""
from pathlib import Path
from common import (NATIVE, Results, app_build, app_clean, build_command, cache_value,
                    clear_directory, configure, core_directory, core_snapshot, parser, record_build, run)


def main():
    p = parser(__doc__)
    p.add_argument('project', type=Path)
    p.add_argument('--app-pch', choices=('on', 'off'), default='off')
    p.add_argument('--core-pch', choices=('auto', 'on', 'off'), default='auto')
    a = p.parse_args()
    project = a.project.resolve()
    if not (project / 'build-speed.json').exists():
        p.error('project must be created by gen_app.py')
    build = project / f'build-{NATIVE}'
    clear_directory(build)
    configure(a, project, a.app_pch, a.core_pch)
    results = Results(a, 'm2', cache_value(build, 'CMAKE_CXX_COMPILER'))
    record_build(results, build)
    results.write({'type': 'layout', 'app_build': str(build), 'core_build': str(core_directory(build)),
                   'core_check': 'Prebuild all targets; compare core artifact timestamps/sizes and build output after every measured build.'})
    run(build_command(a, build))
    snapshot = core_snapshot(build)
    results.started = True  # Cool down after the unmeasured warmup build too.

    def clean():
        app_clean(build)
        return app_build(a, build, snapshot)

    def touch(path):
        path.touch()
        return app_build(a, build, snapshot)

    results.measure('app clean', clean)
    results.measure('touch Widget0.cpp', lambda: touch(project / 'src/Widget0.cpp'))
    results.measure('touch Shared.h', lambda: touch(project / 'src/Shared.h'))


if __name__ == '__main__':
    main()

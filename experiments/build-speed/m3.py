"""Measure configure + clean build of a fresh emptyExample-like project."""
from pathlib import Path
from common import NATIVE, Results, build_command, cache_value, clear_directory, configure, core_directory, parser, record_build, run


def main():
    p = parser(__doc__)
    p.add_argument('project', type=Path, help='disposable empty project made with trusscli new')
    p.add_argument('--core-pch', choices=('auto', 'on', 'off'), default='auto')
    a = p.parse_args()
    project = a.project.resolve()
    build = project / f'build-{NATIVE}'
    clear_directory(build)
    configure(a, project, core_pch=a.core_pch)
    core = core_directory(build)
    results = Results(a, 'm3', cache_value(build, 'CMAKE_CXX_COMPILER'))
    record_build(results, build)
    results.write({'type': 'layout', 'app_build': str(build), 'core_build': str(core),
                   'scope': 'configure plus whole empty app build, including core; core folder located from CMake target directories'})
    print(f'Core build folder: {core}', flush=True)

    def clean():
        clear_directory(core)
        clear_directory(build)
        configure_seconds, _ = configure(a, project, core_pch=a.core_pch)
        build_seconds, _ = run(build_command(a, build))
        return configure_seconds + build_seconds

    results.measure('configure + core + empty app', clean)


if __name__ == '__main__':
    main()

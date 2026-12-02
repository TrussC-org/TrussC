"""Measure a TrussC.h-only TU, using one real core C++ compile command."""
import ctypes
import json
import os
import shutil
from pathlib import Path
import shlex
import tempfile
from common import Results, cache_value, parser, require_shader_compiler, run


def split_command(command):
    if os.name != 'nt':
        return shlex.split(command)
    # CMake command strings on Windows use the native quoting rules.
    argc = ctypes.c_int()
    split = ctypes.windll.shell32.CommandLineToArgvW
    split.argtypes = [ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_int)]
    split.restype = ctypes.POINTER(ctypes.c_wchar_p)
    argv = split(command, ctypes.byref(argc))
    try:
        return [argv[i] for i in range(argc.value)]
    finally:
        ctypes.windll.kernel32.LocalFree(ctypes.cast(argv, ctypes.c_void_p))


def compile_flags(entry):
    tokens = entry.get('arguments') or split_command(entry['command'])
    # Compiler launchers are not part of the per-TU frontend/backend floor.
    while Path(tokens[0]).stem.lower() in ('ccache', 'sccache'):
        tokens = tokens[1:]
    compiler, tokens = tokens[0], tokens[1:]
    # On cl, -MD selects the DLL runtime; only GCC/Clang use it for depfiles.
    is_cl = Path(compiler).name.lower() in ('cl', 'cl.exe')
    flags = []
    index = 0
    while index < len(tokens):
        token = tokens[index]
        index += 1
        if token == '-Xclang' and index < len(tokens) and tokens[index] in ('-include', '-include-pch'):
            index += 1
            if index < len(tokens) and tokens[index] == '-Xclang':
                index += 1
            index += 1
        elif token in ('-o', '-MF', '-MT', '-MQ', '-include', '-include-pch', '/Fo', '/Fd', '/Fp', '/FI', '/Yu', '/Yc'):
            index += 1
        elif token == '-MD' and not is_cl:
            continue
        elif token in ('-c', '-MMD', '-MP', '/c', '/showIncludes', '/FS', '-fpch-preprocess'):
            continue
        elif token.startswith(('/Fo', '/Fd', '/Fp', '/Yc', '/Yu', '/FI', '-MF', '-MT', '-MQ')):
            continue
        elif token == entry['file'] or Path(token).suffix.lower() in ('.cpp', '.cc', '.cxx'):
            continue
        else:
            flags.append(token)
    return compiler, flags


def main():
    p = parser(__doc__)
    p.add_argument('--compile-commands', type=Path)
    p.add_argument('--scratch-parent', type=Path, help='temporary build/PCH parent; removed on exit')
    a = p.parse_args()
    if a.scratch_parent:
        a.scratch_parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='build-speed-m1-', dir=a.scratch_parent) as directory:
        scratch = Path(directory).resolve()
        database = a.compile_commands
        if not database:
            require_shader_compiler(a.tc_root.resolve())
            build = scratch / 'core'
            run(['cmake', '-S', a.tc_root.resolve() / 'core', '-B', build, '-G', 'Ninja' if os.name == 'nt' else 'Unix Makefiles',
                 '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', f'-DCMAKE_BUILD_TYPE={a.config}',
                 '-DTC_EXP_CORE_PCH=OFF', '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
                 *([f'-DCMAKE_CXX_COMPILER={a.compiler}'] if a.compiler else [])])
            run(['cmake', '--build', build, '--target', 'TrussC_shaders_gen', '--parallel', a.jobs])
            database = build / 'compile_commands.json'
        if (database.parent / 'CMakeCache.txt').exists():
            configured_type = cache_value(database.parent, 'CMAKE_BUILD_TYPE')
            if configured_type:
                a.config = configured_type
        entries = json.loads(database.read_text(encoding='utf-8'))
        entry = next((e for e in entries if Path(e['file']).name == 'tcGlobal.cpp'), None)
        if entry is None:
            raise RuntimeError('compile_commands.json must contain core tcGlobal.cpp')
        compiler, flags = compile_flags(entry)
        compiler = a.compiler or compiler
        is_msvc = Path(compiler).name.lower() in ('cl', 'cl.exe')
        results = Results(a, 'm1', compiler)
        results.write({'type': 'compile_command', 'original': entry, 'compiler': compiler,
                       'flags': flags, 'timed_compile_jobs': 1, 'scope': 'compiler only; launchers and existing PCH/dependency/output flags removed'})
        if not is_msvc:
            is_clang = 'clang' in run([compiler, '--version'])[1].lower()
        source = scratch / 'floor.cpp'
        source.write_text('#include <TrussC.h>\n', encoding='utf-8')
        obj = scratch / ('floor.obj' if is_msvc else 'floor.o')
        pch = scratch / ('TrussC.pch' if is_msvc or is_clang else 'prefix.h.gch')
        prefix = scratch / 'prefix.h'
        prefix.write_text('#include <TrussC.h>\n', encoding='utf-8')
        cwd = Path(entry['directory'])
        # MSVC: each timed compile gets a fresh PDB; a PCH user starts from a copy
        # of the /Yc PDB (a shared PDB lets later runs reuse earlier debug info).
        pch_pdb = scratch / 'pch.pdb'
        run_pdb = scratch / 'run.pdb'

        def fresh_pdb(use_pch):
            if run_pdb.exists():
                run_pdb.unlink()
            if use_pch:
                shutil.copyfile(pch_pdb, run_pdb)
            return [f'/Fd{run_pdb}']

        def compile_tu(syntax=False, use_pch=False):
            if obj.exists():
                obj.unlink()
            if is_msvc:
                tail = fresh_pdb(use_pch)
                tail += (['/YuTrussC.h', f'/Fp{pch}'] if use_pch else [])
                tail += ['/Zs'] if syntax else ['/c', f'/Fo{obj}']
            else:
                tail = (['-include-pch', pch] if is_clang else ['-include', prefix]) if use_pch else []
                # GCC makes an invalid PCH fatal instead of silently falling back.
                if use_pch and not is_clang:
                    tail += ['-Werror=invalid-pch']
                tail += ['-fsyntax-only'] if syntax else ['-c', '-o', obj]
            return run([compiler, *flags, *tail, source], cwd=cwd)[0]

        def build_pch():
            if pch.exists():
                pch.unlink()
            if is_msvc:
                if pch_pdb.exists():
                    pch_pdb.unlink()
                tail = ['/c', '/YcTrussC.h', f'/Fp{pch}', f'/Fd{pch_pdb}', f'/Fo{scratch / "pch.obj"}', source]
            else:
                tail = ['-x', 'c++-header', *(['-Xclang', '-emit-pch'] if is_clang else []), prefix, '-o', pch]
            return run([compiler, *flags, *tail], cwd=cwd)[0]

        results.measure('full compile', compile_tu, size=obj)
        results.measure('syntax only', lambda: compile_tu(syntax=True))
        results.measure('PCH build', build_pch, size=pch)
        results.measure('PCH full compile', lambda: compile_tu(use_pch=True), size=obj)
        if is_msvc:
            # /Zs with /Yu fails with C2859 once the PDB is not the /Yc one.
            results.write({'type': 'skipped', 'name': 'PCH syntax only', 'reason': 'MSVC /Zs with /Yu needs the /Yc PDB (C2859)'})
        else:
            results.measure('PCH syntax only', lambda: compile_tu(syntax=True, use_pch=True))


if __name__ == '__main__':
    main()

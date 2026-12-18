"""Offline shader target contract checks (#820)."""
from pathlib import Path
import os
import itertools
import re
import shutil
import subprocess
import tempfile
import time
import unittest
import xml.etree.ElementTree as ET

import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / ".github/scripts"))
from check_build_warnings import run_build


def probe_directory(prefix):
    base = None
    if sys.platform == 'win32':
        # MSBuild warns about intermediate/output directories under %TEMP% (MSB8029).
        base = ROOT / 'build' / 'shader-target-tests'
        base.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(prefix=prefix, dir=base)


class ShaderTargetTests(unittest.TestCase):
    def test_shared_headers_survive_gl_vulkan_gl_builds(self):
        module = ROOT / 'core/cmake/trussc_shaders.cmake'
        source = module.read_text(encoding='utf-8')
        # Keep the real compiler and acquisition helper when copying the rule.
        source = source.replace('${CMAKE_CURRENT_LIST_DIR}/tc_acquire_shdc.cmake',
                                (module.parent / 'tc_acquire_shdc.cmake').as_posix())
        source = source.replace('${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/sokol-shdc',
                                (ROOT / 'core/tools/sokol-shdc').as_posix())
        source = source.replace('${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tc_generate_shader.cmake',
                                (module.parent / 'tc_generate_shader.cmake').as_posix())
        for generator in (None, 'Ninja'):
            if generator == 'Ninja' and not shutil.which('ninja'):
                continue
            with self.subTest(generator=generator), probe_directory('tc backends ') as temporary:
                project = Path(temporary)
                shaders = project / 'src'
                shaders.mkdir()
                for original in ('core/tests/hotReloadLifecycle/src/shaders/reloadProbe.glsl',
                                 'examples/compute/computeTextureExample/src/texture.compute.glsl'):
                    shutil.copyfile(ROOT / original, shaders / Path(original).name)
                rule = project / 'shaders.cmake'
                # Reproduce headers left by a GL build before this fix.
                rule.write_text(source.replace(':spirv_vk', ''), encoding='utf-8')
                (project / 'CMakeLists.txt').write_text('''
cmake_minimum_required(VERSION 3.20)
project(shared_headers NONE)
message(STATUS "Requested backend: ${TC_GFX_BACKEND}")
include("${CMAKE_CURRENT_SOURCE_DIR}/shaders.cmake")
trussc_compile_shaders(fixture "${CMAKE_CURRENT_SOURCE_DIR}/src")
''', encoding='utf-8')

                def configure(backend):
                    command = ['cmake', '-S', str(project), '-B', str(project / backend),
                               '-DTC_GFX_BACKEND=' + ('vulkan' if backend == 'vk' else '')]
                    if generator:
                        command += ['-G', generator]
                    run_build(command, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

                def build(backend):
                    run_build(['cmake', '--build', str(project / backend), '--target',
                               'fixture_shaders_gen', '--config', 'Release'], check=True,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                    return {p.name: p.read_bytes() for p in shaders.glob('*.glsl.h')}

                configure('gl')
                legacy = build('gl')
                self.assertEqual(len(legacy), 2)
                self.assertTrue(all(b'SOKOL_VULKAN' not in data for data in legacy.values()))
                # A rule edit must invalidate existing Makefile outputs as well
                # as Ninja outputs, without touching either shader source.
                # Allow for generators/filesystems with one-second timestamps.
                time.sleep(1.1)
                rule.write_text(source, encoding='utf-8')
                updated = build('gl')
                self.assertTrue(all(b'SOKOL_VULKAN' in data for data in updated.values()))
                configure('vk')
                self.assertEqual(build('vk'), updated)
                configure('gl')
                self.assertEqual(build('gl'), updated)

    @unittest.skipIf(sys.platform == 'win32', 'requires Unix Makefiles/Ninja with a Unix compiler')
    def test_unchanged_shared_header_does_not_recompile_consumers(self):
        # Exercise the real helper/compiler, including recovery of a deleted
        # header, including Makefiles, which do not track missing BYPRODUCTS.
        for generator, separate_output in itertools.product(('Unix Makefiles', 'Ninja'), (False, True)):
            if not shutil.which('make' if generator == 'Unix Makefiles' else 'ninja'):
                continue
            with self.subTest(generator=generator, separate_output=separate_output), probe_directory('tc reuse ') as temporary:
                project = Path(temporary)
                core = project / 'core'
                shaders = core / 'shaders'
                shaders.mkdir(parents=True)
                shader = shaders / 'probe.glsl'
                output = core / 'include' if separate_output else shaders
                output_option = ' OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include"' if separate_output else ''
                shutil.copyfile(ROOT / 'core/tests/hotReloadLifecycle/src/shaders/reloadProbe.glsl', shader)
                (core / 'consumer.cpp').write_text(
                    '#include "sokol_gfx.h"\n#include "probe.glsl.h"\n'
                    'int fixture() { return 42; }\n', encoding='utf-8')
                (core / 'CMakeLists.txt').write_text(f'''
include([==[{ROOT.as_posix()}/core/cmake/trussc_shaders.cmake]==])
trussc_compile_shaders(fixture "${{CMAKE_CURRENT_SOURCE_DIR}}/shaders"{output_option})
add_library(consumer STATIC consumer.cpp)
target_include_directories(consumer PRIVATE [==[{ROOT.as_posix()}/core/include/sokol]==])
target_compile_definitions(consumer PRIVATE SOKOL_GLCORE)
target_link_libraries(consumer PRIVATE fixture_shaders)
''', encoding='utf-8')
                def build(directory, configure=True):
                    # Explicitly hand shared Make rules back to this app, as
                    # trussc_app's ownership guard does in production.
                    if configure:
                        run_build(['cmake', '-S', str(directory.parent), '-B', str(directory)],
                                  check=True, text=True, echo=False)
                    return run_build(['cmake', '--build', str(directory), '--config', 'Release'],
                                     check=True, text=True, echo=False).stdout

                apps = (project / 'first', project / 'nested/second')
                first, second = (app / 'build' for app in apps)
                shared = project / 'shared' if generator == 'Unix Makefiles' else first / 'core'
                core_binary = str(shared) if generator == 'Unix Makefiles' else '${CMAKE_BINARY_DIR}/core'
                header = output / 'probe.glsl.h'
                object_file = None
                for app, directory in zip(apps, (first, second)):
                    app.mkdir(parents=True)
                    (app / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(shader_reuse CXX)
add_subdirectory([==[{core.as_posix()}]==] "{core_binary}")
''', encoding='utf-8')
                    run_build(['cmake', '-S', str(app), '-B', str(directory), '-G', generator],
                              check=True, text=True, echo=False)
                    if object_file:
                        # Rewriting shared rules must not delete their source-tree header.
                        self.assertEqual(header.read_bytes(), contents)
                        self.assertEqual(header.stat().st_mtime_ns, header_mtime)
                    build(directory, configure=False)
                    if object_file:
                        self.assertEqual(header.stat().st_mtime_ns, header_mtime)
                        self.assertEqual(object_file.stat().st_mtime_ns, object_mtime)
                    else:
                        objects = list(shared.rglob('consumer.cpp.o'))
                        self.assertEqual(len(objects), 1)
                        object_file = objects[0]
                        object_mtime = object_file.stat().st_mtime_ns
                        contents = header.read_bytes()
                        header_mtime = header.stat().st_mtime_ns

                # Make the header deterministically older than its inputs, then
                # edit only a comment to force generation with identical output.
                epoch = 1600000000000000000
                os.utime(header, ns=(epoch, epoch))
                shader.write_text(shader.read_text(encoding='utf-8') + '\n// Reuse probe.\n', encoding='utf-8')
                self.assertIn('Compiling shader:', build(first))
                self.assertEqual(header.stat().st_mtime_ns, epoch)
                self.assertEqual(header.read_bytes(), contents)
                self.assertEqual(object_file.stat().st_mtime_ns, object_mtime)
                self.assertNotIn('Compiling shader:', build(first, configure=False))
                build(second)
                self.assertEqual(header.stat().st_mtime_ns, epoch)
                self.assertEqual(object_file.stat().st_mtime_ns, object_mtime)

                # A real shader edit must regenerate and recompile in the same build.
                shader.write_text(shader.read_text(encoding='utf-8').replace(
                    'gl_Position = position;', 'gl_Position = position * 0.5;'), encoding='utf-8')
                build(first)
                self.assertNotEqual(header.read_bytes(), contents)
                self.assertNotEqual(object_file.stat().st_mtime_ns, object_mtime)
                changed = header.read_bytes()
                header.unlink()
                build(first, configure=False)
                self.assertEqual(header.read_bytes(), changed)

    def test_core_mp_is_private_and_visual_studio_only(self):
        source = (ROOT / 'core/CMakeLists.txt').read_text(encoding='utf-8')
        block = source[source.index('# VS compiles a project'):
                       source.index('# Highway remains private')]
        for msvc, generator in itertools.product((False, True), ('Ninja', 'Visual Studio 18 2026')):
            with self.subTest(msvc=msvc, generator=generator), probe_directory('tc mp ') as temporary:
                project = Path(temporary)
                (project / 'probe.cpp').write_text('int probe() { return 42; }\n', encoding='utf-8')
                (project / 'pch.h').write_text('#pragma once\n', encoding='utf-8')
                (project / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(core_mp CXX)
add_library(TrussC STATIC probe.cpp)
target_compile_options(TrussC PRIVATE /utf-8)
target_precompile_headers(TrussC PRIVATE pch.h)
set(saved_generator "${{CMAKE_GENERATOR}}")
set(saved_msvc "${{MSVC}}")
set(MSVC {'TRUE' if msvc else 'FALSE'})
set(CMAKE_GENERATOR "{generator}")
{block}
set(CMAKE_GENERATOR "${{saved_generator}}")
set(MSVC "${{saved_msvc}}")
get_target_property(options TrussC COMPILE_OPTIONS)
get_target_property(interface_options TrussC INTERFACE_COMPILE_OPTIONS)
get_target_property(pch TrussC PRECOMPILE_HEADERS)
file(WRITE "${{CMAKE_BINARY_DIR}}/properties" "${{options}}\\n${{interface_options}}\\n${{pch}}\\n")
''', encoding='utf-8')
                run_build(['cmake', '-S', str(project), '-B', str(project / 'build')],
                          check=True, text=True, echo=False)
                options, public_options, pch = (project / 'build/properties').read_text(encoding='utf-8').splitlines()
                expected = ['/utf-8'] + (['/MP'] if msvc and 'Visual Studio' in generator else [])
                self.assertEqual(options.split(';'), expected)
                self.assertEqual(public_options, 'interface_options-NOTFOUND')
                self.assertEqual(pch, (project / 'pch.h').as_posix())

    def test_plain_glsl_storage_requires_compute_suffix(self):
        module = ROOT / 'core/cmake/trussc_shaders.cmake'
        storage = (ROOT / 'examples/compute/computeParticlesExample/src/particles.compute.glsl').read_text(encoding='utf-8')
        graphics = (ROOT / 'core/tests/hotReloadLifecycle/src/shaders/reloadProbe.glsl').read_text(encoding='utf-8')
        graphics = graphics.replace('gl_Position = position;',
                                    'vec4 vertexBuffer = position; gl_Position = vertexBuffer;')
        graphics = ('// readonly buffer LineComment {\n'
                    '/* buffer BlockComment {\nwriteonly buffer AlsoComment { */\n' + graphics)
        graphics = graphics.replace('@fs reload_probe_fs',
                                    '@fs reload_probe_fs\nlayout(binding=0) uniform sampler2D buffer_tex;')
        with tempfile.TemporaryDirectory(prefix='tc storage guard ') as temporary:
            project = Path(temporary)
            shaders = project / 'src'
            shaders.mkdir()
            shader = shaders / 'probe.glsl'
            (project / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(storage_guard NONE)
include("${{SHADER_MODULE}}")
trussc_compile_shaders(fixture "${{CMAKE_CURRENT_SOURCE_DIR}}/src")
''', encoding='utf-8')

            def configure(name, module_path=module):
                return run_build(['cmake', '-S', str(project), '-B', str(project / name),
                                  f'-DSHADER_MODULE={module_path}'],
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

            # Both generators must reject an edit after a successful build too.
            for generator in ('Unix Makefiles', 'Ninja'):
                if generator == 'Ninja' and not shutil.which('ninja'):
                    continue
                with self.subTest(generator=generator):
                    shader.write_text(graphics, encoding='utf-8')
                    build = project / generator
                    result = run_build(['cmake', '-S', str(project), '-B', str(build),
                                        '-G', generator, f'-DSHADER_MODULE={module}'],
                                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                    self.assertEqual(result.returncode, 0, result.stdout)
                    command = ['cmake', '--build', str(build), '--target', 'fixture_shaders_gen']
                    result = run_build(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                    self.assertEqual(result.returncode, 0, result.stdout)
                    shader.write_text(storage, encoding='utf-8')
                    result = run_build(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                    self.assertNotEqual(result.returncode, 0, result.stdout)
                    self.assertIn('uses storage buffers; rename to probe.compute.glsl', ' '.join(result.stdout.split()))

            for declaration in ('buffer Values {', 'readonly buffer Values {',
                                'writeonly buffer Values {', 'buffer\nValues\n{'):
                shader.write_text(declaration + '\n};\n', encoding='utf-8')
                result = configure('declarations')
                self.assertNotEqual(result.returncode, 0, result.stdout)
                self.assertIn('uses storage buffers; rename to probe.compute.glsl', ' '.join(result.stdout.split()))

            # Execute the CMake-level mutant: the same rejection oracle must fail.
            mutant = project / 'mutant.cmake'
            source = module.read_text(encoding='utf-8')
            self.assertIn('if(_TC_SHADER_CODE MATCHES', source)
            source = source.replace('${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tc_generate_shader.cmake',
                                    (module.parent / 'tc_generate_shader.cmake').as_posix())
            mutant.write_text(source.replace('if(_TC_SHADER_CODE MATCHES',
                                             'if(FALSE AND _TC_SHADER_CODE MATCHES')
                              .replace('${CMAKE_CURRENT_LIST_DIR}/tc_acquire_shdc.cmake',
                                       str(module.parent / 'tc_acquire_shdc.cmake'))
                              .replace('${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/sokol-shdc',
                                       str(ROOT / 'core/tools/sokol-shdc')), encoding='utf-8')
            shader.write_text(storage, encoding='utf-8')
            result = configure('mutant', mutant)
            self.assertEqual(result.returncode, 0, result.stdout)
            self.assertNotIn('uses storage buffers; rename to probe.compute.glsl', ' '.join(result.stdout.split()))
            shader.rename(shaders / 'probe.compute.glsl')
            result = configure('renamed')
            self.assertEqual(result.returncode, 0, result.stdout)
            result = run_build(['cmake', '--build', str(project / 'renamed'),
                                '--target', 'fixture_shaders_gen'],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            self.assertEqual(result.returncode, 0, result.stdout)

    def test_fresh_guest_build_generates_app_and_addon_headers(self):
        source = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding='utf-8')
        block = source[source.index('    # The shader interface exists'):
                       source.index('    # Output settings')]
        shader = (ROOT / 'core/tests/hotReloadLifecycle/src/shaders/reloadProbe.glsl').read_text(encoding='utf-8')
        for generator in (None, 'Ninja'):
            if generator == 'Ninja' and not shutil.which('ninja'):
                continue
            with self.subTest(generator=generator), probe_directory('tc guest ') as temporary:
                project = Path(temporary)
                for directory, name in (('src/shaders', 'app'), ('core-shaders', 'core')):
                    folder = project / directory
                    folder.mkdir(parents=True)
                    (folder / f'{name}.glsl').write_text(shader.replace('reload_probe', name), encoding='utf-8')
                addon = project / 'tcxHap/shaders'
                addon.mkdir(parents=True)
                shutil.copyfile(ROOT / 'addons/tcxHap/src/shaders/ycocg.glsl', addon / 'ycocg.glsl')
                (project / 'main.cpp').write_text('int main() { return 0; }\n', encoding='utf-8')
                (project / 'guest.cpp').write_text('''
#include "sokol_gfx.h"
#include "core.glsl.h"
#include "shaders/app.glsl.h"
#include "ycocg.glsl.h"
int guest_probe() { return 42; }
''', encoding='utf-8')
                (project / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(shader_probe CXX)
if(MSVC)
    add_compile_options(/utf-8)
endif()
include([==[{ROOT.as_posix()}/core/cmake/trussc_shaders.cmake]==])
add_executable(shader_probe EXCLUDE_FROM_ALL main.cpp)
add_library(guest SHARED guest.cpp)
set_target_properties(guest PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
target_include_directories(guest PRIVATE [==[{ROOT.as_posix()}/core/include/sokol]==])
target_compile_definitions(guest PRIVATE SOKOL_GLCORE)
trussc_compile_shaders(TrussC "${{CMAKE_CURRENT_SOURCE_DIR}}/core-shaders")
trussc_compile_shaders(tcxHap "${{CMAKE_CURRENT_SOURCE_DIR}}/tcxHap/shaders")
set(_TC_LOADED_ADDONS tcxHap shaderlessAddon)
{block}
''', encoding='utf-8')
                build = project / 'build'
                command = ['cmake', '-S', str(project), '-B', str(build)]
                if generator:
                    command += ['-G', generator]
                run_build(command, check=True)
                # On VS, inspect the generated utility projects as well as
                # building them: a shared core must not use a solution hash.
                for name in ('TrussC', 'tcxHap', 'shader_probe'):
                    vcxproj = build / f'{name}_shaders_gen.vcxproj'
                    if vcxproj.exists():
                        locations = ET.parse(vcxproj).findall('.//{*}TLogLocation')
                        self.assertEqual([node.text.replace('\\', '/') for node in locations],
                                         [f'{build.as_posix()}/tc_shaders/{name}/'
                                          '$(Platform)/$(Configuration)/tc.tlog/'])
                self.assertEqual(list(project.rglob('*.glsl.h')), [])
                # Build guest alone: app-target dependencies cannot mask a missing guest edge.
                run_build(['cmake', '--build', str(build), '--target', 'guest',
                           '--config', 'Release', '-j4'], check=True)
                for header in ('src/shaders/app.glsl.h', 'core-shaders/core.glsl.h',
                               'tcxHap/shaders/ycocg.glsl.h'):
                    self.assertTrue((project / header).is_file(), header)

    def test_windows_guest_imports_do_not_depend_on_host_target(self):
        source = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding="utf-8")
        self.assertNotIn('target_link_libraries(guest PRIVATE ${PROJECT_NAME})', source)
        self.assertNotIn('add_dependencies(guest ${PROJECT_NAME})', source)
        self.assertIn('add_dependencies(${PROJECT_NAME} guest)', source)
        self.assertIn('add_dependencies(guest _tc_host_import)', source)
        self.assertIn('target_link_libraries(guest PRIVATE "${_TC_HOST_IMPORT_LIB}")', source)
        command = source[source.index('set(_TC_HOST_IMPORT_LIB '):
                         source.index('add_custom_target(_tc_host_import ')]
        for setting in ('/trussc_host_import_$<CONFIG>.lib', '/DEF:${_TC_HOST_IMPORT_DEF}',
                        '/MACHINE:${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}',
                        'DEPENDS _tc_gen_exports "${_TC_DEF_FILE}"'):
            self.assertIn(setting, command)
        self.assertNotIn('/IGNORE:4102', source)
        # TARGET_FILE_NAME has no target dependency (CMP0112 NEW, CMake 3.20).
        # TARGET_FILE / TARGET_LINKER_FILE would reintroduce one.
        self.assertNotIn('$<TARGET_FILE:', command)
        self.assertNotIn('$<TARGET_LINKER_FILE:', command)

    def test_windows_export_definition_excludes_deleting_destructors(self):
        source = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding="utf-8")
        block = source[source.index('            file(WRITE "${_TC_DEF_SCRIPT}"'):
                       source.index('            # Detect the path to dumpbin.exe')]
        # Generate and run the production script, including both CMake quoting
        # layers, with a fake dumpbin public-symbol listing. Ordinary destructors,
        # vtables and similar-looking names must remain available to guests.
        symbols = ['??_GWidget@@UEAAPEAXI@Z', '??_EWidget@@UEAAPEAXI@Z',
                   '??_GOther@@QEAAPEAXI@Z', '??_EOther@@QEAAPEAXI@Z',
                   '??1Widget@@UEAA@XZ', '??_7Widget@@6B@', '?update@Widget@@QEAAXXZ',
                   'core_function', 'core_function', '??_FWidget@@QEAAXXZ',
                   '?_Ghelper@@YAXXZ', 'prefix??_EWidget', '__imp_core_function', 'public',
                   '?dateTime@BuildInfo@trussc@@SAPEBDXZ',
                   '?timestamp@BuildInfo@trussc@@SA_JXZ']
        # An extern "C" function may be named public; only the count line is dropped.
        expected = symbols[4:8] + symbols[9:12] + ['public'] + symbols[-2:]
        with probe_directory('tc exports ') as temporary:
            fixture = Path(temporary)
            # dumpbin doesn't zero-pad offsets: objects early in the lib have
            # short ones, and member headers/counts use the same layout.
            offsets = [0x8, 0x1F, 0xAB, 0x3FC, 0x1234, 0xFFFFF, 0x100000, 0xABCDEF]
            (fixture / 'dumpbin.txt').write_text(
                'Archive member name at 8: /\n           0 mode\n       2A4B8 size\n'
                '\n         8E9 public symbols\n\n' +
                ''.join(f'  {offsets[index % len(offsets)]:X} {symbol}\n'
                        for index, symbol in enumerate(symbols)), encoding="utf-8")
            (fixture / 'dumpbin.cmake').write_text(
                'execute_process(COMMAND "${CMAKE_COMMAND}" -E cat '
                '"${CMAKE_CURRENT_LIST_DIR}/dumpbin.txt")\n', encoding="utf-8")
            (fixture / 'generate.cmake').write_text('''
set(_TC_DEF_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/exports.cmake")
set(LIB_FILE "unused.lib")
set(DEF_FILE "${CMAKE_CURRENT_LIST_DIR}/exports.def")
set(DUMPBIN "${CMAKE_COMMAND};-P;${CMAKE_CURRENT_LIST_DIR}/dumpbin.cmake")
''' + block + '\ninclude("${_TC_DEF_SCRIPT}")\n', encoding="utf-8")
            run_build(['cmake', '-P', str(fixture / 'generate.cmake')], check=True,
                      stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            self.assertEqual((fixture / 'exports.def').read_text(encoding="utf-8"),
                             'EXPORTS\n' + ''.join(f'    {symbol}\n' for symbol in expected))

    def check_import_definition(self, config, librarian=None, readobj=None):
        # Execute the actual CMake block, including its generated script. The
        # exporting executable is deliberately never compiled or linked.
        source = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding="utf-8")
        block = source[source.index('            set(_TC_HOST_IMPORT_LIB '):
                       source.index('            add_custom_target(_tc_host_import ')]
        with probe_directory('tc imports ') as temporary:
            fixture = Path(temporary)
            build = fixture / 'build with spaces'
            (fixture / 'main.c').write_text('int main(void) { return 0; }\n', encoding="utf-8")
            (fixture / 'CMakeLists.txt').write_text('''
cmake_minimum_required(VERSION 3.20)
project(import_probe C)
if(NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "''' + config + '''")
endif()
add_executable(import_probe main.c)
set_target_properties(import_probe PROPERTIES
    OUTPUT_NAME "renamed host" DEBUG_POSTFIX "_debug" SUFFIX ".exe")
set(_TC_DEF_FILE "${CMAKE_BINARY_DIR}/core.def")
file(WRITE "${_TC_DEF_FILE}" "EXPORTS\\n core_function\\n core_data DATA\\n ?dateTime@BuildInfo@trussc@@SAPEBDXZ\\n ?timestamp@BuildInfo@trussc@@SA_JXZ\\n")
add_custom_target(_tc_gen_exports)
set(CMAKE_CXX_COMPILER_ARCHITECTURE_ID x64)
''' + block, encoding="utf-8")
            def run(*command):
                runner = subprocess.run if command[0] == readobj else run_build
                return runner(command, check=True, text=True,
                                      stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, encoding="utf-8", errors="replace").stdout

            run('cmake', '-S', str(fixture), '-B', str(build))
            run('cmake', '-P', str(build / f'_tc_host_import_{config}.cmake'))
            definition = build / f'trussc_host_import_{config}.def'
            module = 'renamed host' + ('_debug' if config == 'Debug' else '') + '.exe'
            self.assertEqual(definition.read_text(encoding="utf-8"),
                             f'NAME "{module}"\nEXPORTS\n core_function\n core_data DATA\n ?dateTime@BuildInfo@trussc@@SAPEBDXZ\n ?timestamp@BuildInfo@trussc@@SA_JXZ\n')
            if librarian:
                for arch in ('x64', 'ARM64'):
                    with self.subTest(config=config, arch=arch):
                        library = build / f'imports_{arch}.lib'
                        run(librarian, '/NOLOGO', f'/DEF:{definition}',
                            f'/OUT:{library}', f'/MACHINE:{arch}')
                        records = run(readobj, '--coff-imports', str(library))
                        # For short COFF import objects, readobj displays the
                        # imported module as File. Check every import record,
                        # including DATA, rather than just archive strings.
                        imports = re.findall(r'File: ([^\n]+)\nFormat: COFF-import-file-',
                                             records)
                        self.assertEqual(imports, [module] * 4, records)
                        self.assertIn('Export name: core_function', records)
                        self.assertIn('Type: data', records)
                        self.assertIn('Export name: core_data', records)
                        self.assertIn('Export name: ?dateTime@BuildInfo@trussc@@SAPEBDXZ', records)
                        self.assertIn('Export name: ?timestamp@BuildInfo@trussc@@SA_JXZ', records)
            self.assertFalse(any(build.rglob('renamed host*.exe')))

    def test_generated_import_definition_names_host(self):
        for config in ('Debug', 'Release'):
            with self.subTest(config=config):
                self.check_import_definition(config)

    def test_llvm_import_records_name_host(self):
        def find_llvm_tool(name):
            return next((path for candidate in
                         [name] + [f'{name}-{version}' for version in range(24, 13, -1)]
                         if (path := shutil.which(candidate))), None)

        librarian = find_llvm_tool('llvm-lib')
        readobj = find_llvm_tool('llvm-readobj')
        if not librarian or not readobj:
            self.skipTest('llvm-lib and llvm-readobj are required for COFF import inspection')
        for config in ('Debug', 'Release'):
            with self.subTest(config=config):
                self.check_import_definition(config, librarian, readobj)

    def test_hot_reload_links_shader_requirements_to_both_consumers(self):
        source = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding="utf-8")
        for consumer in ('${PROJECT_NAME}', 'guest'):
            self.assertIn(f'target_link_libraries({consumer} PRIVATE '
                          'TrussC_shaders ${PROJECT_NAME}_shaders)', source)
            self.assertIn(f'target_link_libraries({consumer} PRIVATE '
                          '${_TC_SHADER_ADDON}_shaders)', source)
        self.assertIn('foreach(_TC_SHADER_ADDON IN LISTS _TC_LOADED_ADDONS)', source)
        self.assertNotIn('add_dependencies(guest TrussC_shaders)', source)
        self.assertNotIn('"${TRUSSC_DIR}/include"', source)

    def test_core_and_addons_publish_shader_requirements(self):
        for filename, statement in (
            ('core/CMakeLists.txt', 'target_link_libraries(TrussC PUBLIC TrussC_shaders)'),
            ('addons/tcxHap/CMakeLists.txt',
             'target_link_libraries(${ADDON_NAME} PUBLIC ${ADDON_NAME}_shaders)'),
            ('addons/tcxLut/CMakeLists.txt',
             'target_link_libraries(${ADDON_NAME} INTERFACE ${ADDON_NAME}_shaders)'),
        ):
            with self.subTest(filename=filename):
                self.assertIn(statement, (ROOT / filename).read_text(encoding="utf-8"))

    def test_msvc_ninja_objects_depend_on_generated_headers(self):
        shaders = (ROOT / 'core/cmake/trussc_shaders.cmake').read_text(encoding="utf-8")
        self.assertIn('function(trussc_shader_object_depends _TC_CONSUMER)', shaders)
        self.assertIn('PROPERTY TC_SHADER_HEADERS ${_TC_SHADER_OUTPUTS}', shaders)
        self.assertIn('APPEND PROPERTY OBJECT_DEPENDS ${_TC_HEADERS}', shaders)
        app = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding="utf-8")
        for consumer in ('${PROJECT_NAME}', 'guest'):
            self.assertIn(f'trussc_shader_object_depends({consumer} ${{_TC_APP_SHADER_TARGETS}})', app)
        # Hot reload: the host executable never gets them (a guest build on
        # Windows would relink the running host).
        host_call = app.index('trussc_shader_object_depends(${PROJECT_NAME}')
        self.assertIn('if(NOT TARGET guest)', app[host_call - 400:host_call])
        for filename, statement in (
            ('core/CMakeLists.txt', 'trussc_shader_object_depends(TrussC TrussC_shaders)'),
            ('core/cmake/use_addon.cmake',
             'trussc_shader_object_depends(${_ADDON_NAME} ${_ADDON_NAME}_shaders)'),
        ):
            with self.subTest(filename=filename):
                self.assertIn(statement, (ROOT / filename).read_text(encoding="utf-8"))
        # Addon authors write only the link line; the loader adds the rest.
        for addon in sorted((ROOT / 'addons').glob('*/CMakeLists.txt')):
            with self.subTest(addon=addon.parent.name):
                self.assertNotIn('trussc_shader_object_depends', addon.read_text(encoding="utf-8"))


if __name__ == '__main__':
    unittest.main()

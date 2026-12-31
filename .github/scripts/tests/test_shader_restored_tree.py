"""Shader content changes must survive cached build-tree timestamps (#1957)."""
from pathlib import Path
import itertools
import os
import shutil
import subprocess
import tarfile
import unittest

from test_shader_targets import ROOT, probe_directory, run_build


class RestoredShaderTests(unittest.TestCase):
    def test_changed_inputs_older_than_restored_stamp(self):
        for generator, separate_output, explicit_configure in itertools.product(
                ('Unix Makefiles', 'Ninja'), (False, True), (False, True)):
            if not shutil.which('make' if generator == 'Unix Makefiles' else 'ninja'):
                continue
            with self.subTest(generator=generator, output=separate_output,
                              configure=explicit_configure), probe_directory('tc restored ') as temporary:
                project = Path(temporary)
                shaders = project / 'src'
                shaders.mkdir()
                shader = shaders / 'probe.glsl'
                shared = shaders / 'common.glslinc'
                shared.write_text('@block color\nvec4 color() { return vec4(0.25); }\n@end\n', encoding='utf-8')
                original = (ROOT / 'core/tests/hotReloadLifecycle/src/shaders/reloadProbe.glsl').read_text(encoding='utf-8')
                shader.write_text('@include common.glslinc\n' + original.replace(
                    '@fs reload_probe_fs', '@fs reload_probe_fs\n@include_block color').replace(
                    'vec4(0.25, 0.0, 0.0, 1.0)', 'color()'), encoding='utf-8')
                option = ' OUTPUT_DIR "${CMAKE_BINARY_DIR}/generated"' if separate_output else ''
                (project / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(restored_shader NONE)
include([==[{ROOT.as_posix()}/core/cmake/trussc_shaders.cmake]==])
trussc_compile_shaders(fixture "${{CMAKE_CURRENT_SOURCE_DIR}}/src"{option})
''', encoding='utf-8')
                build = project / 'build'
                header = (build / 'generated' if separate_output else shaders) / 'probe.glsl.h'
                configure = ['cmake', '-S', str(project), '-B', str(build), '-G', generator]

                def run(command):
                    result = run_build(command, text=True, echo=False,
                                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                    self.assertEqual(result.returncode, 0, result.stdout)
                    return result.stdout

                def rebuild():
                    if explicit_configure:
                        run(configure)
                    return run(['cmake', '--build', str(build), '--target', 'fixture_shaders_gen'])

                run(configure)
                rebuild()
                old = header.read_bytes()
                # Archive just as actions/cache does, preserving generated mtimes.
                archive_path = project / 'cache.tar'
                with tarfile.open(archive_path, 'w') as archive:
                    archive.add(build, arcname='build')
                shutil.rmtree(build)
                with tarfile.open(archive_path) as archive:
                    archive.extractall(project, filter='fully_trusted')
                # Settle generator bookkeeping after tar timestamp rounding
                # before editing; the oracle must exercise the content change.
                rebuild()
                self.assertEqual(header.read_bytes(), old)
                stamp = build / 'tc_shaders/fixture/probe.glsl.stamp'
                stamp_time = stamp.stat().st_mtime_ns
                # Checkout predates the archived shader generation (overlapping
                # jobs), or a user updates sources while preserving old mtimes.
                older = stamp_time - 60_000_000_000
                shader.write_text(shader.read_text(encoding='utf-8').replace(
                    'gl_Position = position;', 'gl_Position = position * 0.5;'), encoding='utf-8')
                os.utime(shader, ns=(older, older))
                self.assertIn('Compiling shader:', rebuild())
                self.assertNotEqual(header.read_bytes(), old)
                changed = header.read_bytes()
                header_time = header.stat().st_mtime_ns
                self.assertNotIn('Compiling shader:', rebuild())
                self.assertEqual(header.stat().st_mtime_ns, header_time)

                # Included blocks also participate in the content fingerprint.
                shared.write_text(shared.read_text(encoding='utf-8').replace('0.25', '0.75'), encoding='utf-8')
                os.utime(shared, ns=(older, older))
                self.assertIn('Compiling shader:', rebuild())
                self.assertNotEqual(header.read_bytes(), changed)

                # Migrate pre-fix empty stamps, and recover deleted headers.
                stamp.write_text('', encoding='utf-8')
                self.assertIn('Compiling shader:', rebuild())
                expected = header.read_bytes()
                header.unlink()
                self.assertIn('Compiling shader:', rebuild())
                self.assertEqual(header.read_bytes(), expected)


if __name__ == '__main__':
    unittest.main()

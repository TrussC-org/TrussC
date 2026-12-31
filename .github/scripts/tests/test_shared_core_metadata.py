"""Offline metadata and shader preflight checks for independent core consumers."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from compile_commands import (load_compile_commands, core_entry, core_archive,
                              core_generated_include, load_link_libraries)
from offline_shdc import preflight_shdc
import run_windowtick_harnesses as runner


class SharedCoreMetadataTests(unittest.TestCase):
    def test_app_and_core_databases(self):
        with tempfile.TemporaryDirectory() as directory:
            app = Path(directory) / 'app'
            core = Path(directory) / 'core'
            (app / 'tc_core').mkdir(parents=True)
            core.mkdir()
            (app / 'compile_commands.json').write_text('[{"file":"main.cpp"}]', encoding='utf-8')
            self.assertEqual(load_compile_commands(app), [{'file': 'main.cpp'}])
            (core / 'compile_commands.json').write_text('[{"file":"tcWindowRuntime.cpp"}]', encoding='utf-8')
            (app / 'tc_core/entry.txt').write_text(str(core) + '\n', encoding='utf-8')
            self.assertEqual([e['file'] for e in load_compile_commands(app)],
                             ['main.cpp', 'tcWindowRuntime.cpp'])

    def test_stale_core_metadata_is_never_selected(self):
        with tempfile.TemporaryDirectory() as directory:
            app = Path(directory) / 'app'
            core = Path(directory) / 'independent core'
            (app / 'tc_core').mkdir(parents=True)
            (app / 'CMakeFiles/allCoreTests.dir').mkdir(parents=True)
            core.mkdir()
            (app / 'compile_commands.json').write_text(json.dumps([
                {'file': 'tcGlobal.cpp', 'command': '-Icore/build-linux/generated'},
                {'file': 'main.cpp'}]), encoding='utf-8')
            (core / 'compile_commands.json').write_text(json.dumps([
                {'file': 'tcGlobal.cpp', 'command': '-I' + str(core / 'generated/include')}]), encoding='utf-8')
            (app / 'tc_core/entry.txt').write_text(str(core) + '\n', encoding='utf-8')
            (core / 'CMakeCache.txt').write_text('CMAKE_BUILD_TYPE:STRING=Release\n', encoding='utf-8')
            archive = core / 'libTrussC.a'
            (core / 'CoreArtifacts-Release.cmake').write_text(
                f'set(archive [==[{archive}]==])\n', encoding='utf-8')
            (app / 'CMakeFiles/allCoreTests.dir/link.txt').write_text(
                'c++ main.o -o app /stale/core/build-linux/libTrussC.a relative/libaddon.a /stale/core/build-linux/libTrussC.a -ldl', encoding='utf-8')
            self.assertEqual(core_entry(app), core)
            self.assertEqual(core_archive(app), archive)
            self.assertEqual(core_generated_include(app), core / 'generated/include')
            commands = load_compile_commands(app)
            self.assertEqual(len(commands), 2)
            self.assertNotIn('build-linux', str(commands))
            self.assertEqual(load_link_libraries(app),
                             [str(archive), str(app / 'relative/libaddon.a'), str(archive), '-ldl'])
            (app / 'tc_core/entry.txt').unlink()
            with self.assertRaises(FileNotFoundError):
                load_link_libraries(app)

    def test_missing_or_wrong_shader_cache_stops_before_configure(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'core/cmake').mkdir(parents=True)
            (root / 'core/cmake/trussc_shaders.cmake').write_text(
                '_TC_SOKOL_SHDC_SHA256_linux "' + '0' * 64 + '"', encoding='utf-8')
            for present in (False, True):
                if present:
                    path = root / 'core/tools/sokol-shdc/sokol-shdc'
                    path.parent.mkdir(parents=True)
                    path.write_bytes(b'wrong cache')
                with self.subTest(present=present):
                    with self.assertRaisesRegex(RuntimeError, 'stopped before configure'):
                        preflight_shdc(root)
                    with patch.object(runner, 'ROOT', root), patch.object(runner, 'run') as run:
                        with self.assertRaisesRegex(RuntimeError, 'stopped before configure'):
                            runner.prerequisites({})
                        run.assert_not_called()


if __name__ == '__main__':
    unittest.main()

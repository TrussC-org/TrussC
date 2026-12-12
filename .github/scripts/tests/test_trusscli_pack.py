"""Offline packaging rename and v1.0 compatibility regressions; run via tcbuild.sh."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
EXE = ".exe" if sys.platform == "win32" else ""
CLI = Path(os.environ.get('TRUSSCLI', ROOT / ('tools/trusscli/bin/trusscli' + EXE))).resolve()


@unittest.skipUnless(sys.platform == 'linux', 'Linux native packaging fixture')
class PackTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='trusscli-pack-')
        self.addCleanup(self.temp.cleanup)
        self.project = Path(self.temp.name) / 'sample'
        (self.project / 'src').mkdir(parents=True)
        (self.project / 'bin').mkdir()
        (self.project / 'addons.make').touch()
        (self.project / 'CMakeLists.txt').write_text('project(sample)\n', encoding='utf-8')
        shutil.copy2('/bin/true', self.project / 'bin/sample')
        self.env = dict(os.environ, TRUSSC_DIR=str(ROOT), TRUSSC_CACHE_DIR=str(Path(self.temp.name) / 'cache'))

    def cli(self, *args, rc=0):
        result = subprocess.run([str(CLI), *args], cwd=self.project, env=self.env,
                                capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, rc, result.stdout + result.stderr)
        return result.stdout + result.stderr

    def config(self, filename, **values):
        (self.project / filename).write_text(json.dumps(values), encoding='utf-8')

    def test_alias_repeats_warning_and_matches_pack(self):
        expected = self.cli('pack', '--no-build', '--dry-run')
        for _ in range(2):
            output = self.cli('dist', '--no-build', '--dry-run')
            self.assertIn(expected.strip(), output)
            self.assertIn('dist is deprecated; use trusscli pack (removed in v1.0.0)', output)
        help_text = self.cli('--help')
        self.assertIn('deprecated alias of pack, removed in v1.0.0', help_text)

    def test_legacy_config_fallback_repeats_warning_and_uses_actual_filename(self):
        self.config('dist.json', name='Legacy', version='1.2.3', typo=True)
        for _ in range(2):
            output = self.cli('pack', '--no-build', '--dry-run')
            self.assertIn('Legacy-1.2.3-', output)
            self.assertIn('dist.json is deprecated; rename it to pack.json (removed in v1.0.0)', output)
            self.assertIn('dist.json: unknown key', output)
        (self.project / 'dist.json').write_text('{broken', encoding='utf-8')
        output = self.cli('pack', '--no-build', '--dry-run', rc=1)
        self.assertIn('dist.json: invalid JSON', output)
        self.assertNotIn('pack.json: invalid JSON', output)

    def test_pack_config_wins_and_info_licenses_uses_same_rule(self):
        self.config('pack.json', name='Current', version='2.0.0')
        (self.project / 'dist.json').write_text('{broken', encoding='utf-8')
        for args in [('pack', '--no-build', '--dry-run'), ('info', 'licenses')]:
            for _ in range(2):
                output = self.cli(*args)
                self.assertIn('dist.json ignored: pack.json takes precedence; delete or merge dist.json', output)
                self.assertIn('dist.json is deprecated; rename it to pack.json (removed in v1.0.0)', output)
                self.assertNotIn('invalid JSON', output)
                if args[0] == 'pack':
                    self.assertIn('Current-2.0.0-', output)
        (self.project / 'pack.json').unlink()
        self.config('dist.json', licenses=[{'name': 'LegacyNotice', 'file': 'NOTICE-test'}])
        (self.project / 'NOTICE-test').write_text('legacy notice', encoding='utf-8')
        output = self.cli('info', 'licenses')
        self.assertIn('LegacyNotice', output)
        self.assertIn('dist.json is deprecated; rename it to pack.json (removed in v1.0.0)', output)

    def test_init_writes_pack_and_never_overwrites_either_config(self):
        args = ('pack', '--init', '--app-name', 'Example', '--app-version', '1.2.3', '--app-author', 'Studio')
        self.cli(*args)
        config = self.project / 'pack.json'
        before = config.read_bytes()
        self.assertEqual(json.loads(before)['name'], 'Example')
        self.assertEqual(json.loads(before)['schemaVersion'], 1)
        self.assertFalse((self.project / 'dist.json').exists())
        self.assertIn('not overwritten', self.cli(*args, rc=1))
        self.assertEqual(before, config.read_bytes())
        self.config('dist.json', name='Legacy')
        legacy_before = (self.project / 'dist.json').read_bytes()
        self.assertIn('dist.json ignored: pack.json takes precedence', self.cli(*args, rc=1))
        self.assertEqual(before, config.read_bytes())
        self.assertEqual(legacy_before, (self.project / 'dist.json').read_bytes())
        (self.project / 'dist.json').unlink()
        config.rename(self.project / 'dist.json')
        for _ in range(2):
            self.assertIn('dist.json is deprecated; rename it to pack.json', self.cli(*args, rc=1))
            self.assertFalse(config.exists())
            self.assertEqual(before, (self.project / 'dist.json').read_bytes())

    def test_schema_versions_accept_legacy_and_warn_for_future(self):
        for filename in ('pack.json', 'dist.json'):
            for version in (None, 1, 2, 18446744073709551615):
                with self.subTest(filename=filename, version=version):
                    values = {'name': 'Versioned'}
                    if version is not None:
                        values['schemaVersion'] = version
                    self.config(filename, **values)
                    try:
                        for args in [('pack', '--no-build', '--dry-run'), ('info', 'licenses')]:
                            output = self.cli(*args)
                            self.assertNotIn('unknown key "schemaVersion"', output)
                            if version is not None and version > 1:
                                self.assertIn(f'{filename}: schemaVersion {version} is newer than supported version 1', output)
                            else:
                                self.assertNotIn('newer than supported', output)
                    finally:
                        (self.project / filename).unlink()

    def test_output_ignore_survives_repacking_and_is_outside_archive(self):
        legacy = self.project / 'dist'
        legacy.mkdir()
        (legacy / 'untouched').write_text('old output', encoding='utf-8')
        self.cli('pack', '--no-build', '--dry-run')
        self.assertFalse((self.project / 'pack').exists())
        self.cli('pack', '--no-build', '--archive')
        output = self.project / 'pack'
        ignore = output / '.gitignore'
        self.assertEqual(ignore.read_bytes(), b'*\n')
        archive = next(output.glob('*.tar.gz'))
        with tarfile.open(archive) as package:
            self.assertTrue(any(name.endswith('/sample') for name in package.getnames()))
            self.assertFalse(any(name.endswith('/.gitignore') for name in package.getnames()))
        ignore.write_text('# kept\n*\n', encoding='utf-8')
        self.cli('pack', '--no-build', '--archive')
        self.assertEqual(ignore.read_text(encoding='utf-8'), '# kept\n*\n')
        self.assertEqual((legacy / 'untouched').read_text(encoding='utf-8'), 'old output')

    def test_explicit_output_gets_no_ignore_file(self):
        self.cli('pack', '--no-build', '--output', '.')
        self.assertFalse((self.project / '.gitignore').exists())

    def test_looping_legacy_entry_does_not_block_pack_json(self):
        self.config('pack.json', name='sample')
        (self.project / 'dist.json').symlink_to('dist.json')
        self.assertIn('dist.json ignored', self.cli('pack', '--no-build', '--dry-run'))


if __name__ == '__main__':
    unittest.main()

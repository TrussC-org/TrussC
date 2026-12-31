"""Pinned SDK layout against filtered listings of all 13 real release archives.

No archives or transport are needed in CI. Fixtures retain original archive
paths; install strips one wrapper directory, except for the flat Windows Python.
"""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from urllib.parse import urlparse

from test_emscripten_sdk import WORKER, PIN, CMAKE

FIXTURE = Path(__file__).parent / 'fixtures/emscripten-6.0.2-listings.json'


def archive_name(url):
    path = urlparse(url).path.split('/')
    return '_'.join(path[-3:]) if path[-3] in ('linux', 'mac', 'win') else 'deps_' + path[-1]


class ArchiveLayoutTests(unittest.TestCase):
    def test_all_platform_required_paths_match_real_archive_listings(self):
        listings = json.loads(FIXTURE.read_text(encoding='utf-8'))
        used = set()
        # Execute the production path table itself, with no transport/install.
        table = WORKER.split('set(suffix "")', 1)[1].split('if(EXISTS "${destination}")', 1)[0]
        for host, artifacts in PIN['platforms'].items():
            with self.subTest(host=host), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                script = root / 'layout.cmake'
                script.write_text('cmake_minimum_required(VERSION 3.20)\nset(suffix "")' + table +
                                  '\nfile(WRITE "${out}" "${required};python/${python_path}")\n', encoding='utf-8')
                subprocess.run([CMAKE, '-Dhost=' + host, '-Dout=' + str(root / 'paths'), '-P', str(script)], check=True, capture_output=True)
                required = (root / 'paths').read_text(encoding='utf-8').split(';')
                actual = {'.emscripten'}
                for kind, artifact in artifacts.items():
                    name = archive_name(artifact['url'])
                    used.add(name)
                    for entry in listings[name]:
                        relative = entry if kind == 'python' and host.startswith('windows') else entry.split('/', 1)[1]
                        actual.add(('upstream' if kind == 'sdk' else kind) + '/' + relative)
                if host.startswith('linux'):
                    required.remove('python/bin/python3')  # Linux deliberately uses system python3.
                for path in required:
                    self.assertIn(path, actual, (host, path, actual))
                self.assertIn('upstream/emscripten/emrun' + ('.exe' if host.startswith('windows') else ''), actual)
                self.assertIn('upstream/emscripten/emrun.py', actual)
                self.assertNotIn('upstream/emscripten/emrun.bat', actual)
                for wrapper in ('emcc', 'em++', 'emcmake'):
                    self.assertIn('upstream/emscripten/' + wrapper + ('.exe' if host.startswith('windows') else ''), required)
        self.assertEqual(used, set(listings))
        self.assertEqual(len(used), 13)


class OfflineInstallerTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.cache = self.root / 'cache'
        self.script = self.root / 'install.cmake'
        self.worker = WORKER.replace('^https://storage[.]googleapis[.]com/webassembly/emscripten-releases-builds/[^?#]+$', '^file:///.+$')

    def manifest(self, host):
        import hashlib
        import zipfile
        listings = json.loads(FIXTURE.read_text(encoding='utf-8'))
        manifest = {'version': PIN['version'], 'platforms': {host: {}}}
        for kind, artifact in PIN['platforms'][host].items():
            path = self.root / (host + '-' + kind + '.zip')
            with zipfile.ZipFile(path, 'w') as archive:
                for name in listings[archive_name(artifact['url'])]:
                    archive.writestr(name, b'fixture: never executed')
            manifest['platforms'][host][kind] = {'url': path.as_uri(), 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
        return manifest

    def install(self, host, manifest, script=None, success=True):
        self.script.write_text(script or self.worker, encoding='utf-8')
        result = subprocess.run([CMAKE, '-Dcommand=install', '-Dhost=' + host, '-Dcache=' + str(self.cache),
                                 '-Dversion=' + PIN['version'], '-Dmanifest=' + json.dumps(manifest), '-P', str(self.script)],
                                capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        return result.stdout + result.stderr

    def test_all_five_platforms_install_from_listing_fixtures(self):
        import shutil
        for host in PIN['platforms']:
            with self.subTest(host=host):
                self.install(host, self.manifest(host))
                sdk = self.cache / 'emsdk' / PIN['version']
                config = {'__file__': str(sdk / '.emscripten')}
                exec((sdk / '.emscripten').read_text(encoding='utf-8'), config)
                self.assertEqual(config['NODE_JS'], str(sdk / ('node/bin/node.exe' if host.startswith('windows') else 'node/bin/node')))
                self.assertTrue(Path(config['NODE_JS']).is_file())
                self.assertFalse((self.cache / '.emsdk-archives').exists())
                shutil.rmtree(sdk)

    def test_failed_layout_reaps_staging_and_retries_without_source_archives(self):
        host = 'windows-x86_64'
        manifest = self.manifest(host)
        boundary = 'foreach(path IN LISTS required)\n    if(NOT EXISTS "${staging}'
        failure = self.worker.replace(boundary, 'list(APPEND required "injected-missing-file")\n' + boundary)
        text = self.install(host, manifest, failure, success=False)
        self.assertIn('incomplete SDK layout: injected-missing-file', text)
        self.assertEqual(list((self.cache / 'emsdk').iterdir()), [])
        self.assertEqual(len(list((self.cache / '.emsdk-archives').iterdir())), 3)
        for path in self.root.glob('*.zip'):
            path.unlink()
        text = self.install(host, manifest)
        self.assertEqual(text.count('Reusing verified Emscripten'), 3)
        self.assertNotIn('Downloading', text)
        self.assertFalse((self.cache / '.emsdk-archives').exists())

    def test_bad_hash_leaves_no_partial_or_staging(self):
        host = 'windows-x86_64'
        manifest = self.manifest(host)
        manifest['platforms'][host]['sdk']['sha256'] = '0' * 64
        text = self.install(host, manifest, success=False)
        self.assertIn('HASH mismatch', text)
        self.assertEqual(list((self.cache / 'emsdk').iterdir()), [])
        self.assertEqual(list((self.cache / '.emsdk-archives').iterdir()), [])

    def test_corrupt_retained_archive_is_replaced(self):
        host = 'windows-x86_64'
        manifest = self.manifest(host)
        downloads = self.cache / '.emsdk-archives'
        downloads.mkdir(parents=True)
        archive = downloads / (manifest['platforms'][host]['sdk']['sha256'] + '.archive')
        archive.write_bytes(b'corrupt')
        text = self.install(host, manifest)
        self.assertIn('Downloading Emscripten SDK (1 of 3): sdk', text)
        self.assertFalse(archive.exists())
        self.assertFalse(downloads.exists())


if __name__ == '__main__':
    unittest.main()

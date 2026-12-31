"""Offline SDK acquisition tests. Network transport uses loopback fixtures only.

Builds must run through tcbuild.sh. The installer is embedded verbatim in the
CLI; run that exact CMake script, with an explicit test-only HTTP transport seam.
"""
import datetime
import hashlib
import http.server
import io
import json
import re
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest
import zipfile
import shutil

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'tools/trusscli/src'
# The script is split into adjacent raw literals (MSVC literal size limit); join them as the compiler does.
INSTALLER_TEXT = (SOURCE / 'EmscriptenInstaller.inc').read_text(encoding='utf-8')
WORKER = ''.join(re.findall(r'R"EMSDKCMAKE\((.*?)\)EMSDKCMAKE"', INSTALLER_TEXT, re.S))[1:]
PIN = json.loads((SOURCE / 'EmscriptenPin.inc').read_text(encoding='utf-8').split('R"EMSDKPIN(', 1)[1].split(')EMSDKPIN"', 1)[0])
HOST = 'linux-x86_64'
CMAKE = shutil.which('cmake')


class EmbeddedInstallerTests(unittest.TestCase):
    def test_literals_fit_msvc_with_crlf(self):
        pieces = re.findall(r'R"EMSDKCMAKE\((.*?)\)EMSDKCMAKE"', INSTALLER_TEXT, re.S)
        self.assertGreater(len(pieces), 1)
        for piece in pieces:
            self.assertLess(len(piece.encode('utf-8')) + piece.count('\n'), 16000)


def tar_bytes(files):
    result = io.BytesIO()
    with tarfile.open(fileobj=result, mode='w:xz') as archive:
        for name, content in files.items():
            entry = tarfile.TarInfo(name)
            entry.size = len(content)
            entry.mode = 0o755
            archive.addfile(entry, io.BytesIO(content))
    return result.getvalue()


class InstallerTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='emsdk-test-')
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name).resolve()
        self.cache = self.base / 'cache with spaces 日本語'
        self.host = HOST
        self.payloads = {
            '/sdk': tar_bytes({'install/bin/clang': b'fixture',
                               'install/bin/wasm-opt': b'fixture',
                               'install/emscripten/emcc': b'fixture, never executed',
                               'install/emscripten/em++': b'fixture',
                               'install/emscripten/emcmake': b'fixture',
                               'install/emscripten/cmake/Modules/Platform/Emscripten.cmake': b'fixture'}),
            '/node': tar_bytes({'node-fixture/bin/node': b'fixture, never executed'})}
        self.requests = []
        self.gate = None
        self.redirect = None
        self.truncate = False
        self.script_edit = lambda script: script
        self.started = threading.Event()
        owner = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *_):
                pass

            def do_GET(self):
                owner.requests.append(self.path)
                if self.path == '/sdk' and owner.redirect:
                    self.send_response(302)
                    self.send_header('Location', owner.redirect)
                    self.end_headers()
                    return
                if self.path == '/sdk':
                    owner.started.set()
                    if owner.gate is not None:
                        if not owner.gate.wait(20):
                            self.send_error(500)
                            return
                payload = owner.payloads[self.path]
                self.send_response(200)
                self.send_header('Content-Length', str(len(payload)))
                self.end_headers()
                try:
                    self.wfile.write(payload[:len(payload) // 2] if owner.truncate else payload)
                except (BrokenPipeError, ConnectionResetError):
                    pass

        self.server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.addCleanup(self.server.server_close)
        thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(lambda: thread.join(20))
        self.addCleanup(self.server.shutdown)
        self.pin = {'version': PIN['version'], 'platforms': {HOST: {
            kind: {'url': 'http://127.0.0.1:' + str(self.server.server_port) + '/' + kind,
                   'sha256': hashlib.sha256(self.payloads['/' + kind]).hexdigest()}
            for kind in ('sdk', 'node')}}}

    @property
    def destination(self):
        return self.cache / 'emsdk' / self.pin['version']

    def script(self, mode='install', production=False):
        script = WORKER
        if not production:
            script = script.replace('^https://storage[.]googleapis[.]com/webassembly/emscripten-releases-builds/[^?#]+$',
                                    '^https?://127[.]0[.]0[.]1:[0-9]+/[^?#]+$')
        path = self.base / (mode + '.cmake')
        if mode == 'lock':
            script = 'cmake_minimum_required(VERSION 3.20)\nfile(MAKE_DIRECTORY "${cache}/.emsdk-locks")\nfile(LOCK "${cache}/.emsdk-locks/${version}.lock" GUARD PROCESS)\nmessage(STATUS "LOCKED")\nwhile(TRUE)\nstring(TIMESTAMP tick)\nendwhile()\n'
        path.write_text(self.script_edit(script), encoding='utf-8')
        return path

    def child(self, mode='install', production=False, **options):
        return subprocess.Popen([CMAKE, '-Dcommand=' + mode, '-Dcache=' + str(self.cache),
                                 '-Dversion=' + self.pin['version'], '-Dhost=' + self.host,
                                 '-Dmanifest=' + json.dumps(self.pin), '-P', str(self.script(mode, production))],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', **options)

    def finish(self, child, success=True):
        output, errors = child.communicate(timeout=25)
        self.assertEqual(child.returncode == 0, success, output + errors)
        return output + errors

    def install(self, success=True, production=False):
        self.progress = self.finish(self.child(production=production), success)
        return self.destination

    def valid(self):
        return json.loads((self.destination / '.installed.json').read_text(encoding='utf-8')) == {'version': self.pin['version'], 'host': HOST}

    def payload(self, kind, data):
        self.payloads['/' + kind] = data
        self.pin['platforms'][HOST][kind]['sha256'] = hashlib.sha256(data).hexdigest()

    def test_install_through_symlinked_root(self):
        real = self.base / 'real-cache'
        real.mkdir()
        self.cache.symlink_to(real, target_is_directory=True)
        self.install()
        self.assertTrue(self.valid())
        self.assertTrue(self.cache.is_symlink())
        self.assertEqual(self.requests, ['/sdk', '/node'])
        self.install()
        self.assertEqual(self.requests, ['/sdk', '/node'])

    def test_absent_cache_under_symlinked_parent(self):
        real = self.base / 'real-parent'
        real.mkdir()
        linked = self.base / 'linked-parent'
        linked.symlink_to(real, target_is_directory=True)
        self.cache = linked / 'not-created' / 'cache'
        self.install()
        self.assertTrue(self.valid())
        self.assertTrue((real / 'not-created/cache/emsdk' / self.pin['version']).is_dir())

    def test_install_reuse_config_and_marker(self):
        self.install()
        self.assertIn('[download 100% complete]', self.progress)
        self.assertIn('Unpacking Emscripten SDK (1 of 2): sdk', self.progress)
        self.assertTrue(self.valid())
        self.assertFalse((self.cache / '.emsdk-archives').exists())
        self.install()
        self.assertEqual(self.requests, ['/sdk', '/node'])
        config = {'__file__': str(self.destination / '.emscripten')}
        exec((self.destination / '.emscripten').read_text(encoding='utf-8'), config)
        self.assertEqual(config['NODE_JS'], str(self.destination / 'node/bin/node'))
        self.assertEqual(config['BINARYEN_ROOT'], str(self.destination / 'upstream'))
        self.assertEqual((self.destination / '.last-used').read_text(encoding='utf-8').strip(), datetime.date.today().isoformat())
        self.assertEqual(list(self.destination.parent.iterdir()), [self.destination])

    def test_success_preserves_unrelated_archives(self):
        downloads = self.cache / '.emsdk-archives'
        downloads.mkdir(parents=True)
        unrelated = downloads / (('f' * 64) + '.archive')
        unrelated.write_bytes(b'keep')
        self.install()
        self.assertEqual(list(downloads.iterdir()), [unrelated])
        self.assertEqual(unrelated.read_bytes(), b'keep')

    def test_remove_cleans_failed_install_archives(self):
        boundary = 'file(RENAME "${staging}" "${destination}")'
        self.script_edit = lambda script: script.replace(boundary, 'message(FATAL_ERROR "forced failure")')
        self.install(success=False)
        downloads = self.cache / '.emsdk-archives'
        self.assertEqual(len(list(downloads.iterdir())), 2)
        self.script_edit = lambda script: script
        self.finish(self.child('remove'))
        self.assertFalse(downloads.exists())

    def test_pin_bump_keeps_separate_cache_entries(self):
        previous = self.install()
        self.pin['version'] = '99.1.2'
        self.assertNotEqual(previous, self.install())
        self.assertTrue(previous.is_dir())
        self.assertTrue(self.valid())

    def test_sha_mismatch_before_unpack_and_retry(self):
        good = self.pin['platforms'][HOST]['sdk']['sha256']
        self.pin['platforms'][HOST]['sdk']['sha256'] = '0' * 64
        self.install(success=False)
        self.assertIn('HASH mismatch', self.progress)
        self.assertNotIn('Unpacking', self.progress)
        self.assertFalse(self.destination.exists())
        self.pin['platforms'][HOST]['sdk']['sha256'] = good
        self.install()
        self.assertEqual(list(self.destination.parent.iterdir()), [self.destination])

    def test_missing_pin_is_refused_before_transport(self):
        self.pin['platforms'][HOST]['node']['sha256'] = 'UNAVAILABLE'
        self.install(success=False)
        self.assertIn('SHA-256 is unavailable', self.progress)
        self.assertEqual(self.requests, [])

    def test_interruption_never_publishes_and_retry(self):
        self.gate = threading.Event()
        self.addCleanup(self.gate.set)
        child = self.child()
        self.assertTrue(self.started.wait(20))
        child.kill()
        child.communicate(timeout=20)
        self.assertFalse(self.destination.exists())
        self.gate.set()
        self.install()
        self.assertTrue(self.valid())

    def test_retry_cleans_interrupted_scratch(self):
        abandoned = self.destination.parent / ('.' + self.pin['version'] + '-aborted')
        abandoned.mkdir(parents=True)
        (abandoned / 'partial').write_bytes(b'partial')
        self.install()
        self.assertFalse(abandoned.exists())

    def test_incomplete_destination_requires_delete(self):
        self.destination.mkdir(parents=True)
        self.install(success=False)
        self.assertIn('delete the folder and retry', self.progress)
        self.assertEqual(self.requests, [])

    def test_two_installers_share_one_download(self):
        self.gate = threading.Event()
        self.addCleanup(self.gate.set)
        first = self.child()
        self.assertTrue(self.started.wait(20))
        second = self.child()
        self.gate.set()
        self.finish(first)
        self.finish(second)
        self.assertEqual(self.requests, ['/sdk', '/node'])

    def test_remove_serializes_with_install(self):
        self.gate = threading.Event()
        self.addCleanup(self.gate.set)
        installer = self.child()
        self.assertTrue(self.started.wait(20))
        remover = self.child('remove')
        self.gate.set()
        self.finish(installer)
        self.finish(remover)
        self.assertFalse(self.destination.exists())

    def test_os_lock_released_when_owner_exits(self):
        child = self.child('lock')
        self.assertIn('LOCKED', child.stdout.readline())
        child.kill()
        child.communicate(timeout=20)
        self.install()

    def test_archive_paths_and_links(self):
        for name, link in (('../outside', None), ('/outside', None), ('C:/outside', None),
                           ('folder\\outside', None), ('inside', '../../outside'), ('inside', '/outside')):
            with self.subTest(name=name, link=link):
                data = io.BytesIO()
                with tarfile.open(fileobj=data, mode='w:xz') as archive:
                    entry = tarfile.TarInfo(name)
                    if link:
                        entry.type = tarfile.SYMTYPE
                        entry.linkname = link
                    else:
                        entry.size = 1
                    archive.addfile(entry, None if link else io.BytesIO(b'x'))
                self.payload('sdk', data.getvalue())
                self.install(success=False)
                self.assertIn('unsafe SDK archive', self.progress)
                self.assertFalse(self.destination.exists())

    def test_link_traversal_cannot_write_outside_extraction(self):
        outside = self.base / 'protected'
        outside.mkdir()
        sentinel = outside / 'sentinel'
        sentinel.write_bytes(b'unchanged')
        for hard in (False, True):
            with self.subTest(hard=hard):
                data = io.BytesIO()
                with tarfile.open(fileobj=data, mode='w:xz') as archive:
                    entry = tarfile.TarInfo('escape')
                    entry.type = tarfile.LNKTYPE if hard else tarfile.SYMTYPE
                    entry.linkname = str(sentinel if hard else outside)
                    archive.addfile(entry)
                    entry = tarfile.TarInfo('escape' if hard else 'escape/sentinel')
                    entry.size = 7
                    archive.addfile(entry, io.BytesIO(b'changed'))
                self.payload('sdk', data.getvalue())
                self.install(success=False)
                self.assertEqual(sentinel.read_bytes(), b'unchanged')
                self.assertFalse(self.destination.exists())

    def test_link_chains_and_cycles_are_rejected_before_extraction(self):
        for links in ({'a': '.', 'b': 'a/../outside'}, {'a': 'b', 'b': 'a'}):
            with self.subTest(links=links):
                data = io.BytesIO()
                with tarfile.open(fileobj=data, mode='w:xz') as archive:
                    for name, target in links.items():
                        entry = tarfile.TarInfo(name)
                        entry.type = tarfile.SYMTYPE
                        entry.linkname = target
                        archive.addfile(entry)
                self.payload('sdk', data.getvalue())
                self.install(success=False)
                self.assertIn('unsafe SDK archive link', self.progress)
                self.assertFalse(self.destination.exists())

    def test_internal_links_and_compressed_formats(self):
        # SDK tar.xz has LLVM sibling links and npm ../ links, as in local emsdk.
        data = io.BytesIO()
        with tarfile.open(fileobj=data, mode='w:xz') as archive:
            for name in ('install/bin/clang-23', 'install/bin/wasm-opt', 'install/emscripten/emcc', 'install/emscripten/em++', 'install/emscripten/emcmake',
                         'install/emscripten/cmake/Modules/Platform/Emscripten.cmake',
                         'install/emscripten/node_modules/terser/bin/terser'):
                entry = tarfile.TarInfo(name)
                entry.size = 1
                archive.addfile(entry, io.BytesIO(b'x'))
            for name, target in [('install/bin/clang', 'clang-23'),
                                 ('install/emscripten/node_modules/.bin/terser', '../terser/bin/terser')]:
                entry = tarfile.TarInfo(name)
                entry.type = tarfile.SYMTYPE
                entry.linkname = target
                archive.addfile(entry)
        self.payload('sdk', data.getvalue())
        # macOS Node uses tar.gz.
        data = io.BytesIO()
        with tarfile.open(fileobj=data, mode='w:gz') as archive:
            entry = tarfile.TarInfo('node-fixture/bin/node')
            entry.size = 1
            archive.addfile(entry, io.BytesIO(b'x'))
        self.payload('node', data.getvalue())
        self.install()
        self.assertTrue((self.destination / 'upstream/bin/clang').is_symlink())
        self.assertTrue((self.destination / 'upstream/emscripten/node_modules/.bin/terser').is_symlink())

    def test_zip_and_zip_traversal(self):
        data = io.BytesIO()
        with zipfile.ZipFile(data, 'w') as archive:
            archive.writestr('node-fixture/bin/node', b'fixture')
        self.payload('node', data.getvalue())
        self.install()
        self.finish(self.child('remove'))
        data = io.BytesIO()
        with zipfile.ZipFile(data, 'w') as archive:
            archive.writestr('../outside', b'fixture')
        self.payload('node', data.getvalue())
        self.install(success=False)
        self.assertIn('unsafe SDK archive path', self.progress)

    def test_mac_and_windows_bundle_python_without_running_it(self):
        for host in ('macos-x86_64', 'macos-arm64', 'windows-x86_64'):
            with self.subTest(host=host):
                self.host = host
                self.pin['version'] = {'macos-x86_64': '1.0.0', 'macos-arm64': '1.0.1', 'windows-x86_64': '1.0.2'}[host]
                windows = host.startswith('windows')
                files = {
                    'sdk': {'install/bin/clang' + ('.exe' if windows else ''): b'x',
                            'install/bin/wasm-opt' + ('.exe' if windows else ''): b'x',
                            'install/emscripten/' + ('emcc.exe' if windows else 'emcc'): b'x',
                            'install/emscripten/cmake/Modules/Platform/Emscripten.cmake': b'x'},
                    'node': {'node-fixture/' + ('bin/node.exe' if windows else 'bin/node'): b'x'},
                    'python': {'python-fixture/' + ('python.exe' if windows else 'bin/python3'): b'x'}}
                for wrapper in ('em++', 'emcmake'):
                    files['sdk']['install/emscripten/' + wrapper + ('.exe' if windows else '')] = b'x'
                self.pin['platforms'][host] = {}
                for kind, contents in files.items():
                    data = io.BytesIO()
                    if windows:
                        with zipfile.ZipFile(data, 'w') as archive:
                            for name, value in contents.items():
                                archive.writestr(name, value)
                    else:
                        with tarfile.open(fileobj=data, mode='w:gz') as archive:
                            for name, value in contents.items():
                                entry = tarfile.TarInfo(name)
                                entry.size = len(value)
                                archive.addfile(entry, io.BytesIO(value))
                    self.payloads['/' + kind] = data.getvalue()
                    self.pin['platforms'][host][kind] = {
                        'url': 'http://127.0.0.1:' + str(self.server.server_port) + '/' + kind,
                        'sha256': hashlib.sha256(data.getvalue()).hexdigest()}
                self.install()
                self.assertTrue((self.destination / 'python' / ('python.exe' if windows else 'bin/python3')).is_file())

    @unittest.skipUnless(shutil.which('openssl'), 'requires openssl for loopback TLS fixture')
    def test_tls_verification_cannot_be_disabled_by_default_variable(self):
        import ssl
        certificate = self.base / 'certificate.pem'
        key = self.base / 'key.pem'
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes',
                        '-keyout', str(key), '-out', str(certificate), '-days', '1',
                        '-subj', '/CN=127.0.0.1', '-addext', 'subjectAltName=IP:127.0.0.1'],
                       check=True, capture_output=True)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certificate, key)
        self.server.socket = context.wrap_socket(self.server.socket, server_side=True)
        for artifact in self.pin['platforms'][HOST].values():
            artifact['url'] = artifact['url'].replace('http:', 'https:')
        self.script_edit = lambda script: 'set(CMAKE_TLS_VERIFY OFF)\n' + script
        self.install(success=False)
        self.assertNotIn('Unpacking', self.progress)
        self.assertEqual(self.requests, [])
        self.script_edit = lambda script: f'set(CMAKE_TLS_CAINFO "{certificate}")\n' + script
        self.install()
        self.assertTrue(self.valid())

    def test_redirects_followed_and_final_bytes_hashed(self):
        self.payloads['/redirected'] = self.payloads['/sdk']
        # CMake follows both same-host and cross-host redirects. No credentials
        # are sent; the pinned final-body hash remains the authenticity check.
        for host in ('127.0.0.1', 'localhost'):
            with self.subTest(host=host):
                self.redirect = f'http://{host}:{self.server.server_port}/redirected'
                self.install()
                self.assertTrue(self.valid())
                self.assertFalse((self.cache / '.emsdk-archives').exists())
                self.finish(self.child('remove'))
                self.assertFalse((self.cache / '.emsdk-archives').exists())
        self.payloads['/redirected'] = b'wrong redirected content'
        self.install(success=False)
        self.assertNotIn('Unpacking', self.progress)
        self.assertFalse(self.destination.exists())

    def test_truncated_download_and_retry(self):
        self.truncate = True
        self.install(success=False)
        self.assertNotIn('Unpacking', self.progress)
        self.assertFalse(self.destination.exists())
        self.truncate = False
        self.install()
        self.assertTrue(self.valid())

    @unittest.skipUnless(os.name == 'posix', 'requires POSIX file size limit')
    def test_short_write_download_and_retry(self):
        import resource
        import signal

        def limit():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (64, 64))

        output = self.finish(self.child(preexec_fn=limit), success=False)
        self.assertNotIn('Unpacking', output)
        self.assertFalse(self.destination.exists())
        self.install()
        self.assertTrue(self.valid())

    @unittest.skipUnless(os.name == 'posix', 'requires POSIX file size limit')
    def test_short_write_during_extraction_and_retry(self):
        import resource
        import signal
        original = self.payloads['/sdk']
        self.payload('sdk', tar_bytes({'install/large': b'x' * 8192}))

        def limit():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (1024, 1024))

        output = self.finish(self.child(preexec_fn=limit), success=False)
        self.assertIn('Unpacking Emscripten SDK (1 of 2): sdk', output)
        self.assertFalse(self.destination.exists())
        self.payload('sdk', original)
        self.install()
        self.assertTrue(self.valid())

    def test_special_files_privilege_bits_and_duplicates(self):
        for kind in ('device', 'fifo', 'setuid', 'setgid', 'duplicate'):
            with self.subTest(kind=kind):
                data = io.BytesIO()
                with tarfile.open(fileobj=data, mode='w:xz') as archive:
                    entry = tarfile.TarInfo('install/bad')
                    if kind == 'device':
                        entry.type = tarfile.CHRTYPE
                    elif kind == 'fifo':
                        entry.type = tarfile.FIFOTYPE
                    else:
                        entry.size = 1
                        entry.mode = 0o4755 if kind == 'setuid' else (0o2755 if kind == 'setgid' else 0o755)
                    archive.addfile(entry, io.BytesIO(b'x') if entry.isfile() else None)
                    if kind == 'duplicate':
                        archive.addfile(entry, io.BytesIO(b'y'))
                self.payload('sdk', data.getvalue())
                self.install(success=False)
                self.assertNotIn('Unpacking Emscripten SDK (2 of 2): node', self.progress)
                self.assertFalse(self.destination.exists())

    def test_case_collision_including_implicit_directories(self):
        for host in ('macos-x86_64', 'windows-x86_64'):
            self.host = host
            self.pin['platforms'][host] = dict(self.pin['platforms'][HOST], python=self.pin['platforms'][HOST]['node'])
            for names in (('install/A', 'install/a'), ('install/A/x', 'install/a/y')):
                with self.subTest(host=host, names=names):
                    data = io.BytesIO()
                    with zipfile.ZipFile(data, 'w') as archive:
                        for name in names:
                            archive.writestr(name, b'x')
                    self.payload('sdk', data.getvalue())
                    self.pin['platforms'][host]['sdk'] = self.pin['platforms'][HOST]['sdk']
                    self.install(success=False)
                    self.assertIn('case collision', self.progress)
                    self.assertFalse(self.destination.exists())

    def test_windows_aliases_rejected(self):
        self.host = 'windows-x86_64'
        self.pin['platforms'][self.host] = dict(self.pin['platforms'][HOST], python=self.pin['platforms'][HOST]['node'])
        for name in ('install/CON', 'install/nul.txt', 'install/name.', 'install/name '):
            with self.subTest(name=name):
                self.payload('sdk', tar_bytes({name: b'x'}))
                self.pin['platforms'][self.host]['sdk'] = self.pin['platforms'][HOST]['sdk']
                self.install(success=False)
                self.assertIn('Windows path', self.progress)
                self.assertFalse(self.destination.exists())

    def test_long_paths_and_zip_absolute_and_external_link(self):
        # A >260-character path is legal on this host; no invented MAX_PATH cap.
        long_name = 'install/' + '/'.join(['long-path'] * 30) + '/file'
        data = io.BytesIO()
        with zipfile.ZipFile(data, 'w') as archive:
            archive.writestr(long_name, b'x')
            archive.writestr('install/bin/node', b'x')
        self.payload('node', data.getvalue())
        self.install()
        self.assertTrue((self.destination / 'node' / long_name.removeprefix('install/')).is_file())
        self.finish(self.child('remove'))
        for name, target in ((str(self.base / 'outside'), None), ('escape', '../../outside')):
            with self.subTest(name=name):
                data = io.BytesIO()
                with zipfile.ZipFile(data, 'w') as archive:
                    entry = zipfile.ZipInfo(name)
                    entry.create_system = 3
                    entry.external_attr = (0o120777 if target else 0o100644) << 16
                    archive.writestr(entry, (target or 'x').encode())
                self.payload('node', data.getvalue())
                self.install(success=False)
                self.assertIn('unsafe SDK archive', self.progress)
                self.assertFalse((self.base / 'outside').exists())

    def test_failures_around_publication_retry_cleanly(self):
        for boundary in ('file(WRITE "${staging}/.last-used"',
                         'file(WRITE "${staging}/.installed.json"',
                         'file(RENAME "${staging}" "${destination}")'):
            with self.subTest(boundary=boundary):
                self.script_edit = lambda script: script.replace(boundary, 'message(FATAL_ERROR "injected interruption")\n' + boundary)
                self.install(success=False)
                self.assertFalse(self.destination.exists())
                self.assertEqual(len(list((self.cache / '.emsdk-archives').iterdir())), 2)
                requests = list(self.requests)
                self.script_edit = lambda script: script
                self.install()
                self.assertTrue(self.valid())
                self.assertEqual(self.requests, requests)
                self.assertEqual(self.progress.count('Reusing verified Emscripten'), 2)
                self.assertFalse((self.cache / '.emsdk-archives').exists())
                self.finish(self.child('remove'))

    def test_failure_after_rename_reuses_complete_install(self):
        self.script_edit = lambda script: script.replace('remove_sdk_tree("${scratch}")',
            'message(FATAL_ERROR "injected failure after publication")')
        self.install(success=False)
        self.assertTrue(self.valid())
        self.script_edit = lambda script: script
        self.install()
        self.assertEqual(self.requests, ['/sdk', '/node'])
        self.assertEqual(list(self.destination.parent.iterdir()), [self.destination])

    def test_foreign_rename_target_is_not_merged(self):
        boundary = 'file(RENAME "${staging}" "${destination}")'
        self.script_edit = lambda script: script.replace(boundary,
            'file(MAKE_DIRECTORY "${destination}")\nfile(WRITE "${destination}/foreign" "preserved")\n' + boundary)
        self.install(success=False)
        self.assertEqual((self.destination / 'foreign').read_text(encoding='utf-8'), 'preserved')
        self.assertFalse((self.destination / '.installed.json').exists())
        self.script_edit = lambda script: script
        self.finish(self.child('remove'))
        self.install()
        self.assertTrue(self.valid())

    def test_read_only_cache_and_removal_symlinks(self):
        self.cache.mkdir()
        self.cache.chmod(0o555)
        try:
            self.install(success=False)
            self.assertEqual(self.requests, [])
        finally:
            self.cache.chmod(0o755)
        outside = self.base / 'outside'
        outside.mkdir()
        sentinel = outside / 'keep'
        sentinel.write_text('keep', encoding='utf-8')
        self.destination.parent.mkdir(exist_ok=True)
        stale = self.destination.parent / ('.' + self.pin['version'] + '-aborted')
        stale.symlink_to(outside, target_is_directory=True)
        self.finish(self.child('remove'), success=False)
        self.assertEqual(sentinel.read_text(encoding='utf-8'), 'keep')
        stale.unlink()
        stale.mkdir()
        (stale / 'nested').symlink_to(outside, target_is_directory=True)
        self.finish(self.child('remove'))
        self.assertFalse(stale.exists())
        self.assertEqual(sentinel.read_text(encoding='utf-8'), 'keep')
        self.destination.symlink_to(outside, target_is_directory=True)
        self.finish(self.child('remove'), success=False)
        self.assertEqual(sentinel.read_text(encoding='utf-8'), 'keep')
        self.destination.unlink()
        self.install()

    def test_https_policy(self):
        for url in ('http://127.0.0.1/sdk', 'https://example.invalid/a',
                    'https://user@storage.googleapis.com/a', 'https://storage.googleapis.com:444/a'):
            self.pin['platforms'][HOST]['sdk']['url'] = url
            self.install(success=False, production=True)
            self.assertIn('pinned HTTPS host', self.progress)
        self.assertEqual(self.requests, [])

    def test_version_and_cache_containment(self):
        for version in ('../6.0.2', '6.0', '', '6.0.2/other', '-6.0.2'):
            self.pin['version'] = version
            self.install(success=False)
            self.assertIn('invalid pinned', self.progress)
        self.pin['version'] = PIN['version']
        self.cache.mkdir()
        (self.cache / 'emsdk').symlink_to(self.base / 'elsewhere')
        self.install(success=False)
        self.assertIn('real directories', self.progress)


@unittest.skipUnless(os.name == 'posix', 'C++ fixture uses POSIX executable fixtures')
class IntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.scratch = tempfile.TemporaryDirectory(prefix='emsdk-driver-')
        cls.addClassCleanup(cls.scratch.cleanup)
        cls.driver = Path(os.environ.get('EMSDK_TEST_DRIVER', Path(cls.scratch.name) / 'driver'))
        if 'EMSDK_TEST_DRIVER' not in os.environ:
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20', '-pthread', '-Wall', '-Wextra', '-Werror',
                            '-I', str(SOURCE), '-I', str(ROOT / 'core/include'),
                            str(ROOT / '.github/scripts/tests/emscripten_sdk_driver.cpp'),
                            *[str(SOURCE / (name + '.cpp')) for name in ('ProcessCapture', 'TrussCVersion', 'AddonVersions')],
                            '-o', str(cls.driver)], check=True)

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='emsdk-integration-')
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name).resolve()
        self.bin = self.base / 'bin'
        self.bin.mkdir()
        (self.bin / 'python3').symlink_to(sys.executable)
        (self.bin / 'cmake').symlink_to(CMAKE)
        self.cache = self.base / 'cache'
        self.env = dict(os.environ, HOME=str(self.base), TRUSSC_CACHE_DIR=str(self.cache), PATH=str(self.bin), EMSDK='')
        for key in ('EM_CONFIG', 'EMSDK_PYTHON'):
            self.env.pop(key, None)
        self.host = 'macos-arm64' if sys.platform == 'darwin' and os.uname().machine == 'arm64' else ('macos-x86_64' if sys.platform == 'darwin' else HOST)

    def run_driver(self, *args, success=True, **options):
        result = subprocess.run([str(self.driver), *args], env=self.env, capture_output=True,
                                text=True, encoding='utf-8', timeout=30, **options)
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        return result.stdout + result.stderr

    def sdk(self, name=PIN['version']):
        root = self.cache / 'emsdk' / name
        for relative in ('upstream/emscripten/emcc', 'upstream/emscripten/em++', 'upstream/emscripten/emcmake', 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake',
                         '.emscripten', 'node/bin/node', 'upstream/bin/clang', 'upstream/bin/wasm-opt'):
            path = root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('fixture', encoding='utf-8')
        if sys.platform == 'darwin':
            runtime = root / 'python/bin/python3'
            runtime.parent.mkdir(parents=True, exist_ok=True)
            runtime.write_text('fixture', encoding='utf-8')
        (root / '.installed.json').write_text(json.dumps({'version': name, 'host': self.host}), encoding='utf-8')
        return root

    def test_pin_and_ci_agree(self):
        self.assertEqual(json.loads(self.run_driver('pin')), PIN)
        for workflow in ('build.yml', 'daily.yml'):
            content = (ROOT / '.github/workflows' / workflow).read_text(encoding='utf-8')
            self.assertIn("version: '" + PIN['version'] + "'", content)

    def test_production_artifact_metadata_is_complete(self):
        expected = {
            'linux-x86_64': [290630564, 30425588],
            'linux-arm64': [270722892, 29126496],
            'macos-x86_64': [256906808, 49423532, 43704726],
            'macos-arm64': [265137732, 47716750, 44280478],
            'windows-x86_64': [644520296, 37497627, 29736374],
        }
        for host, sizes in expected.items():
            artifacts = PIN['platforms'][host]
            self.assertEqual([entry['size_bytes'] for entry in artifacts.values()], sizes)
            for entry in artifacts.values():
                self.assertRegex(entry['sha256'], r'^[0-9a-f]{64}$')
                self.assertTrue(entry['url'].startswith('https://storage.googleapis.com/webassembly/emscripten-releases-builds/'))
                self.assertNotIn('UNAVAILABLE', entry['url'])

    def test_detection_order_and_child_environment(self):
        cached = self.sdk()
        toolchain = 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        self.assertEqual(self.run_driver(), str(cached / toolchain))
        env = json.loads(self.run_driver('environment'))
        self.assertEqual(env['EM_CONFIG'], str(cached / '.emscripten'))
        path_sdk = self.base / 'path-sdk'
        compiler = path_sdk / 'emcc'
        compiler.parent.mkdir()
        compiler.write_text('fixture', encoding='utf-8')
        compiler.chmod(0o755)
        (self.bin / 'emcc').symlink_to(compiler)
        path_toolchain = path_sdk / 'cmake/Modules/Platform/Emscripten.cmake'
        path_toolchain.parent.mkdir(parents=True)
        path_toolchain.write_text('fixture', encoding='utf-8')
        self.assertEqual(self.run_driver(), str(path_toolchain))
        self.assertEqual(json.loads(self.run_driver('environment')), {})
        user_sdk = self.base / 'user-sdk'
        (user_sdk / toolchain).parent.mkdir(parents=True)
        (user_sdk / toolchain).write_text('fixture', encoding='utf-8')
        self.env['EMSDK'] = str(user_sdk)
        self.assertEqual(self.run_driver(), str(user_sdk / toolchain))
        self.env['EMSDK'] = str(self.base / 'stale')
        self.assertEqual(self.run_driver(), str(path_toolchain))

    def test_other_sdk_environment_uses_its_bundled_runtime(self):
        sdk = self.base / 'previous-cache/emsdk/6.0.2'
        toolchain = sdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        for path in (toolchain, sdk / '.emscripten', sdk / 'python/python.exe',
                     sdk / 'node/bin/node', sdk / 'upstream/bin/clang'):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        self.env['EMSDK'] = str(sdk)
        self.env['EMSDK_PYTHON'] = '/wrong/python'
        self.env['EM_CONFIG'] = '/wrong/config'
        env = json.loads(self.run_driver('environment'))
        self.assertEqual(env['EMSDK_PYTHON'], str(sdk / 'python/python.exe'))
        self.assertEqual(env['EM_CONFIG'], str(sdk / '.emscripten'))
        self.assertEqual(env['EM_NODE_JS'], str(sdk / 'node/bin/node'))
        self.assertEqual(env['EM_LLVM_ROOT'], str(sdk / 'upstream/bin'))
        self.assertEqual(env['EM_BINARYEN_ROOT'], str(sdk / 'upstream'))

    def test_user_sdk_keeps_existing_explicit_config_and_python(self):
        sdk = self.sdk()
        external = self.base / 'user-sdk'
        sdk.rename(external)
        bundled = external / 'python/python.exe'
        bundled.parent.mkdir(exist_ok=True)
        bundled.touch()
        config = self.base / 'custom.emscripten'
        python = self.base / 'custom-python'
        config.touch()
        python.touch()
        self.env.update(EM_CONFIG=str(config), EMSDK_PYTHON=str(python))
        compiler = external / 'upstream/emscripten/emcc'
        compiler.chmod(0o755)
        (self.bin / 'emcc').symlink_to(compiler)
        for method in ('EMSDK', 'PATH'):
            with self.subTest(method=method):
                self.env['EMSDK'] = str(external) if method == 'EMSDK' else ''
                env = json.loads(self.run_driver('environment'))
                self.assertEqual(env['EM_CONFIG'], str(config))
                self.assertEqual(env['EMSDK_PYTHON'], str(python))
                explicit = '-DPython3_EXECUTABLE=' + str(python)
                self.assertEqual(json.loads(self.run_driver('configure-python', explicit)), [explicit])
                # With no CMake override, tc_web_data receives EMSDK_PYTHON
                # through the environment and supplies it to FindPython3.
                self.assertEqual(json.loads(self.run_driver('configure-python')), [])

    def test_cache_sdk_replaces_existing_stale_config_and_python(self):
        sdk = self.sdk()
        config = self.base / 'old.emscripten'
        python = self.base / 'old-python'
        config.touch()
        python.touch()
        self.env.update(EM_CONFIG=str(config), EMSDK_PYTHON=str(python))
        env = json.loads(self.run_driver('environment'))
        self.assertEqual(env['EM_CONFIG'], str(sdk / '.emscripten'))
        selected = sdk / 'python/bin/python3' if sys.platform == 'darwin' else self.bin / 'python3'
        self.assertEqual(env['EMSDK_PYTHON'], str(selected))
        self.assertEqual(json.loads(self.run_driver('configure-python', '-DPython3_EXECUTABLE=' + str(python))),
                         ['-DPython3_EXECUTABLE=' + str(python), '-DPython3_EXECUTABLE=' + str(selected)])
        # EMSDK pointing into the cache must still count as managed.
        self.env['EMSDK'] = str(sdk)
        self.assertEqual(json.loads(self.run_driver('environment')), env)
        alias = self.base / 'cache-alias'
        alias.symlink_to(self.cache, target_is_directory=True)
        self.env['TRUSSC_CACHE_DIR'] = str(alias)
        self.assertEqual(json.loads(self.run_driver('environment')), env)

    def test_cache_removal_does_not_need_python(self):
        cached = self.sdk()
        downloads = self.cache / '.emsdk-archives'
        downloads.mkdir()
        for artifacts in PIN['platforms'].values():
            for artifact in artifacts.values():
                (downloads / (artifact['sha256'] + '.archive')).write_bytes(b'fixture')
        unrelated = downloads / '.unrelated'
        unrelated.write_bytes(b'keep')
        (self.bin / 'python3').unlink()
        self.run_driver('cache', 'remove', '--emsdk', PIN['version'])
        self.assertFalse(cached.exists())
        self.assertEqual(list(downloads.iterdir()), [unrelated])
        unrelated.unlink()
        self.run_driver('cache', 'remove', '--emsdk', PIN['version'])
        self.assertFalse(downloads.exists())

    def test_default_home_cache_layout(self):
        self.env.pop('TRUSSC_CACHE_DIR')
        self.cache = self.base / '.trussc'
        cached = self.sdk()
        self.assertEqual(self.run_driver(), str(cached / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'))

    def test_symlinked_cache_root(self):
        real = self.base / 'real-cache'
        real.mkdir()
        self.cache.symlink_to(real, target_is_directory=True)
        cached = self.sdk().resolve()
        self.assertEqual(self.run_driver(), str(cached / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'))
        self.run_driver('cache', 'remove', '--emsdk', PIN['version'])
        self.assertFalse(cached.exists())
        self.assertTrue(self.cache.is_symlink())

    def test_symlinked_default_home_cache(self):
        self.env.pop('TRUSSC_CACHE_DIR')
        self.cache = self.base / '.trussc'
        self.test_symlinked_cache_root()

    def test_exact_pin_and_marker_required(self):
        self.sdk('5.0.0')
        self.assertEqual(self.run_driver(), '')
        cached = self.sdk()
        (cached / '.installed.json').unlink()
        self.assertEqual(self.run_driver(), '')
        self.assertIn('delete the folder', self.run_driver('acquire', success=False))

    def stub_installer(self):
        # Stop at the process boundary: never send production pins to transport.
        (self.bin / 'cmake').unlink()
        (self.bin / 'cmake').write_text('#!/bin/sh\necho "fixture installer invoked"\nexit 1\n', encoding='utf-8')
        (self.bin / 'cmake').chmod(0o755)

    def test_consent_keeps_the_resolved_cache_destination(self):
        original = self.base / 'original-cache'
        relocated = self.base / 'relocated-cache'
        original.mkdir()
        relocated.mkdir()
        self.cache.symlink_to(original, target_is_directory=True)
        (self.bin / 'cmake').unlink()
        (self.bin / 'cmake').write_text('#!/bin/sh\nprintf "%s\\n" "$@"\nexit 1\n', encoding='utf-8')
        (self.bin / 'cmake').chmod(0o755)
        output = self.run_driver('retarget-cache', str(relocated), success=False)
        self.assertIn('-Dcache=' + str(original), output)
        self.assertNotIn('-Dcache=' + str(relocated), output)
        self.assertEqual(self.cache.resolve(), relocated)
        self.assertFalse((relocated / 'emsdk').exists())

    def test_consent_and_yes_reaches_installer(self):
        for answer in ('', 'y\n'):
            with self.subTest(answer=answer):
                output = self.run_driver('acquire', success=False, input=answer)
                self.assertIn('--yes', output)
                self.assertNotIn('Download now? [Y/n] ', output)
                self.assertFalse(self.cache.exists())
        total = sum(artifact['size_bytes'] for artifact in PIN['platforms'][self.host].values())
        self.assertIn(f'download {total / 1_000_000:.2f} MB', output)
        self.assertIn('about 2 GB installed', output)
        self.assertFalse(self.cache.exists())
        self.stub_installer()
        output = self.run_driver('acquire', 'yes', success=False)
        self.assertIn('emdawnwebgpu', output)
        self.assertIn('fixture installer invoked', output)
        self.assertFalse((self.cache / 'emsdk' / PIN['version']).exists())

    def test_cmake_filesystem_failure_reaps_scratch_immediately(self):
        # Trigger a real CMake fatal filesystem error, bypassing fail(). The
        # C++ worker must run its locked cleanup operation after child failure.
        failure = self.base / 'filesystem-failure.cmake'
        failure.write_text(
            'cmake_minimum_required(VERSION 3.20)\n'
            'set(scratch "${cache}/emsdk/.${version}-forced")\n'
            'file(MAKE_DIRECTORY "${scratch}/staging")\n'
            'file(WRITE "${scratch}/partial" "partial")\n'
            'file(WRITE "${scratch}/blocked" "file")\n'
            'file(MAKE_DIRECTORY "${scratch}/blocked")\n', encoding='utf-8')
        (self.bin / 'cmake').unlink()
        (self.bin / 'cmake').write_text(
            f'#!{sys.executable}\nimport os, sys\n'
            'args = sys.argv[1:]\n'
            'if "-Dcommand=install" in args:\n'
            f'    args[-1] = {str(failure)!r}\n'
            f'os.execv({CMAKE!r}, [{CMAKE!r}, *args])\n', encoding='utf-8')
        (self.bin / 'cmake').chmod(0o755)
        output = self.run_driver('acquire', 'yes', success=False)
        self.assertIn('CMake Error', output)
        self.assertIn('blocked', output)
        self.assertEqual(list((self.cache / 'emsdk').iterdir()), [])
        self.assertEqual(list((self.cache / '.emsdk-locks').glob('worker-*')), [])

    def test_missing_linux_python_is_reported_before_consent(self):
        if sys.platform != 'linux':
            self.skipTest('Linux runtime prerequisite')
        (self.bin / 'python3').unlink()
        output = self.run_driver('acquire', 'yes', success=False)
        self.assertIn('requires python3 on Linux', output)
        self.assertNotIn('Download now?', output)
        self.assertFalse(self.cache.exists())

    def terminal_driver(self, *args, answer=b'y\n', **options):
        master, slave = os.openpty()
        try:
            os.write(master, answer)
            return self.run_driver(*args, stdin=slave, **options)
        finally:
            os.close(master)
            os.close(slave)

    def test_terminal_default_accepts_once_then_starts_installer(self):
        self.stub_installer()
        output = self.terminal_driver('acquire', answer=b'\n', success=False)
        self.assertEqual(output.count('Download now? [Y/n]'), 1)
        self.assertIn('fixture installer invoked', output)

    def test_terminal_decline_does_not_start_install(self):
        output = self.terminal_driver('acquire', answer=b'n\n', success=False)
        self.assertEqual(output.count('Download now? [Y/n]'), 1)
        self.assertIn('download was not approved', output)
        self.assertFalse(self.cache.exists())

    def test_confirmed_autoremove_and_clear_preserve_other_versions(self):
        old = self.sdk('5.0.0')
        (old / '.last-used').write_text('2000-01-01\n', encoding='utf-8')
        cached = self.sdk()
        self.run_driver('mark')
        self.terminal_driver('cache', 'autoremove')
        self.assertFalse(old.exists())
        self.assertTrue(cached.is_dir())
        self.terminal_driver('cache', 'clear')
        self.assertFalse(cached.exists())
        self.assertTrue((self.cache / '.emsdk-locks').is_dir())
        self.assertIn('Total: 0 B', self.run_driver('cache', 'list'))

    def test_process_cancellation_stops_cache_worker(self):
        cached = self.sdk()
        # Hold the real SDK lock in another process. Cancellation must stop the
        # worker waiting on that lock without touching the completed SDK.
        script = self.base / 'lock.cmake'
        script.write_text('cmake_minimum_required(VERSION 3.20)\nfile(MAKE_DIRECTORY "${cache}/.emsdk-locks")\nfile(LOCK "${cache}/.emsdk-locks/${version}.lock" GUARD PROCESS)\nmessage(STATUS "LOCKED")\nwhile(TRUE)\nstring(TIMESTAMP tick)\nendwhile()\n', encoding='utf-8')
        owner = subprocess.Popen([CMAKE, '-Dcache=' + str(self.cache), '-Dversion=' + PIN['version'], '-P', str(script)],
                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8')
        try:
            self.assertIn('-- LOCKED\n', [owner.stdout.readline()])
            self.assertIn('stopped', self.run_driver('cancel-remove', success=False))
            self.assertTrue(cached.is_dir())
        finally:
            owner.terminate()
            owner.communicate(timeout=20)

    def test_worker_is_private_even_with_permissive_umask(self):
        cached = self.sdk()
        self.run_driver('cache', 'remove', '--emsdk', PIN['version'], umask=0)
        self.assertFalse(cached.exists())
        for directory in (self.cache, self.cache / 'emsdk', self.cache / '.emsdk-locks'):
            self.assertEqual(directory.stat().st_mode & 0o022, 0)
        self.assertEqual(list((self.cache / '.emsdk-locks').glob('worker-*')), [])

    def test_cache_override_empty_root_and_relative(self):
        for value in ('', '/', '/tmp/..'):
            with self.subTest(value=value):
                self.env['TRUSSC_CACHE_DIR'] = value
                self.assertIn('TRUSSC_CACHE_DIR', self.run_driver('cache', 'remove', '--emsdk', PIN['version'], success=False))
        self.env['TRUSSC_CACHE_DIR'] = 'relative cache 日本語'
        (self.base / 'relative cache 日本語/emsdk' / PIN['version']).mkdir(parents=True)
        self.run_driver('cache', 'remove', '--emsdk', PIN['version'], cwd=self.base)
        self.assertTrue((self.base / 'relative cache 日本語/emsdk').is_dir())
        self.assertEqual(list((self.base / 'relative cache 日本語/.emsdk-locks').glob('worker-*')), [])

    def test_cache_list_remove_mark_and_autoremove(self):
        cached = self.sdk()
        self.run_driver('mark')
        date = datetime.date.today().isoformat()
        self.assertEqual((cached / '.last-used').read_text(encoding='utf-8').strip(), date)
        self.assertIn('emsdk ' + PIN['version'], self.run_driver('cache', 'list'))
        self.assertNotIn('emsdk ' + PIN['version'], self.run_driver('cache', 'autoremove', input='y\n'))
        old = self.sdk('5.0.0')
        (old / '.last-used').write_text('2000-01-01\n', encoding='utf-8')
        self.assertIn('emsdk 5.0.0', self.run_driver('cache', 'autoremove', input='y\n'))
        self.assertTrue(old.exists(), 'non-TTY must refuse deletion')
        self.run_driver('cache', 'remove', '--emsdk', '5.0.0')
        self.assertFalse(old.exists())
        self.assertTrue(cached.exists())
        self.run_driver('cache', 'remove', '--emsdk', '../outside', success=False)


if __name__ == '__main__':
    unittest.main()

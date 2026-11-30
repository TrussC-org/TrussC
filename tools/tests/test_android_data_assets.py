"""Offline staging and host execution of Android's production copy routine.

Run through tcbuild.sh; the host substitutes only the NDK asset API and logger.
"""
from pathlib import Path
import json
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
EXCLUDED = ['.DS_Store', '._foo', 'Thumbs.db', 'desktop.ini', 'foo~',
            'foo.swp', 'foo.swo', '.git/HEAD', '.svn/entries', '.hg/store',
            '__pycache__/module.pyc']
INCLUDED = {prefix + name: contents
            for prefix in ['', 'nested/']
            for name, contents in {'.gitkeep': '', '.gitignore': '*.log', '.env': 'env',
                                   '.config/x.json': '{}'}.items()}


class AndroidDataAssetsTests(unittest.TestCase):
    def test_staging(self):
        with tempfile.TemporaryDirectory(prefix='android-data-', dir=ROOT) as scratch:
            work = Path(scratch)
            data, assets = work / 'bin/data', work / 'assets'
            def stage():
                subprocess.run(['cmake', f'-DDATA_DIR={data}', f'-DASSETS_DIR={assets}',
                                '-P', str(ROOT / 'core/cmake/tc_android_assets.cmake')], check=True)
            stage()
            self.assertEqual(list(assets.iterdir()), [])
            (data / 'nested').mkdir(parents=True)
            (data / 'nested/日本語 name.json').write_text('{}', encoding='utf-8')
            (data / 'image.png').write_bytes(b'png')
            stage()
            old_id = (assets / 'trussc-data.manifest').read_text(encoding='utf-8').splitlines()[0]
            included = dict(INCLUDED, **{'directory~/file': 'kept',
                        '.hidden/file': 'hidden',
                        'nested/.hidden': 'nested', '_folder/keep.txt': 'kept'})
            for name, contents in included.items():
                file = data / name
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text(contents, encoding='utf-8')
            for name in EXCLUDED + ['nested/' + name for name in EXCLUDED]:
                file = data / name
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text('ignored', encoding='utf-8')
            stage()
            manifest = (assets / 'trussc-data.manifest').read_text(encoding='utf-8')
            self.assertNotEqual(manifest.splitlines()[0], old_id)
            expected = dict(included, **{'image.png': 'png', 'nested/日本語 name.json': '{}'})
            entries = [line.split('\t', 1) for line in manifest.splitlines()[1:]]
            self.assertEqual([original for _, original in entries], sorted(expected))
            for asset_name, original in entries:
                self.assertEqual((assets / 'data' / asset_name).read_text(encoding='utf-8'), expected[original])
            stage()
            self.assertEqual((assets / 'trussc-data.manifest').read_text(encoding='utf-8'), manifest)
            (data / 'image.png').write_bytes(b'PNG')
            stage()
            self.assertNotEqual((assets / 'trussc-data.manifest').read_text(encoding='utf-8').splitlines()[0],
                                manifest.splitlines()[0])
            (data / 'image.png').unlink()
            stage()
            self.assertEqual(len(list((assets / 'data').iterdir())), len(expected) - 1)
            (data / 'nested/日本語 name.json').unlink()
            for name in included:
                (data / name).unlink()
            stage()
            self.assertEqual(list(assets.iterdir()), [])
            for name in ['0', 'OFF', 'FALSE']:
                (data / name).write_text('single', encoding='utf-8')
                stage()
                self.assertEqual((assets / 'trussc-data.manifest').read_text(
                    encoding='utf-8').splitlines()[1:], ['f0\t' + name])
                (data / name).unlink()

    @unittest.skipIf(os.name == 'nt', 'POSIX fake aapt and signing tools')
    def test_packaging_dependencies(self):
        source = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding='utf-8')
        packaging = source[source.index('            # Data changes must'):source.index('            message(STATUS "[${PROJECT_NAME}] APK auto-packaging enabled")')]
        with tempfile.TemporaryDirectory(prefix='android-apk-', dir=ROOT) as scratch:
            work = Path(scratch)
            (work / 'dummy.c').write_text('int dummy(void) { return 0; }\n', encoding='utf-8')
            # Exercise the actual packaging command and data dependencies without an SDK.
            aapt = work / 'aapt'
            aapt.write_text('#!/usr/bin/env python3\n'
                            'from pathlib import Path\nimport fnmatch\nimport sys\n'
                            'assert sys.argv[sys.argv.index("--ignore-assets") + 1] == ".DS_Store"\n'
                            'assets = Path(sys.argv[sys.argv.index("-A") + 1])\n'
                            'assert not any(fnmatch.fnmatchcase(p.name.lower(), ".ds_store") for p in assets.rglob("*"))\n'
                            'extensions = {sys.argv[i + 1] for i, arg in enumerate(sys.argv) if arg == "-0"}\n'
                            'assert "wav" in extensions\n'
                            'for line in (assets / "trussc-data.manifest").read_text().splitlines()[1:] if (assets / "trussc-data.manifest").exists() else []:\n'
                            '    name, original = line.split("\\t", 1)\n'
                            '    if Path(original).suffix[1:] in extensions:\n'
                            '        assert Path(name).suffix == Path(original).suffix\n'
                            '        assert (assets / "data" / name).is_file()\n'
                            'with (assets.parent / "packages").open("a") as log:\n'
                            '    log.write("package\\n")\n', encoding='utf-8')
            aapt.chmod(0o755)
            (work / 'CMakeLists.txt').write_text(
                'cmake_minimum_required(VERSION 3.20)\nproject(apk_fixture C)\n'
                'add_library(apk_fixture SHARED dummy.c)\n'
                f'set(_TC_HR_TRUSSC_DIR "{ROOT}/core")\n'
                f'set(_TC_AAPT "{aapt}")\n'
                'set(_TC_ZIPALIGN /bin/true)\nset(_TC_APKSIGNER /bin/true)\n' + packaging, encoding='utf-8')
            build = work / 'build'
            subprocess.run(['cmake', '-S', str(work), '-B', str(build),
                            '-DFETCHCONTENT_FULLY_DISCONNECTED=ON'], check=True)
            def rebuild(expected):
                subprocess.run(['cmake', '--build', str(build)], check=True)
                self.assertEqual(len((build / 'packages').read_text(encoding='utf-8').splitlines()), expected)
            rebuild(1)
            rebuild(1)
            data = work / 'bin/data'
            (data / 'nested').mkdir(parents=True)
            file = data / 'nested/日本語 name.wav'
            file.write_text('first', encoding='utf-8')
            rebuild(2)
            file.write_text('second', encoding='utf-8')
            rebuild(3)
            self.assertEqual((build / 'apk_assets/data/f0.wav').read_text(encoding='utf-8'), 'second')
            file.unlink()
            rebuild(4)
            self.assertFalse((build / 'apk_assets/trussc-data.manifest').exists())
            shared = work / 'shared'
            shared.mkdir()
            (data / 'shared').symlink_to(shared, target_is_directory=True)
            (shared / 'a.txt').write_text('first', encoding='utf-8')
            rebuild(5)
            (shared / 'a.txt').write_text('second', encoding='utf-8')
            rebuild(6)
            self.assertEqual((build / 'apk_assets/data/f0.txt').read_text(
                encoding='utf-8'), 'second')

    def test_copy(self):
        source = (ROOT / 'core/platform/android/tcPlatform_android.cpp').read_text(encoding='utf-8')
        routine = source[source.index('void internal::copyAndroidDataAssets()'):source.index('static bool immersiveMode_')]
        header = (ROOT / 'core/include/TrussC.h').read_text(encoding='utf-8')
        callback = header[header.index('inline void _setup_cb_impl()'):header.index('inline void _setup_cb(void*')]
        self.assertLess(callback.index('copyAndroidDataAssets();'), callback.index('        setup();'))
        with tempfile.TemporaryDirectory(prefix='android-copy-', dir=ROOT) as scratch:
            work = Path(scratch)
            data, assets = work / 'bin/data', work / 'assets'
            (data / 'nested folder/空のフォルダー').mkdir(parents=True)
            (data / '日本語 ファイル.txt').write_text('日本語 contents', encoding='utf-8')
            (data / 'nested folder/space name.txt').write_text('nested contents', encoding='utf-8')
            extra = {'audio.wav': 'audio', 'image.png': 'image', 'font.ttf': 'font',
                     'digits.A12': 'digits', 'archive.tar.gz': 'archive',
                     'name.日本語': 'unicode extension', 'name.a b': 'space extension',
                     'name.a-b': 'punctuation extension', 'no-extension': 'bare', 'trailing.': 'dot'}
            extra.update(INCLUDED)
            for name, contents in extra.items():
                file = data / name
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text(contents, encoding='utf-8')
            excluded = EXCLUDED + ['nested folder/' + name for name in EXCLUDED]
            for name in excluded:
                file = data / name
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text('ignored', encoding='utf-8')
            subprocess.run(['cmake', f'-DDATA_DIR={data}', f'-DASSETS_DIR={assets}',
                            '-P', str(ROOT / 'core/cmake/tc_android_assets.cmake')], check=True)
            self.assertTrue(all(p.name.isascii() for p in assets.rglob('*')))
            mapping = dict(line.split('\t', 1)[::-1] for line in
                           (assets / 'trussc-data.manifest').read_text(encoding='utf-8').splitlines()[1:])
            self.assertEqual(set(mapping), set(extra) | {'日本語 ファイル.txt', 'nested folder/space name.txt'})
            for original in extra:
                filename = Path(original).name
                suffix = '.' + filename.rsplit('.', 1)[1] if '.' in filename else ''
                kept = suffix[1:].isascii() and suffix[1:].isalnum()
                self.assertRegex(mapping[original], r'^f[0-9]+' + (r'\.' + suffix[1:] if kept else '') + r'$')
            self.assertTrue(mapping['日本語 ファイル.txt'].endswith('.txt'))
            (work / 'test.cpp').write_text(r'''
#include <algorithm>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
namespace fs = std::filesystem;
struct AAsset { std::string bytes; size_t position = 0; bool broken = false; bool throws = false; };
struct AAssetManager { std::map<std::string, std::string> files; std::string fail, throws; int opens = 0; };
constexpr int AASSET_MODE_STREAMING = 2;
AAsset* AAssetManager_open(AAssetManager* manager, const char* name, int) {
    ++manager->opens;
    auto it = manager->files.find(name);
    return it == manager->files.end() ? nullptr : new AAsset{it->second, 0, manager->fail == name, manager->throws == name};
}
int AAsset_read(AAsset* asset, void* buffer, size_t size) {
    if (asset->throws) throw std::bad_alloc();
    if (asset->broken) return -1;
    size_t count = std::min(size, asset->bytes.size() - asset->position);
    std::memcpy(buffer, asset->bytes.data() + asset->position, count);
    asset->position += count;
    return static_cast<int>(count);
}
void AAsset_close(AAsset* asset) { delete asset; }
struct ANativeActivity { AAssetManager* assetManager; const char* internalDataPath; };
ANativeActivity activity;
void* sapp_android_get_native_activity() { return &activity; }
std::ostringstream errors, notices;
std::ostream& logError(const char*) { return errors; }
std::ostream& logNotice(const char*) { return notices; }
namespace internal { void copyAndroidDataAssets(); }
''' + routine + r'''
std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {});
}
int main(int argc, char** argv) {
    assert(argc == 3);
    fs::path base = argv[1];
    std::string directory = base.string();
    AAssetManager manager;
    activity = {&manager, directory.c_str()};
    auto copy = [] { internal::copyAndroidDataAssets(); };
    copy();
    assert(!fs::exists(base / "data"));
    fs::current_path(base);
    fs::create_directory(base / "data");
    std::ofstream(base / "data/keep") << "keep";
    manager.files["trussc-data.manifest"] = "invalid-path-test\nf0\tvalid\n";
    for (const char* invalid : {static_cast<const char*>(nullptr), "", "relative"}) {
        errors.str("");
        activity.internalDataPath = invalid;
        copy();
        assert(read(base / "data/keep") == "keep");
        assert(!fs::exists(base / "relative"));
        assert(!fs::exists(base / ".trussc-data-copy"));
        assert(errors.str().find("Invalid internal storage path") != std::string::npos);
    }
    activity.internalDataPath = directory.c_str();
    const std::string name = "nested/日本語 name.json";
    manager.files = {{"trussc-data.manifest", "one\nf0\t" + name + "\nf1\tlarge.bin\nf2\tempty\n"},
                     {"data/f0", "{}"}, {"data/f1", std::string(150000, 'x')},
                     {"data/f2", ""}};
    copy();
    assert(read(base / "data/.trussc-data-id") == "one\n");
    assert(read(base / "data" / name) == "{}");
    assert(read(base / "data/large.bin") == std::string(150000, 'x'));
    assert(fs::file_size(base / "data/empty") == 0);
    int opens = manager.opens;
    copy();
    assert(manager.opens == opens + 1);
    assert(notices.str().find("skipping copy") != std::string::npos);
    manager.files["trussc-data.manifest"] = "two\nf3\tnew.txt\n";
    manager.files["data/f3"] = "new";
    copy();
    assert(!fs::exists(base / "data/large.bin"));
    assert(read(base / "data/new.txt") == "new");
    fs::remove_all(base / "data");
    copy();
    assert(read(base / "data/.trussc-data-id") == "two\n");
    manager.files["trussc-data.manifest"] = "three\nfirst\tfirst\nmissing\tmissing\nlast\tlast\n";
    manager.files["data/first"] = "first";
    manager.files["data/last"] = "last";
    copy();
    assert(read(base / "data/first") == "first");
    assert(read(base / "data/last") == "last");
    assert(!fs::exists(base / "data/.trussc-data-id"));
    assert(errors.str().find("missing") != std::string::npos);
    manager.files["data/missing"] = "recovered";
    manager.fail = "data/missing";
    copy();
    assert(!fs::exists(base / "data/.trussc-data-id"));
    manager.fail.clear();
    fs::create_directory(base / ".trussc-data-copy");
    copy();
    assert(!fs::exists(base / "data/.trussc-data-id"));
    fs::remove_all(base / ".trussc-data-copy");
    copy();
    assert(read(base / "data/missing") == "recovered");
    assert(read(base / "data/.trussc-data-id") == "three\n");
    manager.files["trussc-data.manifest"] = "four\nf0\t../escape\nf1\t/absolute\nmalformed\nvalid\tvalid\n";
    manager.files["data/valid"] = "ok";
    copy();
    assert(!fs::exists(base / "escape"));
    assert(!fs::exists(base / "data/.trussc-data-id"));
    assert(read(base / "data/valid") == "ok");
    assert(errors.str().find("../escape") != std::string::npos);
    manager.throws = "data/valid";
    copy();
    assert(!fs::exists(base / "data/.trussc-data-id"));
    manager.throws.clear();
    // An absent manifest preserves existing files.
    std::ofstream(base / "data/valid") << "ok";
    manager.files.erase("trussc-data.manifest");
    copy();
    assert(read(base / "data/valid") == "ok");
    manager.files.clear();
    const fs::path assets = argv[2];
    for (const auto& file : fs::recursive_directory_iterator(assets)) {
        if (file.is_regular_file()) {
            manager.files[fs::relative(file.path(), assets).generic_string()] = read(file.path());
        }
    }
    copy();
    assert(read(base / "data/日本語 ファイル.txt") == "日本語 contents");
    assert(read(base / "data/nested folder/space name.txt") == "nested contents");
    for (const char* original : {''' + ', '.join(json.dumps(name, ensure_ascii=False) for name in extra) + r'''}) {
        assert(fs::is_regular_file(base / "data" / original));
        assert(read(base / "data" / original) == read(assets.parent_path() / "bin/data" / original));
    }
    for (const char* original : {''' + ', '.join(json.dumps(name) for name in excluded) + r'''}) {
        assert(!fs::exists(base / "data" / original));
    }
    // Empty folders remain omitted, as with the original file-only manifest.
    assert(!fs::exists(base / "data/nested folder/空のフォルダー"));
    assert(read(base / "data/.trussc-data-id") ==
           manager.files["trussc-data.manifest"].substr(0, 65));
}
''', encoding='utf-8')
            binary = work / 'copy-test'
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra',
                            '-Werror', str(work / 'test.cpp'), '-o', str(binary)], check=True)
            subprocess.run([str(binary), str(work), str(assets)], check=True)


if __name__ == '__main__':
    unittest.main()

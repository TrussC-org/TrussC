// =============================================================================
// core/tests/filePath — behavioral regression test for fs::path unification.
//
// Headless, console, exit code = pass/fail (build_all.py runs it in CI on
// macOS / Linux / Windows).
//
// Guards the invariant: file paths survive end-to-end as fs::path — through
// getDataPath composition, the tc file utilities, and the C-library
// boundaries (stb, miniaudio, nlohmann, pugixml) — including non-ASCII
// (Japanese) names, spaces/parentheses, and absolute-path passthrough.
//
// Sections 1-7 save and load through the same narrow UTF-8 strings, so a
// Windows code page that mangles both directions the same way still round-
// trips there. Section 8 (#259) creates its names from u8 literals, which
// never go through the code page, and checks the UTF-8 strings going into and
// coming out of fs::path against them. What it catches in CI:
//   - Windows: a missing UTF-8 activeCodePage manifest (the GetACP() check),
//     a listDirectory that loses an entry it cannot convert (a name
//     holding an unpaired UTF-16 surrogate), and `log << path` or the
//     loadJson / tcFile / Xml / Pixels / VideoPlayer / SoundBuffer error
//     paths or setLogFile throwing for such a name
//     (log text must use pathToDisplayUtf8, not pathToUtf8).
//   - every platform: `log << path` falling back to the std::ostream
//     inserter, which quotes the path, and the UTF-16 -> UTF-8 conversion
//     behind pathToDisplayUtf8 (checked on UTF-16 strings).
// What it does not catch anywhere: the path helpers, VideoPlayer::load or
// AudioRecorder going back from pathToUtf8() to path::string(). With the
// manifest, the Windows process code page is UTF-8, and on POSIX
// path::string() already is UTF-8, so both return the same bytes there.
// Nor AudioRecorder's log lines going back to pathToUtf8(): this test does
// not start the audio engine.
// =============================================================================

#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <algorithm>
#include <cstdio>
#include <cerrno>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace std;
using namespace tc;

namespace {

static int g_fail = 0;
static void check(const char* name, bool ok) {
    std::printf("%-64s %s\n", name, ok ? "PASS" : "FAIL");
    std::fflush(stdout);   // flush per line so CI logs survive a later crash
    if (!ok) ++g_fail;
}

// check() for a body that may throw: an exception counts as FAIL instead of
// ending the run.
template <class F>
static void checkNoThrow(const char* name, F&& body) {
    bool ok = false;
    try {
        ok = body();
    } catch (const std::exception& e) {
        std::printf("  exception: %s\n", e.what());
    } catch (...) {
        std::printf("  exception (unknown type)\n");
    }
    check(name, ok);
}

// The bytes of a u8 literal as std::string: the UTF-8 the tc helpers must return
static string utf8(const char8_t* s) {
    return string(reinterpret_cast<const char*>(s));
}

// Minimal 16-bit mono PCM WAV (440 Hz-ish square, ~0.1 s @ 44100)
static vector<uint8_t> makeWavBytes() {
    const uint32_t sampleRate = 44100;
    const uint32_t numSamples = 4410;
    const uint32_t dataSize = numSamples * 2;
    vector<uint8_t> b;
    auto push32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) b.push_back(uint8_t(v >> (8 * i))); };
    auto push16 = [&](uint16_t v) { for (int i = 0; i < 2; i++) b.push_back(uint8_t(v >> (8 * i))); };
    auto pushStr = [&](const char* s) { while (*s) b.push_back(uint8_t(*s++)); };
    pushStr("RIFF"); push32(36 + dataSize); pushStr("WAVE");
    pushStr("fmt "); push32(16); push16(1); push16(1);
    push32(sampleRate); push32(sampleRate * 2); push16(2); push16(16);
    pushStr("data"); push32(dataSize);
    for (uint32_t i = 0; i < numSamples; i++) {
        push16(uint16_t(((i / 50) % 2) ? 12000 : -12000));
    }
    return b;
}

} // namespace

TC_CORE_TEST_MAIN() {
    // Sandbox under the OS temp dir. On Windows this is an absolute path like
    // C:\Users\...\Temp — using it as the data-path root exercises the
    // fs::is_absolute() root detection (the old path[0]=='/' check failed it).
    const fs::path sandbox = fs::temp_directory_path() / "tc_filePath_test";
    std::error_code ec;
    fs::remove_all(sandbox, ec);
    fs::create_directories(sandbox);

    // Apple data folders (#285): exercise the production probe on a fake
    // bundle on every OS. It selects a folder once, not a folder per file.
    {
        const fs::path bin = sandbox / "bundle-layout";
        const fs::path exe = bin / "MyApp.app/Contents/MacOS";
        const fs::path resources = exe / "../Resources/data";
        fs::create_directories(exe);
        fs::create_directories(bin / "data");
        { std::ofstream out(bin / "data/outside-only.txt"); out << "outside"; }

        internal::DataPathState dev;
        dev.root = "../../../data";
        internal::resolveAppleDataPathRootOnce(dev, exe);
        check("Apple probe: dev bin/data used without Resources/data",
              dev.probed && dev.root == "../../../data");

        fs::create_directories(resources);
        internal::DataPathState release;
        release.root = "../../../data";
        internal::resolveAppleDataPathRootOnce(release, exe);
        check("Apple probe: Resources/data wins over dev bin/data",
              release.probed && release.root == "../Resources/data");

        // getDataPath must keep the chosen folder even for a missing file.
        auto& live = internal::dataPathState();
        // DataPathState holds a mutex and an atomic: save and restore by field.
        const fs::path savedRoot = live.root;
        const bool savedUserSet = live.userSet;
        const bool savedProbed = live.probed.load();
        live.userSet = release.userSet;
        live.probed.store(release.probed.load());
        live.root = (exe / release.root).lexically_normal();
        check("Apple probe: no per-file fallback to outside-only asset",
              getDataPath("outside-only.txt") == live.root / "outside-only.txt" &&
              !fs::exists(getDataPath("outside-only.txt")) &&
              fs::exists(bin / "data/outside-only.txt"));
        live.root = savedRoot;
        live.userSet = savedUserSet;
        live.probed.store(savedProbed);

        fs::remove_all(resources);
        internal::resolveAppleDataPathRootOnce(release, exe);
        check("Apple probe: selected root is latched after folder removal",
              release.root == "../Resources/data");
        fs::create_directories(resources);
        internal::resolveAppleDataPathRootOnce(dev, exe);
        check("Apple probe: dev root is latched after bundle data appears",
              dev.root == "../../../data");

        fs::create_directories(exe / "data");
        internal::DataPathState flat;
        flat.root = "../../../data";
        internal::resolveAppleDataPathRootOnce(flat, exe);
        check("Apple probe: flat data wins over both macOS folders",
              flat.root == "data");

        internal::DataPathState custom;
        custom.root = "custom";
        custom.userSet = true;
        internal::resolveAppleDataPathRootOnce(custom, exe);
        check("Apple probe: explicit root bypasses selection",
              custom.root == "custom" && !custom.probed);
        internal::DataPathState early;
        early.root = "../../../data";
        internal::resolveAppleDataPathRootOnce(early, {});
        internal::resolveAppleDataPathRootOnce(early, "/");
        check("Apple probe: unavailable executable path does not latch", !early.probed);
        internal::resolveAppleDataPathRootOnce(early, exe);
        check("Apple probe: retries after executable path becomes available",
              early.probed && early.root == "data");

        fs::remove_all(exe / "data");
        { std::ofstream out(exe / "data"); out << "not a folder"; }
        internal::DataPathState notFolder;
        notFolder.root = "../../../data";
        internal::resolveAppleDataPathRootOnce(notFolder, exe);
        check("Apple probe: regular file named data is not selected",
              notFolder.root == "../Resources/data");
    }

    // --- 1. data-path root + getDataPath composition ---
    {
        setDataPathRoot(sandbox);
        check("setDataPathRoot(absolute): root round-trips",
              fs::path(getDataPathRoot()) == sandbox ||
              fs::path(getDataPathRoot()) == sandbox / "");

        fs::path p = getDataPath("sub/file.txt");
        check("getDataPath(relative): resolves under the absolute root",
              p.is_absolute() && p == sandbox / "sub" / "file.txt");

        const fs::path abs = sandbox / "already_absolute.bin";
        check("getDataPath(absolute): passthrough unchanged",
              fs::path(getDataPath(abs)) == abs);

        const fs::path relative = fs::path(u8"日本語") / "missing.txt";
        check("getAbsolutePath(relative): data-relative UTF-8, missing file",
              utf8ToPath(getAbsolutePath(relative)) == sandbox / relative);
        check("getAbsolutePath(empty): data folder",
              utf8ToPath(getAbsolutePath("")) == getDataPath(""));
        const fs::path absolute = sandbox / "sub" / ".." / relative;
        check("getAbsolutePath(absolute): preserves components unchanged",
              getAbsolutePath(absolute) == pathToUtf8(absolute));

        const fs::path workingDir = fs::current_path();
        check("getWorkingDir: absolute current working directory",
              getWorkingDir().is_absolute() && getWorkingDir() == workingDir);
        check("joinPath(getWorkingDir(), relative): old CWD behavior",
              utf8ToPath(joinPath(getWorkingDir(), relative)) == fs::absolute(relative));
        fs::current_path(sandbox);
        check("getWorkingDir: follows working directory changes",
              getWorkingDir() == fs::current_path());
        check("getAbsolutePath: independent of working directory",
              utf8ToPath(getAbsolutePath(relative)) == sandbox / relative);
        fs::current_path(workingDir);

#if defined(__linux__) && !defined(__ANDROID__)
        // Linux allows removing the current directory, making current_path fail.
        const fs::path removedDir = sandbox / "removed-working-directory";
        fs::create_directory(removedDir);
        fs::current_path(removedDir);
        fs::remove(removedDir);
        int warnings = 0;
        auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
            if (e.level == LogLevel::Warning &&
                e.message.find("Cannot get current working directory:") != string::npos) {
                ++warnings;
            }
        });
        checkNoThrow("getWorkingDir: failure returns empty without throwing", [&] {
            return getWorkingDir().empty() && getWorkingDir().empty();
        });
        check("getWorkingDir: each failure logs a warning", warnings == 2);
        fs::current_path(workingDir);
        check("getWorkingDir: recovers after failure", getWorkingDir() == workingDir);
#endif
    }

    // --- 2. text round-trip: ASCII / Japanese name / Japanese content ---
    {
        check("saveTextFile: ASCII name", saveTextFile("ascii.txt", "hello").ok());
        check("loadTextFile: ASCII round-trip", loadTextFile("ascii.txt") == "hello");

        const string jpName = "日本語ファイル名.txt";
        const string jpBody = "こんにちはTrussC。改行\nもある。";
        check("saveTextFile: Japanese name", saveTextFile(jpName, jpBody).ok());
        check("loadTextFile: Japanese name + content round-trip",
              loadTextFile(jpName) == jpBody);
        check("fileExists: Japanese name", fileExists(jpName));
        check("getFileSize: Japanese name", getFileSize(jpName) == (int64_t)jpBody.size());
    }

    // --- 3. spaces / parentheses / Japanese directory (exhibition-PC case) ---
    {
        const string dir = "新しいフォルダー (2)";
        check("createDirectory: Japanese + space + parens", createDirectory(dir));
        const string f = dir + "/テスト ファイル.txt";
        check("saveTextFile: file inside that directory", saveTextFile(f, "data").ok());
        check("loadTextFile: reads it back", loadTextFile(f) == "data");

        auto listing = listDirectory(dir);
        bool found = false;
        for (auto& e : listing) {
            if (fs::path(e).filename() == fs::path("テスト ファイル.txt")) found = true;
        }
        check("listDirectory: finds the Japanese-named file", found);

        check("removeFile: Japanese path", removeFile(f) && !fileExists(f));
    }

    // --- 4. binary round-trip through the stb boundary (PNG) ---
    {
        Pixels px;
        px.allocate(4, 4, 4);
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++)
                px.setColor(x, y, Color(x / 3.0f, y / 3.0f, 0.5f, 1.0f));

        const string imgPath = "画像/テスト画像.png";
        createDirectory("画像");
        check("Pixels::save: PNG with Japanese path", px.save(imgPath).ok());

        Pixels loaded;
        bool ok = loaded.load(getDataPath(imgPath)).ok();
        check("Pixels::load: PNG back from Japanese path", ok);
        bool same = ok && loaded.getWidth() == 4 && loaded.getHeight() == 4;
        if (same) {
            Color a = loaded.getColor(3, 0);
            same = a.r > 0.9f && a.g < 0.1f;   // (1, 0, 0.5) corner survived
        }
        check("Pixels round-trip: pixel data intact", same);
    }

    // --- 5. sound decode through the miniaudio boundary (WAV) ---
    {
        const auto wav = makeWavBytes();
        const fs::path wavPath = sandbox / "音" / "テスト音声.wav";
        fs::create_directories(wavPath.parent_path());
        {
            std::ofstream out(wavPath, std::ios::binary);
            out.write(reinterpret_cast<const char*>(wav.data()), wav.size());
        }
        Sound snd;
        check("Sound::load: WAV with Japanese absolute path", snd.load(wavPath).ok());
        check("Sound::load: decoded duration > 0", snd.getDuration() > 0.05f);
    }

    // --- 6. JSON / XML round-trip with Japanese paths and values ---
    {
        Json j;
        j["名前"] = "トラス";
        j["value"] = 42;
        createDirectory("設定");   // the save helpers create it too (#356)
        check("saveJsonFile: Japanese path", saveJsonFile("設定/データ.json", j).ok());
        Json k = loadJson("設定/データ.json");
        check("loadJson: values round-trip",
              k.value("value", 0) == 42 && k.value("名前", string()) == "トラス");

        Xml xml;
        XmlNode root = xml.addRoot("root");
        root.append_attribute("名") = "値";
        check("Xml::save: Japanese path", xml.save("設定/データ.xml").ok());
        Xml xml2;
        check("Xml::load: back from Japanese path", xml2.load("設定/データ.xml").ok());
        check("Xml round-trip: root + Japanese attribute survive",
              string(xml2.root().name()) == "root" &&
              string(xml2.root().attribute("名").value()) == "値");
    }

    // --- 7. FileWriter / FileReader line round-trip ---
    {
        const string txtPath = "書き込み/ログ.txt";
        createDirectory("書き込み");
        {
            FileWriter w;
            check("FileWriter::open: Japanese path", w.open(txtPath).ok());
            w.writeLine("一行目");
            w.writeLine("second line");
        }
        {
            FileReader r;
            bool ok = r.open(txtPath);   // relative: resolved via getDataPath
            check("FileReader::open: Japanese path", ok);
            check("FileReader: Japanese content line survives",
                  ok && r.readLine() == "一行目" && r.readLine() == "second line");
        }
    }

    // --- 8. UTF-8 strings into and out of fs::path (#259) ---
    // On Windows, before #259, fs::path(std::string) decoded UTF-8 in the
    // process ANSI code page, and path::string() / `log << path` threw for
    // characters outside it, so the non-ASCII checks here failed on a CP1252
    // or CP932 machine. The names are made from u8 literals, which fs::path
    // always decodes as UTF-8: they are exact on disk whatever the code page.
    {
#ifdef _WIN32
        const unsigned acp = ::GetACP();
        std::printf("GetACP() = %u\n", acp);
        check("GetACP() == 65001 (UTF-8 activeCodePage manifest embedded)", acp == 65001);
#endif
        const fs::path root = sandbox / "utf8";
        fs::create_directories(root);
        setDataPathRoot(root);

        struct Name { const char* label; const char8_t* name; };
        const vector<Name> names = {
            {"a.txt",                   u8"a.txt"},
            {"z.txt",                   u8"z.txt"},
            {"Japanese",                u8"日本語ファイル名.txt"},
            {"WAVE DASH U+301C",        u8"波\u301Cダッシュ.txt"},
            {"NFD (U+3099, from macOS)", u8"か\u3099.json"},
        };
        const char8_t* nfdJson = names[4].name;
        for (const auto& n : names) {
            // fs::path opens wide on Windows: the exact name lands on disk
            std::ofstream out(root / fs::path(n.name), std::ios::binary);
            out << (n.name == nfdJson ? "{\"v\":1}" : "x");
        }

        // Directory entries retain their native path representation.
        checkNoThrow("listDirectory: all five names, as native paths", [&] {
            vector<fs::path> got = listDirectory("");
            vector<fs::path> want;
            for (const auto& n : names) want.push_back(fs::path(n.name));
            std::sort(got.begin(), got.end());
            std::sort(want.begin(), want.end());
            return got == want;
        });
        // Returned names can be used directly as paths.
        checkNoThrow("listDirectory names reopen via fileExists(fs::path)", [&] {
            vector<fs::path> got = listDirectory("");
            bool ok = got.size() == names.size();
            for (const auto& s : got) ok = ok && fileExists(s);
            return ok;
        });
#ifdef _WIN32
        // NTFS permits unpaired UTF-16 surrogates. Preserve native names
        // even when they cannot be displayed as UTF-8.
        {
            const fs::path dir = sandbox / "surrogate";
            std::wstring bad = L"b";
            bad += wchar_t(0xD800);
            bad += L".txt";
            checkNoThrow("unpaired-surrogate name created on disk", [&] {
                fs::create_directories(dir);
                for (const std::wstring& n : {std::wstring(L"a.txt"), bad, std::wstring(L"z.txt")}) {
                    std::ofstream out(dir / fs::path(n), std::ios::binary);
                    out << "x";
                }
                for (const auto& e : fs::directory_iterator(dir)) {
                    if (e.path().filename().wstring() == bad) return true;
                }
                return false;
            });
            checkNoThrow("listDirectory: preserves an unpaired-surrogate filename", [&] {
                vector<fs::path> got = listDirectory(dir);
                std::sort(got.begin(), got.end());
                vector<fs::path> want{"a.txt", fs::path(bad), "z.txt"};
                std::sort(want.begin(), want.end());
                return got == want;
            });
        }
#endif

#if defined(__linux__) && !defined(__ANDROID__)
        {
            const fs::path dir = sandbox / "native-bytes";
            const fs::path name = std::string("non-utf8-\xff.txt");
            fs::create_directories(dir);
            errno = 0;
            std::ofstream output(dir / name, std::ios::binary);
            const int fixtureError = errno;
            if (!output.is_open() && fixtureError == EILSEQ) {
                // Some filesystems/sandboxes reject native byte names themselves.
                std::printf("listDirectory non-UTF-8 fixture: SKIP (filesystem rejected name with EILSEQ)\n");
            } else {
                check("non-UTF-8 filename fixture opens", output.is_open());
                output << "native filename";
                output.close();
                const auto entries = listDirectory(dir);
                check("listDirectory preserves non-UTF-8 native names",
                      entries == vector<fs::path>{name} && fileExists(dir / entries.front()));
            }
        }
#endif

        for (const auto& n : names) {
            const string label = string("getFileName: ") + n.label;
            checkNoThrow(label.c_str(), [&] {
                return getFileName(getDataPath("") / fs::path(n.name)) == utf8(n.name);
            });
        }
        checkNoThrow("getBaseName / getFileExtension: NFD name", [&] {
            const fs::path p = getDataPath("") / fs::path(nfdJson);
            return getBaseName(p) == utf8(u8"か\u3099") && getFileExtension(p) == "json";
        });
        checkNoThrow("joinPath / getParentDirectory / getAbsolutePath: UTF-8", [&] {
            const fs::path p = root / fs::path(nfdJson);
            return utf8ToPath(joinPath(root, fs::path(nfdJson))) == p &&
                   utf8ToPath(getParentDirectory(p)) == root &&
                   utf8ToPath(getAbsolutePath(p)) == getDataPath(p);
        });

        // loadJson logs the path after a successful parse (logVerbose, which
        // formats whatever the log level)
        checkNoThrow("loadJson: NFD name parses and returns v == 1", [&] {
            Json j = loadJson(getDataPath("") / fs::path(nfdJson));
            return j.is_object() && j.value("v", 0) == 1;
        });
        // Xml::save / Xml::load log the path on success too
        checkNoThrow("Xml::save / Xml::load: WAVE DASH name", [&] {
            const fs::path p = getDataPath("") / fs::path(u8"波\u301C.xml");
            Xml out;
            out.addRoot("root");
            Xml in;
            return out.save(p).ok() && in.load(p) && string(in.root().name()) == "root";
        });

        // Entry: a narrow UTF-8 literal names the file by its real name
        checkNoThrow("saveTextFile(narrow UTF-8 literal): real name on disk", [&] {
            if (!saveTextFile("写真.txt", "x")) return false;
            for (const auto& e : fs::directory_iterator(root)) {
#ifdef _WIN32
                if (e.path().filename().wstring() == L"写真.txt") return true;
#else
                if (e.path().filename() == fs::path(u8"写真.txt")) return true;
#endif
            }
            return false;
        });

        // `log << path` writes pathToUtf8(path): UTF-8, no quotes, no throw
        // for these names (valid Unicode)
        {
            vector<string> seen;
            EventListener sub = getLogger().onLog.listen([&](LogEventArgs& e) {
                seen.push_back(e.message);
            });
            for (const auto& n : names) {
                const string label = string("logNotice() << path: ") + n.label;
                checkNoThrow(label.c_str(), [&] {
                    const fs::path p = getDataPath("") / fs::path(n.name);
                    seen.clear();
                    logNotice() << "path: " << p;
                    return seen.size() == 1 && seen[0] == "path: " + pathToUtf8(p);
                });
            }
        }

        // Log and error text goes through internal::pathToDisplayUtf8, which
        // never throws for a name: a UTF-16 unit with no UTF-8 form (an
        // unpaired surrogate) comes out as U+FFFD, where pathToUtf8 throws.
        // The conversion is checked here on every platform, on UTF-16
        // strings; names that need it only exist on Windows (below).
        {
            const string R = utf8(u8"�");
            auto lossy = [](const u16string& s) {
                return internal::utf16ToUtf8Lossy(u16string_view(s));
            };
            checkNoThrow("utf16ToUtf8Lossy: valid 1-4 byte text is exact", [&] {
                return lossy(u"a.txt") == "a.txt" &&
                       lossy(u"Café 日本 \U0001F3AC") ==
                           utf8(u8"Café 日本 \U0001F3AC");
            });
            checkNoThrow("utf16ToUtf8Lossy: unpaired surrogates become U+FFFD", [&] {
                const u16string high = u"b" + u16string(1, char16_t(0xD800)) + u".txt";
                const u16string low = u"b" + u16string(1, char16_t(0xDC00)) + u".txt";
                const u16string atEnd = u"z" + u16string(1, char16_t(0xD83D));
                const u16string beforePair = u16string(1, char16_t(0xD800)) + u"\U0001F3AC";
                const u16string reversed = u16string{char16_t(0xDC00), char16_t(0xD800)};
                return lossy(high) == "b" + R + ".txt" &&
                       lossy(low) == "b" + R + ".txt" &&
                       lossy(atEnd) == "z" + R &&
                       lossy(beforePair) == R + utf8(u8"\U0001F3AC") &&
                       lossy(reversed) == R + R;
            });
            // On Windows this compares the lossy converter with u8string()
            checkNoThrow("pathToDisplayUtf8 == pathToUtf8 for valid names", [&] {
                bool ok = true;
                for (const auto& n : names) {
                    const fs::path p = getDataPath("") / fs::path(n.name);
                    ok = ok && internal::pathToDisplayUtf8(p) == pathToUtf8(p);
                }
                return ok;
            });
        }
#ifdef _WIN32
        // Names holding an unpaired surrogate go through `log << path` and
        // the error paths of loadJson, the tcFile helpers and Xml::load
        // without an exception (the log calls in catch blocks included), and
        // the log text carries U+FFFD in place of the surrogate.
        {
            const string R = utf8(u8"�");
            const fs::path dir = sandbox / "surrogate-log";
            auto bad = [&](const wchar_t* stem, const wchar_t* ext) {
                std::wstring n = stem;
                n += wchar_t(0xD800);
                n += ext;
                return dir / fs::path(n);
            };
            const fs::path goodJson = bad(L"c", L".json");   // parses
            const fs::path brokenJson = bad(L"d", L".json"); // parse error
            const fs::path missing = bad(L"e", L".txt");     // never created
            const fs::path fullDir = bad(L"f", L"");         // a non-empty directory
            fs::create_directories(fullDir);
            { std::ofstream out(goodJson, std::ios::binary); out << "{\"v\":2}"; }
            { std::ofstream out(brokenJson, std::ios::binary); out << "{"; }
            { std::ofstream out(fullDir / "x.txt", std::ios::binary); out << "x"; }

            vector<string> seen;
            EventListener sub = getLogger().onLog.listen([&](LogEventArgs& e) {
                seen.push_back(e.message);
            });
            // A line that starts with `prefix` and names the file by `tail`
            auto logged = [&](const string& prefix, const string& tail) {
                for (const auto& m : seen) {
                    if (m.rfind(prefix, 0) == 0 && m.find(tail) != string::npos) return true;
                }
                return false;
            };
            checkNoThrow("logNotice() << path: unpaired surrogate as U+FFFD", [&] {
                seen.clear();
                logNotice() << "path: " << missing;
                return logged("path: ", "e" + R + ".txt");
            });
            checkNoThrow("loadJson(unpaired-surrogate name): v == 2 after its log", [&] {
                Json j = loadJson(goodJson);
                return j.is_object() && j.value("v", 0) == 2;
            });
            checkNoThrow("loadJson(unpaired-surrogate name): parse error logged", [&] {
                seen.clear();
                Json j = loadJson(brokenJson);
                return j.is_null() && logged("JSON parse error: ", "d" + R + ".json");
            });
            checkNoThrow("loadTextFile(missing unpaired-surrogate name): logged", [&] {
                seen.clear();
                return loadTextFile(missing).empty() &&
                       logged("[File] file not found: ", "e" + R + ".txt");
            });
            checkNoThrow("removeFile(non-empty dir, unpaired surrogate): catch logs", [&] {
                seen.clear();
                return !removeFile(fullDir) &&
                       logged("Failed to remove file: ", "f" + R);
            });
            checkNoThrow("FileReader::open(missing unpaired-surrogate name): logged", [&] {
                seen.clear();
                FileReader r;
                return !r.open(missing) &&
                       logged("[FileReader] file not found: ", "e" + R + ".txt");
            });
            checkNoThrow("Xml::load(missing unpaired-surrogate name): logged", [&] {
                seen.clear();
                Xml xml;
                return !xml.load(missing) && logged("[Xml] file not found: ", "e" + R + ".txt");
            });
            checkNoThrow("Pixels::load(missing surrogate): FileNotFound, U+FFFD", [&] {
                seen.clear();
                Pixels pixels;
                const LoadResult r = pixels.load(bad(L"missing", L".png"));
                return !r && r.error == LoadError::FileNotFound &&
                       r.message.find("missing" + R + ".png") != string::npos &&
                       logged("[Pixels] file not found: ", "missing" + R + ".png");
            });
            checkNoThrow("Pixels::loadHDR(missing surrogate): FileNotFound, U+FFFD", [&] {
                seen.clear();
                Pixels pixels;
                const LoadResult r = pixels.loadHDR(bad(L"missing", L".hdr"));
                return !r && r.error == LoadError::FileNotFound &&
                       r.message.find("missing" + R + ".hdr") != string::npos &&
                       logged("[Pixels] file not found: ", "missing" + R + ".hdr");
            });
            checkNoThrow("VideoPlayer::load(missing surrogate): FileNotFound, U+FFFD", [&] {
                seen.clear();
                VideoPlayer video;
                const LoadResult r = video.load(bad(L"missing", L".mp4"));
                return !r && r.error == LoadError::FileNotFound &&
                       r.message.find("missing" + R + ".mp4") != string::npos &&
                       logged("[VideoPlayer] file not found: ", "missing" + R + ".mp4");
            });
            checkNoThrow("SoundBuffer::load(missing surrogate WAV): failure, U+FFFD", [&] {
                seen.clear();
                SoundBuffer buffer;
                const LoadResult r = buffer.load(bad(L"missing", L".wav"));
                return !r && r.error == LoadError::FileNotFound &&
                       r.message.find("missing" + R + ".wav") != string::npos &&
                       logged("[SoundBuffer] file not found: ", "missing" + R + ".wav");
            });
            checkNoThrow("SoundBuffer::load(missing surrogate OGG): failure, U+FFFD", [&] {
                seen.clear();
                SoundBuffer buffer;
                const LoadResult r = buffer.load(bad(L"missing", L".ogg"));
                return !r && r.error == LoadError::FileNotFound &&
                       r.message.find("missing" + R + ".ogg") != string::npos &&
                       logged("[SoundBuffer] file not found: ", "missing" + R + ".ogg");
            });
            const fs::path logPath = bad(L"g", L".log");
            Logger& logger = getLogger();
            const LogLevel previousFileLevel = logger.getFileLogLevel();
            logger.setFileLogLevel(LogLevel::Notice);
            checkNoThrow("setLogFile(surrogate): opens, reports U+FFFD, writes", [&] {
                if (!logger.setLogFile(logPath)) return false;
                const bool reported = logger.isFileOpen() &&
                    logger.getLogFilePath().find("g" + R + ".log") != string::npos;
                logNotice() << "surrogate log marker";
                logger.closeFile();
                std::ifstream in(logPath, std::ios::binary);
                const string text((istreambuf_iterator<char>(in)), istreambuf_iterator<char>());
                return reported && text.find("surrogate log marker") != string::npos;
            });
            checkNoThrow("setLogFile(surrogate): failure logs U+FFFD, keeps file", [&] {
                if (!logger.setLogFile(logPath)) return false;
                seen.clear();
                const string previousPath = logger.getLogFilePath();
                // A directory cannot be opened as a log file.
                const bool failed = !logger.setLogFile(fullDir).ok();
                const bool kept = logger.isFileOpen() && logger.getLogFilePath() == previousPath;
                const bool displayed = logged("[Logger] Failed to open log file: ", "f" + R);
                logger.closeFile();
                std::ifstream in(logPath, std::ios::binary);
                const string text((istreambuf_iterator<char>(in)), istreambuf_iterator<char>());
                return failed && kept && displayed &&
                       text.find("Failed to open log file: ") != string::npos &&
                       text.find("f" + R) != string::npos;
            });
            logger.closeFile();
            logger.setFileLogLevel(previousFileLevel);
        }
#endif

        // VideoPlayer::load checks the path for a URL scheme before touching
        // the file: a missing file is FileNotFound, not an exception
        checkNoThrow("VideoPlayer::load(missing emoji name): FileNotFound", [&] {
            VideoPlayer video;
            LoadResult r = video.load(fs::path(u8"Café🎬.mp4"));
            return !r.ok() && r.error == LoadError::FileNotFound;
        });
    }

    fs::remove_all(sandbox, ec);

    std::printf("\n%s  (%d failure%s)\n", g_fail ? "FAILED" : "PASSED",
                g_fail, g_fail == 1 ? "" : "s");
    std::fflush(stdout);
    return g_fail ? 1 : 0;
}

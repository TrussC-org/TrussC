#pragma once

// =============================================================================
// Dist - `trusscli dist`: package a built project to run on another machine
// (#1272). Everything here is plain logic over files, without running the
// build, so core/tests/trusscliDist can test it; tools/src/main.cpp (cmdDist)
// builds the project and drives it.
//
// Package layout (Windows / Linux):
//   <output>/<Name>-<version>-<platform>-<arch>/
//     <exe> and everything else in bin/ (minus build leftovers and exclude),
//     include entries, VC++ runtime DLLs (Windows), licenses/,
//     THIRD_PARTY_NOTICES.txt
//   <output>/<Name>-<version>-<platform>-<arch>-symbols/   .pdb (Windows)
// macOS: the .app with bin/data in Contents/Resources/data and include
// entries under Contents/Resources/; licenses/ and the notices beside it.
// =============================================================================

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace dist {

namespace fs = std::filesystem;

// -----------------------------------------------------------------------------
// dist.json
// -----------------------------------------------------------------------------

struct IncludeEntry {
    std::string from;   // relative to the project folder, or absolute
    std::string to;     // inside the package ('/'-separated)
};

struct LicenseEntry {
    std::string name;   // shown in the report and the notices
    std::string file;   // relative to the project folder, or absolute
};

// dist.json "installer" (used with --installer). Shortcuts and start at
// login are not here: the installer asks the person installing.
struct InstallerOptions {
    bool showEula = false;      // EULA.txt as an acceptance page (needs an EULA)
    bool showNotices = false;   // THIRD_PARTY_NOTICES.txt as a read-only page
};

struct Config {
    std::string name;       // "" = project folder name
    std::string version;    // "" = 0.1.0
    std::string author;     // person / studio / company; "" = not set
    std::string eulaFile;   // the app's own license terms, shipped as EULA.txt;
                            // "" = kDefaultEula in the project folder if it exists
    std::string entitlements; // Optional plist, relative to the project folder.
    std::vector<IncludeEntry> include;
    std::vector<std::string> exclude;
    std::vector<LicenseEntry> licenses;
    InstallerOptions installer;
};

constexpr const char* kDefaultVersion = "0.1.0";
constexpr const char* kDefaultEula = "EULA.txt";   // in the project folder

// "© <year> <author>", or "" without an author.
std::string copyrightLine(const std::string& author);

// Parses dist.json. Unknown keys and keys of a later phase add a warning and
// are otherwise ignored. Returns false with `error` for invalid JSON or a
// known key of the wrong type.
bool parseConfig(const std::string& text, Config& out, std::vector<std::string>& warnings,
                 std::string& error);

// The dist.json that `trusscli dist --init` writes.
std::string configTemplate(const std::string& name, const std::string& version,
                           const std::string& author);

// "v1.2.0" / "1.2.0" -> "1.2.0". Exactly three dot-separated numbers of at
// most 65535 (the Windows installer adds the fourth, 0). False for anything
// else: "1.2", "1.2.", "1.2.3.4", "1.2.0-rc1".
bool normalizeVersion(const std::string& input, std::string& out);

// The name used in file and folder names: spaces become '-', characters that
// are not allowed in file names on some OS are dropped. Never empty ("app").
std::string fileSafeName(const std::string& name);

// -----------------------------------------------------------------------------
// exclude patterns
// -----------------------------------------------------------------------------

// Glob on '/'-separated paths: '*' and '?' stay within one path segment,
// '**' spans any number of segments ("data/**/*.psd" also matches
// "data/a.psd"). Case-sensitive.
bool globMatch(const std::string& pattern, const std::string& path);

// A path is excluded when a pattern matches it or one of its parent folders
// ("data/raw" excludes "data/raw/a.png").
bool isExcluded(const std::vector<std::string>& patterns, const std::string& path);

// -----------------------------------------------------------------------------
// Executables
// -----------------------------------------------------------------------------

struct BinaryInfo {
    bool valid = false;               // a PE, ELF or Mach-O file
    std::string format;               // "pe", "elf", "macho"
    std::string arch;                 // "x64", "arm64", "x86", "universal", or "" if unknown
    std::vector<std::string> imports; // PE only: imported DLL names, lowercase
};

// Reads the header (and, for PE, the import table) of an executable or DLL.
// Never throws; a file it cannot read gives valid == false.
BinaryInfo readBinaryInfo(const fs::path& file);

// Windows: a debug CRT DLL (cannot be redistributed): vcruntime140d.dll,
// msvcp140d.dll, ucrtbased.dll, ...
bool isDebugCrt(const std::string& dllLower);

// Windows: DLLs missing on N / KN editions (Media Foundation).
bool isMediaFoundation(const std::string& dllLower);

// The VC++ runtime folder of a Visual Studio installation for `arch`
// ("x64", "arm64", "x86"): VC/Redist/MSVC/<newest version>/<arch>/Microsoft.VC*.CRT.
// Empty if there is none.
fs::path findVcRuntimeDir(const fs::path& vsInstallPath, const std::string& arch);

// -----------------------------------------------------------------------------
// Licenses
// -----------------------------------------------------------------------------

struct LicenseSource {
    std::string component;          // "TrussC", "tcxGltf", or a dist.json name
    std::string declared;           // addon.json "license" (the addon's own), may be ""
    std::vector<fs::path> files;    // notice files found
    std::string note;               // shown when files is empty
    bool inCoreList = false;        // an addon whose dependencies TrussC's
                                    // docs/LICENSE.md lists (Addon column)
};

// Top-level notice files of an addon: LICENSE*, LICENSES*, COPYING*, NOTICE*
// (case-insensitive), sorted.
std::vector<fs::path> findNoticeFiles(const fs::path& dir);

// What `dist` and `info licenses` report: TrussC core, then the addons in
// the order given, then dist.json "licenses" (relative to projectDir).
// An addon named in the Addon column of TrussC's docs/LICENSE.md tables has
// its dependencies' notices there (inCoreList), so no file of its own is a gap
// only for the other addons.
std::vector<LicenseSource> collectLicenses(const fs::path& tcRoot,
                                           const std::vector<std::pair<std::string, fs::path>>& addons,
                                           const std::vector<LicenseEntry>& extra,
                                           const fs::path& projectDir);

// The report table printed after packaging and by `trusscli info licenses`.
std::string formatLicenseReport(const std::vector<LicenseSource>& sources);

// -----------------------------------------------------------------------------
// Packaging
// -----------------------------------------------------------------------------

enum class Platform { Windows, MacOS, Linux };
const char* platformName(Platform platform);  // "windows", "macos", "linux"

// Linux: the distribution, from /etc/os-release. A Linux package depends on
// the shared libraries of the distribution it was built on, so its name says
// which one.
struct LinuxDistro {
    std::string id;         // ID: "arch", "ubuntu", "debian", ...
    std::string versionId;  // VERSION_ID: "24.04"; "" on a rolling release
    std::vector<std::string> idLike;  // ID_LIKE: "ubuntu debian" -> {"ubuntu", "debian"}
};

// Reads the text of /etc/os-release (KEY=value lines, values optionally quoted).
LinuxDistro parseOsRelease(const std::string& text);

// The distribution in package names: id + versionId ("ubuntu24.04", "arch"),
// lowercase, only [a-z0-9._]. "linux" when the id is unknown.
std::string distroTag(const LinuxDistro& distro);

struct PlanInput {
    Platform platform = Platform::Windows;
    std::string platformTag;    // in the package name; "" = platformName(platform)
                                // (Linux: distroTag of the build machine)
    fs::path projectDir;
    fs::path binDir;            // projectDir/bin
    fs::path outputDir;         // where the package folder goes
    std::string projectName;    // executable / bundle name: the CMake target
                                // (sanitizeProjectName of the folder name)
    Config config;              // name and version already resolved
    std::vector<LicenseSource> licenses;
    fs::path vcRuntimeDir;      // Windows: from findVcRuntimeDir, may be empty
};

struct CopyItem {
    fs::path source;
    std::string target;         // inside the package folder, '/'-separated
    std::string link;           // non-empty: `source` is a symlink with this
                                // relative target, to the same folder tree; the
                                // package gets the same link (Windows: a copy of
                                // the file under the link's name)
};

struct Plan {
    std::string folderName;     // <Name>-<version>-<platform>-<arch>
    fs::path packageDir;
    fs::path symbolsDir;        // empty when there are no symbols
    std::string arch;
    fs::path bundle;            // macOS: the .app in bin/ (copied whole, symlinks kept)
    std::string bundleName;     // macOS: "<name>.app"
    std::vector<CopyItem> files;
    std::vector<CopyItem> symbols;          // target relative to symbolsDir
    std::vector<std::string> excluded;      // what exclude left out (logical paths)
    std::vector<std::string> runtimeDlls;   // Windows: VC++ runtime DLLs copied
    std::vector<std::string> warnings;
    std::string launcherName;               // Linux: launcher script in the package
    fs::path eulaSource;                    // shipped as EULA.txt; empty = no EULA
    std::string executableName;             // Windows / Linux: the executable in the package
};

// Works out what goes where, reading bin/ and the dist.json entries but
// writing nothing. False with `error` when the build is missing or cannot be
// shipped (a debug CRT, a missing include source or eulaFile, ...).
// The EULA (eulaFile, or EULA.txt in the project folder when present) goes to
// the package root as EULA.txt (beside the bundle on macOS).
bool makePlan(const PlanInput& input, Plan& plan, std::string& error);

// Writes the package: replaces plan.packageDir and plan.symbolsDir, copies,
// writes licenses/ and THIRD_PARTY_NOTICES.txt, sets the macOS bundle
// version and writes the Linux launcher. Does not sign or archive.
bool writePackage(const PlanInput& input, const Plan& plan, std::string& error);

// One line per file for --dry-run.
std::string formatPlan(const Plan& plan);

// macOS signing and installer metadata. These helpers never launch a process.
struct SigningIdentity {
    std::string sha1;
    std::string name;
};
std::vector<SigningIdentity> parseSigningIdentities(const std::string& output,
                                                  const std::string& certificateType);
struct NotaryResult {
    std::string status;
    std::string id;
};
bool parseNotaryResult(const std::string& output, NotaryResult& result);
std::string notaryIssues(const std::string& output);
std::string macDistributionXml(const std::string& xml, const std::string& title);
std::string nonRelocatableComponents(const std::string& plist);
std::string defaultEntitlements();

// -----------------------------------------------------------------------------
// Windows installer (NSIS)
// -----------------------------------------------------------------------------

// Every file in a written package, relative and '/'-separated, sorted.
std::vector<std::string> listPackageFiles(const fs::path& packageDir);

struct NsisInput {
    std::string name;            // shown in the installer, Start menu, Programs list
    std::string version;
    std::string author;          // publisher; may be ""
    std::string arch;            // "x64", "arm64", "x86"
    std::string executable;      // file name inside the package
    fs::path packageDir;         // what gets installed
    std::vector<std::string> files;  // listPackageFiles(packageDir): what the uninstaller removes
    fs::path setupExe;           // the installer to write
    fs::path eulaPage;           // UTF-8 text for the EULA page, or empty
    fs::path noticesPage;        // UTF-8 text for the notices page, or empty
    InstallerOptions options;
};

// An NSIS script (Unicode; give makensis /INPUTCHARSET UTF8). Installs for
// all users under Program Files, registers in Apps & features (the 64-bit
// registry view for x64 / arm64, with the installed size), offers the
// shortcuts (checked) and start at login (unchecked) as checkboxes; a silent
// install (setup.exe /S) takes those defaults. Installing over an earlier
// version runs its uninstaller first. The uninstaller deletes
// exactly the installed files (and any of the shortcuts), then the folders
// left empty. zlib compression keeps the whole installer under the zlib/libpng
// license (LZMA's decompressor would be CPL code).
std::string nsisScript(const NsisInput& input);

// A copy of a UTF-8 text file with a byte order mark, which NSIS needs to
// read non-ASCII text on its license pages. False if it cannot be written.
bool writeWithBom(const fs::path& source, const fs::path& target);

// True for valid UTF-8 (a leading BOM allowed). makePlan warns about an EULA
// or license file that is not, such as one saved in a system code page
// (CP949, CP932): its text would show garbled in the installer and notices.
bool isUtf8Text(const std::string& bytes);

// -----------------------------------------------------------------------------
// Linux packages (--installer)
// -----------------------------------------------------------------------------
// The package installs the dist folder to /opt/<package>/, links
// /usr/bin/<package> to the launcher, and adds a Start menu entry and its
// icon. Its dependencies are the distribution packages that own the shared
// libraries the app loads, so the package manager installs them too.

enum class LinuxPackageFormat { None, Pacman, Deb };

// From ID, then ID_LIKE: arch -> Pacman; debian, ubuntu -> Deb.
LinuxPackageFormat packageFormatFor(const LinuxDistro& distro);

// The package name: lowercase, only [a-z0-9+._-], starting with a letter or
// digit (what pacman and dpkg both accept). Never empty ("app").
std::string linuxPackageName(const std::string& name);

// pacman's architecture name: "x64" -> "x86_64", "arm64" -> "aarch64".
std::string pacmanArch(const std::string& arch);

// The NEEDED entries in `objdump -p` output: the shared libraries an ELF file
// loads directly, in order.
std::vector<std::string> parseNeeded(const std::string& objdumpOutput);

// `ldd` output -> (library name, resolved path) for each library it found.
// "not found" and the loader line are left out.
std::vector<std::pair<std::string, std::string>> parseLdd(const std::string& lddOutput);

struct DesktopEntryInput {
    std::string name;       // shown in the menu
    std::string exec;       // absolute path of the launcher
    std::string icon;       // icon name (the package name)
    std::string wmClass;    // the window's WM_CLASS (TrussC: the executable's name)
};

// A freedesktop .desktop file for the Start menu.
std::string desktopEntry(const DesktopEntryInput& input);

struct PacmanInput {
    std::string pkgname;    // linuxPackageName
    std::string version;
    std::string description;
    std::string arch;       // pacmanArch
    std::vector<std::string> depends;
    fs::path packageDir;    // the dist folder, installed to /opt/<pkgname>
    std::string launcher;   // file name of the launcher in packageDir
    fs::path desktopFile;   // written by desktopEntry
    fs::path icon;          // PNG, any size (goes to /usr/share/pixmaps)
};

// A PKGBUILD that packages the already-built dist folder (no build step).
std::string pkgbuild(const PacmanInput& input);

// dpkg's architecture name: "x64" -> "amd64", "arm64" -> "arm64", "x86" -> "i386".
std::string debArch(const std::string& arch);

// The value of "shlibs:Depends=" in `dpkg-shlibdeps -O` output
// ("libc6 (>= 2.34), libgtk-3-0t64 (>= 3.0.0)"), or "" when there is none.
std::string parseShlibdeps(const std::string& output);

struct DebInput {
    std::string package;        // linuxPackageName
    std::string version;
    std::string arch;           // debArch
    std::string maintainer;     // the author, or the app name without one
    std::string description;
    std::string depends;        // parseShlibdeps
    uint64_t installedSizeKiB = 0;
};

// DEBIAN/control of the .deb.
std::string debControl(const DebInput& input);

} // namespace dist

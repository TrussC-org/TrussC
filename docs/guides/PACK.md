# Packing an App (`trusscli pack`)

`trusscli dist` is now `trusscli pack`; rename `dist.json` to `pack.json`. Output now goes to `pack/`: `dist/` is no longer written; delete it yourself when you no longer need it.

```sh
mv dist.json pack.json
trusscli pack --release
```

Until v1.0.0, `dist` remains a deprecated alias and `dist.json` is read with the warning `dist.json is deprecated; rename it to pack.json (removed in v1.0.0)` when `pack.json` is absent. When both files exist, `pack.json` takes precedence and a warning asks you to delete or merge `dist.json`. `--init` never overwrites either file; with only `dist.json`, rename it first:

```sh
mv dist.json pack.json
trusscli pack --release
```

`trusscli build` makes an executable that runs on your machine. `trusscli pack` packages it so it runs on another one: a folder with everything the app needs, and optionally an archive or an installer.

```bash
cd myApp
trusscli pack                 # build (RelWithDebInfo) and write pack/<name>-<version>-<platform>-<arch>/
trusscli pack --archive       # also write a zip (Windows, macOS) or a tar.gz (Linux)
trusscli pack --installer     # also write an installer: setup.exe (Windows), a pacman package or .deb (Linux)
trusscli pack --dry-run       # list what would go into the package, change nothing
trusscli pack --init          # write a pack.json template and stop
```

Other options:

| Option | What it does |
|---|---|
| `--release` | Build as Release, without debug symbols |
| `--no-build` | Package the existing build (a Debug build is refused) |
| `-o <dir>` | Output folder (default: `pack/` in the project) |
| `--app-name`, `--app-version`, `--app-author` | Override the values in `pack.json` |
| `-j`, `--verbose`, `-p` | As in `trusscli build` |

```sh
trusscli pack --release
```

The default `pack/` folder contains a `.gitignore` with `*`, created only if absent (a folder given with `--output` gets none). It stays outside the app folder and is not included in archives or installers. Existing `dist/` folders are left untouched.

## 1. What goes into the package

The top of the package is your project's `bin/` folder, minus build leftovers:

| In the project | In the package |
|---|---|
| `bin/myApp` (`myApp.exe`, `myApp.app`) | `myApp` |
| `bin/data/...` | `data/...` (macOS: inside the `.app`, `Contents/Resources/data/`) |
| other folders in `bin/` | next to the executable |
| `pack.json` `include` entries | where their `to` says |
| `EULA.txt` in the project folder, or `eulaFile` | `EULA.txt` |
| (written by pack) | `licenses/`, `THIRD_PARTY_NOTICES.txt` |
| (written by pack, Linux) | `myApp.sh`, the launcher |
| (written by pack, Windows) | the VC++ runtime DLLs the app imports |

Windows `.pdb` files go to a separate `<name>-<version>-windows-<arch>-symbols/` folder next to the package. Keep it to read crash reports; do not ship it.
A `.pdb` is copied only when a packaged `.exe` or `.dll` was built with it (the binary records its PDB name). A leftover PDB from an older build, such as a RelWithDebInfo PDB next to a Release exe, is skipped with a warning. To get symbols that match, pack without `--release` (the default build keeps debug symbols):

```sh
trusscli pack --archive
```

### Other programs and large data

Files the app uses have to be in the package too. Find them from the app relative to the app, never by their path on your machine: `getDataPath()` resolves against the data folder next to the app, `bin/data/` during development and `data/` in the package.

```cpp
void tcApp::setup() { auto path = getDataPath("nodeApp/index.js"); }
```

> **macOS is not settled yet:** where these files land inside the `.app` may change (see [5. macOS](#5-macos)). The examples below are tested on Linux.

```cpp
void tcApp::setup() { auto path = getDataPath("nodeApp/index.js"); }
```

#### Other programs

A program the app runs (a Node.js app, a converter, ...) usually has its own repository. Keep it either way:

**1. In `bin/data/` as a git submodule.** It keeps its own history, this project records which commit it uses, and it goes into the package as it is.

```bash
git submodule add https://github.com/me/nodeApp.git bin/data/nodeApp
```

```cpp
fs::path nodeAppDir() { return getDataPath("nodeApp"); }   // development and package alike
```

**2. Outside the project, copied by `include`.** For a program several projects share. `include` copies it into the package only; `bin/` and git are not involved.

```
projectLocation/
  myApp/        this TrussC project
  nodeApp/      the Node.js app, with its own repository
    index.js
```

`to` is where it goes in the package; choose what suits the app. During development it is not there (only the package gets the copy), so the app also looks in the original place:

| `pack.json` | In the package | Found with |
|---|---|---|
| `{"from": "../nodeApp", "to": "data/nodeApp"}` | `data/nodeApp/` | `getDataPath("nodeApp")`; during development `getDataPath("../../../nodeApp")` |
| `{"from": "../nodeApp", "to": "nodeApp"}` | `nodeApp/`, next to the executable | `getExecutableDir() / "nodeApp"`; during development `getExecutableDir() / "../../nodeApp"` |

> **Note:** `getExecutableDir()` takes no argument; join a path to it with `/`.

```cpp
void tcApp::setup() { auto path = getExecutableDir() / "nodeApp"; }
```

```cpp
// With "to": "data/nodeApp".
fs::path nodeAppDir() {
    const fs::path packaged = getDataPath("nodeApp");   // in the package
    if (fs::exists(packaged)) return packaged;
    return getDataPath("../../../nodeApp");             // development: bin/data/../../../ is projectLocation
}
// then run: node <nodeAppDir()>/index.js
```

```cpp
// With "to": "nodeApp" (next to the executable).
fs::path nodeAppDir() {
    const fs::path packaged = getExecutableDir() / "nodeApp";   // in the package
    if (fs::exists(packaged)) return packaged;
    return getExecutableDir() / "../../nodeApp";                // development: bin/../../ is projectLocation
}
```

Run it with `trusscli run` during development and package it with `trusscli pack`; neither the code nor `pack.json` changes in between. `from` is read on your machine when packaging: a path relative to the project folder, as above, works on every developer's machine and in CI, an absolute one only on yours.

```sh
trusscli pack --release
```

A script also needs its interpreter on the other machine, and `pack` cannot tell that the app runs one. Either ship it yourself (for example the `node` executable, with another `include` entry, and have the app run that one), or tell the people installing the app to install it.

```json
{"include": [{"from": "../node", "to": "data/tools/node"}]}
```

#### Large data

Put it in `bin/data/`. `pack` packages what is in `bin/`, whether git tracks it or not, so keep large files out of the repository in one of two ways:

- **Ignore them** with `.gitignore` (`bin/data/videos/`) and share them another way, for example a shared drive. Cloning the repository does not bring them; copy the shared files before packaging.
  ```sh
  mkdir -p bin/data/videos
  cp /shared/videos/* bin/data/videos/
  trusscli pack --release
  ```
- **Track them with [Git LFS](https://git-lfs.com/)** (`git lfs track "bin/data/videos/**"`). The repository keeps small pointers, and cloning with Git LFS installed brings the files.

### Symlinks

A symlink in `bin/`, or in a folder copied by `include`, is packaged as the same link when it is relative and points inside that folder, such as `libfoo.so.1 -> libfoo.so.1.2` (on Windows, which needs a privilege to create links, as a copy under the link's name). Any other link stops `pack` with an error, because the package would not hold what it points to. For a link out of the folder, the error shows the `include` entry that would copy its target instead.

```json
{"include": [{"from": "../assets", "to": "data/assets"}]}
```

### Names

The executable keeps the name the build gave it, so `pack` takes it from the build. The app name (`name` in `pack.json`, the project folder name by default) is what people see: the package folder, the Start menu, the Windows installer, the Apps & features list. It may contain spaces and non-ASCII characters.

Linux package names only allow `a-z`, `0-9` and `+ . _ -`, so other characters are dropped there (`My App 한글` becomes `my-app`). Set an ASCII `name` in `pack.json` if that matters, for example to keep two apps with non-ASCII names apart.

```sh
trusscli pack --app-name MyApp
```

## 2. `pack.json`

`pack --init` writes `"schemaVersion": 1`. Files without it are treated as version 1.
Newer schema versions produce a warning; known fields are still read.
There is no C++ API for manifest schema selection.

Optional. `trusscli pack --init` writes it with every key, so turning something on is changing a value:

```json
{
  "schemaVersion": 1,
  "name": "myApp",
  "version": "0.1.0",
  "author": "",
  "eulaFile": "",
  "include": [],
  "exclude": [],
  "licenses": [],
  "installer": {
    "showEula": false,
    "showNotices": false
  }
}
```

| Key | Default | Meaning |
|---|---|---|
| `schemaVersion` | `1` | Manifest schema version; writers emit `1` |
| `name` | the project folder name | The app name people see |
| `version` | `0.1.0` | Three numbers, `1.2.0` (a leading `v` is dropped). The Windows installer adds a fourth, `0` |
| `author` | `""` | Person, studio or company: publisher in Windows, `© <year> <author>` in the notices |
| `eulaFile` | `""` | Your license terms, shipped as `EULA.txt`. Empty: `EULA.txt` in the project folder if there is one. A file named here must exist |
| `include` | `[]` | `[{"from": "...", "to": "..."}]`: files or folders from outside `bin/` |
| `exclude` | `[]` | Glob patterns left out of the package: `"data/**/*.psd"`, `"data/raw"` |
| `licenses` | `[]` | `[{"name": "Node.js", "file": "..."}]`: your own third-party notices |
| `installer.showEula` | `false` | Windows installer: an EULA page with "I Agree" |
| `installer.showNotices` | `false` | Windows installer: a read-only page with the third-party notices |

With no `author`, `--installer` prints an advisory and leaves the copyright line absent; set it in `pack.json`: `{"author": "Example Studio"}`.

Unknown keys give a warning and are ignored. Use the template to check the supported keys:

```sh
trusscli pack --init
```

### Saving settings and other user files

The installed `data/` folder under Windows Program Files or Linux `/opt/<package>/` is not writable by normal users; on macOS it is inside the signed `.app` bundle. Use `getDataPath()` for bundled files the app reads, `getUserDataPath()` for files it writes and keeps, and `getTempPath()` for temporary files. For a persistent writable path:

```cpp
void tcApp::setup() { auto path = getUserDataPath("settings.json"); }
```

For example, with a `Json settings;` member in `tcApp.h`, load and save settings in `tcApp.cpp`:

```cpp
void tcApp::setup() {
    auto path = getUserDataPath("settings.json");
    if (fs::exists(path)) settings = loadJson(path);
}

void tcApp::exit() {
    saveJson(settings, getUserDataPath("settings.json"));
}
```

The user-data folder is created on first use: `%LOCALAPPDATA%\<app>\` on Windows, `$XDG_DATA_HOME/<app>/` (default `~/.local/share/<app>/`) on Linux, and `~/Library/Application Support/<id>/` on macOS. Here `<app>` is the executable name and `<id>` is the bundle ID.

#### Uninstalling keeps the user data

Uninstalling the app does not delete its user-data folder. The Windows uninstaller, `pacman -R`, `apt remove` and `apt purge`, and moving the app to the Trash on macOS all leave it. That is why settings survive an update or a reinstall. To remove the settings too, delete the folder by hand:

| | Delete the user data |
|---|---|
| Windows (PowerShell) | `Remove-Item -Recurse "$env:LOCALAPPDATA\myApp"` |
| Linux | `rm -r ~/.local/share/myApp` |
| macOS | `rm -r ~/Library/Application\ Support/<id>` |

To let people reset the app from inside it, delete the folder from the app. With the `Json settings;` member above:

```cpp
void tcApp::keyPressed(int key) {
    if (key == 'r') {
        error_code ec;
        fs::remove_all(getUserDataPath(), ec);
        if (ec) {
            logError("Settings") << "Reset failed: " << ec.message();
        }
        settings = Json::object();
    }
}
```

The next `saveJson()` creates the folder again. Files the app still has open can block the delete on Windows; `ec` reports it.

If the app sets another folder with `setUserDataPathRoot()`, `getUserDataPath()` returns that folder, so the reset deletes it and that is the folder to delete by hand. `remove_all` deletes everything in the folder, so give the app a folder of its own, never a shared one such as Documents:

```cpp
void tcApp::setup() {
    setUserDataPathRoot("D:/myAppData");   // a folder only this app uses
}
```

## 3. Windows

`--installer` builds `<name>-<version>-windows-<arch>-setup.exe` with NSIS (free, zlib/libpng license). Install NSIS once:

```
winget install NSIS.NSIS
```

The installer installs for all users under Program Files and registers in Apps & features, with `author` as the publisher. It asks the person installing whether to add shortcuts (checked by default) and to start the app at login (unchecked). With `showEula`, the person has to click "I Agree" to install; with `showNotices`, the third-party notices are shown for reading. The uninstaller removes exactly the installed files. It keeps the user-data folder (see [Uninstalling keeps the user data](#uninstalling-keeps-the-user-data)).

Without NSIS, `--installer` fails after the folder (and archive) are written.

The package holds the VC++ runtime DLLs the app imports, so the app runs on a PC without the Visual C++ Redistributable. A Debug build is refused (its runtime cannot be redistributed). An app that uses Media Foundation (video) gets a warning: Windows N / KN editions do not have it. There is no packaging API that installs Media Foundation; enable the OS Media Feature Pack on the target PC. Package a release build with:

```sh
trusscli pack --release
```

## 4. Linux

### Why a Linux build runs where it was built

The executable uses the distribution's shared libraries (ffmpeg, GTK 3, GStreamer, X11, GL, ...) down to their version numbers, and needs at least the glibc it was built with. Built on current Arch, an app needs `libavcodec.so.63` and glibc 2.43; Ubuntu 24.04 has `libavcodec.so.60` and glibc 2.39, so it does not start there. `pack` does not bundle these libraries: glibc, GL drivers and X11/Wayland break when copied to another system, and a distribution's ffmpeg may be built with GPL codecs.

```sh
trusscli pack --installer
```

So `<platform>` in the package name is the distribution and release it was built on, from `/etc/os-release`: `arch`, `endeavouros`, `ubuntu24.04`, `linuxmint22`. Derivatives that use their base's repositories usually run each other's builds: an `endeavouros` build runs on Arch, a `linuxmint22` build on Ubuntu 24.04.

### Packages (`--installer`)

`--installer` builds a package for the distribution `pack` runs on: a pacman package on Arch and its derivatives, a `.deb` on Debian, Ubuntu and their derivatives. On other distributions use `--archive`.

```sh
trusscli pack --archive
```

The package installs the app to `/opt/<package>/`, links `/usr/bin/<package>` to the launcher, and adds a Start menu entry with its icon (the first PNG in the project's `icon/` folder, else TrussC's). Its dependencies are found from the libraries the app loads, so the package manager installs them with it. People install and remove it with:

| | Install | Remove |
|---|---|---|
| pacman (Arch, EndeavourOS, Manjaro, ...) | `sudo pacman -U <package>-<version>-1-x86_64.pkg.tar.zst` | `sudo pacman -R <package>` |
| .deb (Debian, Ubuntu, Mint, ...) | `sudo apt install ./<package>_<version>_amd64.deb` | `sudo apt remove <package>` |

(The `./` matters: without it apt looks for the name in its repositories.)

Packages do not ask questions during installation, so there is no desktop shortcut and no "start at login" choice. There is no packaging API for these Linux installation choices.

```sh
trusscli pack --installer
```

Tools needed to build them: `makepkg` and `objdump` (`sudo pacman -S --needed base-devel`), or `dpkg-deb` and `dpkg-shlibdeps` (`sudo apt install dpkg-dev binutils`).

### The folder and the tar.gz

The folder runs on the same distribution and release with the same libraries installed: start `myApp.sh`, which also finds `.so` files you put next to the executable. For other people, prefer a package. To run the folder elsewhere, the person needs the libraries the app uses; `ldd myApp | grep "not found"` lists the missing ones.

```sh
ldd myApp | grep "not found"
```

### Packages for another distribution

Build in a container of that distribution. With [distrobox](https://distrobox.it/), on any distribution with docker or podman:

```bash
# once: an Ubuntu 24.04 container with TrussC's build dependencies
distrobox create --name ubuntu2404 --image docker.io/library/ubuntu:24.04
distrobox enter ubuntu2404 -- sh -c 'sudo apt-get update && sudo apt-get install -y build-essential cmake git'
```

distrobox shares your home folder, so a TrussC checkout there is visible in the container. Build outputs would mix, though (`tools/trusscli/build`, `core/build-core`, your project's `build-linux` and `bin/`): use a separate checkout or git worktree of TrussC, and a copy of the project, for the container.

```bash
git -C ~/TrussC worktree add ~/TrussC-ubuntu        # a second checkout for the container
distrobox enter ubuntu2404
  cd ~/TrussC-ubuntu/tools && ./install_dependencies_linux.sh -y
  mkdir -p build && cd build && cmake .. && cmake --build . -j
  cd ~/myApp-ubuntu && ~/TrussC-ubuntu/tools/trusscli/bin/trusscli pack --installer
```

The result is named `ubuntu24.04` and its `.deb` carries Ubuntu's dependencies. To try it as someone without your build tools would, install it in a clean container: `docker run --rm -it -v "$PWD/pack:/pkg" ubuntu:24.04`, then `apt update && apt install /pkg/<package>.deb`.

## 5. macOS

`pack` copies the `.app` with `bin/data` in `Contents/Resources/data`, writes the version and copyright into `Info.plist`, and signs the bundle ad hoc. An app signed ad hoc is blocked by Gatekeeper when downloaded from the internet (open it with right-click > Open); copying it by USB or a network share is fine. Developer ID signing, notarization and a `.pkg` installer are not done yet; there is no trusscli API for them. The supported packaging command is:

```sh
trusscli pack --release --archive
```

## 6. Licenses and the EULA

`pack` puts TrussC's `LICENSE.md` and each addon's `LICENSE*` / `COPYING*` / `NOTICE*` files in `licenses/`, and combines them in `THIRD_PARTY_NOTICES.txt`. It reports addons without a notice file. `trusscli info licenses` prints the same report without packaging. Collecting the files is not checking them: the licenses are yours to read, especially for libraries you add yourself (list their notices under `licenses` in `pack.json`).

```sh
trusscli info licenses
```

Your own terms go in `EULA.txt`. Only the Windows installer asks for acceptance ("I Agree", with `installer.showEula`). Linux packages install `EULA.txt` and the notices under `/opt/<package>/`; Arch packages also link them from `/usr/share/licenses/<package>`.

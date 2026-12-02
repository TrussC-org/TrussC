# Build-speed measurements

Python 3 (stdlib only), Git, CMake 3.25+ (native preset format), a native C++20 compiler, the usual TrussC
platform libraries, and a **trusscli built from this branch** are required.
Windows also needs Ninja and an x64 VS developer PowerShell prompt. M4 needs
an existing ccache installation. No script installs or downloads anything:
prepopulate the branch's pinned `core/tools/sokol-shdc/sokol-shdc[.exe]` first.
Run from the repository root. Set CLI/$cli to your fresh binary; the Linux example uses a scratch build. Linux/macOS use make. Use disposable project paths that do not exist.

Linux (bantou; every build stays inside the admission guard):

```bash
TC="$PWD"; CLI="$PWD/.verification/bs/bin/trusscli"
run() { /home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh "$@"; }
run python3 experiments/build-speed/m1.py --tc-root "$TC"
run python3 experiments/build-speed/m1.py --tc-root "$TC" --compiler clang++-18
run python3 experiments/build-speed/gen_app.py --classes 30 --trusscli "$CLI" --tc-root "$TC" .verification/bs/app
for core in off on; do for app in off on; do
  run python3 experiments/build-speed/m2.py .verification/bs/app --tc-root "$TC" --app-pch "$app" --core-pch "$core"
done; done
run "$CLI" new .verification/bs/empty --tc-root "$TC" --ide cmake
run python3 experiments/build-speed/m3.py .verification/bs/empty --tc-root "$TC"
run python3 experiments/build-speed/m4.py .verification/bs/app --tc-root "$TC"
```

macOS (Apple clang; keep the Air cool between measured runs):

```bash
TC="$PWD"; CLI="$PWD/tools/bin/trusscli"
python3 experiments/build-speed/m1.py --tc-root "$TC" --cool-down 180
python3 experiments/build-speed/gen_app.py --classes 30 --trusscli "$CLI" --tc-root "$TC" /tmp/bs-app
for app in off on; do
  python3 experiments/build-speed/m2.py /tmp/bs-app --tc-root "$TC" --app-pch "$app" --cool-down 180
done
"$CLI" new /tmp/bs-empty --tc-root "$TC" --ide cmake
python3 experiments/build-speed/m3.py /tmp/bs-empty --tc-root "$TC" --cool-down 180
python3 experiments/build-speed/m4.py /tmp/bs-app --tc-root "$TC" --cool-down 180
```

Windows (VS developer PowerShell; M4 does not apply):

```powershell
$tc = (Get-Location).Path; $cli = "$tc/tools/bin/trusscli.exe"
python experiments/build-speed/m1.py --tc-root "$tc"
python experiments/build-speed/gen_app.py --classes 30 --trusscli "$cli" --tc-root "$tc" "$env:TEMP/bs-app"
foreach ($core in 'off','on') { foreach ($app in 'off','on') {
  python experiments/build-speed/m2.py "$env:TEMP/bs-app" --tc-root "$tc" --app-pch $app --core-pch $core
} }
& $cli new "$env:TEMP/bs-empty" --tc-root "$tc" --ide cmake
python experiments/build-speed/m3.py "$env:TEMP/bs-empty" --tc-root "$tc"
```

All runners default to `--runs 3 -j 4 --config RelWithDebInfo`; M4 deliberately
runs exactly two builds. Use `--compiler PATH` on fresh configurations, and
`--compile-commands PATH` on M1 to reuse a core compile database. M1 removes
launchers, existing PCH and dependency/output flags, preserving other TU flags;
its JSON records both commands. Universal macOS builds need a single-architecture
compile database for M1's explicit clang PCH. MSVC M1 needs the VS environment
in the calling shell, matching the VS installation selected by trusscli; presets do not export it to Python.

M2 reconfigures an empty native `build-linux`, `build-macos`, or `build-windows`
folder for each invocation, prebuilds all targets, then deletes **only app**
objects/PCH for clean samples. Every measured build checks core artifact
sizes/timestamps and rejects core compile lines in build output. `Shared.h`
is included by exactly three widget headers (or all widgets if fewer than three).
M3 times configure + whole empty app build; it prints and records the core folder
and clears **both** app and core build folders each run. Makefiles uses the shared
`core/build-<OS>` folder, so run experiments serially in a dedicated clone.
M4 uses a private temporary cache, clears it after prebuilding core, and reports
cold/second app-only PCH builds plus raw hit/miss statistics. Add
`--relax-include-times` for the optional include mtime/ctime sloppiness variant.
M1 uses no launcher; M2/M3 inherit any configured launcher (recorded in JSON),
so report whether the inherited cache was cold or warm when comparing results.
For uncached Linux measurements under tcbuild, pass `env CCACHE_DISABLE=1`
after tcbuild; the runners then explicitly empty both CMake compiler launchers.
Each measured sample records `uptime` before/after when that command is available.
M4 retains a diagnostic ccache log beside its JSONL to distinguish PCH producers
from PCH users; run it with `CCACHE_DISABLE` unset.

Send back `experiments/build-speed/results/<machine>-m*-<UTC timestamp>.jsonl`
and the short stdout tables, including failures. JSON contains machine/compiler,
commit, config, jobs, flags, raw times, medians, byte sizes and relevant cache data.
Afterward delete the disposable projects and the **contents** of any shared core
build folder used by them; preserve build-folder symlinks. M1 and M4 remove their
temporary PCH/cache folders automatically. Never delete a shared core folder
while another build is running.

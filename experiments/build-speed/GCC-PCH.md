# GCC app-target PCH investigation

Research for the owner; no product change or PR is proposed by this measurement.

Machine: bantou, Intel i5-13500 (20 logical CPUs). GCC 13.3.0, clang 18.1.3,
CMake 3.28.3, Unix Makefiles, 8 build jobs. Commit `51d22ad4aa4cfe4e459534c902fb16cde48a2da3`.
All timed samples in the original investigation (Tasks 1–4 below) use `CCACHE_DISABLE=1`; both CMake compiler launchers are explicitly empty
and their caches are recorded. Times exclude build-slot admission and quiet waiting.
Each sample waits for load1 < 2 and no visible compiler/linker/make, polling every 30 s,
with a 20 minute fallback that is flagged per sample. **The sandbox exposes only its own PID
namespace: foreign host compiler counts cannot be established.** Recorded visible counts
are not proof that the host was compiler-free. Load averages remain host-wide.
The requested last three lines of `~/.local/state/tcbuild.log` are captured, but that file is
read-only here; this sandbox's guard admissions appear in each raw command log instead.
Negative deltas mean faster. Ranges are min–max, not confidence intervals.

## Task 1: GCC M2

30 generated classes, 32 ordinary app TUs plus the icon TU; core prebuilt with core PCH AUTO
(default OFF on Linux). Five alternating OFF/ON rounds per configuration, three actions.
Shared.h reaches five TUs (three Widget headers plus tcApp/main). Clean removes only app
objects/PCH; all timed app builds check the core artifact snapshot and reject core compile output.
The O0 configuration appends `-O0` to the app target after `-O2 -g -DNDEBUG`; core stays
RelWithDebInfo. This uses a scratch CMake target option, not a product change.
It measures an ordinary app, not the real hot-reload guest.

| Compiler / config | Action | n off/on | OFF median [range] s | ON median [range] s | Δ median | Start load / note |
|---|---|---:|---:|---:|---:|---|
| gcc-RelWithDebInfo | clean | 5/5 | 57.541 [57.227–66.208] | 56.772 [55.646–59.224] | -1.3% | 1.372–1.778; timeout 0/10; PID visibility limited |
| gcc-RelWithDebInfo | cpp | 5/5 | 10.469 [10.422–10.481] | 8.339 [8.313–8.427] | -20.3% | 1.301–1.999; timeout 0/10; PID visibility limited |
| gcc-RelWithDebInfo | header | 5/5 | 13.304 [13.272–13.415] | 10.872 [10.778–10.915] | -18.3% | 1.329–1.919; timeout 0/10; PID visibility limited |
| gcc-Debug | clean | 5/5 | 44.667 [43.057–51.255] | 40.957 [39.551–48.236] | -8.3% | 1.392–1.995; timeout 0/10; PID visibility limited |
| gcc-Debug | cpp | 5/5 | 8.579 [8.548–9.611] | 6.528 [6.367–7.238] | -23.9% | 1.404–1.918; timeout 0/10; PID visibility limited |
| gcc-Debug | header | 5/5 | 10.486 [10.433–11.965] | 8.104 [7.935–9.308] | -22.7% | 1.341–1.900; timeout 0/10; PID visibility limited |
| gcc-O0 | clean | 5/5 | 42.280 [42.115–44.339] | 40.554 [39.784–41.013] | -4.1% | 1.454–1.949; timeout 0/10; PID visibility limited |
| gcc-O0 | cpp | 5/5 | 8.196 [8.145–9.169] | 5.950 [5.925–6.029] | -27.4% | 1.377–1.942; timeout 0/10; PID visibility limited |
| gcc-O0 | header | 5/5 | 10.235 [10.138–11.656] | 7.618 [7.535–7.646] | -25.6% | 1.347–1.875; timeout 0/10; PID visibility limited |

## Task 2: compiler costs, memory and page cache

Exact compile commands come from compile_commands.json, preserving all TU flags and the
CMake PCH include/validation options. Only the output path changes; `-ftime-report` and
`/usr/bin/time -v` are added. These are diagnostic runs (n=1 per TU/state), not the M2 samples.
Widget0 is the small representative TU; tcApp includes all 30 Widget headers and instantiates
their shared_ptr construction. PCH construction is also profiled. Raw reports are retained.
Clang trace percentages use ExecuteCompiler wall time; per-phase user time is not
available from that trace. External timer totals include compiler-driver overhead.
GCC phase totals contain subcategories: name lookup, template instantiation and PCH restore
must not be added to phase totals. "PCH restore" is GCC's reported restore category;
it does not isolate mmap or page-fault system-call time.

| Compiler / config / PCH / TU | Metric (overlap noted below) | User s (%) | Wall s (%) | Peak RSS KiB | Start load / note |
|---|---|---:|---:|---:|---|
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | TOTAL | 8.660 (100%) | 11.120 (100%) | 1175044 | 1.384–1.384; timeout 0/1; PID visibility limited |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | phase setup | 0.000 (0%) | 0.010 (0%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | phase parsing | 2.940 (34%) | 4.230 (38%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | phase lang. deferred | 2.440 (28%) | 3.060 (28%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | name lookup | 0.680 (8%) | 1.040 (9%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | overload resolution | 1.640 (19%) | 2.120 (19%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | template instantiation | 2.910 (34%) | 3.800 (34%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | phase opt and generate | 3.070 (35%) | 3.590 (32%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | phase last asm | 0.210 (2%) | 0.230 (2%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | phase finalize | 0.000 (0%) | 0.000 (0%) |  |  |
| gcc-RelWithDebInfo-off-Widget0.cpp-profile | symout | 0.530 (6%) | 0.650 (6%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | TOTAL | 9.950 (100%) | 12.530 (100%) | 1365408 | 1.405–1.405; timeout 0/1; PID visibility limited |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | phase setup | 0.000 (0%) | 0.010 (0%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | phase parsing | 2.960 (30%) | 4.210 (34%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | phase lang. deferred | 2.680 (27%) | 3.280 (26%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | name lookup | 0.740 (7%) | 1.010 (8%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | overload resolution | 1.760 (18%) | 2.180 (17%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | template instantiation | 3.120 (31%) | 3.930 (31%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | phase opt and generate | 4.050 (41%) | 4.750 (38%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | phase last asm | 0.260 (3%) | 0.280 (2%) |  |  |
| gcc-RelWithDebInfo-off-tcApp.cpp-profile | symout | 0.510 (5%) | 0.660 (5%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | TOTAL | 6.160 (100%) | 7.470 (100%) | 1139908 | 1.389–1.389; timeout 0/1; PID visibility limited |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | PCH main state restore | 0.140 (2%) | 0.170 (2%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | phase setup | 0.000 (0%) | 0.000 (0%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | phase parsing | 0.150 (2%) | 0.190 (3%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | phase lang. deferred | 2.180 (35%) | 2.910 (39%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | name lookup | 0.210 (3%) | 0.270 (4%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | overload resolution | 1.130 (18%) | 1.450 (19%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | template instantiation | 1.980 (32%) | 2.600 (35%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | phase opt and generate | 3.590 (58%) | 4.120 (55%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | phase last asm | 0.240 (4%) | 0.250 (3%) |  |  |
| gcc-RelWithDebInfo-on-Widget0.cpp-profile | symout | 0.360 (6%) | 0.380 (5%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | TOTAL | 7.680 (100%) | 9.190 (100%) | 1325268 | 1.620–1.620; timeout 0/1; PID visibility limited |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | PCH main state restore | 0.150 (2%) | 0.170 (2%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | phase setup | 0.000 (0%) | 0.000 (0%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | phase parsing | 0.190 (2%) | 0.250 (3%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | phase lang. deferred | 2.360 (31%) | 3.110 (34%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | name lookup | 0.290 (4%) | 0.400 (4%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | overload resolution | 1.160 (15%) | 1.540 (17%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | template instantiation | 2.150 (28%) | 2.850 (31%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | phase opt and generate | 4.830 (63%) | 5.510 (60%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | phase last asm | 0.300 (4%) | 0.320 (3%) |  |  |
| gcc-RelWithDebInfo-on-tcApp.cpp-profile | symout | 0.440 (6%) | 0.460 (5%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | TOTAL | 9.580 (100%) | 11.260 (100%) | 1295876 | 1.598–1.598; timeout 0/1; PID visibility limited |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | PCH main state save | 2.450 (26%) | 2.730 (24%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | PCH preprocessor state save | 0.020 (0%) | 0.030 (0%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | PCH pointer reallocation | 1.460 (15%) | 1.580 (14%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | PCH pointer sort | 2.640 (28%) | 2.670 (24%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | phase setup | 0.000 (0%) | 0.010 (0%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | phase parsing | 9.580 (100%) | 11.250 (100%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | name lookup | 0.400 (4%) | 0.690 (6%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | overload resolution | 0.660 (7%) | 0.800 (7%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | template instantiation | 0.950 (10%) | 1.470 (13%) |  |  |
| gcc-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | symout | 0.120 (1%) | 0.100 (1%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | TOTAL | 6.500 (100%) | 8.520 (100%) | 1048956 | 1.780–1.780; timeout 0/1; PID visibility limited |
| gcc-O0-off-Widget0.cpp-profile | phase setup | 0.000 (0%) | 0.010 (0%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | phase parsing | 2.890 (44%) | 4.130 (48%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | phase lang. deferred | 2.520 (39%) | 3.090 (36%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | name lookup | 0.750 (12%) | 1.130 (13%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | overload resolution | 1.810 (28%) | 2.230 (26%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | template instantiation | 2.910 (45%) | 3.880 (46%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | phase opt and generate | 1.010 (16%) | 1.190 (14%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | phase last asm | 0.080 (1%) | 0.100 (1%) |  |  |
| gcc-O0-off-Widget0.cpp-profile | symout | 0.300 (5%) | 0.390 (5%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | TOTAL | 7.140 (100%) | 9.330 (100%) | 1134444 | 1.734–1.734; timeout 0/1; PID visibility limited |
| gcc-O0-off-tcApp.cpp-profile | phase setup | 0.000 (0%) | 0.010 (0%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | phase parsing | 2.890 (40%) | 4.130 (44%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | phase lang. deferred | 2.610 (37%) | 3.240 (35%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | name lookup | 0.720 (10%) | 1.060 (11%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | overload resolution | 1.760 (25%) | 2.280 (24%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | template instantiation | 2.960 (41%) | 3.900 (42%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | phase opt and generate | 1.520 (21%) | 1.830 (20%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | phase last asm | 0.120 (2%) | 0.120 (1%) |  |  |
| gcc-O0-off-tcApp.cpp-profile | symout | 0.430 (6%) | 0.380 (4%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | TOTAL | 3.900 (100%) | 4.830 (100%) | 1041640 | 1.702–1.702; timeout 0/1; PID visibility limited |
| gcc-O0-on-Widget0.cpp-profile | PCH main state restore | 0.150 (4%) | 0.170 (4%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | phase setup | 0.000 (0%) | 0.000 (0%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | phase parsing | 0.150 (4%) | 0.190 (4%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | phase lang. deferred | 2.170 (56%) | 2.840 (59%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | name lookup | 0.250 (6%) | 0.300 (6%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | overload resolution | 1.070 (27%) | 1.480 (31%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | template instantiation | 1.940 (50%) | 2.420 (50%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | phase opt and generate | 1.480 (38%) | 1.690 (35%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | phase last asm | 0.100 (3%) | 0.110 (2%) |  |  |
| gcc-O0-on-Widget0.cpp-profile | symout | 0.170 (4%) | 0.220 (5%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | TOTAL | 4.920 (100%) | 6.040 (100%) | 1122752 | 1.390–1.390; timeout 0/1; PID visibility limited |
| gcc-O0-on-tcApp.cpp-profile | PCH main state restore | 0.150 (3%) | 0.170 (3%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | phase setup | 0.000 (0%) | 0.010 (0%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | phase parsing | 0.190 (4%) | 0.240 (4%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | phase lang. deferred | 2.950 (60%) | 3.690 (61%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | name lookup | 0.250 (5%) | 0.420 (7%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | overload resolution | 1.170 (24%) | 1.390 (23%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | template instantiation | 2.150 (44%) | 2.900 (48%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | phase opt and generate | 1.640 (33%) | 1.950 (32%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | phase last asm | 0.140 (3%) | 0.150 (2%) |  |  |
| gcc-O0-on-tcApp.cpp-profile | symout | 0.310 (6%) | 0.280 (5%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | TOTAL | 9.310 (100%) | 10.980 (100%) | 1262316 | 1.358–1.358; timeout 0/1; PID visibility limited |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | PCH main state save | 2.250 (24%) | 2.550 (23%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | PCH preprocessor state save | 0.020 (0%) | 0.040 (0%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | PCH pointer reallocation | 1.410 (15%) | 1.550 (14%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | PCH pointer sort | 2.650 (28%) | 2.650 (24%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | phase setup | 0.000 (0%) | 0.000 (0%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | phase parsing | 9.310 (100%) | 10.980 (100%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | name lookup | 0.490 (5%) | 0.680 (6%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | overload resolution | 0.700 (8%) | 0.890 (8%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | template instantiation | 1.000 (11%) | 1.370 (12%) |  |  |
| gcc-O0-on-cmake_pch.hxx.cxx-profile | symout | 0.120 (1%) | 0.220 (2%) |  |  |
| clang-RelWithDebInfo-off-Widget0.cpp-profile | TOTAL (external timer; Clang trace below) | 7.12 (100%) | 7.669 (100%) | 640864 | 1.624–1.624; timeout 0/1; PID visibility limited |
| clang-RelWithDebInfo-off-Widget0.cpp-profile | Total ExecuteCompiler (trace, overlapping) | — | 7.616 (100.0%) | | |
| clang-RelWithDebInfo-off-Widget0.cpp-profile | Total Frontend (trace, overlapping) | — | 5.450 (71.6%) | | |
| clang-RelWithDebInfo-off-Widget0.cpp-profile | Total InstantiateClass (trace, overlapping) | — | 2.109 (27.7%) | | |
| clang-RelWithDebInfo-off-Widget0.cpp-profile | Total InstantiateFunction (trace, overlapping) | — | 2.768 (36.3%) | | |
| clang-RelWithDebInfo-off-Widget0.cpp-profile | Total Backend (trace, overlapping) | — | 2.124 (27.9%) | | |
| clang-RelWithDebInfo-off-Widget0.cpp-profile | Total OptModule (trace, overlapping) | — | 0.930 (12.2%) | | |
| clang-RelWithDebInfo-off-tcApp.cpp-profile | TOTAL (external timer; Clang trace below) | 8.67 (100%) | 9.358 (100%) | 680704 | 1.527–1.527; timeout 0/1; PID visibility limited |
| clang-RelWithDebInfo-off-tcApp.cpp-profile | Total ExecuteCompiler (trace, overlapping) | — | 9.316 (100.0%) | | |
| clang-RelWithDebInfo-off-tcApp.cpp-profile | Total Frontend (trace, overlapping) | — | 5.845 (62.7%) | | |
| clang-RelWithDebInfo-off-tcApp.cpp-profile | Total InstantiateClass (trace, overlapping) | — | 2.264 (24.3%) | | |
| clang-RelWithDebInfo-off-tcApp.cpp-profile | Total InstantiateFunction (trace, overlapping) | — | 2.895 (31.1%) | | |
| clang-RelWithDebInfo-off-tcApp.cpp-profile | Total Backend (trace, overlapping) | — | 3.424 (36.8%) | | |
| clang-RelWithDebInfo-off-tcApp.cpp-profile | Total OptModule (trace, overlapping) | — | 1.502 (16.1%) | | |
| clang-RelWithDebInfo-on-Widget0.cpp-profile | TOTAL (external timer; Clang trace below) | 2.45 (100%) | 2.807 (100%) | 293956 | 1.446–1.446; timeout 0/1; PID visibility limited |
| clang-RelWithDebInfo-on-Widget0.cpp-profile | Total ExecuteCompiler (trace, overlapping) | — | 2.758 (100.0%) | | |
| clang-RelWithDebInfo-on-Widget0.cpp-profile | Total ReadAST (trace, overlapping) | — | 0.001 (0.0%) | | |
| clang-RelWithDebInfo-on-Widget0.cpp-profile | Total Frontend (trace, overlapping) | — | 0.686 (24.9%) | | |
| clang-RelWithDebInfo-on-Widget0.cpp-profile | Total InstantiateClass (trace, overlapping) | — | 0.110 (4.0%) | | |
| clang-RelWithDebInfo-on-Widget0.cpp-profile | Total InstantiateFunction (trace, overlapping) | — | 0.057 (2.0%) | | |
| clang-RelWithDebInfo-on-Widget0.cpp-profile | Total Backend (trace, overlapping) | — | 2.021 (73.3%) | | |
| clang-RelWithDebInfo-on-Widget0.cpp-profile | Total OptModule (trace, overlapping) | — | 0.899 (32.6%) | | |
| clang-RelWithDebInfo-on-tcApp.cpp-profile | TOTAL (external timer; Clang trace below) | 4.25 (100%) | 4.736 (100%) | 339984 | 1.446–1.446; timeout 0/1; PID visibility limited |
| clang-RelWithDebInfo-on-tcApp.cpp-profile | Total ExecuteCompiler (trace, overlapping) | — | 4.691 (100.0%) | | |
| clang-RelWithDebInfo-on-tcApp.cpp-profile | Total ReadAST (trace, overlapping) | — | 0.001 (0.0%) | | |
| clang-RelWithDebInfo-on-tcApp.cpp-profile | Total Frontend (trace, overlapping) | — | 1.126 (24.0%) | | |
| clang-RelWithDebInfo-on-tcApp.cpp-profile | Total InstantiateClass (trace, overlapping) | — | 0.281 (6.0%) | | |
| clang-RelWithDebInfo-on-tcApp.cpp-profile | Total InstantiateFunction (trace, overlapping) | — | 0.283 (6.0%) | | |
| clang-RelWithDebInfo-on-tcApp.cpp-profile | Total Backend (trace, overlapping) | — | 3.506 (74.8%) | | |
| clang-RelWithDebInfo-on-tcApp.cpp-profile | Total OptModule (trace, overlapping) | — | 1.527 (32.6%) | | |
| clang-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | TOTAL (external timer; Clang trace below) | 6.21 (100%) | 6.559 (100%) | 777560 | 1.410–1.410; timeout 0/1; PID visibility limited |
| clang-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | Total ExecuteCompiler (trace, overlapping) | — | 6.498 (100.0%) | | |
| clang-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | Total Frontend (trace, overlapping) | — | 5.138 (79.1%) | | |
| clang-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | Total InstantiateClass (trace, overlapping) | — | 2.110 (32.5%) | | |
| clang-RelWithDebInfo-on-cmake_pch.hxx.cxx-profile | Total InstantiateFunction (trace, overlapping) | — | 2.607 (40.1%) | | |
| clang-O0-off-Widget0.cpp-profile | TOTAL (external timer; Clang trace below) | 5.91 (100%) | 6.413 (100%) | 636428 | 1.735–1.735; timeout 0/1; PID visibility limited |
| clang-O0-off-Widget0.cpp-profile | Total ExecuteCompiler (trace, overlapping) | — | 6.360 (100.0%) | | |
| clang-O0-off-Widget0.cpp-profile | Total Frontend (trace, overlapping) | — | 5.721 (90.0%) | | |
| clang-O0-off-Widget0.cpp-profile | Total InstantiateClass (trace, overlapping) | — | 2.265 (35.6%) | | |
| clang-O0-off-Widget0.cpp-profile | Total InstantiateFunction (trace, overlapping) | — | 2.947 (46.3%) | | |
| clang-O0-off-Widget0.cpp-profile | Total Backend (trace, overlapping) | — | 0.588 (9.3%) | | |
| clang-O0-off-Widget0.cpp-profile | Total OptModule (trace, overlapping) | — | 0.550 (8.6%) | | |
| clang-O0-off-tcApp.cpp-profile | TOTAL (external timer; Clang trace below) | 6.55 (100%) | 7.178 (100%) | 675540 | 1.676–1.676; timeout 0/1; PID visibility limited |
| clang-O0-off-tcApp.cpp-profile | Total ExecuteCompiler (trace, overlapping) | — | 7.134 (100.0%) | | |
| clang-O0-off-tcApp.cpp-profile | Total Frontend (trace, overlapping) | — | 6.071 (85.1%) | | |
| clang-O0-off-tcApp.cpp-profile | Total InstantiateClass (trace, overlapping) | — | 2.376 (33.3%) | | |
| clang-O0-off-tcApp.cpp-profile | Total InstantiateFunction (trace, overlapping) | — | 3.070 (43.0%) | | |
| clang-O0-off-tcApp.cpp-profile | Total Backend (trace, overlapping) | — | 1.006 (14.1%) | | |
| clang-O0-off-tcApp.cpp-profile | Total OptModule (trace, overlapping) | — | 0.937 (13.1%) | | |
| clang-O0-on-Widget0.cpp-profile | TOTAL (external timer; Clang trace below) | 1.11 (100%) | 1.504 (100%) | 281360 | 1.622–1.622; timeout 0/1; PID visibility limited |
| clang-O0-on-Widget0.cpp-profile | Total ExecuteCompiler (trace, overlapping) | — | 1.457 (100.0%) | | |
| clang-O0-on-Widget0.cpp-profile | Total ReadAST (trace, overlapping) | — | 0.002 (0.2%) | | |
| clang-O0-on-Widget0.cpp-profile | Total Frontend (trace, overlapping) | — | 0.794 (54.5%) | | |
| clang-O0-on-Widget0.cpp-profile | Total InstantiateClass (trace, overlapping) | — | 0.137 (9.4%) | | |
| clang-O0-on-Widget0.cpp-profile | Total InstantiateFunction (trace, overlapping) | — | 0.075 (5.1%) | | |
| clang-O0-on-Widget0.cpp-profile | Total Backend (trace, overlapping) | — | 0.559 (38.4%) | | |
| clang-O0-on-Widget0.cpp-profile | Total OptModule (trace, overlapping) | — | 0.529 (36.3%) | | |
| clang-O0-on-tcApp.cpp-profile | TOTAL (external timer; Clang trace below) | 1.75 (100%) | 2.156 (100%) | 328288 | 1.572–1.572; timeout 0/1; PID visibility limited |
| clang-O0-on-tcApp.cpp-profile | Total ExecuteCompiler (trace, overlapping) | — | 2.118 (100.0%) | | |
| clang-O0-on-tcApp.cpp-profile | Total ReadAST (trace, overlapping) | — | 0.001 (0.1%) | | |
| clang-O0-on-tcApp.cpp-profile | Total Frontend (trace, overlapping) | — | 1.091 (51.5%) | | |
| clang-O0-on-tcApp.cpp-profile | Total InstantiateClass (trace, overlapping) | — | 0.287 (13.5%) | | |
| clang-O0-on-tcApp.cpp-profile | Total InstantiateFunction (trace, overlapping) | — | 0.283 (13.3%) | | |
| clang-O0-on-tcApp.cpp-profile | Total Backend (trace, overlapping) | — | 0.970 (45.8%) | | |
| clang-O0-on-tcApp.cpp-profile | Total OptModule (trace, overlapping) | — | 0.909 (42.9%) | | |
| clang-O0-on-cmake_pch.hxx.cxx-profile | TOTAL (external timer; Clang trace below) | 6.19 (100%) | 6.570 (100%) | 777724 | 1.572–1.572; timeout 0/1; PID visibility limited |
| clang-O0-on-cmake_pch.hxx.cxx-profile | Total ExecuteCompiler (trace, overlapping) | — | 6.510 (100.0%) | | |
| clang-O0-on-cmake_pch.hxx.cxx-profile | Total Frontend (trace, overlapping) | — | 5.163 (79.3%) | | |
| clang-O0-on-cmake_pch.hxx.cxx-profile | Total InstantiateClass (trace, overlapping) | — | 2.120 (32.6%) | | |
| clang-O0-on-cmake_pch.hxx.cxx-profile | Total InstantiateFunction (trace, overlapping) | — | 2.645 (40.6%) | | |

PCH cache experiment: the target file alone is read for warm samples, or fsynced then given
POSIX_FADV_DONTNEED for cold samples. No sudo or global cache drop. fincore is unavailable;
mincore records resident/total pages after the operation without faulting file pages in.
These are three runs per mode and configuration. The same profiled TU command is used.
Scratch storage is ZFS: the operation targets file pages, not ZFS ARC or hardware storage caches.
A zero mincore count would establish file-page eviction, not physical-disk coldness.
Here the cold-request residency remains nonzero: the requested fadvise operation did not
establish a cold file. These are operation timings, **not a verified warm/cold comparison**.

| Config | Mode | n | Median [range] s | Start load / note | Resident pages / total (each run) |
|---|---|---:|---:|---|---|
| gcc-RelWithDebInfo | warm | 3 | 7.856 [7.834–7.964] | 1.329–1.647; timeout 0/3; PID visibility limited | {'pages': 124595, 'resident_pages': 119672}; {'pages': 124595, 'resident_pages': 119672}; {'pages': 124595, 'resident_pages': 119672} |
| gcc-RelWithDebInfo | cold request; eviction not established | 3 | 7.958 [7.878–8.036] | 1.463–1.595; timeout 0/3; PID visibility limited | {'pages': 124595, 'resident_pages': 119672}; {'pages': 124595, 'resident_pages': 119672}; {'pages': 124595, 'resident_pages': 119672} |
| gcc-O0 | warm | 3 | 5.147 [5.065–5.215] | 1.461–1.645; timeout 0/3; PID visibility limited | {'pages': 122831, 'resident_pages': 116742}; {'pages': 122831, 'resident_pages': 116742}; {'pages': 122831, 'resident_pages': 116742} |
| gcc-O0 | cold request; eviction not established | 3 | 5.149 [5.101–5.180] | 1.424–1.593; timeout 0/3; PID visibility limited | {'pages': 122831, 'resident_pages': 116742}; {'pages': 122831, 'resident_pages': 116742}; {'pages': 122831, 'resident_pages': 116742} |

## Task 3: clang control

Same fixture, core/default PCH, uncached settings, actions and alternating rounds as task 1.
C sources still use the native GCC compiler. Debug M2 and O0 M2 are optional and were not run;
Debug PCH size is measured separately without a complete Debug app/core prebuild.

| Compiler / config | Action | n off/on | OFF median [range] s | ON median [range] s | Δ median | Start load / note |
|---|---|---:|---:|---:|---:|---|
| clang-RelWithDebInfo | clean | 5/5 | 44.724 [42.314–47.276] | 21.209 [20.553–21.443] | -52.6% | 1.385–1.926; timeout 0/10; PID visibility limited |
| clang-RelWithDebInfo | cpp | 5/5 | 7.571 [7.517–7.633] | 3.194 [3.156–3.452] | -57.8% | 1.330–1.978; timeout 0/10; PID visibility limited |
| clang-RelWithDebInfo | header | 5/5 | 9.650 [9.600–9.697] | 4.787 [4.744–5.242] | -50.4% | 1.330–1.899; timeout 0/10; PID visibility limited |

## Task 4: compatibility, disk and small app

The tiny cases use GCC 13.3, RelWithDebInfo, ccache disabled with empty launchers,
and a generated one-Widget scratch app; build results include the link step.
These are correctness probes (n=1), not timed performance comparisons; their duration is not
used as evidence of speed. Full compiler/linker diagnostics remain in results.

| Case | App PCH | Build/link result | Evidence | Load note |
|---|---|---|---|---|
| case-c-off-build | OFF | built and linked |  [log](results/gcc-pch-case-c-off-build.log) | untimed correctness probe |
| case-c-on-build | ON | failed | error: cstdint: No such file or directory [log](results/gcc-pch-case-c-on-build.log) | untimed correctness probe |
| case-names-off-build | OFF | built and linked |  [log](results/gcc-pch-case-names-off-build.log) | untimed correctness probe |
| case-names-on-build | ON | failed | error: reference to ‘Color’ is ambiguous [log](results/gcc-pch-case-names-on-build.log) | untimed correctness probe |
| case-stb-off-build | OFF | failed | multiple definition of `stbi_write_tga_with_rle' [log](results/gcc-pch-case-stb-off-build.log) | untimed correctness probe |
| case-stb-on-build | ON | failed | multiple definition of `stbi_write_tga_with_rle' [log](results/gcc-pch-case-stb-on-build.log) | untimed correctness probe |
| case-c-scoped-fixed-build | CXX-scoped replacement | built and linked |  [log](results/gcc-pch-case-c-scoped-fixed-build.log) | untimed correctness probe |
| case-stb-image-off-build | OFF | built and linked |  [log](results/gcc-pch-case-stb-image-off-build.log) | untimed correctness probe |
| case-stb-image-on-build | ON | failed | multiple definition of `stbi_failure_reason' [log](results/gcc-pch-case-stb-image-on-build.log) | untimed correctness probe |

The initial CXX-scoping probe had an experiment-script error: an unescaped `>` in the
generator expression generated a literal `#include >` for C. Its failed log is retained
as `gcc-pch-case-c-scoped-build.log`, excluded above, and the corrected case is rerun.
The copied STB write header with STBIW_STATIC still defines public global variables;
both OFF and ON fail to link, so this is a baseline duplicate-implementation problem,
not a PCH-specific regression. A separate STB_IMAGE_STATIC case tests a private implementation.

The private STB image case links OFF and fails ON with duplicate `stbi_failure_reason`
and other public definitions. The forced header arrives before STB_IMAGE_STATIC can
select private linkage; the copied header's implementation still expands. The names
case similarly builds OFF but becomes ambiguous ON because tc::Color is newly visible.
For sources requiring independent names or pre-include macros, the verified baseline is:

```sh
cmake --preset linux -DTC_EXP_APP_PCH=OFF
```

CXX-only scoping fixes the C-source probe. The scratch replacement below clears the
unscoped list before adding a language-scoped header; `$<ANGLE-R>` is required inside
the generator expression. This is CMake configuration; no tcApp API controls PCH scoping.

```cmake
set_property(TARGET ${PROJECT_NAME} PROPERTY PRECOMPILE_HEADERS "")
target_precompile_headers(${PROJECT_NAME} PRIVATE
  "$<$<COMPILE_LANGUAGE:CXX>:<TrussC.h$<ANGLE-R>>")
```

ObjC++ (.mm): **reasoning only**. Non-Apple source discovery excludes .mm/.m, so a Linux
pass would not validate it. On Apple CMake generates a separate PCH for each compile language;
C++ and ObjC++ PCH files are not interchangeable. Mixed-language targets incur another PCH
producer and must preserve language-specific flags/framework imports. No macOS test was run.
The hot-reload guest also uses an unscoped `<TrussC.h>` PCH, and its source list contains app
sources other than main: the C-language risk applies there too (reasoning from CMake).

Disk sizes below are actual PCH outputs before cleanup; OFF creates no app PCH.

| Compiler / config | App PCH bytes | MiB | ccache | Load note |
|---|---:|---:|---|---|
| gcc-RelWithDebInfo | 510340155 | 486.70 | disabled | size, not a timed sample |
| gcc-Debug | 504867976 | 481.48 | disabled | size, not a timed sample |
| gcc-O0 | 503114666 | 479.81 | disabled | size, not a timed sample |
| clang-RelWithDebInfo | 95739280 | 91.30 | disabled | size, not a timed sample |
| clang-Debug | 96192248 | 91.74 | disabled | size, not a timed sample |
| clang-O0 | 95717084 | 91.28 | disabled | size, not a timed sample |

Small app: copied emptyExample; two ordinary TUs plus icon, core prebuilt. Five alternating rounds.

| Compiler / config | Action | n off/on | OFF median [range] s | ON median [range] s | Δ median | Start load / note |
|---|---|---:|---:|---:|---:|---|
| small-RelWithDebInfo | clean | 5/5 | 11.353 [11.318–11.440] | 21.125 [21.070–21.343] | +86.1% | 1.284–1.968; timeout 0/10; PID visibility limited |

## Interpretation and recommendation

The earlier GCC incremental slowdown did **not** reproduce. Across the three configurations,
PCH ON reduces cpp/header-update medians by about 18–27%; clean gains are only 1–8%.
The RelWithDebInfo clean ranges overlap substantially. These are load-gated shared-host
observations, not proof that earlier differences were caused only by load: host compiler
visibility is unavailable, and only five pairs were measured.

For GCC RelWithDebInfo Widget0, parsing falls from 4.23 s to 0.19 s, including a 0.17 s
PCH main-state restore. Template instantiation still costs 2.60 s (versus 3.80 s OFF),
the deferred-language phase remains 2.91 s (versus 3.06 s), and optimization/generation
remains 4.12 s (versus 3.59 s). PCH does not cache the resulting object code. Fresh GCC
PCH production takes 11.25 s internally: main-state save is 2.73 s, pointer reallocation
1.58 s and pointer sorting 2.67 s (nested within the producer parsing phase).
That serial producer precedes app TUs and limits clean-build savings. With only two
ordinary emptyExample TUs plus its icon, ON is **86.1% slower** (21.125 versus 11.353 s).

Clang's actual CMake producer command includes `-fpch-instantiate-templates`.
Its Widget0 trace shows function-template instantiation dropping from 2.768 s to 0.057 s,
class instantiation from 2.109 s to 0.110 s, and frontend work from 5.450 s to 0.686 s;
backend work stays near 2.12/2.02 s. The producer is 6.50 s and the PCH is 91.3 MiB,
versus GCC's 486.7 MiB. Clang Widget0 peak RSS falls from 640864 to 293956 KiB;
GCC stays near 1175044/1139908 KiB. These measurements are consistent with Clang moving
more header-template work into its PCH, while GCC retains substantial per-TU template
work and pays more to serialize its header state. The compiler controls use their real
CMake PCH flags; they do not isolate identical PCH implementation capabilities.

**Recommendation for GCC: keep app PCH OFF as the general default.** It is a useful
opt-in for homogeneous C++ apps with repeated edits, but does not offer a substantial
RelWithDebInfo clean win here, nearly doubles small-app clean time, and adds roughly
half a GiB per app/configuration. Forced includes also change source-name and macro
visibility and break unscoped C sources. Matching the hot-reload guest's existing PCH
does not remove these compatibility costs. Any adoption needs an explicit language/source
policy; this investigation changes neither the app default nor the guest implementation.

## ccache ON

Follow-up 2026-12-03, same host/compiler/configurations and 30-class generator.
The original ccache OFF measurements above remain unchanged. New measurements use
ccache 4.9.1, separate private caches per PCH variant, both C/C++ launchers set to
`ccache` and verified in CMakeCache. Private config: `max_size=700M`, empty
`base_dir`, `hash_dir=false`; environment: `CCACHE_SLOPPINESS=pch_defines,time_macros`.
The guard exports a shared cache, so the inner process overrides both CCACHE_DIR
and CCACHE_CONFIGPATH after admission. The shared cache is never used or cleared.

Each of five alternating OFF/ON rounds starts with an empty variant cache and
an app-only clean build (cold), then another app-only clean (warm), then touches
Widget0.cpp and Shared.h with that populated cache. Touches change timestamps,
not source content. These incremental samples measure cache reuse after a touch;
they do not establish timings for a content-changing edit/cache miss. Core is
prebuilt outside timing and checked unchanged for every sample. The original
load gate, 30-second polling, 20-minute flagged fallback and state-log capture
apply. Host compiler visibility remains unavailable in the sandbox.

The read-only source facade places Makefiles' core output under scratch too.
Results are comparable experiments, not simultaneous paired reruns of the prior
ccache OFF study. The old OFF clean figures are repeated beside both cold/warm
rows as an uncached reference; OFF had no separate ccache cold/warm states.

| Config | Action | ccache OFF: PCH off / on median [range] s | ccache ON: PCH off / on median [range] s | ON cache: Δ PCH |
|---|---|---|---|---:|
| RelWithDebInfo | cold | 57.541 [57.227–66.208] / 56.772 [55.646–59.224] | 62.062 [61.726–70.660] / 62.552 [61.252–64.447] | +0.8% |
| RelWithDebInfo | warm | 57.541 [57.227–66.208] / 56.772 [55.646–59.224] | 1.918 [1.827–1.976] / 13.002 [12.741–14.551] | +578.1% |
| RelWithDebInfo | cpp | 10.469 [10.422–10.481] / 8.339 [8.313–8.427] | 1.820 [1.756–1.916] / 2.236 [2.201–2.508] | +22.8% |
| RelWithDebInfo | header | 13.304 [13.272–13.415] / 10.872 [10.778–10.915] | 1.852 [1.834–1.875] / 2.321 [2.298–2.661] | +25.3% |
| Debug | cold | 44.667 [43.057–51.255] / 40.957 [39.551–48.236] | 48.515 [45.569–49.224] / 49.175 [47.212–57.180] | +1.4% |
| Debug | warm | 44.667 [43.057–51.255] / 40.957 [39.551–48.236] | 2.180 [2.135–2.207] / 12.142 [9.981–12.669] | +456.9% |
| Debug | cpp | 8.579 [8.548–9.611] / 6.528 [6.367–7.238] | 2.134 [2.112–2.180] / 2.527 [2.469–2.542] | +18.4% |
| Debug | header | 10.486 [10.433–11.965] / 8.104 [7.935–9.308] | 2.165 [2.095–2.231] / 2.548 [2.506–2.599] | +17.7% |

Five samples per cell; median [min–max], seconds. Delta compares app PCH ON
against OFF **within ccache ON**. Previous ccache OFF data are a separate study,
not evidence that ccache itself adds exactly the difference between cold medians.

RelWithDebInfo cold is 62.062 / 62.552 s (OFF / ON, +0.8%); Debug cold is
48.515 / 49.175 s (+1.4%), with overlapping ranges. This gives no clear cold-cache
PCH win. Warm clean is 1.918 / 13.002 s in RelWithDebInfo and 2.180 / 12.142 s in
Debug. Warm cpp/header touches are also slower with PCH: +22.8%/+25.3% in
RelWithDebInfo and +18.4%/+17.7% in Debug. This reverses the incremental advantage
observed with ccache OFF; the cache state must be specified with any recommendation.

The per-sample counters are identical across all five rounds in both configurations:

| Action | PCH OFF direct hits / misses / uncacheable | PCH ON direct hits / misses / uncacheable | PCH producer / ordinary PCH users |
|---|---|---|---|
| cold clean | 0 / 32 / 1 | 0 / 33 / 1 | producer miss; all 32 users miss |
| warm clean | 32 / 0 / 1 | 33 / 0 / 1 | producer hit; all 32 users hit |
| cpp touch | 1 / 0 / 0 | 1 / 0 / 0 | producer not invoked; 1 user hit |
| Shared.h touch | 5 / 0 / 0 | 5 / 0 / 0 | producer not invoked; 5 users hit |

There are no preprocessed-mode hits. The additional icon TU is uncacheable in both
variants (`unsupported_code_directive`, its assembly `.incbin`); with PCH ON it
also consumes the PCH and **is never served from ccache**. Thus 32/32 refers to
ordinary app TUs, not all 33 TUs. Compiler-invocation logs distinguish this TU
from the cacheable PCH producer. Raw JSONL retains each sample's full counter
delta, elapsed time, load and log tail; the cache audit retains each invocation.
The PCH producer and users hit with the requested base sloppiness, so
`include_file_mtime,include_file_ctime` were neither added nor measured.

Cache hits do not eliminate all PCH costs: the warm producer restores a roughly
510 MB PCH, and each TU still performs cache validation/retrieval. The generated
icon is a concrete additional cost. A guarded, load-gated diagnostic recompiles
its exact compile-database command (only output path changed), without ccache:

| GCC config | Icon PCH OFF seconds | Icon PCH ON seconds | n per variant |
|---|---:|---:|---:|
| RelWithDebInfo | 0.024 | 4.669 | 1 |
| Debug | 0.028 | 3.792 | 1 |

These compiler-only diagnostics are not the five-round app timings and do not
isolate every part of the warm-build penalty. They show why the icon cannot be
treated as a free cache hit: ON forces TrussC.h into a TU that otherwise just
embeds the icon. The PCH-hit logs also record producer restoration and PCH-aware
TU lookups. No experiment skipping PCH for the icon was run; no product change
is proposed here.

**Updated GCC recommendation: keep app PCH OFF as the general default.** The
uncached incremental benefit remains valid for that measured workload. A warm
ccache makes OFF substantially faster here even though PCH caching works. This
strengthens the default recommendation; it does not establish timings for a
content-changing edit, a different icon pipeline, or a mixed cache-hit workload.


## Final binary size

Follow-up linked ELF measurements use the same generated 30-class app, with core
PCH AUTO, app PCH OFF/ON, GCC 13.3 and clang++-18 18.1.3, RelWithDebInfo and Debug.
The final comparisons reuse one project/target/path per pair, freeze build-date
macros with `SOURCE_DATE_EPOCH=1796256000`, and disable ccache with empty launchers.
Only app objects/PCH/deps are cleaned between OFF and ON. Core config/compiler
match the app; the executable is linked but never launched. Link maps are enabled
only in scratch. The `.o` sum includes all 32 ordinary TUs plus the icon TU,
excludes core objects/archive and PCH, and retains debug information.
`strip --strip-all` operates on a scratch copy, never on the build output.

| Compiler / config | PCH | Executable bytes | size text / data / bss | Stripped bytes | App .o sum bytes |
|---|---|---:|---|---:|---:|
| g++ / RelWithDebInfo | OFF | 194,631,800 | 3983730 / 51580 / 99593 | 4,045,424 | 373,344,480 |
| g++ / RelWithDebInfo | ON | 196,652,392 | 3984090 / 51620 / 99625 | 4,045,424 | 382,298,224 |
| g++ / Debug | OFF | 115,244,960 | 9926322 / 61760 / 99856 | 9,996,592 | 244,219,128 |
| g++ / Debug | ON | 116,387,208 | 9964894 / 61768 / 99888 | 10,037,552 | 249,752,832 |
| clang++-18 / RelWithDebInfo | OFF | 74,861,576 | 3880287 / 49584 / 97793 | 3,938,424 | 72,038,824 |
| clang++-18 / RelWithDebInfo | ON | 74,750,712 | 3880559 / 49624 / 97825 | 3,942,552 | 71,970,720 |
| clang++-18 / Debug | OFF | 61,160,184 | 7469898 / 62712 / 98297 | 7,543,144 | 94,015,416 |
| clang++-18 / Debug | ON | 60,954,584 | 7470550 / 62752 / 98329 | 7,547,272 | 94,235,264 |

All values are bytes; each cell comes from one linked build, not a timing median.
The four OFF→ON pairs passed core-artifact invariance checks. The ELF and stripped
sizes answer different questions: DWARF remains in the original executable, while
file alignment can make two stripped lengths equal despite different contents.
**All four stripped SHA256 pairs differ.**

- GCC RelWithDebInfo: executable +2,020,592 bytes, app objects +8,953,744 bytes;
  `.debug_info` alone grows 1,806,149 bytes. Stripped file length is unchanged,
  but `size` text/data/bss grow 360/40/32 bytes. The actual `.text` section grows
  224 bytes; nm adds a 219-byte icon initialization function and a 32-byte
  `trussc::internal::base64_chars` object.
- GCC Debug: executable +1,142,248 bytes, objects +5,533,704 bytes; stripped
  +40,960 bytes. `.debug_info` grows 1,015,069 bytes, `.text` 784 bytes and
  `.rodata` 37,312 bytes. The map attributes an extra 37,308 bytes of input
  `.rodata` to the icon object, with four bytes of final alignment difference.
  nm shows another private `tc_pbr_fs_pbr_source_glsl430` (19,786 bytes), other
  shader strings, header constants and static initialization helpers. These
  internal-linkage data copies survive the link.
- Clang RelWithDebInfo/Debug: executable decreases 110,864/205,600 bytes, while
  stripped length grows 4,128 bytes in each. `.debug_info` decreases
  155,077/212,699 bytes. Actual `.text` grows only 144/272 bytes; the icon gains
  a private base64 object and initializer. Debug also has small changes to which
  weak string-template bodies are selected, recorded in the nm multiset diff.

The duplicate-code question is measured separately from debug/file size:

| Compiler / config | COMDAT groups OFF / ON | Unique signatures OFF / ON | Redundant app instances OFF / ON | Icon groups OFF / ON |
|---|---:|---:|---:|---:|
| g++ / RelWithDebInfo | 7,006 / 7,088 | 660 / 660 | 6,346 / 6,428 | 0 / 82 |
| g++ / Debug | 69,886 / 70,808 | 4,505 / 4,505 | 65,381 / 66,303 | 0 / 922 |
| clang++-18 / RelWithDebInfo | 8,630 / 8,724 | 721 / 721 | 7,909 / 8,003 | 0 / 94 |
| clang++-18 / Debug | 64,398 / 65,217 | 4,103 / 4,103 | 60,295 / 61,114 | 0 / 819 |

“Redundant app instances” sums (copies − 1) per COMDAT signature among app objects;
it is not a count of all discarded linker sections, which also include core input.
For GCC RelWithDebInfo, `std::ctype<char>::do_widen(char) const` has 32 app-object
definitions OFF and 33 ON, but exactly **one** 7-byte weak definition in each
executable. Their link maps list 52/53 discarded text copies including core
copies. Every compiler/configuration has a recorded duplicate-function probe
with multiple app definitions and exactly one linked definition. Link commands
use neither LTO nor `--gc-sections`: ordinary ELF COMDAT selection discards
redundant out-of-line inline/template bodies and associated group members.

Thus the large summed `.o` sizes do **not** become repeated copies of those
COMDAT functions in the executable. Inlined instructions inside different
functions are not established as identical/folded by this probe; no general ICF
claim is made. Private non-COMDAT data and per-TU initialization can remain,
as GCC Debug's shader strings demonstrate. Debug information also remains in
the unstripped ELF and accounts for most of GCC's file growth. App PCH therefore
is not binary-neutral in this fixture, even when stripped file lengths match.

Raw evidence: `results/gcc-pch-followup1.jsonl`, per-sample `fu1-*.log` and
`fu1-*.ccache.log`, `*-binary.nm.txt.gz`, `*-binary.sections.txt`, compressed full
`*-binary.link.map.gz`, and the cache audit/binary diff/audit JSON files.
Preliminary binary records without the `-binary` suffix use different target
paths and an earlier COMDAT signature parser; they are excluded and superseded
by the normalized pairs above. Complete commands, script refinements, limitations
and deletion audit are in [Follow-up 1](GCC-PCH-FU1.md#follow-up-1).


## ccache warm, content edits

Follow-up 2 measures actual cache misses, separately from FU1's timestamp-only
cache hits. Recorded host: `nextcloud-server`, Intel i5-13500; source commit
`12da38b6dbf516af7ca5f9b60adb148db4633062`. GCC 13.3 and clang++-18 18.1.3,
RelWithDebInfo, Unix Makefiles, 30 classes, 32 ordinary TUs plus icon, `-j8`.
Core is prebuilt outside timing with PCH AUTO and checked unchanged for all
90 samples. No product changes are proposed.

Five rounds alternate OFF, ON, ON + icon skip. Every action starts from restored
baseline contents and a populated private cache for that compiler and variant. The body edit
changes a used constant in Widget20.cpp; the header edit changes a used inline
constant included by **exactly 10 TUs**, Widget0.cpp through Widget9.cpp only.
All 60 edit values are unique. SOURCE_DATE_EPOCH fixes generated build-date
macros; 30 baseline audits verify identical sources and stable per-variant
compile commands. Both launchers are ccache, with `pch_defines,time_macros` only.
All Clang variants use `-Xclang -fno-pch-timestamp`, ccache's PCH prerequisite.
The shared cache is never used. Configuration/build commands use tcbuild.

Scratch `BS_ICON_SKIP_PCH` sets `SKIP_PRECOMPILE_HEADERS ON` on the generated
icon source. All six compile databases confirm OFF has no forced PCH, ordinary
ON applies it to the icon and all 32 ordinary TUs, and icon skip removes it from
the icon alone. Timings include app compilation/cache retrieval and linking,
excluding guard admission, baseline warming and quiet waiting.

Five samples per cell, median [min–max] seconds. Each Δ compares with OFF in
the same compiler/action, calculated before rounding; negative means faster.

**g++, RelWithDebInfo, warm private ccache**

| Action | PCH OFF | PCH ON | PCH ON + icon skip |
|---|---:|---:|---:|
| warm clean | 2.127 [1.960–2.430] | 13.615 [13.380–15.658]; Δ +11.488 s (+540.0%) | 5.947 [5.685–5.968]; Δ +3.820 s (+179.6%) |
| cpp body edit (1 TU) | 11.470 [11.437–12.235] | 8.961 [8.896–10.115]; Δ -2.509 s (-21.9%) | 11.861 [11.676–12.319]; Δ +0.391 s (+3.4%) |
| header edit (10 TUs) | 23.983 [23.748–27.487] | 18.903 [18.847–21.888]; Δ -5.080 s (-21.2%) | 18.792 [18.681–19.164]; Δ -5.191 s (-21.6%) |

**clang++-18, RelWithDebInfo, warm private ccache**

| Action | PCH OFF | PCH ON | PCH ON + icon skip |
|---|---:|---:|---:|
| warm clean | 0.961 [0.911–1.082] | 2.694 [2.654–2.724]; Δ +1.734 s (+180.5%) | 1.572 [1.524–1.607]; Δ +0.611 s (+63.6%) |
| cpp body edit (1 TU) | 8.201 [7.682–8.283] | 3.501 [3.426–3.560]; Δ -4.700 s (-57.3%) | 3.548 [3.497–3.650]; Δ -4.653 s (-56.7%) |
| header edit (10 TUs) | 16.719 [16.299–17.912] | 6.933 [6.874–6.967]; Δ -9.786 s (-58.5%) | 6.708 [6.686–6.787]; Δ -10.011 s (-59.9%) |

Counters per sample: direct hits / preprocessed hits / misses / uncacheable; frequency in parentheses.

| Compiler | Action | Variant | D / P / M / U |
|---|---|---|---|
| g++ | warm clean | off | 32 / 0 / 0 / 1 (5/5) |
| g++ | warm clean | on | 33 / 0 / 0 / 1 (5/5) |
| g++ | warm clean | on-skip | 33 / 0 / 0 / 1 (5/5) |
| g++ | cpp body edit (1 TU) | off | 0 / 0 / 1 / 0 (5/5) |
| g++ | cpp body edit (1 TU) | on | 0 / 0 / 1 / 0 (5/5) |
| g++ | cpp body edit (1 TU) | on-skip | 0 / 0 / 1 / 0 (5/5) |
| g++ | header edit (10 TUs) | off | 0 / 0 / 10 / 0 (5/5) |
| g++ | header edit (10 TUs) | on | 0 / 0 / 10 / 0 (5/5) |
| g++ | header edit (10 TUs) | on-skip | 0 / 0 / 10 / 0 (5/5) |
| clang++-18 | warm clean | off | 32 / 0 / 0 / 1 (5/5) |
| clang++-18 | warm clean | on | 33 / 0 / 0 / 1 (5/5) |
| clang++-18 | warm clean | on-skip | 33 / 0 / 0 / 1 (5/5) |
| clang++-18 | cpp body edit (1 TU) | off | 0 / 0 / 1 / 0 (5/5) |
| clang++-18 | cpp body edit (1 TU) | on | 0 / 0 / 1 / 0 (5/5) |
| clang++-18 | cpp body edit (1 TU) | on-skip | 0 / 0 / 1 / 0 (5/5) |
| clang++-18 | header edit (10 TUs) | off | 0 / 0 / 10 / 0 (5/5) |
| clang++-18 | header edit (10 TUs) | on | 0 / 0 / 10 / 0 (5/5) |
| clang++-18 | header edit (10 TUs) | on-skip | 0 / 0 / 10 / 0 (5/5) |

All 90 counter checks match; no sample is flagged. There are no preprocessed
hits. Warm ON's 33 hits include the producer plus 32 ordinary users. The icon
remains uncacheable (`unsupported_code_directive`, assembly `.incbin`) even
without PCH. Body edits invoke only Widget20; header edits invoke only Widget0–9.
The independent audit reconciles all 1,340 compiler invocations with counters.

Every start has load1 < 2.0 (1.349–1.988), zero visible compiler processes and
three requested read-only state-log lines; no 20-minute fallback occurs.
**Host foreign compiler quietness remains unverified because of PID namespaces.**
These are shared-host observations, with five samples and uncontrolled file-page
residency, not confidence intervals or isolated PCH restoration costs. Separate
PCH images and file-page residency also limit causal interpretation of the
ON versus icon-skip body-edit difference.

GCC ordinary ON improves real body/header edits by 21.9%/21.2% with a warm cache.
GCC icon skip's body edit is roughly flat (+3.4%, overlapping ranges), while its header edit improves 21.6%.
Clang improves body edits 56.7–57.3% and header edits 58.5–59.9% with either PCH variant.
Thus FU1's all-hit touch results do not predict the behavior of content edits that miss.
GCC icon skip removes 66.7% of the warm-clean ON penalty, but leaves +3.820 s (+179.6%) versus OFF.
Clang icon skip removes 64.8% of that penalty, but leaves +0.611 s (+63.6%) versus OFF.
PCH caching works; skipping the icon does not eliminate the remaining warm-clean cost.
The general GCC OFF recommendation is unchanged; real-miss data now supports a workload-specific edit-heavy opt-in.

Commands, preflight exclusions, script refinements, limitations and cleanup are
in [Follow-up 2](GCC-PCH-FU2.md#follow-up-2). Raw evidence is ignored under
`results/gcc-pch-followup2.jsonl`, per-command `gcc-pch-followup2-*.log` and
`*.ccache.log`, `gcc-pch-followup2-tables.md`, `gcc-pch-followup2-cache-audit.json`
and `gcc-pch-followup2-validation.json`. Preflight-prefixed evidence is excluded.


## Reproduction and evidence

`gcc_pch.py` is the serial driver and `summarize_gcc_pch.py` renders these tables.
Bootstrap commands and all phase commands are listed in GCC-PCH-RUN.md. Expanded commands,
compile databases, launcher caches, load data, guard-log tails and exit statuses are in
`results/gcc-pch.jsonl`; individual logs use the `gcc-pch-` prefix. Results are ignored.
Missing cells mean not measured, never a zero-cost operation. No other build/test gate or
reference regeneration is run during this research-only experiment.
Archive an existing study's gcc-pch-prefixed evidence before rerunning; the driver rejects
mixing new samples into an already-measured phase.

Original investigation audit: 162 successful timed samples (130 M2/small, 32 diagnostic), 130 core-invariance checks, 0 quiet-timeout fallbacks. The maximum observed .verification logical size was 2,400,524,228 bytes (<5 GB); minimum observed free space on / was 95.06 GiB.

Original investigation cleanup: every generated project/build was removed, including .verification/bs/bin and cli-build; core/build-linux contents were emptied while preserving its symlink. Pre-existing verification data was preserved. The pinned shader compiler still matches its required hash.

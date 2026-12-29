@echo off
setlocal EnableExtensions DisableDelayedExpansion
REM =============================================================================
REM trusscli Build Script (Windows)
REM =============================================================================
REM Run this script to build trusscli (TrussC Hub GUI + the
REM trusscli command-line tool — same binary, different entry points).
REM =============================================================================

REM Save the script path first: shift below also moves %0.
set "TC_SELF_DIR=%~dp0"
set "TC_SELF_NAME=%~nx0"
set "JOBS="
:parse_args
if "%~1"=="" goto args_done
if "%~1"=="--jobs" goto parse_jobs
if "%~1"=="--help" goto help
if "%~1"=="-h" goto help
echo ERROR: Unknown option: %~1 >&2
call :usage
exit /b 1

:parse_jobs
set "JOBS=%~2"
if not defined JOBS goto invalid_jobs
REM Validate as text, so leading zeros and large counts are not batch arithmetic.
REM The # prefix keeps the variable defined: !X:2=! on an empty X yields "2=".
setlocal EnableDelayedExpansion
set "NON_DIGITS=#!JOBS!"
for %%d in (0 1 2 3 4 5 6 7 8 9) do set "NON_DIGITS=!NON_DIGITS:%%d=!"
if not "!NON_DIGITS!"=="#" (
    endlocal
    goto invalid_jobs
)
set "NON_ZERO=#!JOBS:0=!"
if "!NON_ZERO!"=="#" (
    endlocal
    goto invalid_jobs
)
endlocal
shift
shift
goto parse_args

:invalid_jobs
echo ERROR: --jobs requires a positive integer. >&2
call :usage
exit /b 1

:help
call :usage
exit /b 0

:usage
echo Usage: %TC_SELF_NAME% [options]
echo   --jobs N           Use N parallel build jobs ^(positive integer^)
echo   -h, --help         Show this help
exit /b 0

:args_done
echo ==========================================
echo   trusscli Build Script
echo ==========================================
echo.

REM Move to script directory
cd /d "%TC_SELF_DIR%"
set SCRIPT_DIR=%cd%

REM Build the ordinary TrussC project beside this script.
set SOURCE_DIR=%SCRIPT_DIR%\trusscli

REM The old upgrader renames its binary before invoking this script.
REM A later normal build has a binary beside .old and can retire the folder.
set "OLD_LAYOUT_UPGRADE="
if exist "%SCRIPT_DIR%\bin\trusscli.exe.old" if not exist "%SCRIPT_DIR%\bin\trusscli.exe" set "OLD_LAYOUT_UPGRADE=1"

REM Create build folder
if not exist "%SOURCE_DIR%\build" (
    echo Creating build directory...
    mkdir "%SOURCE_DIR%\build"
)

cd /d "%SOURCE_DIR%\build"

REM Setup Visual Studio environment
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS_PATH=%%i
if defined VS_PATH call "%VS_PATH%\VC\Auxiliary\Build\vcvarsall.bat" x64

REM A leftover CMakeCache.txt can be stale in two different ways, and BOTH
REM abort the configure below with an error that never names the cache:
REM
REM  1. It records a different generator (e.g. a Visual Studio generator from
REM     before this Ninja switch) -> -G Ninja fails on a generator mismatch.
REM  2. It records an absolute compiler path that no longer exists. This is
REM     what upgrading Visual Studio does: the cache still points at, say,
REM     .../Visual Studio/2022/.../cl.exe while only VS2026 is installed, and
REM     CMake fails with "is not a full path to an existing compiler tool".
REM     CI hits the same thing whenever the hosted runner image moves to a
REM     newer VS while the restored build-directory cache does not.
REM
REM Wipe the cache in either case so the switch is seamless. Written without
REM delayed expansion: every value is read on a later line than it is set.
set "CACHE_CLEAN_REASON="
if not exist "CMakeCache.txt" goto cache_checked

findstr /C:"CMAKE_GENERATOR:INTERNAL=Ninja" "CMakeCache.txt" >nul 2>&1
if errorlevel 1 set "CACHE_CLEAN_REASON=generator changed"

set "CACHED_CXX="
set "CACHED_CC="
for /f "usebackq tokens=1,* delims==" %%i in (`findstr /b /c:"CMAKE_CXX_COMPILER:FILEPATH=" "CMakeCache.txt"`) do set "CACHED_CXX=%%j"
for /f "usebackq tokens=1,* delims==" %%i in (`findstr /b /c:"CMAKE_C_COMPILER:FILEPATH=" "CMakeCache.txt"`) do set "CACHED_CC=%%j"
REM Print what was read, so a log shows which branch ran (#251: in one CI run
REM this check stayed silent and the cause could not be reconstructed). The
REM quotes keep a path containing & or ^ from breaking the line.
echo Cached compilers: CXX="%CACHED_CXX%" C="%CACHED_CC%"
if defined CACHED_CXX set "CACHED_CXX=%CACHED_CXX:/=\%"
if defined CACHED_CC set "CACHED_CC=%CACHED_CC:/=\%"
if defined CACHED_CXX if not exist "%CACHED_CXX%" set "CACHE_CLEAN_REASON=recorded compiler no longer exists"
if defined CACHED_CC if not exist "%CACHED_CC%" set "CACHE_CLEAN_REASON=recorded compiler no longer exists"

:cache_checked
if defined CACHE_CLEAN_REASON (
    echo Stale CMake cache ^(%CACHE_CLEAN_REASON%^), cleaning...
    del /q "CMakeCache.txt"
    if exist "CMakeFiles" rmdir /s /q "CMakeFiles"
)

REM CMake configuration. Force the Ninja generator: without -G, CMake defaults
REM to the Visual Studio generator on Windows, which fails when the installed
REM CMake doesn't recognize a newer VS (e.g. VS2026 / "Visual Studio 18"). The
REM vcvarsall call above puts cl.exe and VS-bundled ninja on PATH, so Ninja
REM builds work across VS versions. Single-config generator -> set the build
REM type here (the --build --config flag is multi-config only).
REM
REM If configure fails anyway, retry once from a clean cache: whatever made a
REM leftover cache unusable (the checks above can miss a case, #251), a fresh
REM configure gets past it, and a real error simply fails twice.
echo Running CMake...
cmake -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel ..
if %ERRORLEVEL% neq 0 (
    echo.
    echo CMake configuration failed - retrying once with a clean cache...
    if exist "CMakeCache.txt" del /q "CMakeCache.txt"
    if exist "CMakeFiles" rmdir /s /q "CMakeFiles"
    cmake -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel ..
)
if %ERRORLEVEL% neq 0 (
    echo.
    echo ERROR: CMake configuration failed!
    echo Please make sure CMake is installed and in your PATH.
    echo.
    pause
    exit /b 1
)

REM Calculate parallel jobs from available RAM, matching build_linux.sh.
if defined JOBS goto jobs_ready
set "AVAIL_MIB="
REM Convert KiB to MiB in PowerShell before using signed 32-bit batch arithmetic.
for /f %%m in ('powershell -NoProfile -Command "try { $kb = (Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).FreePhysicalMemory; if ($null -eq $kb -or $kb -lt 0) { exit 1 }; [math]::Floor($kb / 1024) } catch { exit 1 }" 2^>nul') do set "AVAIL_MIB=%%m"
if not defined AVAIL_MIB (
    echo Available memory query failed; using the build tool's default parallel jobs.
    goto jobs_ready
)
set /a JOBS=AVAIL_MIB / 1536
if %JOBS% lss 1 set "JOBS=1"
set /a MAX_JOBS=%NUMBER_OF_PROCESSORS% + 2
if %JOBS% gtr %MAX_JOBS% set "JOBS=%MAX_JOBS%"

:jobs_ready
REM Build; an empty JOBS preserves the previous fallback of bare --parallel.
echo.
REM The nested TrussC core build reads only CMAKE_BUILD_PARALLEL_LEVEL.
if defined JOBS set "CMAKE_BUILD_PARALLEL_LEVEL=%JOBS%"
if defined JOBS (
    echo Building ^(parallel jobs: %JOBS%^)...
) else (
    echo Building...
)
cmake --build . --config MinSizeRel --parallel %JOBS%
if %ERRORLEVEL% neq 0 (
    echo.
    echo ERROR: Build failed!
    echo If this started after installing or upgrading Visual Studio, delete tools\trusscli\build and run build_win.bat again.
    echo.
    pause
    exit /b 1
)

REM An old-layout upgrade restores its .old executable unless tools\bin\trusscli.exe
REM exists after this script returns. Keep a compatibility copy for this run;
REM the next build removes tools\bin normally, even if a locked .old remains.
if defined OLD_LAYOUT_UPGRADE (
    copy /Y "%SOURCE_DIR%\bin\trusscli.exe" "%SCRIPT_DIR%\bin\trusscli.exe" >nul
) else (
    if exist "%SCRIPT_DIR%\bin" rmdir /s /q "%SCRIPT_DIR%\bin" >nul 2>&1
)
if exist "%SCRIPT_DIR%\build" rmdir /s /q "%SCRIPT_DIR%\build" >nul 2>&1
if exist "%SCRIPT_DIR%\trusscli.exe" del /q "%SCRIPT_DIR%\trusscli.exe" >nul 2>&1

REM Add trusscli to the user PATH so it's callable globally from any directory.
REM This mirrors the /usr/local/bin symlink step in the macOS/Linux scripts.
REM No admin needed: this writes the *user* PATH (HKCU\Environment). We use the
REM .NET Environment API via PowerShell instead of setx, because setx silently
REM truncates PATH to 1024 chars.
echo.
set "BIN_DIR=%SOURCE_DIR%\bin"
set "OLD_BIN_DIR=%SCRIPT_DIR%\bin"
REM Replace the old entry in place without another opt-in.
powershell -NoProfile -ExecutionPolicy Bypass -Command "$old = $env:OLD_BIN_DIR; $parts = [Environment]::GetEnvironmentVariable('Path','User') -split ';'; $found = $false; $parts = @($parts | ForEach-Object { if ($_.Trim().Trim([char]34).TrimEnd('\') -ieq $old) { $found = $true; $env:BIN_DIR } else { $_ } }); if ($found) { [Environment]::SetEnvironmentVariable('Path', ($parts -join ';'), 'User'); Write-Host ('  Moved trusscli user PATH entry to: ' + $env:BIN_DIR); exit 10 }"
if %ERRORLEVEL% equ 10 goto path_done
set "INSTALL_PATH="
set /p "INSTALL_PATH=Add trusscli to your PATH (so 'trusscli' works anywhere)? [y/N]: "
if /i not "%INSTALL_PATH%"=="y" goto skip_path
powershell -NoProfile -ExecutionPolicy Bypass -Command "$bin = $env:BIN_DIR; $userPath = [Environment]::GetEnvironmentVariable('Path','User'); if (($userPath -split ';') -contains $bin) { Write-Host '  trusscli is already on your PATH.' } else { $newPath = if ([string]::IsNullOrEmpty($userPath)) { $bin } else { $userPath.TrimEnd(';') + ';' + $bin }; [Environment]::SetEnvironmentVariable('Path', $newPath, 'User'); Write-Host ('  Added to user PATH: ' + $bin); Write-Host '  Open a NEW terminal for the change to take effect.' }"
goto path_done
:skip_path
echo Skipped PATH installation. To add it later, put this on your PATH:
echo   %BIN_DIR%
:path_done

echo.
echo ==========================================
echo   Build completed successfully!
echo ==========================================
echo.
REM Set TC_NO_LAUNCH=1 for non-interactive builds (for example CI).
if not defined TC_NO_LAUNCH (
    echo Launching TrussC Hub...
    start "" "%SOURCE_DIR%\bin\trusscli.exe"
) else (
    REM The unattended PATH prompt may have reached EOF after a successful build.
    exit /b 0
)

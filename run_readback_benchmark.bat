@echo off
setlocal EnableDelayedExpansion

rem Create output directory with timestamp
for /f "tokens=1-3 delims=/ " %%a in ("%date%") do set d=%%c%%a%%b
for /f "tokens=1-2 delims=: " %%a in ("%time%") do set t=%%a%%b
set TIMESTAMP=%d%_%t%
set OUTDIR=benchmark_%TIMESTAMP%
mkdir "%OUTDIR%"

rem Common environment variables
set XFAWA_MESH=1
set XFAWA_NO_VSYNC=1
set XFAWA_PROFILE_FRAME=1
set XFAWA_BENCH_FRAMES=500

rem ---------------------------------------------------
rem Group A – original NONE path (force original with env var)
rem ---------------------------------------------------
set XFAWA_NONE_ORIGINAL=1
call :runTest A
set XFAWA_NONE_ORIGINAL=

rem Wait 60 seconds between groups
timeout /t 60 /nobreak >nul

rem ---------------------------------------------------
rem Group B – default NONE+Blit Resolve path
rem ---------------------------------------------------
call :runTest B

rem After both runs, process logs with PowerShell
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0process_readback.ps1" "%OUTDIR%"

goto :eof

:runTest
set "GROUP=%1"
echo Running test group %GROUP% ...
set "LOGFILE=%OUTDIR%\log_%GROUP%.txt"
set "EXITCODEFILE=%OUTDIR%\exit_%GROUP%.txt"

pushd "%~dp0"
rem Run the benchmark executable (scene_cube_gallery.exe) – adjust if another scene is desired
"bin\scene_cube_gallery.exe" > "%LOGFILE%" 2>&1
rem Capture exit code
> "%EXITCODEFILE%" echo !errorlevel!
popd

echo Test group %GROUP% finished. Exit code saved to %EXITCODEFILE%

exit /b 0

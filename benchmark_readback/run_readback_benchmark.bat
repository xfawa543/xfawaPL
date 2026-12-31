@echo off
setlocal EnableDelayedExpansion

rem -------------------------------------------------------------------
rem Create a timestamped output directory under this script's folder
rem -------------------------------------------------------------------
for /f "tokens=1-3 delims=/ " %%a in ("%date%") do set d=%%c%%a%%b
for /f "tokens=1-2 delims=: " %%a in ("%time%") do set t=%%a%%b
set TIMESTAMP=%d%_%t%
set OUTDIR=%~dp0benchmark_%TIMESTAMP%
mkdir "%OUTDIR%"

rem -------------------------------------------------------------------
rem Common environment variables for both runs
rem -------------------------------------------------------------------
set XFAWA_MESH=1
set XFAWA_NO_VSYNC=1
set XFAWA_PROFILE_FRAME=1
set XFAWA_BENCH_FRAMES=500

rem -------------------------------------------------------------------
rem Group A – original NONE path (force original with env var)
rem -------------------------------------------------------------------
set XFAWA_NONE_ORIGINAL=1
call :runTest A
set XFAWA_NONE_ORIGINAL=

rem Wait 60 seconds between groups
timeout /t 60 /nobreak >nul

rem -------------------------------------------------------------------
rem Group B – default NONE+Blit Resolve path
rem -------------------------------------------------------------------
call :runTest B

rem -------------------------------------------------------------------
rem Group C – MSAA4 path
rem -------------------------------------------------------------------
set XFAWA_MESH_AA=msaa4
call :runTest C
set XFAWA_MESH_AA=

rem -------------------------------------------------------------------
rem -------------------------------------------------------------------
rem Parse the logs and generate CSV / report (pure batch)            
rem -------------------------------------------------------------------

rem Helper to convert a floating‑point ms string to integer thousandths
:toIntThousandsrem   %1 = original string (e.g. 20.423)rem   sets variable %2 to integer (20423)set "orig=%~1"for /f "tokens=1,2 delims=." %%a in ("%orig%") do (
    set "intPart=%%a"
    set "fracPart=%%b"
    if "!fracPart!"=="" set "fracPart=0"    rem pad to 3 digits    if "!fracPart:~2,1!"=="" set "fracPart=!fracPart!0"    if "!fracPart:~1,1!"=="" set "fracPart=!fracPart!00"    set /a "%2=!intPart!*1000+!fracPart!")exit /b

:processGrouprem   %1 = group letter (A or B)set "grp=%~1"set "log=%OUTDIR%\log_!grp!.txt"
set "temp=%OUTDIR%\frames_!grp!.txt"
set "sorted=%OUTDIR%\frames_!grp!_sorted.txt"

if not exist "%log%" (
    echo Log file %log% not found – skipping group %grp% >> "%OUTDIR%\readback_ab_report.txt"
    goto :eof
)

:: extract frame total times> "%temp%" (    for /f "tokens=* delims=" %%L in ('findstr /r "\[Frame\].* total=" "%log%"') do (        for /f "tokens=2 delims==" %%M in ("%%L") do (            set "val=%%M"            call :toIntThousands "!val!" intVal            echo !intVal!        )    )):: sort numerictype "%temp%" | sort /n > "%sorted%":: count framesfor /f %%C in ('find /c /v "" "%sorted%"') do set "cnt=%%C":: sum valuesset /a sum=0for /f %%V in ("%sorted%") do set /a sum+=%%V:: compute average (thousandths)set /a avg=sum/cnt:: compute max (last line)for /f %%L in ("%sorted%") do set "max=%%L":: compute percentiles (positions are 1‑based)set /a p50Pos=(cnt+1)/2set /a p95Pos=cnt*95/100set /a p99Pos=cnt*99/100:: retrieve percentile valuesset "p50="set "p95="set "p99="set "idx=0"for /f %%V in ("%sorted%") do (    set /a idx+=1    if !idx! equ %p50Pos% set "p50=%%V"    if !idx! equ %p95Pos% set "p95=%%V"    if !idx! equ %p99Pos% set "p99=%%V"):: extract other metrics from profiler reportset "avgFPS="set "meshReadback="set "resolve="set "swap="set "other="for /f "tokens=*" %%L in ('findstr /c:"Frame Total:" "%log%"') do (    for /f "tokens=2,4 delims=() " %%F in ("%%L") do (        set "avgFPS=%%G"        set "avgMs=%%F"    ))for /f "tokens=*" %%L in ('findstr /c:"Mesh Readback:" "%log%"') do (    for /f "tokens=2" %%F in ("%%L") do set "meshReadback=%%F")for /f "tokens=*" %%L in ('findstr /c:"MSAA Resolve:" "%log%"') do (    for /f "tokens=2" %%F in ("%%L") do set "resolve=%%F")for /f "tokens=*" %%L in ('findstr /c:"SwapBuffers:" "%log%"') do (    for /f "tokens=2" %%F in ("%%L") do set "swap=%%F")for /f "tokens=*" %%L in ('findstr /c:"Other (overhead):" "%log%"') do (    for /f "tokens=2" %%F in ("%%L") do set "other=%%F")
:: extract additional metrics from profiler report
set "meshDraw="
set "meshBlit="
set "presentUpload="
set "presentQuad="
set "presentFlush="
for /f "tokens=*" %%L in ('findstr /c:"Mesh Draw:" "%log%"') do (
    for /f "tokens=2" %%F in ("%%L") do set "meshDraw=%%F"
)
for /f "tokens=*" %%L in ('findstr /c:"Mesh Blit:" "%log%"') do (
    for /f "tokens=2" %%F in ("%%L") do set "meshBlit=%%F"
)
for /f "tokens=*" %%L in ('findstr /c:"Present Upload:" "%log%"') do (
    for /f "tokens=2" %%F in ("%%L") do set "presentUpload=%%F"
)
for /f "tokens=*" %%L in ('findstr /c:"Quad draw:" "%log%"') do (
    for /f "tokens=2" %%F in ("%%L") do set "presentQuad=%%F"
)
for /f "tokens=*" %%L in ('findstr /c:"glFlush:" "%log%"') do (
    for /f "tokens=2" %%F in ("%%L") do set "presentFlush=%%F"
)

:: read exit code
set "exitCode=0"
set "exitFile=%OUTDIR%\exit_!grp!.txt"
if exist "%exitFile%" set /p exitCode=<"%exitFile%"

:: write CSV line
set "csvLine=!grp!,!avgFPS!,!avgMs!,!p50!,!p95!,!p99!,!max!,!swap!,!other!,!meshReadback!,!resolve!,!meshDraw!,!meshBlit!,!presentUpload!,!presentQuad!,!presentFlush!,!exitCode!"
>> "%OUTDIR%\readback_ab_summary.csv" echo !csvLine!:: append to human report>> "%OUTDIR%\readback_ab_report.txt" echo === Group !grp! ===>> "%OUTDIR%\readback_ab_report.txt" echo Average FPS: !avgFPS!>> "%OUTDIR%\readback_ab_report.txt" echo Average frame time (ms): !avgMs!>> "%OUTDIR%\readback_ab_report.txt" echo Percentiles (ms): P50=!p50! P95=!p95! P99=!p99! Max=!max!>> "%OUTDIR%\readback_ab_report.txt" echo Mesh Readback avg (ms): !meshReadback!
>> "%OUTDIR%\readback_ab_report.txt" echo Mesh Draw avg (ms): !meshDraw!
>> "%OUTDIR%\readback_ab_report.txt" echo Mesh Blit avg (ms): !meshBlit!
>> "%OUTDIR%\readback_ab_report.txt" echo Present Upload avg (ms): !presentUpload!
>> "%OUTDIR%\readback_ab_report.txt" echo Present Quad draw avg (ms): !presentQuad!
>> "%OUTDIR%\readback_ab_report.txt" echo Present Flush avg (ms): !presentFlush!>> "%OUTDIR%\readback_ab_report.txt" echo Resolve (blit) avg (ms): !resolve!>> "%OUTDIR%\readback_ab_report.txt" echo SwapBuffers avg (ms): !swap!>> "%OUTDIR%\readback_ab_report.txt" echo Other overhead avg (ms): !other!>> "%OUTDIR%\readback_ab_report.txt" echo Exit code: !exitCode!>> "%OUTDIR%\readback_ab_report.txt" echo. goto :eof

rem -------------------------------------------------------------------
rem Main processing after both runs
rem -------------------------------------------------------------------
rem Create CSV header
set "header=Group,AvgFPS,AvgFrameMs,P50,P95,P99,Max,SwapAvg,OtherAvg,MeshReadbackAvg,ResolveAvg,MeshDrawAvg,MeshBlitAvg,PresentUploadAvg,PresentQuadAvg,PresentFlushAvg,ExitCode"> "%OUTDIR%\readback_ab_summary.csv" echo %header%:: process group A then Bcall :processGroup A
call :processGroup B
call :processGroup Crem final messagesecho Benchmark completed. CSV saved to %OUTDIR%\readback_ab_summary.csvecho Report saved to %OUTDIR%\readback_ab_report.txtgoto :eof

:runTest
set "GROUP=%1"

echo Running test group %GROUP% ...
set "LOGFILE=%OUTDIR%\log_%GROUP%.txt"
set "EXITCODEFILE=%OUTDIR%\exit_%GROUP%.txt"

rem Determine the project root (parent of this script's folder)
set "PROJECT_ROOT=%~dp0..\"
pushd "%PROJECT_ROOT%"
rem Adjust the executable if you want a different scene
"%PROJECT_ROOT%bin\scene_cube_gallery.exe" > "%LOGFILE%" 2>&1
rem Capture exit code
> "%EXITCODEFILE%" echo !errorlevel!
popd

echo Test group %GROUP% finished. Exit code saved to %EXITCODEFILE%
exit /b 0

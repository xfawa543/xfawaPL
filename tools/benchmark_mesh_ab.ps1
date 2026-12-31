# benchmark_mesh_ab.ps1 — pure-mesh A/B performance benchmark (stage 1).
#
# Compares the xgraphics mesh pipeline (compiled .xf programs) against the
# native OpenGL reference renderer (native_mesh_ref.exe) on box-only scenes
# (8 / 128 / 4096 cubes) at a verified 1280x720 client, AA=none, no VSync.
#
# Per run: independent timestamped directory, stdout/stderr logs, per-frame
# CSV (XFAWA_FRAME_TIMES_CSV for xgraphics; native writes the same format),
# one BMP capture (pass 1), process CPU time via Get-Process TotalProcessorTime
# deltas, machine-readable summary.json. Exit code reflects the result.
#
# Sampling is frame-count based (the runtime's only auto-exit mechanism):
# warmup = first 600 frames (discarded), sampling = next 1800 frames.
# Actual wall time per run varies with FPS and is recorded from the CSV
# wall_ms column.

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$OutputRoot = "",
    [int]$Passes = 3,
    [int]$Frames = 2400,
    [int]$Warmup = 600,
    [int]$TimeoutSec = 300,
    [string]$Scales = '8,128,4096'
)

$ErrorActionPreference = 'Stop'
if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\mesh_ab' }

Add-Type -AssemblyName System.Drawing

$script:Checks = New-Object System.Collections.Generic.List[object]
$script:Failed = $false
function Add-Check($id, $status, $detail) {
    $script:Checks.Add([pscustomobject]@{ check = $id; status = $status; detail = "$detail" })
    Write-Output "[mesh-ab] $status  $id  $detail"
    if ($status -eq 'FAIL') { $script:Failed = $true }
}
function Write-Info($msg) { Write-Output "[mesh-ab] $msg" }

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"
$runStart = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'

$logicalProcs = $env:NUMBER_OF_PROCESSORS
$sceneDir = Join-Path $RepoRoot 'test_results\mesh_ab_scenes'
$xgExe  = @{ '8' = (Join-Path $sceneDir 'mesh8.exe'); '128' = (Join-Path $sceneDir 'mesh128.exe'); '4096' = (Join-Path $sceneDir 'stress_4096.exe') }
$sceneXf = @{ '8' = (Join-Path $sceneDir 'mesh8.xf'); '128' = (Join-Path $sceneDir 'mesh128.xf'); '4096' = (Join-Path $sceneDir 'stress_4096.xf') }
# NOTE: test_results\stress_128.xf actually contains 65536 boxes (misleading
# name; verified by count). mesh128.xf is a true 128-box scene generated from
# stress_4096.xf's first 128 boxes.
$nativeExe = Join-Path $RepoRoot 'build\Release\native_mesh_ref.exe'

# ---- preflight ----
foreach ($k in '8','128','4096') {
    if (-not (Test-Path $xgExe[$k])) { Add-Check 'preflight' 'FAIL' "missing $($xgExe[$k])" }
}
if (-not (Test-Path $nativeExe)) { Add-Check 'preflight' 'FAIL' "missing $nativeExe" }

function Analyze-Csv([string]$path, [int]$warmup) {
    if (-not (Test-Path $path)) { return $null }
    $rows = Import-Csv $path
    $sampled = @($rows | Where-Object { [long]$_.seq -ge $warmup } | ForEach-Object { [double]$_.frame_ms })
    if ($sampled.Count -lt 50) { return $null }
    $sorted = $sampled | Sort-Object
    $n = $sorted.Count
    $wall0 = [double]($rows | Select-Object -First 1).wall_ms
    $wall1 = [double]($rows | Select-Object -Last 1).wall_ms
    return [pscustomobject]@{
        samples  = $n
        avgMs    = [Math]::Round(($sampled | Measure-Object -Average).Average, 4)
        p50Ms    = [Math]::Round($sorted[[int][Math]::Floor($n * 0.50)], 4)
        p95Ms    = [Math]::Round($sorted[[int][Math]::Floor($n * 0.95)], 4)
        p99Ms    = [Math]::Round($sorted[[int][Math]::Floor($n * 0.99)], 4)
        maxMs    = [Math]::Round(($sampled | Measure-Object -Maximum).Maximum, 4)
        minMs    = [Math]::Round(($sampled | Measure-Object -Minimum).Minimum, 4)
        avgFps   = [Math]::Round(1000.0 / (($sampled | Measure-Object -Average).Average), 2)
        wallSec  = [Math]::Round(($wall1 - $wall0) / 1000.0, 2)
    }
}

$impls = @(
    @{ id = 'xg';              label = 'xgraphics (default present path)' },
    @{ id = 'native_merged';   label = 'native OpenGL, batched (1 VBO, 1 draw)' },
    @{ id = 'native_percube';  label = 'native OpenGL, per-cube draw' }
)

$results = New-Object System.Collections.Generic.List[object]
$captures = New-Object System.Collections.Generic.List[object]

if (-not $script:Failed) {
$scaleList = $Scales -split "," | ForEach-Object { $_.Trim() }
    foreach ($scale in $scaleList) {
        foreach ($impl in $impls) {
            for ($pass = 1; $pass -le $Passes; $pass++) {
                $tag = "$($impl.id)_s$scale" + "_p$pass"
                $outCsv = Join-Path $runRoot "$tag`_frames.csv"
                $stdout = Join-Path $runRoot "$tag`_stdout.log"
                $stderr = Join-Path $runRoot "$tag`_stderr.log"

                # Fresh env per run.
                $env:XFAWA_MESH_RES   = '4'
                $env:XFAWA_MESH_AA    = 'none'
                $env:XFAWA_NO_VSYNC   = '1'
                $env:XFAWA_WINDOW     = '1280x720'
                Remove-Item Env:XFAWA_PROFILE_FRAME -ErrorAction SilentlyContinue
                Remove-Item Env:XFAWA_SHOW_FPS -ErrorAction SilentlyContinue
                Remove-Item Env:XFAWA_MESH_SYNC -ErrorAction SilentlyContinue
                Remove-Item Env:XFAWA_PRESENT_FILTER -ErrorAction SilentlyContinue
                $absCsv = $outCsv
                if ($impl.id -eq 'xg') {
                    $env:XFAWA_FRAME_TIMES_CSV = $absCsv
                    $env:XFAWA_BENCH_FRAMES = "$Frames"
                    Remove-Item Env:XFAWA_SAVE_FRAME -ErrorAction SilentlyContinue
                    Remove-Item Env:XFAWA_SAVE_TAG -ErrorAction SilentlyContinue
                    if ($pass -eq 1) {
                        $env:XFAWA_SAVE_FRAME = '1200'
                        $env:XFAWA_SAVE_TAG   = "xg_s$scale"
                    }
                    $exePath = $xgExe[$scale]
                    $argList = @()
                } else {
                    Remove-Item Env:XFAWA_FRAME_TIMES_CSV -ErrorAction SilentlyContinue
                    Remove-Item Env:XFAWA_BENCH_FRAMES -ErrorAction SilentlyContinue
                    if ($pass -eq 1) { $env:XFAWA_SAVE_FRAME = '1200'; $env:XFAWA_SAVE_TAG = "native_s$scale" }
                    else { Remove-Item Env:XFAWA_SAVE_FRAME -ErrorAction SilentlyContinue; Remove-Item Env:XFAWA_SAVE_TAG -ErrorAction SilentlyContinue }
                    $exePath = $nativeExe
                    $mode = if ($impl.id -eq 'native_percube') { 'percube' } else { 'merged' }
                    $argList = @($sceneXf[$scale], "$Frames", $absCsv, $mode, "$Warmup")
                }

                $stdoutLog = Join-Path $runRoot "$tag`_stdout.log"
                $stderrLog = Join-Path $runRoot "$tag`_stderr.log"
                $psiCwd = $runRoot
                $proc = Start-Process -FilePath $exePath -ArgumentList $argList -WorkingDirectory $psiCwd -PassThru `
                     -RedirectStandardOutput $stdoutLog -RedirectStandardError $stderrLog
                $null = $proc.Handle
                $cpuBefore = $proc.TotalProcessorTime.TotalMilliseconds
                $wallBefore = [DateTime]::UtcNow
                $exited = $proc.WaitForExit($TimeoutSec * 1000)
                if (-not $exited) {
                    try { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue } catch {}
                    Add-Check $tag 'FAIL' "TIMEOUT after ${TimeoutSec}s"
                    $results.Add([pscustomobject]@{ impl = $impl.id; scale = $scale; pass = $pass; status = 'TIMEOUT'; csv = $outCsv })
                    Start-Sleep -Milliseconds 800
                    continue
                }
                $cpuAfter = $proc.TotalProcessorTime.TotalMilliseconds
                $wallAfter = [DateTime]::UtcNow
                $exitCode = $proc.ExitCode

                $m = Analyze-Csv $outCsv $Warmup
                $cpuPct = if ($exited -and $m) {
                    [Math]::Round((($cpuAfter - $cpuBefore) / ($wallAfter - $wallBefore).TotalMilliseconds) * 100.0 / $logicalProcs, 1)
                } else { $null }
                if ($m) {
                    $results.Add([pscustomobject]@{
                        impl = $impl.id; scale = $scale; pass = $pass; status = 'OK'; exitCode = $exitCode
                        samples = $m.samples; avgMs = $m.avgMs; p50Ms = $m.p50Ms; p95Ms = $m.p95Ms; p99Ms = $m.p99Ms
                        maxMs = $m.maxMs; minMs = $m.minMs; avgFps = $m.avgFps; wallSec = $m.wallSec
                        cpuPct = $cpuPct; csv = $outCsv
                    })
                    Write-Info ("{0,-16} s{1,-4} p{2}  avg {3,8:F3} ms  p50 {4,8:F3}  p95 {5,8:F3}  fps {6,7:F1}  cpu {7,5:F1}%" -f $impl.id, $scale, $pass, $m.avgMs, $m.p50Ms, $m.p95Ms, $m.avgFps, $cpuPct)
                } else {
                    Add-Check $tag 'FAIL' "no usable CSV data (exit=$exitCode)"
                    $results.Add([pscustomobject]@{ impl = $impl.id; scale = $scale; pass = $pass; status = 'NO_DATA'; exitCode = $exitCode; csv = $outCsv })
                }
                Start-Sleep -Milliseconds 800
            }
            # Register capture BMP produced in pass 1.
            $capName = if ($impl.id -eq 'xg') { "xg_s$scale`_1200.bmp" } else { "native_s$scale`_1200.bmp" }
            $capPath = Join-Path $runRoot $capName
            $captures.Add([pscustomobject]@{ impl = $impl.id; scale = $scale; file = $capPath; exists = (Test-Path $capPath) })
        }
    }
} else {
    foreach ($k in '8','128','4096') { Add-Check "preflight_$k" 'NOT_VERIFIED' 'preflight failed' }
}

# ---- summary ----
$okRows = @($results | Where-Object { $_.status -eq 'OK' })
$summary = [pscustomobject]@{
    test = 'mesh_ab_stage1'
    startedAt = $runStart
    finishedAt = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
    config = [pscustomobject]@{
        client = '1280x720 (XFAWA_WINDOW, verified WS_POPUP path)'
        meshRes = 'XFAWA_MESH_RES=4 (internal 1280x720, verified)'
        aa = 'XFAWA_MESH_AA=none (explicit; unset defaults to XAA)'
        vsync = 'XFAWA_NO_VSYNC=1 (wglSwapIntervalEXT(0) verified both sides)'
        sampling = "frame-count based: warmup=$Warmup frames discarded, next $($Frames - $Warmup) frames analyzed"
        logicalProcessors = $logicalProcs
        cpuMetric = 'process TotalProcessorTime delta / wall delta / logicalProcs (avg % over whole run)'
    }
    captures = $captures
    runs = $results
    checks = $script:Checks
}
# Per-impl/scale aggregates.
$agg = @()
foreach ($impl in $impls) {
    foreach ($scale in $scaleList) {
        $rows = @($okRows | Where-Object { $_.impl -eq $impl.id -and $_.scale -eq $scale })
        if ($rows.Count -gt 0) {
            $avg = [Math]::Round((($rows | Measure-Object avgMs -Average).Average), 4)
            $best = ($rows | Measure-Object avgMs -Minimum).Minimum
            $agg += [pscustomobject]@{
                impl = $impl.id; scale = $scale; passes = $rows.Count
                avgMsAcrossPasses = $avg
                bestPassAvgMs = [Math]::Round($best, 4)
                avgFpsAtAvg = [Math]::Round(1000.0 / $avg, 2)
                cpuPctAvg = [Math]::Round((($rows | Where-Object { $null -ne $_.cpuPct }) | Measure-Object cpuPct -Average).Average, 1)
            }
        }
    }
}
$summary | Add-Member -NotePropertyName aggregates -NotePropertyValue $agg
$json = $summary | ConvertTo-Json -Depth 6
[IO.File]::WriteAllText((Join-Path $runRoot 'summary.json'), $json)

Write-Info '=== aggregates (avg across passes) ==='
$agg | ForEach-Object { Write-Info ("{0,-16} s{1,-5} passes={2} avgMs={3} bestMs={4} fps={5} cpu%={6}" -f $_.impl, $_.scale, $_.passes, $_.avgMsAcrossPasses, $_.bestPassAvgMs, $_.avgFpsAtAvg, $_.cpuPctAvg) }
Write-Info "artifacts: $runRoot"
$result = if ($script:Failed) { 'FAILED' } elseif ($okRows.Count -lt ($Passes * 3 * $scaleList.Count)) { 'INCONCLUSIVE' } else { 'PASSED' }
Write-Info "RESULT: $result"
[IO.File]::WriteAllText((Join-Path $runRoot 'RESULT.txt'), $result)
if ($result -eq 'PASSED') { exit 0 } else { exit 1 }

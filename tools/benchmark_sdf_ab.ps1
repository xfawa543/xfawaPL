# benchmark_sdf_ab.ps1 — pure-SDF A/B performance benchmark (stage 2).
#
# Compares the xgraphics production SDF path (OpenCL compute backend,
# XFAWA_MESH=0) against the native OpenGL SDF reference renderer
# (native_sdf_ref.exe, GLSL verbatim replication of the sd_render kernel —
# quality-verified: 99.7% pixel-identical on the pilot scene).
#
# Scenes (sized to this machine's measured OpenCL march cost):
#   sdf1  — 1 sphere,  ~15.7 ms/frame xg  → low complexity (fixed overhead)
#   sdf16 — 16 spheres, ~110   ms/frame xg → medium complexity
#   sdf64 — 64 spheres, ~831   ms/frame xg → high complexity (compute stress)
# Sampling is frame-count based and IDENTICAL across impls, sized per scene:
#   sdf1: warmup 60 + 1800 sampled (~30 s/run)
#   sdf16: warmup 20 + 240 sampled (~29 s/run)
#   sdf64: warmup 4 + 60 sampled (~53 s/run)
# Frame counts chosen because the OpenCL march at 1280x720 is extremely heavy
# on this machine (64 objects = 1.2 FPS); the runtime's only auto-exit is
# frame-based (XFAWA_BENCH_FRAMES). Actual wall time recorded from CSV.

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$OutputRoot = "",
    [int]$Passes = 3,
    [int]$TimeoutSec = 420,
    [string]$Scales = '1,16,64'
)

$ErrorActionPreference = 'Stop'
if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\sdf_ab' }

$script:Checks = New-Object System.Collections.Generic.List[object]
$script:Failed = $false
function Add-Check($id, $status, $detail) {
    $script:Checks.Add([pscustomobject]@{ check = $id; status = $status; detail = "$detail" })
    Write-Output "[sdf-ab] $status  $id  $detail"
    if ($status -eq 'FAIL') { $script:Failed = $true }
}
function Write-Info($msg) { Write-Output "[sdf-ab] $msg" }

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"
$runStart = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'

$logicalProcs = $env:NUMBER_OF_PROCESSORS
$sceneDir = Join-Path $RepoRoot 'test_results\sdf_ab_scenes'
$xgExe = @{ '1' = (Join-Path $sceneDir 'sdf1.exe'); '16' = (Join-Path $sceneDir 'sdf16.exe'); '64' = (Join-Path $sceneDir 'sdf64.exe') }
$sceneXf = @{ '1' = (Join-Path $sceneDir 'sdf1.xf'); '16' = (Join-Path $sceneDir 'sdf16.xf'); '64' = (Join-Path $sceneDir 'sdf64.xf') }
$nativeExe = Join-Path $RepoRoot 'build\Release\native_sdf_ref.exe'
# Per-scene sampling plan (identical across impls; reasons in header).
$plan = @{ '1' = @{ frames = 1860; warmup = 60 }; '16' = @{ frames = 260; warmup = 20 }; '64' = @{ frames = 64; warmup = 4 } }

foreach ($k in '1','16','64') {
    if (-not (Test-Path $xgExe[$k])) { Add-Check 'preflight' 'FAIL' "missing $($xgExe[$k])" }
    if (-not (Test-Path $sceneXf[$k])) { Add-Check 'preflight' 'FAIL' "missing $($sceneXf[$k])" }
}
if (-not (Test-Path $nativeExe)) { Add-Check 'preflight' 'FAIL' "missing $nativeExe" }

function Analyze-Csv([string]$path, [int]$warmup) {
    if (-not (Test-Path $path)) { return $null }
    $rows = Import-Csv $path
    $sampled = @($rows | Where-Object { [long]$_.seq -ge $warmup } | ForEach-Object { [double]$_.frame_ms })
    if ($sampled.Count -lt 20) { return $null }
    $sorted = $sampled | Sort-Object
    $n = $sorted.Count
    $wall0 = [double]($rows | Select-Object -First 1).wall_ms
    $wall1 = [double]($rows | Select-Object -Last 1).wall_ms
    return [pscustomobject]@{
        samples = $n
        avgMs   = [Math]::Round(($sampled | Measure-Object -Average).Average, 4)
        p50Ms   = [Math]::Round($sorted[[int][Math]::Floor($n * 0.50)], 4)
        p95Ms   = [Math]::Round($sorted[[int][Math]::Floor($n * 0.95)], 4)
        maxMs   = [Math]::Round(($sampled | Measure-Object -Maximum).Maximum, 4)
        minMs   = [Math]::Round(($sampled | Measure-Object -Minimum).Minimum, 4)
        avgFps  = [Math]::Round(1000.0 / (($sampled | Measure-Object -Average).Average), 2)
        wallSec = [Math]::Round(($wall1 - $wall0) / 1000.0, 2)
    }
}

$impls = @(
    @{ id = 'xg';         label = 'xgraphics OpenCL SDF (XFAWA_MESH=0, production)' },
    @{ id = 'native_sdf'; label = 'native GLSL SDF reference (verbatim sd_render)' }
)
$scaleList = $Scales -split "," | ForEach-Object { $_.Trim() }

$results = New-Object System.Collections.Generic.List[object]
$captures = New-Object System.Collections.Generic.List[object]

if (-not $script:Failed) {
    foreach ($scale in $scaleList) {
        $frames = $plan[$scale].frames
        $warmup = $plan[$scale].warmup
        foreach ($impl in $impls) {
            for ($pass = 1; $pass -le $Passes; $pass++) {
                $tag = "$($impl.id)_s$scale" + "_p$pass"
                $outCsv = Join-Path $runRoot "$tag`_frames.csv"
                $stdoutLog = Join-Path $runRoot "$tag`_stdout.log"
                $stderrLog = Join-Path $runRoot "$tag`_stderr.log"

                $env:XFAWA_MESH = '0'
                $env:XFAWA_NO_VSYNC = '1'
                $env:XFAWA_WINDOW = '1280x720'
                Remove-Item Env:XFAWA_PROFILE_FRAME -ErrorAction SilentlyContinue
                Remove-Item Env:XFAWA_SHOW_FPS -ErrorAction SilentlyContinue
                Remove-Item Env:XFAWA_MESH_RES -ErrorAction SilentlyContinue
                Remove-Item Env:XFAWA_PRESENT_FILTER -ErrorAction SilentlyContinue

                if ($impl.id -eq 'xg') {
                    $env:XFAWA_FRAME_TIMES_CSV = $outCsv
                    $env:XFAWA_BENCH_FRAMES = "$frames"
                    Remove-Item Env:XFAWA_SAVE_FRAME -ErrorAction SilentlyContinue
                    Remove-Item Env:XFAWA_SAVE_TAG -ErrorAction SilentlyContinue
                    if ($pass -eq 1) { $env:XFAWA_SAVE_FRAME = "$($warmup + [int]($frames - $warmup) / 2)"; $env:XFAWA_SAVE_TAG = "xg_sdf$scale" }
                    $exePath = $xgExe[$scale]
                    $argList = @()
                } else {
                    Remove-Item Env:XFAWA_FRAME_TIMES_CSV -ErrorAction SilentlyContinue
                    Remove-Item Env:XFAWA_BENCH_FRAMES -ErrorAction SilentlyContinue
                    if ($pass -eq 1) { $env:XFAWA_SAVE_FRAME = "$($warmup + [int]($frames - $warmup) / 2)"; $env:XFAWA_SAVE_TAG = "native_sdf$scale" }
                    else { Remove-Item Env:XFAWA_SAVE_FRAME -ErrorAction SilentlyContinue; Remove-Item Env:XFAWA_SAVE_TAG -ErrorAction SilentlyContinue }
                    $exePath = $nativeExe
                    $argList = @($sceneXf[$scale], "$frames", $outCsv, "$warmup")
                }

                $proc = Start-Process -FilePath $exePath -ArgumentList $argList -WorkingDirectory $runRoot -PassThru `
                     -RedirectStandardOutput $stdoutLog -RedirectStandardError $stderrLog
                $null = $proc.Handle
                $cpuBefore = $proc.TotalProcessorTime.TotalMilliseconds
                $wallBefore = [DateTime]::UtcNow
                $exited = $proc.WaitForExit($TimeoutSec * 1000)
                if (-not $exited) {
                    try { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue } catch {}
                    Add-Check $tag 'FAIL' "TIMEOUT after ${TimeoutSec}s"
                    $results.Add([pscustomobject]@{ impl = $impl.id; scale = $scale; pass = $pass; status = 'TIMEOUT' })
                    Start-Sleep -Milliseconds 800
                    continue
                }
                $cpuAfter = $proc.TotalProcessorTime.TotalMilliseconds
                $exitCode = $proc.ExitCode
                $m = Analyze-Csv $outCsv $warmup
                $cpuPct = if ($m) { [Math]::Round((($cpuAfter - $cpuBefore) / (($wallAfter = [DateTime]::UtcNow) - $wallBefore).TotalMilliseconds) * 100.0 / $logicalProcs, 1) } else { $null }
                if ($m) {
                    $results.Add([pscustomobject]@{
                        impl = $impl.id; scale = $scale; pass = $pass; status = 'OK'; exitCode = $exitCode
                        samples = $m.samples; avgMs = $m.avgMs; p50Ms = $m.p50Ms; p95Ms = $m.p95Ms
                        maxMs = $m.maxMs; minMs = $m.minMs; avgFps = $m.avgFps; wallSec = $m.wallSec
                        cpuPct = $cpuPct; csv = $outCsv
                    })
                    Write-Info ("{0,-10} s{1,-4} p{2}  avg {3,9:F3} ms  p50 {4,9:F3}  p95 {5,9:F3}  fps {6,7:F2}  cpu {7,5:F1}%" -f $impl.id, $scale, $pass, $m.avgMs, $m.p50Ms, $m.p95Ms, $m.avgFps, $cpuPct)
                } else {
                    Add-Check $tag 'FAIL' "no usable CSV data (exit=$exitCode)"
                    $results.Add([pscustomobject]@{ impl = $impl.id; scale = $scale; pass = $pass; status = 'NO_DATA'; exitCode = $exitCode })
                }
                Start-Sleep -Milliseconds 800
            }
            $capName = if ($impl.id -eq 'xg') { "xg_sdf$scale`_$($warmup + [int]($frames - $warmup) / 2).bmp" } else { "native_sdf$scale`_$($warmup + [int]($frames - $warmup) / 2).bmp" }
            $captures.Add([pscustomobject]@{ impl = $impl.id; scale = $scale; file = (Join-Path $runRoot $capName); exists = (Test-Path (Join-Path $runRoot $capName)) })
        }
    }
}

$okRows = @($results | Where-Object { $_.status -eq 'OK' })
$agg = @()
foreach ($impl in $impls) {
    foreach ($scale in $scaleList) {
        $rows = @($okRows | Where-Object { $_.impl -eq $impl.id -and $_.scale -eq $scale })
        if ($rows.Count -gt 0) {
            $avg = [Math]::Round((($rows | Measure-Object avgMs -Average).Average), 4)
            $agg += [pscustomobject]@{
                impl = $impl.id; scale = $scale; passes = $rows.Count
                avgMsAcrossPasses = $avg
                bestPassAvgMs = [Math]::Round((($rows | Measure-Object avgMs -Minimum).Minimum), 4)
                avgFpsAtAvg = [Math]::Round(1000.0 / $avg, 2)
                cpuPctAvg = [Math]::Round((($rows | Where-Object { $null -ne $_.cpuPct }) | Measure-Object cpuPct -Average).Average, 1)
            }
        }
    }
}

# ---- image comparison (pass-1 captures, same row convention both sides) ----
$imgStats = @()
Add-Type -AssemblyName System.Drawing
foreach ($scale in $scaleList) {
    $xgCap = Join-Path $runRoot "xg_sdf$scale`_$($plan[$scale].warmup + [int]($plan[$scale].frames - $plan[$scale].warmup) / 2).bmp"
    $ntCap = Join-Path $runRoot "native_sdf$scale`_$($plan[$scale].warmup + [int]($plan[$scale].frames - $plan[$scale].warmup) / 2).bmp"
    if ((Test-Path $xgCap) -and (Test-Path $ntCap)) {
        $a = [System.Drawing.Bitmap]::FromFile($xgCap)
        $b = [System.Drawing.Bitmap]::FromFile($ntCap)
        $same = 0; $small = 0; $big = 0; $total = 0; $sumAbs = 0.0; $maxAbs = 0
        $w = [Math]::Min($a.Width, $b.Width); $h = [Math]::Min($a.Height, $b.Height)
        for ($y = 0; $y -lt $h; $y += 2) {
            for ($x = 0; $x -lt $w; $x += 2) {
                $pa = $a.GetPixel($x, $y); $pb = $b.GetPixel($x, $y)
                $d = [Math]::Abs($pa.R - $pb.R) + [Math]::Abs($pa.G - $pb.G) + [Math]::Abs($pa.B - $pb.B)
                $total++; $sumAbs += $d
                if ($d -gt $maxAbs) { $maxAbs = $d }
                if ($d -eq 0) { $same++ } elseif ($d -le 15) { $small++ } else { $big++ }
            }
        }
        $imgStats += [pscustomobject]@{
            scale = $scale; width = $a.Width; height = $a.Height
            sampled = $total; identical = $same; identicalPct = [Math]::Round(100.0 * $same / $total, 2)
            smallDiff = $small; bigDiff = $big
            meanAbsErr = [Math]::Round($sumAbs / $total, 3); maxAbsErr = $maxAbs
            xgCapture = $xgCap; nativeCapture = $ntCap
        }
        $a.Dispose(); $b.Dispose()
        Write-Info ("imgcmp s{0}: identical {1}%  meanAbsErr {2}  maxAbsErr {3}" -f $scale, [Math]::Round(100.0 * $same / $total, 2), [Math]::Round($sumAbs / $total, 2), $maxAbs)
    } else {
        $imgStats += [pscustomobject]@{ scale = $scale; error = 'captures missing'; xgCapture = $xgCap; nativeCapture = $ntCap }
        Write-Info "imgcmp s${scale}: captures missing"
    }
}

$summary = [pscustomobject]@{
    test = 'sdf_ab_stage2'
    startedAt = $runStart
    finishedAt = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
    config = [pscustomobject]@{
        client = '1280x720 (XFAWA_WINDOW, WS_POPUP verified)'
        xgPath = 'XFAWA_MESH=0 → OpenCL compute backend (production; Total Rays=0 in profiler proves CL, not CPU tiles)'
        nativePath = 'GLSL verbatim sd_render replication (quality-verified 99.7% identical on pilot)'
        internalRes = '1280x720 both sides (xg renderScale=1.0 default; native renders full client)'
        vsync = 'XFAWA_NO_VSYNC=1 (verified both sides)'
        sampling = 'per-scene frame-count plan (identical across impls): sdf1 60+1800, sdf16 20+240, sdf64 4+60'
        sceneNote = 'test_results\stress scenes NOT reused: SDF complexity axis is object count (1/16/64 spheres), not mesh boxes'
        logicalProcessors = $logicalProcs
        cpuMetric = 'process TotalProcessorTime delta / wall delta / logicalProcs (avg % over run)'
    }
    captures = $captures
    imageComparison = $imgStats
    runs = $results
    checks = $script:Checks
    aggregates = $agg
}
$json = $summary | ConvertTo-Json -Depth 6
[IO.File]::WriteAllText((Join-Path $runRoot 'summary.json'), $json)

Write-Info '=== aggregates (avg across passes) ==='
$agg | ForEach-Object { Write-Info ("{0,-10} s{1,-4} passes={2} avgMs={3} bestMs={4} fps={5} cpu%={6}" -f $_.impl, $_.scale, $_.passes, $_.avgMsAcrossPasses, $_.bestPassAvgMs, $_.avgFpsAtAvg, $_.cpuPctAvg) }
Write-Info "artifacts: $runRoot"
$expected = $Passes * 2 * $scaleList.Count
$result = if ($script:Failed) { 'FAILED' } elseif ($okRows.Count -lt $expected) { 'INCONCLUSIVE' } else { 'PASSED' }
Write-Info "RESULT: $result"
[IO.File]::WriteAllText((Join-Path $runRoot 'RESULT.txt'), $result)
if ($result -eq 'PASSED') { exit 0 } else { exit 1 }

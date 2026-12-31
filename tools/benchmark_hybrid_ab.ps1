# benchmark_hybrid_ab.ps1 — hybrid Mesh+SDF A/B performance benchmark (stage 3).
#
# Compares the xgraphics production hybrid path (mesh pipeline: SDF objects
# extracted to chunk meshes via DualContouring + analytic box cubes, one GL
# depth buffer, readback→DIB→GDI→upload→quad→swap present) against the native
# OpenGL hybrid reference (native_hybrid_ref.exe) which REUSES the runtime's
# inline extraction components for bit-identical geometry, then draws directly
# with the same fixed-function state.
#
# Scenes (hybrid_ab_scenes, static camera, all objects in frustum):
#   h1 — 8 boxes + 8 spheres  (2 chunks, 432 tris)  → fixed cost
#   h2 — 64 boxes + 64 spheres (8 chunks, 4374 tris) → medium
#   h3 — 256 boxes + 256 spheres (18 chunks, 17496 tris) → high
# Sampling: 600 warmup + 1800 sampled frames per pass (frame-count based;
# the runtime's only auto-exit mechanism), identical across impls.
# Extraction happens on the first frame (runtime) / at startup (native) —
# outside the sampling window on both sides; one-time cost reported separately.

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$OutputRoot = "",
    [int]$Passes = 3,
    [int]$Frames = 2400,
    [int]$Warmup = 600,
    [int]$TimeoutSec = 300,
    [string]$Scales = 'h1,h2,h3'
)

$ErrorActionPreference = 'Stop'
if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\hybrid_ab' }

$script:Checks = New-Object System.Collections.Generic.List[object]
$script:Failed = $false
function Add-Check($id, $status, $detail) {
    $script:Checks.Add([pscustomobject]@{ check = $id; status = $status; detail = "$detail" })
    Write-Output "[hyb-ab] $status  $id  $detail"
    if ($status -eq 'FAIL') { $script:Failed = $true }
}
function Write-Info($msg) { Write-Output "[hyb-ab] $msg" }

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"
$runStart = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
$logicalProcs = $env:NUMBER_OF_PROCESSORS

$sceneDir = Join-Path $RepoRoot 'test_results\hybrid_ab_scenes'
$xgExe = @{ 'h1' = (Join-Path $sceneDir 'hybrid_h1.exe'); 'h2' = (Join-Path $sceneDir 'hybrid_h2.exe'); 'h3' = (Join-Path $sceneDir 'hybrid_h3.exe') }
$sceneXf = @{ 'h1' = (Join-Path $sceneDir 'hybrid_h1.xf'); 'h2' = (Join-Path $sceneDir 'hybrid_h2.xf'); 'h3' = (Join-Path $sceneDir 'hybrid_h3.xf') }
$nativeExe = Join-Path $RepoRoot 'build\Release\native_hybrid_ref.exe'
$scaleList = $Scales -split "," | ForEach-Object { $_.Trim() }

foreach ($k in $scaleList) {
    if (-not (Test-Path $xgExe[$k])) { Add-Check 'preflight' 'FAIL' "missing $($xgExe[$k])" }
    if (-not (Test-Path $sceneXf[$k])) { Add-Check 'preflight' 'FAIL' "missing $($sceneXf[$k])" }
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
        samples = $n
        avgMs  = [Math]::Round(($sampled | Measure-Object -Average).Average, 4)
        p50Ms  = [Math]::Round($sorted[[int][Math]::Floor($n * 0.50)], 4)
        p95Ms  = [Math]::Round($sorted[[int][Math]::Floor($n * 0.95)], 4)
        maxMs  = [Math]::Round(($sampled | Measure-Object -Maximum).Maximum, 4)
        minMs  = [Math]::Round(($sampled | Measure-Object -Minimum).Minimum, 4)
        avgFps = [Math]::Round(1000.0 / (($sampled | Measure-Object -Average).Average), 2)
        wallSec = [Math]::Round(($wall1 - $wall0) / 1000.0, 2)
    }
}

$impls = @(
    @{ id = 'xg';     label = 'xgraphics hybrid (mesh pipeline, production)' },
    @{ id = 'native'; label = 'native OpenGL hybrid reference (same extraction components)' }
)

$results = New-Object System.Collections.Generic.List[object]
$captures = New-Object System.Collections.Generic.List[object]

if (-not $script:Failed) {
    foreach ($scale in $scaleList) {
        foreach ($impl in $impls) {
            for ($pass = 1; $pass -le $Passes; $pass++) {
                $tag = "$($impl.id)_$scale" + "_p$pass"
                $outCsv = Join-Path $runRoot "$tag`_frames.csv"
                $stdoutLog = Join-Path $runRoot "$tag`_stdout.log"
                $stderrLog = Join-Path $runRoot "$tag`_stderr.log"

                foreach ($v in 'XFAWA_MESH','XFAWA_MESH_RES','XFAWA_MESH_AA','XFAWA_PRESENT_FILTER','XFAWA_PROFILE_FRAME','XFAWA_SHOW_FPS','XFAWA_PRESENT_BENCH','XFAWA_BENCH_FRAMES','XFAWA_FRAME_TIMES_CSV','XFAWA_SAVE_FRAME','XFAWA_SAVE_TAG','XFAWA_NO_VSYNC','XFAWA_WINDOW') {
                    Remove-Item Env:$v -ErrorAction SilentlyContinue
                }
                $env:XFAWA_MESH_RES = '4'
                $env:XFAWA_MESH_AA = 'none'
                $env:XFAWA_NO_VSYNC = '1'
                $env:XFAWA_WINDOW = '1280x720'

                if ($impl.id -eq 'xg') {
                    $env:XFAWA_FRAME_TIMES_CSV = $outCsv
                    $env:XFAWA_BENCH_FRAMES = "$Frames"
                    if ($pass -eq 1) { $env:XFAWA_SAVE_FRAME = '1200'; $env:XFAWA_SAVE_TAG = "xg_$scale" }
                    $exePath = $xgExe[$scale]
                    $argList = @()
                } else {
                    if ($pass -eq 1) { $env:XFAWA_SAVE_FRAME = '1200'; $env:XFAWA_SAVE_TAG = "native_$scale" }
                    $exePath = $nativeExe
                    $argList = @($sceneXf[$scale], "$Frames", $outCsv, "$Warmup")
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
                $wallAfter = [DateTime]::UtcNow
                $exitCode = $proc.ExitCode
                $m = Analyze-Csv $outCsv $Warmup
                $cpuPct = if ($m) { [Math]::Round((($cpuAfter - $cpuBefore) / ($wallAfter - $wallBefore).TotalMilliseconds) * 100.0 / $logicalProcs, 1) } else { $null }
                if ($m) {
                    $results.Add([pscustomobject]@{
                        impl = $impl.id; scale = $scale; pass = $pass; status = 'OK'; exitCode = $exitCode
                        samples = $m.samples; avgMs = $m.avgMs; p50Ms = $m.p50Ms; p95Ms = $m.p95Ms
                        maxMs = $m.maxMs; minMs = $m.minMs; avgFps = $m.avgFps; wallSec = $m.wallSec
                        cpuPct = $cpuPct; csv = $outCsv
                    })
                    Write-Info ("{0,-7} {1,-4} p{2}  avg {3,8:F3} ms  p50 {4,8:F3}  p95 {5,8:F3}  fps {6,7:F2}  cpu {7,5:F1}%" -f $impl.id, $scale, $pass, $m.avgMs, $m.p50Ms, $m.p95Ms, $m.avgFps, $cpuPct)
                } else {
                    Add-Check $tag 'FAIL' "no usable CSV data (exit=$exitCode)"
                    $results.Add([pscustomobject]@{ impl = $impl.id; scale = $scale; pass = $pass; status = 'NO_DATA'; exitCode = $exitCode })
                }
                Start-Sleep -Milliseconds 800
            }
            $capName = if ($impl.id -eq 'xg') { "xg_${scale}_1200.bmp" } else { "native_${scale}_1200.bmp" }
            $captures.Add([pscustomobject]@{ impl = $impl.id; scale = $scale; file = (Join-Path $runRoot $capName); exists = (Test-Path (Join-Path $runRoot $capName)) })
        }
    }
}

# ---- image comparison (raw; plus 0.851-normalized variant, factor from stage 1) ----
$imgStats = @()
Add-Type -AssemblyName System.Drawing
foreach ($scale in $scaleList) {
    $xgCap = Join-Path $runRoot "xg_${scale}_1200.bmp"
    $ntCap = Join-Path $runRoot "native_${scale}_1200.bmp"
    if ((Test-Path $xgCap) -and (Test-Path $ntCap)) {
        $a = [System.Drawing.Bitmap]::FromFile($xgCap)
        $b = [System.Drawing.Bitmap]::FromFile($ntCap)
        $same = 0; $small = 0; $big = 0; $bigNorm = 0; $total = 0; $sumAbs = 0.0; $maxAbs = 0
        $w = [Math]::Min($a.Width, $b.Width); $h = [Math]::Min($a.Height, $b.Height)
        for ($y = 0; $y -lt $h; $y += 2) {
            for ($x = 0; $x -lt $w; $x += 2) {
                $pa = $a.GetPixel($x, $y); $pb = $b.GetPixel($x, $y)
                $d = [Math]::Abs($pa.R - $pb.R) + [Math]::Abs($pa.G - $pb.G) + [Math]::Abs($pa.B - $pb.B)
                $total++; $sumAbs += $d
                if ($d -gt $maxAbs) { $maxAbs = $d }
                if ($d -eq 0) { $same++ } elseif ($d -le 15) { $small++ } else { $big++ }
                $nr = [int]($pb.R * 0.851); $ng = [int]($pb.G * 0.851); $nb = [int]($pb.B * 0.851)
                $d2 = [Math]::Abs($pa.R - $nr) + [Math]::Abs($pa.G - $ng) + [Math]::Abs($pa.B - $nb)
                if ($d2 -gt 60) { $bigNorm++ }
            }
        }
        $imgStats += [pscustomobject]@{
            scale = $scale; width = $a.Width; height = $a.Height
            sampled = $total; identical = $same; identicalPct = [Math]::Round(100.0 * $same / $total, 2)
            smallDiff = $small; bigDiff = $big
            bigDiffAfter0851Norm = $bigNorm
            meanAbsErr = [Math]::Round($sumAbs / $total, 3); maxAbsErr = $maxAbs
            xgCapture = $xgCap; nativeCapture = $ntCap
        }
        $a.Dispose(); $b.Dispose()
        Write-Info ("imgcmp {0}: identical {1}%  meanAbsErr {2}  big {3}  bigAfter0.851norm {4}" -f $scale, [Math]::Round(100.0 * $same / $total, 2), [Math]::Round($sumAbs / $total, 2), $big, $bigNorm)
    } else {
        $imgStats += [pscustomobject]@{ scale = $scale; error = 'captures missing' }
        Write-Info "imgcmp ${scale}: captures missing"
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

$summary = [pscustomobject]@{
    test = 'hybrid_ab_stage3'
    startedAt = $runStart
    finishedAt = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
    config = [pscustomobject]@{
        client = '1280x720 (XFAWA_WINDOW, WS_POPUP verified)'
        meshRes = 'XFAWA_MESH_RES=4 (internal 1280x720)'
        aa = 'XFAWA_MESH_AA=none (explicit)'
        vsync = 'XFAWA_NO_VSYNC=1 (verified)'
        sampling = "frame-count: warmup=$Warmup + $($Frames - $Warmup) sampled, identical across impls"
        geometryParity = 'native reuses runtime inline extraction (SDFScene.h + SurfaceExtractor.h + verbatim chunk/box pipeline) — bit-identical geometry'
        extractionCost = 'one-time, outside sampling window on both sides'
        logicalProcessors = $logicalProcs
        cpuMetric = 'process TotalProcessorTime delta / wall delta / logicalProcs'
        colorFactorNote = 'xg present quad modulates final frame by 0.85 (stage-1 finding); imageComparison includes a 0.851-normalized bigDiff column'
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
$agg | ForEach-Object { Write-Info ("{0,-7} {1,-4} passes={2} avgMs={3} bestMs={4} fps={5} cpu%={6}" -f $_.impl, $_.scale, $_.passes, $_.avgMsAcrossPasses, $_.bestPassAvgMs, $_.avgFpsAtAvg, $_.cpuPctAvg) }
Write-Info "artifacts: $runRoot"
$expected = $Passes * 2 * $scaleList.Count
$result = if ($script:Failed) { 'FAILED' } elseif ($okRows.Count -lt $expected) { 'INCONCLUSIVE' } else { 'PASSED' }
Write-Info "RESULT: $result"
[IO.File]::WriteAllText((Join-Path $runRoot 'RESULT.txt'), $result)
if ($result -eq 'PASSED') { exit 0 } else { exit 1 }

# benchmark_present_diag.ps1 — present-pipeline overhead diagnosis campaign.
#
# Configs (all reuse existing scenes/binaries; production source untouched):
#   sdf1_base     — SDF production path, clean end-to-end CSV (no profile)
#   sdf1_prof     — same + XFAWA_PROFILE_FRAME=1 → per-frame [Frame] stage
#                   lines (SAFE on this path: no per-draw GL timer queries;
#                   disturbance quantified vs sdf1_base)
#   sdf64_prof    — high-complexity SDF stage trend (perturbation-checked)
#   mesh8_base    — Mesh production path, clean end-to-end CSV
#   mesh8_linear  — XFAWA_PRESENT_FILTER=linear: skips meshPathBlitToDIB CPU
#                   upscale, uploads the internal raster, GL_LINEAR instead of
#                   NEAREST, and LOSES the GDI overlay (documented quality
#                   change). Difference vs base bounds the blit+DIB-upload
#                   share, NOT the whole present cost.
#   mesh8_prof    — Mesh path with profile: KNOWN DISTURBANCE (per-draw
#                   blocking GL timer queries in RenderMeshes) — single pass,
#                   explicitly labeled perturbation study, trend read only.
#   pbench1/7/10  — XFAWA_PRESENT_BENCH: present machinery in isolation
#                   (1=upload+quad+flush+swap @480x270 scratch, 7=swap only,
#                   10=DIB FillRect only). Requires profile for per-frame
#                   lines; no timer queries on this path.
#   probe_full / probe_swap — independent present_probe at production
#                   resolution 1280x720 with a fixed buffer (full) or
#                   SwapBuffers-only baseline (swaponly, approximate).
#
# All runs: timestamped dir, CSV (runtime assist or probe format), stdout/
# stderr logs, exit codes, summary.json. [Frame]/[PresentBench] lines are
# parsed from stdout into per-config stage tables.

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$OutputRoot = "",
    [int]$TimeoutSec = 420
)

$ErrorActionPreference = 'Stop'
if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\present_diag' }

$script:Checks = New-Object System.Collections.Generic.List[object]
$script:Failed = $false
function Add-Check($id, $status, $detail) {
    $script:Checks.Add([pscustomobject]@{ check = $id; status = $status; detail = "$detail" })
    Write-Output "[pdiag] $status  $id  $detail"
    if ($status -eq 'FAIL') { $script:Failed = $true }
}
function Write-Info($msg) { Write-Output "[pdiag] $msg" }

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"
$runStart = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
$logicalProcs = $env:NUMBER_OF_PROCESSORS

$sceneDir = Join-Path $RepoRoot 'test_results\sdf_ab_scenes'
$meshDir  = Join-Path $RepoRoot 'test_results\mesh_ab_scenes'
$exe = @{
    sdf1  = Join-Path $sceneDir 'sdf1.exe'
    sdf64 = Join-Path $sceneDir 'sdf64.exe'
    mesh8 = Join-Path $meshDir  'mesh8.exe'
    probe = Join-Path $RepoRoot 'build\Release\present_probe.exe'
}
foreach ($k in 'sdf1','sdf64','mesh8','probe') {
    if (-not (Test-Path $exe[$k])) { Add-Check 'preflight' 'FAIL' "missing $($exe[$k])" }
}

function Analyze-Csv([string]$path, [int]$warmup) {
    if (-not (Test-Path $path)) { return $null }
    $rows = Import-Csv $path
    $col = if ($rows[0].PSObject.Properties.Name -contains 'frame_ms') { 'frame_ms' } else { $null }
    if (-not $col) { return $null }
    $sampled = @($rows | Where-Object { [long]$_.seq -ge $warmup } | ForEach-Object { [double]$_.frame_ms })
    if ($sampled.Count -lt 20) { return $null }
    $sorted = $sampled | Sort-Object
    $n = $sorted.Count
    return [pscustomobject]@{
        samples = $n
        avgMs = [Math]::Round(($sampled | Measure-Object -Average).Average, 4)
        p50Ms = [Math]::Round($sorted[[int][Math]::Floor($n * 0.50)], 4)
        p95Ms = [Math]::Round($sorted[[int][Math]::Floor($n * 0.95)], 4)
        maxMs = [Math]::Round(($sampled | Measure-Object -Maximum).Maximum, 4)
        avgFps = [Math]::Round(1000.0 / (($sampled | Measure-Object -Average).Average), 2)
    }
}

# Parse [Frame] lines: seq total gap be meshR sky upd cmp gdi preUp quad flush swap aa resolve
function Parse-FrameLines([string]$log, [int]$skip) {
    if (-not (Test-Path $log)) { return $null }
    $rows = @()
    foreach ($line in (Get-Content $log)) {
        if ($line -match '\[Frame\] seq=\d+ total=([\d.eE+-]+) gap=([\d.eE+-]+) be=([\d.eE+-]+) meshR=([\d.eE+-]+) sky=([\d.eE+-]+) upd=([\d.eE+-]+) cmp=([\d.eE+-]+) gdi=([\d.eE+-]+) preUp=([\d.eE+-]+) quad=([\d.eE+-]+) flush=([\d.eE+-]+) swap=([\d.eE+-]+) aa=([\d.eE+-]+) resolve=([\d.eE+-]+)') {
            $rows += [pscustomobject]@{
                total = [double]$Matches[1]; gap = [double]$Matches[2]; be = [double]$Matches[3]
                meshR = [double]$Matches[4]; sky = [double]$Matches[5]; upd = [double]$Matches[6]
                cmp = [double]$Matches[7]; gdi = [double]$Matches[8]; preUp = [double]$Matches[9]
                quad = [double]$Matches[10]; flush = [double]$Matches[11]; swap = [double]$Matches[12]
                aa = [double]$Matches[13]; resolve = [double]$Matches[14]
            }
        }
    }
    if ($rows.Count -le $skip) { return $null }
    $rows = $rows | Select-Object -Skip $skip
    $fields = 'total','gap','be','meshR','sky','upd','cmp','gdi','preUp','quad','flush','swap','aa','resolve'
    $out = [ordered]@{ frames = $rows.Count }
    foreach ($f in $fields) {
        $vals = @($rows | ForEach-Object { $_.$f })
        $sorted = $vals | Sort-Object
        $out[$f] = [pscustomobject]@{
            avg = [Math]::Round(($vals | Measure-Object -Average).Average, 3)
            p50 = [Math]::Round($sorted[[int][Math]::Floor($vals.Count * 0.5)], 3)
            p95 = [Math]::Round($sorted[[int][Math]::Floor($vals.Count * 0.95)], 3)
        }
    }
    # Derived: march = total - gap - (all printed stages except itself).
    # Exact for the SDF path (meshR/meshReadback are 0 there); approximate otherwise.
    $known = 'be','cmp','gdi','preUp','quad','flush','swap','aa','resolve','meshR','sky','upd'
    $marchVals = @()
    foreach ($r in $rows) {
        $s = 0.0
        foreach ($f in $known) { $s += $r.$f }
        $marchVals += ($r.total - $r.gap - $s)
    }
    $mSorted = $marchVals | Sort-Object
    $out['marchDerived'] = [pscustomobject]@{
        avg = [Math]::Round(($marchVals | Measure-Object -Average).Average, 3)
        p50 = [Math]::Round($mSorted[[int][Math]::Floor($marchVals.Count * 0.5)], 3)
        note = 'derived: total - gap - printed stages; exact only when meshR/meshReadback/blit/reb/can/clk/cul are 0 (true for the SDF path)'
    }
    return [pscustomobject]$out
}

# Parse [PresentBench] lines: frame mode total upload quad flush swap clear
function Parse-BenchLines([string]$log, [int]$skip) {
    if (-not (Test-Path $log)) { return $null }
    $rows = @()
    foreach ($line in (Get-Content $log)) {
        if ($line -match '\[PresentBench\] frame=\d+ mode=\d+ total=([\d.eE+-]+) upload=([\d.eE+-]+) quad=([\d.eE+-]+) flush=([\d.eE+-]+) swap=([\d.eE+-]+) clear=([\d.eE+-]+)') {
            $rows += [pscustomobject]@{
                total = [double]$Matches[1]; upload = [double]$Matches[2]; quad = [double]$Matches[3]
                flush = [double]$Matches[4]; swap = [double]$Matches[5]; clear = [double]$Matches[6]
            }
        }
    }
    if ($rows.Count -le $skip) { return $null }
    $rows = $rows | Select-Object -Skip $skip
    $fields = 'total','upload','quad','flush','swap','clear'
    $out = [ordered]@{ frames = $rows.Count }
    foreach ($f in $fields) {
        $vals = @($rows | ForEach-Object { $_.$f })
        $sorted = $vals | Sort-Object
        $out[$f] = [pscustomobject]@{
            avg = [Math]::Round(($vals | Measure-Object -Average).Average, 3)
            p50 = [Math]::Round($sorted[[int][Math]::Floor($vals.Count * 0.5)], 3)
        }
    }
    return [pscustomobject]$out
}

# ---- config table ----
$passesDefault = 3
$configs = @(
    @{ id = 'sdf1_base';    exe = 'sdf1';  passes = 3; frames = 1860; warmup = 60;  env = @{ XFAWA_MESH = '0' }; csv = $true }
    @{ id = 'sdf1_prof';    exe = 'sdf1';  passes = 3; frames = 1860; warmup = 60;  env = @{ XFAWA_MESH = '0' }; profile = $true }
    @{ id = 'sdf64_prof';   exe = 'sdf64'; passes = 3; frames = 64;   warmup = 4;   env = @{ XFAWA_MESH = '0' }; profile = $true }
    @{ id = 'mesh8_base';   exe = 'mesh8'; passes = 3; frames = 2400; warmup = 600; env = @{ XFAWA_MESH_RES = '4'; XFAWA_MESH_AA = 'none' }; csv = $true }
    @{ id = 'mesh8_linear'; exe = 'mesh8'; passes = 3; frames = 2400; warmup = 600; env = @{ XFAWA_MESH_RES = '4'; XFAWA_MESH_AA = 'none'; XFAWA_PRESENT_FILTER = 'linear' }; csv = $true }
    @{ id = 'mesh8_prof';   exe = 'mesh8'; passes = 1; frames = 600;  warmup = 100; env = @{ XFAWA_MESH_RES = '4'; XFAWA_MESH_AA = 'none' }; profile = $true; note = 'PERTURBATION STUDY: per-draw blocking timer queries active' }
    @{ id = 'pbench1';      exe = 'mesh8'; passes = 3; frames = 300;  warmup = 30;  env = @{ XFAWA_PRESENT_BENCH = '1' }; profile = $true }
    @{ id = 'pbench7';      exe = 'mesh8'; passes = 3; frames = 300;  warmup = 30;  env = @{ XFAWA_PRESENT_BENCH = '7' }; profile = $true }
    @{ id = 'pbench10';     exe = 'mesh8'; passes = 3; frames = 300;  warmup = 30;  env = @{ XFAWA_PRESENT_BENCH = '10' }; profile = $true }
    @{ id = 'probe_full';   exe = 'probe'; passes = 3; frames = 400;  warmup = 60;  env = @{}; csv = $true; probeMode = 'full' }
    @{ id = 'probe_swap';   exe = 'probe'; passes = 3; frames = 400;  warmup = 60;  env = @{}; csv = $true; probeMode = 'swaponly'; note = 'approximate baseline: swap-only changes GPU queue state' }
)

$results = New-Object System.Collections.Generic.List[object]
$stageTables = New-Object System.Collections.Generic.List[object]

if (-not $script:Failed) {
    foreach ($cfg in $configs) {
        for ($pass = 1; $pass -le $cfg.passes; $pass++) {
            $tag = "$($cfg.id)_p$pass"
            $outCsv = Join-Path $runRoot "$tag`_frames.csv"
            $stdoutLog = Join-Path $runRoot "$tag`_stdout.log"
            $stderrLog = Join-Path $runRoot "$tag`_stderr.log"

            # Clean per-run env.
            foreach ($v in 'XFAWA_MESH','XFAWA_MESH_RES','XFAWA_MESH_AA','XFAWA_PRESENT_FILTER','XFAWA_PRESENT_BENCH','XFAWA_PROFILE_FRAME','XFAWA_SHOW_FPS','XFAWA_BENCH_FRAMES','XFAWA_FRAME_TIMES_CSV','XFAWA_SAVE_FRAME','XFAWA_SAVE_TAG','XFAWA_NO_VSYNC','XFAWA_WINDOW') {
                Remove-Item Env:$v -ErrorAction SilentlyContinue
            }
            $env:XFAWA_NO_VSYNC = '1'
            $env:XFAWA_WINDOW = '1280x720'
            foreach ($k in $cfg.env.Keys) { Set-Item -Path "Env:$k" -Value $cfg.env[$k] }

            $argList = @()
            if ($cfg.exe -eq 'probe') {
                $env:XFAWA_SAVE_FRAME = '0'
                $argList = @('x', "$($cfg.frames)", $outCsv, $cfg.probeMode, "$($cfg.warmup)")
                if ($cfg.profile) { $env:XFAWA_PROFILE_FRAME = '1' }
            } elseif ($cfg.csv) {
                $env:XFAWA_FRAME_TIMES_CSV = $outCsv
                $env:XFAWA_BENCH_FRAMES = "$($cfg.frames)"
            } else {
                $env:XFAWA_BENCH_FRAMES = "$($cfg.frames)"
                $env:XFAWA_PROFILE_FRAME = '1'
            }

            $proc = Start-Process -FilePath $exe[$cfg.exe] -ArgumentList $argList -WorkingDirectory $runRoot -PassThru `
                 -RedirectStandardOutput $stdoutLog -RedirectStandardError $stderrLog
            $null = $proc.Handle
            $cpuBefore = $proc.TotalProcessorTime.TotalMilliseconds
            $wallBefore = [DateTime]::UtcNow
            $exited = $proc.WaitForExit($TimeoutSec * 1000)
            if (-not $exited) {
                try { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue } catch {}
                Add-Check $tag 'FAIL' "TIMEOUT after ${TimeoutSec}s"
                $results.Add([pscustomobject]@{ config = $cfg.id; pass = $pass; status = 'TIMEOUT' })
                Start-Sleep -Milliseconds 800
                continue
            }
            $cpuAfter = $proc.TotalProcessorTime.TotalMilliseconds
            $wallAfter = [DateTime]::UtcNow
            $exitCode = $proc.ExitCode
            $m = Analyze-Csv $outCsv $cfg.warmup
            $cpuPct = if ($m) { [Math]::Round((($cpuAfter - $cpuBefore) / ($wallAfter - $wallBefore).TotalMilliseconds) * 100.0 / $logicalProcs, 1) } else { $null }
            if ($m) {
                $results.Add([pscustomobject]@{
                    config = $cfg.id; pass = $pass; status = 'OK'; exitCode = $exitCode
                    samples = $m.samples; avgMs = $m.avgMs; p50Ms = $m.p50Ms; p95Ms = $m.p95Ms
                    maxMs = $m.maxMs; avgFps = $m.avgFps; cpuPct = $cpuPct; csv = $outCsv
                })
                Write-Info ("{0,-14} p{1}  avg {2,9:F3} ms  p50 {3,9:F3}  p95 {4,9:F3}  cpu {5,5:F1}%" -f $cfg.id, $pass, $m.avgMs, $m.p50Ms, $m.p95Ms, $cpuPct)
            } else {
                # PROFILE-only runs (no CSV): parse stdout stage lines instead.
                if ($cfg.profile -and -not $cfg.csv) {
                    $stageTable = Parse-FrameLines $stdoutLog 3
                    if ($stageTable -and $stageTable.frames -ge 10) {
                        $stageTables.Add([pscustomobject]@{ config = $cfg.id; pass = $pass; source = 'FrameLines'; table = $stageTable })
                        Add-Check $tag 'PASS' "stage lines parsed (frames=$($stageTable.frames)); no end-to-end CSV (profile-only run)"
                        $results.Add([pscustomobject]@{ config = $cfg.id; pass = $pass; status = 'OK_STAGES'; exitCode = $exitCode; frames = $stageTable.frames })
                        Start-Sleep -Milliseconds 800
                        continue
                    }
                    $benchTable = Parse-BenchLines $stdoutLog 3
                    if ($benchTable -and $benchTable.frames -ge 10) {
                        $stageTables.Add([pscustomobject]@{ config = $cfg.id; pass = $pass; source = 'PresentBenchLines'; table = $benchTable })
                        Add-Check $tag 'PASS' "bench lines parsed (frames=$($benchTable.frames))"
                        $results.Add([pscustomobject]@{ config = $cfg.id; pass = $pass; status = 'OK_STAGES'; exitCode = $exitCode; frames = $benchTable.frames })
                        Start-Sleep -Milliseconds 800
                        continue
                    }
                }
                Add-Check $tag 'FAIL' "no usable data (exit=$exitCode)"
                $results.Add([pscustomobject]@{ config = $cfg.id; pass = $pass; status = 'NO_DATA'; exitCode = $exitCode })
            }
            Start-Sleep -Milliseconds 800
        }
    }
}

# ---- summary ----
$agg = @()
foreach ($cfg in $configs) {
    $rows = @($results | Where-Object { $_.config -eq $cfg.id -and $_.status -eq 'OK' })
    if ($rows.Count -gt 0) {
        $avg = [Math]::Round((($rows | Measure-Object avgMs -Average).Average), 4)
        $agg += [pscustomobject]@{
            config = $cfg.id; passes = $rows.Count
            avgMsAcrossPasses = $avg
            bestPassAvgMs = [Math]::Round((($rows | Measure-Object avgMs -Minimum).Minimum), 4)
            avgFpsAtAvg = [Math]::Round(1000.0 / $avg, 2)
            cpuPctAvg = [Math]::Round((($rows | Where-Object { $null -ne $_.cpuPct }) | Measure-Object cpuPct -Average).Average, 1)
        }
    }
}

$summary = [pscustomobject]@{
    test = 'present_diag'
    startedAt = $runStart
    finishedAt = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
    config = [pscustomobject]@{
        client = '1280x720'; vsync = 'XFAWA_NO_VSYNC=1'
        logicalProcessors = $logicalProcs
        cpuMetric = 'process TotalProcessorTime delta / wall delta / logicalProcs'
        safety = 'PROFILE on the SDF/present-bench paths enables NO per-draw GL timer queries (queries exist only in RenderMeshes); mesh8_prof is the ONLY deliberately disturbed config'
    }
    runs = $results
    stageTables = $stageTables
    checks = $script:Checks
    aggregates = $agg
}
$json = $summary | ConvertTo-Json -Depth 7
[IO.File]::WriteAllText((Join-Path $runRoot 'summary.json'), $json)

Write-Info '=== aggregates ==='
$agg | ForEach-Object { Write-Info ("{0,-14} passes={1} avgMs={2} bestMs={3} fps={4} cpu%={5}" -f $_.config, $_.passes, $_.avgMsAcrossPasses, $_.bestPassAvgMs, $_.avgFpsAtAvg, $_.cpuPctAvg) }
Write-Info "artifacts: $runRoot"
$expectedTotal = 0
foreach ($cfg in $configs) { $expectedTotal += $cfg.passes }
$okCount = @($results | Where-Object { $_.status -eq 'OK' -or $_.status -eq 'OK_STAGES' }).Count
$result = if ($script:Failed) { 'FAILED' } elseif ($okCount -lt $expectedTotal) { 'INCONCLUSIVE' } else { 'PASSED' }
Write-Info "RESULT: $result"
[IO.File]::WriteAllText((Join-Path $runRoot 'RESULT.txt'), $result)
if ($result -eq 'PASSED') { exit 0 } else { exit 1 }

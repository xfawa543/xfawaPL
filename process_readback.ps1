#requires -Version 3
param(
    [Parameter(Mandatory=$true)][string]$OutDir
)

function Get-Percentile([double[]]$data, [double]$pct) {
    if ($data.Length -eq 0) { return $null }
    $sorted = $data | Sort-Object
    $rank = ($pct/100) * ($sorted.Length - 1) + 1
    $int = [int][Math]::Floor($rank)
    $frac = $rank - $int
    if ($int -ge $sorted.Length) { return $sorted[-1] }
    if ($int -le 0) { return $sorted[0] }
    $lower = $sorted[$int-1]
    $upper = $sorted[$int]
    return $lower + $frac * ($upper - $lower)
}

function Parse-Log([string]$logPath) {
    $content = Get-Content -Path $logPath -Raw
    $lines = $content -split "`n"
    $result = [ordered]@{
        AvgFPS = $null; AvgFrameMs = $null; P50 = $null; P95 = $null; P99 = $null; Max = $null; Low1pct = $null; Low0_1pct = $null
        MeshReadbackAvg = $null; ResolveAvg = $null; SwapAvg = $null; OtherAvg = $null
        ExitCode = $null; Errors = @()
    }

    # collect per‑frame total times
    $frameTimes = @()
    foreach ($line in $lines) {
        if ($line -match "\\[Frame\\].* total=([0-9\.]+)") {
            $frameTimes += [double]$Matches[1]
        }
    }
    if ($frameTimes.Count -gt 0) {
        $result.AvgFrameMs = ($frameTimes | Measure-Object -Average).Average
        if ($result.AvgFrameMs -ne 0) { $result.AvgFPS = 1000.0 / $result.AvgFrameMs }
        $result.P50 = Get-Percentile $frameTimes 50
        $result.P95 = Get-Percentile $frameTimes 95
        $result.P99 = Get-Percentile $frameTimes 99
        $result.Max = ($frameTimes | Measure-Object -Maximum).Maximum
        $result.Low1pct = Get-Percentile $frameTimes 1
        $result.Low0_1pct = Get-Percentile $frameTimes 0.1
    }

    # parse profiler report sections
    $inProf = $false
    foreach ($line in $lines) {
        if ($line -match "^===+ xfawaPL Profiler Report ===+$") { $inProf = $true; continue }
        if (-not $inProf) { continue }
        if ($line -match "Frame Total:\s+([0-9\.]+) ms\s+\((\d+\.\d+) FPS\)") {
            $result.AvgFrameMs = [double]$Matches[1]
            $result.AvgFPS = [double]$Matches[2]
        }
        elseif ($line -match "Mesh Readback:\s+([0-9\.]+) ms") {
            $result.MeshReadbackAvg = [double]$Matches[1]
        }
        elseif ($line -match "MSAA Resolve:\s+([0-9\.]+) ms") {
            $result.ResolveAvg = [double]$Matches[1]
        }
        elseif ($line -match "SwapBuffers:\s+([0-9\.]+) ms") {
            $result.SwapAvg = [double]$Matches[1]
        }
        elseif ($line -match "Other \(overhead\):\s+([0-9\.]+) ms") {
            $result.OtherAvg = [double]$Matches[1]
        }
    }

    # read exit code file (same base name with exit_?.txt)
    $base = [System.IO.Path]::GetFileNameWithoutExtension($logPath)
    $suffix = $base.Substring(4)   # assuming log_A or log_B
    $exitFile = Join-Path $OutDir "exit_$suffix.txt"
    if (Test-Path $exitFile) {
        $code = Get-Content $exitFile -First 1
        $result.ExitCode = [int]$code
    }
    # basic error detection
    if ($result.ExitCode -ne 0) { $result.Errors += "Non‑zero exit code $($result.ExitCode)" }
    if ($content -match "black frame|crash|GL error|fatal") { $result.Errors += "Possible crash or black frame detected" }
    return $result
}

# ---------------------------------------------------------------------
# Main processing
# ---------------------------------------------------------------------
$logA = Join-Path $OutDir "log_A.txt"
$logB = Join-Path $OutDir "log_B.txt"
$statsA = Parse-Log $logA
$statsB = Parse-Log $logB

# Write CSV summary
$csvPath = Join-Path $OutDir "readback_ab_summary.csv"
$header = "Group,AvgFPS,AvgFrameMs,P50,P95,P99,Max,Low1pct,Low0_1pct,MeshReadbackAvg,ResolveAvg,SwapAvg,OtherAvg,ExitCode,Errors"
$linesOut = @($header)
foreach ($pair in @(@('A',$statsA),@('B',$statsB))) {
    $g = $pair[0]; $s = $pair[1]
    $err = if ($s.Errors.Count) { $s.Errors -join " | " } else { "" }
    $line = "{0},{1},{2},{3},{4},{5},{6},{7},{8},{9},{10},{11},{12},{13},\"{14}\"" -f 
        $g,
        ($s.AvgFPS   -as [string] -replace ',', ''),
        ($s.AvgFrameMs -as [string] -replace ',', ''),
        ($s.P50 -as [string] -replace ',', ''),
        ($s.P95 -as [string] -replace ',', ''),
        ($s.P99 -as [string] -replace ',', ''),
        ($s.Max -as [string] -replace ',', ''),
        ($s.Low1pct -as [string] -replace ',', ''),
        ($s.Low0_1pct -as [string] -replace ',', ''),
        ($s.MeshReadbackAvg -as [string] -replace ',', ''),
        ($s.ResolveAvg -as [string] -replace ',', ''),
        ($s.SwapAvg -as [string] -replace ',', ''),
        ($s.OtherAvg -as [string] -replace ',', ''),
        $s.ExitCode,
        $err
    $linesOut += $line
}
Set-Content -Path $csvPath -Value $linesOut -Encoding UTF8

# Write human‑readable report
$reportPath = Join-Path $OutDir "readback_ab_report.txt"
$report = @()
$report += "Xraphics Mesh Readback Benchmark Report"
$report += "Generated: $(Get-Date)"
$report += "Output directory: $OutDir"
$report += ""
foreach ($pair in @(@('A',$statsA),@('B',$statsB))) {
    $g = $pair[0]; $s = $pair[1]
    $report += "=== Group $g ==="
    $report += "Average FPS: {0:N2}" -f $s.AvgFPS
    $report += "Average frame time: {0:N3} ms" -f $s.AvgFrameMs
    $report += "Percentiles (frame ms): P50={0:N3}, P95={1:N3}, P99={2:N3}, Max={3:N3}" -f $s.P50,$s.P95,$s.P99,$s.Max
    $report += "Low frame times: 1%={0:N3} ms, 0.1%={1:N3} ms" -f $s.Low1pct,$s.Low0_1pct
    $report += "Mesh Readback avg: {0:N3} ms" -f $s.MeshReadbackAvg
    $report += "Resolve (blit) avg: {0:N3} ms" -f $s.ResolveAvg
    $report += "SwapBuffers avg: {0:N3} ms" -f $s.SwapAvg
    $report += "Other overhead avg: {0:N3} ms" -f $s.OtherAvg
    $report += "Exit code: $($s.ExitCode)"
    if ($s.Errors.Count) { $report += "Errors: $($s.Errors -join '; ')" }
    $report += ""
}
Set-Content -Path $reportPath -Value $report -Encoding UTF8

Write-Host "Benchmark completed. Summary CSV: $csvPath" -ForegroundColor Green
Write-Host "Human readable report: $reportPath" -ForegroundColor Green

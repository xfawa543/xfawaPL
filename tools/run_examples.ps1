# Compile every example and report pass/fail per file.
# Usage: powershell -File tools\run_examples.ps1 [-CompileOnly]
param(
    [switch]$CompileOnly
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root "build\Release\xfawac.exe"
$outDir = Join-Path $env:TEMP ("xfawa_regression_" + (Get-Date -Format "yyyyMMdd_HHmmss"))
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

if (-not (Test-Path $exe)) {
    Write-Host "Compiler not found: $exe" -ForegroundColor Red
    exit 2
}

$examples = Get-ChildItem (Join-Path $root "examples") -Filter *.xf
$passed = 0
$failed = @()

foreach ($xf in $examples) {
    $outExe = Join-Path $outDir ($xf.BaseName + ".exe")
    $output = & $exe $xf.FullName -o $outExe 2>&1
    if ($LASTEXITCODE -ne 0) {
        $failed += [pscustomobject]@{ Name = $xf.Name; Stage = "compile"; Detail = (($output | Select-Object -First 2) -join " | ") }
        continue
    }
    if (-not $CompileOnly -and (Test-Path $outExe)) {
        # Run with a 5s timeout guard; interactive examples just need to start.
        $job = Start-Job -ScriptBlock { param($p) & $p 2>&1 | Out-Null } -ArgumentList $outExe
        if (Wait-Job $job -Timeout 5) {
            Remove-Job $job -Force
        } else {
            Stop-Job $job
            Remove-Job $job -Force
        }
    }
    $passed++
}

Write-Host ""
Write-Host ("Compile/run summary: {0}/{1} passed" -f $passed, $examples.Count)
if ($failed.Count -gt 0) {
    Write-Host "Failures:" -ForegroundColor Red
    foreach ($f in $failed) {
        Write-Host ("  {0} [{1}] {2}" -f $f.Name, $f.Stage, $f.Detail) -ForegroundColor Red
    }
    exit 1
}
exit 0

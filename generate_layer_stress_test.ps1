# Layer Stress Test Automation Script
# ---------------------------------------------------------------
# This script generates a series of XGraphics test scenes with a
# variable number of vertical "layers" (Y slices). For each layer count
# it compiles the scene, runs a benchmark (300 frames) and extracts:
#   - Average FPS (from the final Frame Total line)
#   - Average Frame Time (ms)
#   - GPU time per frame (Backend (GL) line)
#   - CPU render time per frame (CPU Render line)
# The results are written to "layer_benchmark_report.txt" in the
# project root.
# ---------------------------------------------------------------

$ErrorActionPreference = "Stop"

# ----------------------------------------------------------------
# Configuration (adjust if needed)
# ----------------------------------------------------------------
$layerCounts = @(1,2,4,8,16,32,64,128)
# If XFAWA_TEST_LAYERS is set, use its value (must be a positive integer)
if ($env:XFAWA_TEST_LAYERS) {
    $value = $env:XFAWA_TEST_LAYERS.Trim()
    if ($value -match '^\d+$' -and ([int]$value) -gt 0) {
        $layerCounts = @([int]$value)
        Write-Host "XFAWA_TEST_LAYERS=$value => using single layer count"
    } else {
        Write-Warning "Invalid XFAWA_TEST_LAYERS='$value', using default layer counts."
    }
}
$baseDir = "$PSScriptRoot\benchmarks\layer_tests"
$reportPath = "$PSScriptRoot\layer_benchmark_report.txt"

# Ensure a clean report file
if (Test-Path $reportPath) { Remove-Item $reportPath }
"Layer | Avg FPS | Avg Frame Time (ms) | GPU Time (ms) | CPU Render Time (ms) | FPS Drop %" | Out-File -FilePath $reportPath -Encoding utf8
"---- | ------- | ------------------- | -------------- | -------------------- | -----------" | Out-File -Append -FilePath $reportPath -Encoding utf8

function Compile-XF($xfPath, $outExe) {
    $compiler = "$PSScriptRoot\build\Release\xfawac.exe"
    & $compiler $xfPath -o $outExe
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $xfPath" }
}

function Run-Benchmark($exePath, $logPath) {
    $env:XFAWA_MESH_RES = "4"
    $env:XFAWA_MESH_AA = "none"
    $env:XFAWA_WINDOW = "1920x1080"
    $env:XFAWA_BENCH_FRAMES = "30"
    $env:XFAWA_MESH = "0"
    $env:XFAWA_DISABLE_OPENCL = "1"
    $env:XFAWA_GPU_PROFILE = "1"
    $env:XFAWA_PROFILE_FRAME = "1"
    $env:XFAWA_SHOW_FPS = "0"
    # Run the executable and wait for it to finish, capturing both stdout and stderr
    Start-Process -FilePath $exePath -NoNewWindow -RedirectStandardOutput $logPath -Wait
    if ($LASTEXITCODE -ne 0) { Write-Warning "Benchmark exited with code $LASTEXITCODE for $exePath" }
}

function Parse-Log($logPath) {
    $content = Get-Content -Path $logPath -Raw
    $frameMatch = [regex]::Matches($content, "Frame Total:\s*([0-9.]+)\s*ms\s*\(\s*([0-9.]+)\s*FPS\)")

    if ($frameMatch.Count -eq 0) { throw "Could not find Frame Total line in $logPath" }
    $last = $frameMatch[$frameMatch.Count - 1]
    $avgFrameMs = [double]$last.Groups[1].Value
    $avgFps = [double]$last.Groups[2].Value
    $gpuMatch = [regex]::Match($content, "Backend \(GL\):\s*([0-9.]+)\s*ms")
    $gpuMs = if ($gpuMatch.Success) {[double]$gpuMatch.Groups[1].Value} else { 0.0 }
    $cpuMatch = [regex]::Match($content, "CPU Render:\s*([0-9.]+)\s*ms")
    $cpuMs = if ($cpuMatch.Success) {[double]$cpuMatch.Groups[1].Value} else { 0.0 }
    return [pscustomobject]@{AvgFps=$avgFps; AvgFrameMs=$avgFrameMs; GpuMs=$gpuMs; CpuMs=$cpuMs}
}

$prevFps = $null

# Compile a generic scene (layer 1) only once
$genericDir = Join-Path $baseDir "generic"
New-Item -ItemType Directory -Force -Path $genericDir | Out-Null
$xfPath = Join-Path $genericDir "layer_test_1.xf"
$exePath = Join-Path $genericDir "layer_test_1.exe"
# Generate minimal .xf scene (same as for L=1)
$lines = @()
$lines += "#layer_test_1 {"
$lines += "    fn main() {"
$lines += "        window {"
$lines += "            width: 1920"
$lines += "            height: 1080"
$lines += "            title: `"Layer Test 1`""
$lines += "            class Scene3D {"




$lines += "                camera = x3d.camera("
$lines += "                    position=(8, -1, 8)"
$lines += "                    yaw=0"
$lines += "                    pitch=85"
$lines += "                    fov=70"
$lines += "                )"
$lines += "            }"
$lines += "        }"
$lines += "    }"
$lines += "}"
Set-Content -Path $xfPath -Value $lines -Encoding ASCII
Compile-XF -xfPath $xfPath -outExe $exePath
foreach ($L in $layerCounts) {
    Write-Host "=== Testing Layer Count: $L ==="
    $env:XFAWA_TEST_LAYERS = $L
    $logPath = Join-Path $baseDir ("layer_${L}_log.txt")
    Run-Benchmark -exePath $exePath -logPath $logPath
    Start-Sleep -Seconds 1

    $result = Parse-Log -logPath $logPath
    $fpsDrop = if ($null -ne $prevFps) { "{0:N2}" -f ((($prevFps - $result.AvgFps) / $prevFps) * 100.0) } else { "-" }
    $prevFps = $result.AvgFps
    $line = "{0,5} | {1,7:N2} | {2,19:N3} | {3,13:N3} | {4,21:N3} | {5}" -f $L, $result.AvgFps, $result.AvgFrameMs, $result.GpuMs, $result.CpuMs, $fpsDrop
    $line | Out-File -Append -FilePath $reportPath -Encoding utf8
}

Write-Host "Layer stress test completed. Report saved to $reportPath"

# Generic layer benchmark using a single test_3d_canvas binary and XFAWA_TEST_LAYERS env var
# Powers of two: 1 2 4 8 16 32 64 128
$layerCounts = @(1,2,4,8,16,32,64,128)
$exe = 'C:\Users\Administrator\Desktop\xfawaPL\build\Release\test_3d_canvas.exe'
$summary = 'C:\Users\Administrator\Desktop\xfawaPL\generic_layer_summary.txt'
if (Test-Path $summary) { Remove-Item $summary }
'Layer | Avg FPS | Avg Frame Time (ms) | GPU Time (ms) | CPU Render Time (ms) | FPS Drop %' | Out-File $summary -Encoding utf8
'---- | ------- | ------------------- | -------------- | -------------------- | -----------' | Out-File $summary -Append -Encoding utf8
$prevFps = $null
foreach ($L in $layerCounts) {
    Write-Host "Running layer count $L"
    $env:XFAWA_TEST_LAYERS = $L
    $env:XFAWA_MESH_RES = '4'
    $env:XFAWA_MESH_AA = 'none'
    $env:XFAWA_WINDOW = '800x600'
    $env:XFAWA_BENCH_FRAMES = '30'
    $env:XFAWA_GPU_PROFILE = '1'
    $env:XFAWA_PROFILE_FRAME = '1'
    $env:XFAWA_SHOW_FPS = '0'
    $log = "C:\Users\Administrator\Desktop\xfawaPL\generic_layer_${L}_log.txt"
    Start-Process -FilePath $exe -NoNewWindow -RedirectStandardOutput $log -Wait
    $prof = Get-Content 'C:\Users\Administrator\Desktop\xfawaPL\profiler_report.txt' -Raw
    $m = [regex]::Match($prof, 'Frame Total:\s*([0-9.]+)\s*ms\s*\(\s*([0-9.]+)\s*FPS\)')
    if ($m.Success) {
        $frameMs = [double]$m.Groups[1].Value
        $fps = [double]$m.Groups[2].Value
    } else {
        $frameMs = 0; $fps = 0
    }
    $gm = [regex]::Match($prof, 'Backend \(GL\):\s*([0-9.]+)\s*ms')
    if ($gm.Success) { $gpuMs = [double]$gm.Groups[1].Value } else { $gpuMs = 0 }
    $cm = [regex]::Match($prof, 'CPU Render:\s*([0-9.]+)\s*ms')
    if ($cm.Success) { $cpuMs = [double]$cm.Groups[1].Value } else { $cpuMs = 0 }
    $drop = if ($prevFps -ne $null) { "{0:N2}" -f ((($prevFps - $fps) / $prevFps) * 100) } else { '-' }
    $prevFps = $fps
    $line = '{0,5} | {1,7:N2} | {2,19:N3} | {3,13:N3} | {4,21:N3} | {5}' -f $L, $fps, $frameMs, $gpuMs, $cpuMs, $drop
    $line | Out-File $summary -Append -Encoding utf8
}
Write-Host "Benchmark completed. Summary at $summary"
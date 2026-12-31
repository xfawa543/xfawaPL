$env:XFAWA_MESH = "0"
$env:XFAWA_DISABLE_OPENCL = "1"
$env:SDF_USE_GRID = "1"
$env:XFAWA_BENCH_FRAMES = "10"
$proc = Start-Process -FilePath "bin\test_grid_world_grid.exe" -PassThru -NoNewWindow
while (-not $proc.HasExited) { Start-Sleep -Milliseconds 100; $proc.Refresh() }
$proc.Refresh()
"Done"

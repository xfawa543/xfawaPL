$env:XFAWA_MESH_RES='4'
$env:XFAWA_MESH_AA='none'
$env:XFAWA_WINDOW='1920x1080'
$env:XFAWA_SHOW_FPS='1'

$proc = Start-Process -FilePath 'C:\Users\Administrator\Desktop\xfawaPL\benchmarks\4k_none\minecraft_world_4k_none.exe' -NoNewWindow -PassThru
Start-Sleep -Seconds 5
if ($proc -and -not $proc.HasExited) {
    Stop-Process -Id $proc.Id -Force
}
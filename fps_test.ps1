$env:XFAWA_MESH_RES = "4"
$env:XFAWA_MESH_AA = "none"
$env:XFAWA_WINDOW = "1920x1080"
$env:XFAWA_SHOW_FPS = "1"

$p = Start-Process -FilePath "C:\Users\Administrator\Desktop\xfawaPL\benchmarks\4k_none\minecraft_world_4k_none.exe" -PassThru
Start-Sleep -Seconds 5

Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class WinApi {
    [DllImport("user32.dll", SetLastError=true, CharSet=CharSet.Auto)]
    public static extern IntPtr FindWindow(string lpClassName, string lpWindowName);
    [DllImport("user32.dll", SetLastError=true, CharSet=CharSet.Auto)]
    public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
}
'@

$hwnd = [WinApi]::FindWindow("XfawaXraphicsWindow", $null)
if ($hwnd -ne [IntPtr]::Zero) {
    $sb = New-Object System.Text.StringBuilder 256
    [WinApi]::GetWindowText($hwnd, $sb, $sb.Capacity) | Out-Null
    Write-Output "Window title: $($sb.ToString())"
} else {
    Write-Output "Window not found"
}

$p | Stop-Process -Force
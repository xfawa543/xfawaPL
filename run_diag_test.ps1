$env:XFAWA_MESH='1'
$env:XFAWA_MESH_AA='xaa'
$env:XFAWA_PROFILE_FRAME='1'
$exe = (Resolve-Path ".\bin\auto_rotate2_test.exe").Path
$startInfo = New-Object System.Diagnostics.ProcessStartInfo
$startInfo.FileName = $exe
$startInfo.RedirectStandardOutput = $true
$startInfo.RedirectStandardError = $true
$startInfo.UseShellExecute = $false
$startInfo.CreateNoWindow = $false
$proc = [System.Diagnostics.Process]::Start($startInfo)
Start-Sleep -Seconds 5
if (!$proc.HasExited) { $proc.Kill(); $proc.WaitForExit(3000) | Out-Null }
$stdout = $proc.StandardOutput.ReadToEnd()
$stderr = $proc.StandardError.ReadToEnd()
$stdout | Set-Content -Path "test_diag_out.log" -Encoding UTF8
$stderr | Set-Content -Path "test_diag_err.log" -Encoding UTF8
"exit code: $($proc.ExitCode)"

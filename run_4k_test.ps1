param(
    [int]$DurationSec,
    [string]$Tag,
    [int]$CpuKillThresholdPct = 90,
    [int]$CpuStreakMax = 3,
    [int]$MemKillMB = 2048
)
$ErrorActionPreference = 'Stop'
$exe = '.\bin\auto_rotate2_test.exe'
$logOut = ("test4k_{0}_out.log" -f $Tag)
$logErr = ("test4k_{0}_err.log" -f $Tag)
$env:XFAWA_MESH='1'
$env:XFAWA_MESH_AA='xaa'
$env:XFAWA_WINDOW='3840x2160'
$env:XFAWA_PROFILE_FRAME='1'
Remove-Item Env:\XFAFA_WINDOW -ErrorAction SilentlyContinue
Remove-Item $logOut,$logErr -ErrorAction SilentlyContinue
$startInfo = New-Object System.Diagnostics.ProcessStartInfo
$startInfo.FileName = (Resolve-Path $exe).Path
$startInfo.RedirectStandardOutput = $true
$startInfo.RedirectStandardError  = $true
$startInfo.UseShellExecute = $false
$startInfo.CreateNoWindow = $false
$proc = [System.Diagnostics.Process]::Start($startInfo)
$t0 = Get-Date
$skillsCpu = New-Object System.Collections.Generic.List[double]
$skillsMem = New-Object System.Collections.Generic.List[double]
$killed = $false; $killReason = ''
$highStreak = 0
$prevCpu = $proc.TotalProcessorTime.TotalSeconds
$prevWall = $t0
while($true){
    if($proc.HasExited){ break }
    $now = Get-Date
    $elapsed = ($now - $t0).TotalSeconds
    if($elapsed -ge $DurationSec){
        try { $proc.Kill(); $proc.WaitForExit(1500) | Out-Null } catch {}; $killed = $true; $killReason = "TIMEOUT ${DurationSec}s"
        break
    }
    $cpuNow = $proc.TotalProcessorTime.TotalSeconds
    $memMB = $proc.PrivateMemorySize64 / 1MB
    $wallDelta = ($now - $prevWall).TotalSeconds
    $cpuPct = 0.0
    if($wallDelta -gt 0){ $cpuPct = 100.0 * ($cpuNow - $prevCpu) / $wallDelta / [math]::Max(1,[Environment]::ProcessorCount) }
    $prevCpu = $cpuNow; $prevWall = $now
    $skillsCpu.Add($cpuPct); $skillsMem.Add($memMB)
    if($memMB -gt $MemKillMB){ try { $proc.Kill(); $proc.WaitForExit(1500) | Out-Null } catch {}; $killed=$true; $killReason="MEM ${memMB}MB"; break }
    if($cpuPct -gt $CpuKillThresholdPct){ $highStreak++ } else { $highStreak = 0 }
    if($highStreak -ge $CpuStreakMax){ try { $proc.Kill(); $proc.WaitForExit(1500) | Out-Null } catch {}; $killed=$true; $killReason="CPU ${cpuPct}%>"+$CpuKillThresholdPct; break }
    Start-Sleep -Milliseconds 40
}
$stdout = $proc.StandardOutput.ReadToEnd()
$stderr = $proc.StandardError.ReadToEnd()
$stdout | Set-Content -Path $logOut -Encoding UTF8
$stderr | Set-Content -Path $logErr -Encoding UTF8
$txt = $stdout -replace "\x1b\[[0-9;]*m", ""
$ncpu = $skillsCpu.Count; $nmem = $skillsMem.Count
$avgCpu = if($ncpu){ [math]::Round(($skillsCpu | Measure-Object -Average).Average,1) } else { 0 }
$maxCpu = if($ncpu){ [math]::Round(($skillsCpu | Measure-Object -Maximum).Maximum,1) } else { 0 }
$avgMem = if($nmem){ [math]::Round(($skillsMem | Measure-Object -Average).Average,1) } else { 0 }
$maxMem = if($nmem){ [math]::Round(($skillsMem | Measure-Object -Maximum).Maximum,1) } else { 0 }
$fpsAvg = 0.0; $gpuAvg = 'N/A'; $gpuMax = 'N/A'
$mFps = [regex]::Matches($txt, 'Frame Total:\s+([0-9.]+)\s+ms\s+\(\s*([0-9.]+)\s+FPS\)')
if($mFps.Count -gt 0){
    $last = $mFps[$mFps.Count - 1]
    $fpsAvg = [math]::Round(1000.0 / [double]$last.Groups[1].Value, 1)
}
$mGpu = [regex]::Match($txt, 'XAA GPU:\s+([0-9.]+)\s+ms')
if($mGpu.Success){ $gpuAvg = [math]::Round([double]$mGpu.Groups[1].Value, 3) }
$mGpuP = [regex]::Match($txt, '\[OpenGLBackend\] XAA GPU:.*?avg=([0-9.]+)\s+ms.*?max=([0-9.]+)\s+ms')
if($mGpuP.Success){ $gpuMax = [math]::Round([double]$mGpuP.Groups[2].Value, 3) }
"=== 4K TEST ($Tag) ==="
"exe=$exe  target=3840x2160  aa=xaa"
"limit=${DurationSec}s  elapsed=$([math]::Round(((Get-Date)-$t0).TotalSeconds,2))s  exits=$($proc.HasExited)  rc=$(if($proc.HasExited){$proc.ExitCode}else{'-'})  killed=$killed"
"kill_reason='$killReason'"
"CPU pct samples n=$ncpu avg=$avgCpu% max=$maxCpu%"
"MEM  MB  samples n=$nmem avg=$avgMem max=$maxMem"
"FPS avg=$fpsAvg"
"GPU avg=${gpuAvg}ms  max=${gpuMax}ms"
Remove-Item Env:\XFAWA_MESH, Env:\XFAWA_MESH_AA, Env:\XFAWA_WINDOW, Env:\XFAWA_PROFILE_FRAME -ErrorAction SilentlyContinue

# regression_window_resize.ps1 - WM_SIZE path regression for xraphics (S6.5a).
#
# Verifies the window resize path with REAL resize operations (MoveWindow):
#   initial size record -> resize #1 (700x500 CLIENT) -> verify exact client
#   size + process alive + painted content + view stability -> resize #2
#   (560x420 CLIENT, continuous-resize check) -> graceful close.
#
# The desired sizes are CLIENT sizes; the outer window rectangle needed to
# achieve them is computed with AdjustWindowRect for the actual window style
# (WS_OVERLAPPEDWINDOW, DPI/border aware) - the test never assumes that the
# outer window size equals the client size.
#
# Content check: after each resize the captured window must contain
# non-background pixels (the 3D scene repaints at the new size), and the
# view must stabilise (two identical consecutive screenshots).
#
# There is NO image baseline for this test (no prior recorded hash): results
# are structural observations, reported as such.

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$XfawacPath = "",
    [string]$SourceXf = "",
    [string]$OutputRoot = "",
    [int]$SettleSeconds = 6
)

$ErrorActionPreference = 'Stop'

if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $XfawacPath) { $XfawacPath = Join-Path $RepoRoot 'build\Release\xfawac.exe' }
if (-not $SourceXf)   { $SourceXf   = Join-Path $RepoRoot 'examples\free_roam_scene.xf' }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\regression_window_resize' }

Add-Type -AssemblyName System.Drawing
Add-Type -Namespace RRZ -Name W -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);
[DllImport("user32.dll")] public static extern bool MoveWindow(System.IntPtr h, int x, int y, int w, int hh, bool repaint);
[DllImport("user32.dll")] public static extern bool GetClientRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool GetWindowRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool AdjustWindowRect(ref RECT r, uint style, bool menu);
[DllImport("user32.dll")] public static extern bool PrintWindow(System.IntPtr h, System.IntPtr dc, uint flags);
public struct RECT { public int L, T, R, B; }
'@

$script:Failed = $false
function Write-Info($msg)  { Write-Output "[resize-reg] $msg" }
function Write-Fail($test, $phase, $detail) {
    Write-Output "[resize-reg] FAIL  test=$test phase=$phase detail=$detail"
    $script:Failed = $true
}

function Shot([System.IntPtr]$hwnd, [int]$w, [int]$h, [string]$path) {
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [RRZ.W]::PrintWindow($hwnd, $dc, 2) | Out-Null
    $g.ReleaseHdc($dc); $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
}

function ShotDiff([string]$p1, [string]$p2) {
    $a = [System.Drawing.Bitmap]::FromFile($p1)
    $b = [System.Drawing.Bitmap]::FromFile($p2)
    $diff = 0
    for ($y = 0; $y -lt $a.Height; $y += 2) {
        for ($x = 0; $x -lt $a.Width; $x += 2) {
            if ($a.GetPixel($x, $y).ToArgb() -ne $b.GetPixel($x, $y).ToArgb()) { $diff++ }
        }
    }
    $a.Dispose(); $b.Dispose()
    return $diff
}

function Test-ContentPainted([string]$png) {
    $bmp = [System.Drawing.Bitmap]::FromFile($png)
    $nonBg = 0; $samples = 0
    for ($y = 0; $y -lt $bmp.Height; $y += 4) {
        for ($x = 0; $x -lt $bmp.Width; $x += 4) {
            $px = $bmp.GetPixel($x, $y); $samples++
            if (-not ($px.R -gt 240 -and $px.G -gt 240 -and $px.B -gt 240)) { $nonBg++ }
        }
    }
    $bmp.Dispose()
    return @{ nonBg = $nonBg; samples = $samples }
}

# ---- 0. Preflight ----
if (-not (Test-Path $XfawacPath)) { Write-Fail 'preflight' 'TOOLING_MISSING' "$XfawacPath"; exit 1 }
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"

# ---- 1. Compile ----
$exe = Join-Path $runRoot 'free_roam_under_test.exe'
$eapB = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
& $XfawacPath $SourceXf -o $exe 2>&1 | Out-File (Join-Path $runRoot 'compile.log') -Encoding utf8
$compileExit = $LASTEXITCODE; $ErrorActionPreference = $eapB
if ($compileExit -ne 0 -or -not (Test-Path $exe)) {
    Write-Fail 'compile' 'COMPILE_FAILED' (Join-Path $runRoot 'compile.log'); exit 1
}
Write-Info "compiled: $exe"

# ---- 2. Launch (default overlapped window, no XFAWA_WINDOW override) ----
$p = Start-Process -FilePath $exe -WorkingDirectory $runRoot -PassThru `
     -RedirectStandardOutput (Join-Path $runRoot 'stdout.log') `
     -RedirectStandardError (Join-Path $runRoot 'stderr.log')
$null = $p.Handle
Start-Sleep -Seconds $SettleSeconds
if ($p.MainWindowHandle -eq [IntPtr]::Zero) { Start-Sleep -Seconds 4 }
$hwnd = $p.MainWindowHandle
if ($hwnd -eq [IntPtr]::Zero -or $p.HasExited) {
    Write-Fail 'launch' 'WINDOW_MISSING' "hwnd=$hwnd exited=$($p.HasExited)"
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
    exit 1
}
$cr0 = New-Object RRZ.W+RECT
[RRZ.W]::GetClientRect($hwnd, [ref]$cr0) | Out-Null
$initClient = "$($cr0.R - $cr0.L)x$($cr0.B - $cr0.T)"
Write-Info "initial client: $initClient"

try {
    # ---- 3. Two sequential resizes (700x500 then 560x420, CLIENT sizes) ----
    foreach ($target in @(@{ w = 700; h = 500; tag = 'r1' }, @{ w = 560; h = 420; tag = 'r2' })) {
        $t = $target.tag
        # Compute the outer rect that yields the requested client size for the
        # current style (DPI/border aware, same mechanism the OS applies).
        $adj = New-Object RRZ.W+RECT
        $adj.L = 0; $adj.T = 0; $adj.R = $target.w; $adj.B = $target.h
        [RRZ.W]::AdjustWindowRect([ref]$adj, 0x00CF0000, $false) | Out-Null   # WS_OVERLAPPEDWINDOW
        $outerW = $adj.R - $adj.L
        $outerH = $adj.B - $adj.T

        [RRZ.W]::MoveWindow($hwnd, 8, 8, $outerW, $outerH, $true) | Out-Null
        Start-Sleep -Milliseconds 1200   # WM_SIZE + repaint settle

        $cr = New-Object RRZ.W+RECT
        [RRZ.W]::GetClientRect($hwnd, [ref]$cr) | Out-Null
        $cw = $cr.R - $cr.L; $ch = $cr.B - $cr.T
        if ($cw -ne $target.w -or $ch -ne $target.h) {
            Write-Fail $t 'CLIENT_SIZE' "expected $($target.w)x$($target.h), got ${cw}x${ch}"
            continue
        }
        if ($p.HasExited) { Write-Fail $t 'PROCESS_DIED' 'target exited during resize'; break }

        Shot $hwnd ($cw + 16) ($ch + 40) "$runRoot\${t}_shot.png"
        $content = Test-ContentPainted "$runRoot\${t}_shot.png"
        if ($content.nonBg -le 0) {
            Write-Fail $t 'CONTENT_BLANK' 'no non-background pixels after resize'
            continue
        }
        # repaint stability at the new size (two identical shots 700ms apart)
        Shot $hwnd ($cw + 16) ($ch + 40) "$runRoot\${t}_stabA.png"
        Start-Sleep -Milliseconds 700
        Shot $hwnd ($cw + 16) ($ch + 40) "$runRoot\${t}_stabB.png"
        $stab = ShotDiff "$runRoot\${t}_stabA.png" "$runRoot\${t}_stabB.png"
        if ($stab -ne 0) {
            Write-Fail $t 'NOT_STABLE' "content keeps changing at new size (diff=$stab)"
            continue
        }
        Write-Info ("PASS  test=$t client=$($target.w)x$($target.h) content nonBg=$($content.nonBg)/$($content.samples) stable")
    }
} finally {
    # graceful close (original path)
    [RRZ.W]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    if (-not $p.WaitForExit(8000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
}

$exitOk = ($p.ExitCode -eq 0)
if (-not $exitOk) { Write-Fail 'close' 'ABNORMAL_EXIT' "exit code $($p.ExitCode)" }
else { Write-Info "close: graceful, exit=0" }

Write-Info "artifacts: $runRoot"
if ($script:Failed) { Write-Info 'RESULT: FAILED'; exit 1 }
Write-Info 'RESULT: PASSED'
exit 0

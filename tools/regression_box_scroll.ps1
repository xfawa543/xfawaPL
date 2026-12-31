# regression_box_scroll.ps1 - box wheel-scroll regression for xraphics (S6.5f).
#
# Uses app_calculator's display box (300x50, visible ~34px). Clicks RND 4
# times to accumulate 5 lines of text (~100px), which overflows the visible
# area. Then scrolls the wheel over the box and verifies the scroll offset
# changed by comparing screenshots (content shifts vertically).
#
# Wheel delta: positive = scroll up = decrease scrollOffset (content moves
# down); negative = scroll down = increase scrollOffset (content moves up).
# Original semantics preserved verbatim in uiScrollBox.

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$XfawacPath = "",
    [string]$OutputRoot = "",
    [int]$SettleSeconds = 6
)

$ErrorActionPreference = 'Stop'

if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $XfawacPath) { $XfawacPath = Join-Path $RepoRoot 'build\Release\xfawac.exe' }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\regression_box_scroll' }

Add-Type -AssemblyName System.Drawing
Add-Type -Namespace RBS -Name W -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);
[DllImport("user32.dll")] public static extern IntPtr SendMessage(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, int data, UIntPtr extra);
[DllImport("user32.dll")] public static extern bool GetWindowRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);
[DllImport("user32.dll")] public static extern bool PrintWindow(System.IntPtr h, System.IntPtr dc, uint flags);
[DllImport("user32.dll")] public static extern bool ClientToScreen(System.IntPtr h, ref POINT p);
public struct RECT { public int L, T, R, B; }
public struct POINT { public int X, Y; }
'@

$script:Failed = $false
function Write-Info($msg)  { Write-Output "[box-scroll] $msg" }
function Write-Fail($test, $phase, $detail) {
    Write-Output "[box-scroll] FAIL  test=$test phase=$phase detail=$detail"
    $script:Failed = $true
}

function Shot([System.IntPtr]$hwnd, [int]$w, [int]$h, [string]$path) {
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [RBS.W]::PrintWindow($hwnd, $dc, 2) | Out-Null
    $g.ReleaseHdc($dc); $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
}

function ShotDiff([string]$p1, [string]$p2) {
    $a = [System.Drawing.Bitmap]::FromFile($p1)
    $b = [System.Drawing.Bitmap]::FromFile($p2)
    $diff = 0
    for ($y = 0; $y -lt $a.Height; $y++) {
        for ($x = 0; $x -lt $a.Width; $x++) {
            if ($a.GetPixel($x, $y).ToArgb() -ne $b.GetPixel($x, $y).ToArgb()) { $diff++ }
        }
    }
    $a.Dispose(); $b.Dispose()
    return $diff
}

function Wait-Stable($hwnd, $w, $h, $dir, $tag, [int]$tries) {
    foreach ($i in 1..$tries) {
        Shot $hwnd $w $h "$dir\${tag}_gateA.png"
        Start-Sleep -Milliseconds 700
        Shot $hwnd $w $h "$dir\${tag}_gateB.png"
        if ((ShotDiff "$dir\${tag}_gateA.png" "$dir\${tag}_gateB.png") -eq 0) { return $true }
        Start-Sleep -Seconds 1
    }
    return $false
}

# ---- 0. Preflight ----
if (-not (Test-Path $XfawacPath)) { Write-Fail 'preflight' 'TOOLING_MISSING' "$XfawacPath"; exit 1 }
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"

# ---- 1. Compile ----
$exe = Join-Path $runRoot 'app_calculator.exe'
$eapB = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
& $XfawacPath (Join-Path $RepoRoot 'examples\app_calculator.xf') -o $exe 2>&1 | Out-Null
$compileExit = $LASTEXITCODE; $ErrorActionPreference = $eapB
if ($compileExit -ne 0 -or -not (Test-Path $exe)) {
    Write-Fail 'compile' 'COMPILE_FAILED' (Join-Path $runRoot 'compile.log'); exit 1
}
Write-Info "compiled: $exe"

# ---- 2. Launch + focus ----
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
[RBS.W]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 300
$wr = New-Object RBS.W+RECT
[RBS.W]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$w = $wr.R - $wr.L; $h = $wr.B - $wr.T

try {
    # ---- 3. Accumulate text: click RND (60,135) 4 times ----
    # Display box: client (25,45,300x50). After 4 clicks: text = "0" + 4 random
    # lines separated by "\r\n" → ~5 lines × ~20px = ~100px > visible 34px.
    foreach ($i in 1..4) {
        $pt = New-Object RBS.W+POINT; $pt.X = $wr.L + 60; $pt.Y = $wr.T + 135
        [RBS.W]::SetCursorPos($pt.X, $pt.Y) | Out-Null
        Start-Sleep -Milliseconds 100
        [RBS.W]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 80
        [RBS.W]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 500
    }
    if (-not (Wait-Stable $hwnd $w $h $runRoot 'accum' 4)) {
        Write-Fail 'accumulate' 'UNSTABLE' 'view never stabilised after RND clicks'
    } else {
        Shot $hwnd $w $h "$runRoot\before_scroll.png"
        Write-Info 'text accumulated (4 RND clicks); ready to scroll'

        # ---- 4. Scroll down (posted WM_MOUSEWHEEL, delta = -120) ----
        # Display box center in client coords: (25+150, 45+25) = (175,70)
        # WM_MOUSEWHEEL (0x020A): wParam high word = wheel delta, lParam = client pt.
        # Posted delivery (deterministic; physical wheel events route through
        # OS focus chain which is unreliable in automation, same as keyboard).
        $spt = New-Object RBS.W+POINT
        $spt.X = $wr.L + 8 + 175; $spt.Y = $wr.T + 31 + 70
        [RBS.W]::SetCursorPos($spt.X, $spt.Y) | Out-Null
        Start-Sleep -Milliseconds 150
        # WM_MOUSEWHEEL lParam = SCREEN coordinates (the handler calls
        # ScreenToClient internally). Convert client (175,70) to screen.
        $cpt = New-Object RBS.W+POINT; $cpt.X = 175; $cpt.Y = 70
        [RBS.W]::ClientToScreen($hwnd, [ref]$cpt) | Out-Null
        $cLp = [IntPtr](($cpt.Y -shl 16) -bor ($cpt.X -band 0xFFFF))
        foreach ($i in 1..4) {
            $wP = [IntPtr]((-120) * 65536)
            [RBS.W]::SendMessage($hwnd, 0x020A, $wP, $cLp) | Out-Null
            Start-Sleep -Milliseconds 150
        }
        Start-Sleep -Milliseconds 800
        Shot $hwnd $w $h "$runRoot\after_scroll_down.png"

        $dDown = ShotDiff "$runRoot\before_scroll.png" "$runRoot\after_scroll_down.png"
        if ($dDown -le 0) {
            Write-Fail 'scroll_down' 'NO_EFFECT' "no visual change after wheel-down (diff=$dDown)"
        } else {
            Write-Info "PASS  scroll_down: content shifted (diff=$dDown px)"
        }

        # ---- 5. Scroll up (posted WM_MOUSEWHEEL, delta = +120) ----
        foreach ($i in 1..5) {
            $wP = [IntPtr](120 * 65536)
            [RBS.W]::SendMessage($hwnd, 0x020A, $wP, $cLp) | Out-Null
            Start-Sleep -Milliseconds 150
        }
        Start-Sleep -Milliseconds 800
        Shot $hwnd $w $h "$runRoot\after_scroll_up.png"

        $dUp = ShotDiff "$runRoot\after_scroll_down.png" "$runRoot\after_scroll_up.png"
        if ($dUp -le 0) {
            Write-Fail 'scroll_up' 'NO_EFFECT' "no visual change after wheel-up (diff=$dUp)"
        } else {
            Write-Info "PASS  scroll_up: content shifted back (diff=$dUp px)"
        }
    }
} finally {
    if (-not $p.HasExited) {
        [RBS.W]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        if (-not $p.WaitForExit(8000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
    }
}

if ($p.ExitCode -ne 0 -and -not $script:Failed) {
    Write-Fail 'close' 'ABNORMAL_EXIT' "exit code $($p.ExitCode)"
}
Write-Info "artifacts: $runRoot"
if ($script:Failed) { Write-Info 'RESULT: FAILED'; exit 1 }
Write-Info 'RESULT: PASSED'
exit 0

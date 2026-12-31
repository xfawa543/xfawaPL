# regression_ui_triggers.ps1 - button trigger regression for xraphics (S6.5d).
#
# Verifies the three button trigger types with generated minimal scenes and
# OBSERVABLE geometry changes:
#
#   Scene W  window-click() : any click (non-button area) activates the
#           button's x-animation -> button moves from x=10 to x=460.
#   Scene K  key-click:"A"  : posted WM_KEYDOWN VK_A activates -> same move.
#   Scene B  button-click   : posted WM_LBUTTONDOWN on the button itself
#           activates -> same move. (Posted click also fires the handler;
#           these scenes have NO handler body, so no MessageBox interference.)
#
# Four-layer assertions per scene:
#   input layer  - posted messages (documented: message-path, NOT physical
#                  device input; physical mouse injection was unreliable in
#                  automation, S6.5a/b; physical keyboard IME-flaky)
#   trigger layer- inferred: without the trigger the button never moves
#                  (no autonomous animation exists)
#   state layer  - button RESTS at the target x after the animation window
#                  (active=false on completion) - post-shots stability-gated
#   presentation - origin crop vacates (background shows) AND destination
#                  crop gains the button (non-background), both asserted
#
# Animation semantics verified from code (xr_ui.cpp): animation(init,target)
# duration defaults to 1000ms; trigger sets active=true + startTime=0;
# updateAnimation lerps currentValue over elapsed time; completion sets
# active=false. Wait is bounded at 2.5s (duration + settle), not infinite.

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$XfawacPath = "",
    [string]$OutputRoot = "",
    [int]$SettleSeconds = 6,
    [string]$Mode = "all"   # all | window | key | button
)

$ErrorActionPreference = 'Stop'

if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $XfawacPath) { $XfawacPath = Join-Path $RepoRoot 'build\Release\xfawac.exe' }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\regression_ui_triggers' }

Add-Type -AssemblyName System.Drawing
Add-Type -Namespace RTG -Name W -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);
[DllImport("user32.dll")] public static extern bool GetWindowRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool GetClientRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);
[DllImport("user32.dll")] public static extern bool PrintWindow(System.IntPtr h, System.IntPtr dc, uint flags);
public struct RECT { public int L, T, R, B; }
'@

$script:Failed = $false
function Write-Info($msg)  { Write-Output "[trig-reg] $msg" }
function Write-Fail($test, $phase, $detail) {
    Write-Output "[trig-reg] FAIL  test=$test phase=$phase detail=$detail"
    $script:Failed = $true
}

function Shot([System.IntPtr]$hwnd, [int]$w, [int]$h, [string]$path) {
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [RTG.W]::PrintWindow($hwnd, $dc, 2) | Out-Null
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

# Pixel sample in client space (bitmap offset = borders computed by caller).
function Sample-Client($png, $cx, $cy, $bx, $ty) {
    $bmp = [System.Drawing.Bitmap]::FromFile($png)
    $p = $bmp.GetPixel($cx + $bx, $cy + $ty)
    $bmp.Dispose()
    return $p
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

# ---- 1. Generate minimal trigger scenes (isolated: run directory only) ----
# Written WITHOUT BOM (the xfawa lexer does not skip a UTF-8 BOM).
# Scenes are 600x300 white; button (10,80,100,40); x-animation moves x to 460
# (460+100=560 fits inside 600). Animations live INSIDE animation-trigger{}
# so they do NOT auto-activate on load.
function Write-Scene($path, $triggerBlock) {
    $xssPath = $path -replace '\.xf$', '.xss'
    $xssName = [IO.Path]::GetFileName($xssPath)
    $xf = "#trig_scene {`n    fn main() {`n        window {`n            width: 600`n            height: 300`n            title: `"trig`"`n            color: white`n            style: `"$xssName`"`n`n            button {`n                x: 10`n                y: 80`n                width: 100`n                height: 40`n                text: `"Animated Button`"`n            }`n        }`n    }`n}`n"
    [IO.File]::WriteAllText($path, $xf)
    # The style carries the trigger + ALL FOUR animation channels.
    # Runtime semantics (verified S6.5d): a trigger activates x/y/width/height
    # animations unconditionally - channels NOT defined in the style animate
    # their defaults (0 -> 0), collapsing the button to 0x0 at y=0. Defining
    # all four keeps the button whole while it moves.
    $xss = "button {`nbackground-color: #808080`nborder-radius: 0`nborder-width: 0`nanimation-trigger {`n$triggerBlock`nx-animation: animation(10, 460)`ny-animation: animation(80, 80)`nwidth-animation: animation(100, 100)`nheight-animation: animation(40, 40)`n}`n}`n"
    [IO.File]::WriteAllText($xssPath, $xss)
}

$scenes = @(
    @{ tag = 'window'; trigger = 'window-click()' },
    @{ tag = 'key';    trigger = 'key-click: "A"' },
    @{ tag = 'button'; trigger = 'button-click: "b1"' }
)
foreach ($s in $scenes) {
    Write-Scene (Join-Path $runRoot "trig_$($s.tag).xf") $s.trigger
}

# Compile all scenes
$exes = @{}
foreach ($s in $scenes) {
    $exe = Join-Path $runRoot "trig_$($s.tag).exe"
    $eapB = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    & $XfawacPath (Join-Path $runRoot "trig_$($s.tag).xf") -o $exe 2>&1 | Out-Null
    $ec = $LASTEXITCODE; $ErrorActionPreference = $eapB
    if ($ec -ne 0 -or -not (Test-Path $exe)) {
        Write-Fail $s.tag 'COMPILE_FAILED' "scene compile exit=$ec"; exit 1
    }
    $exes[$s.tag] = $exe
}
Write-Info "scenes compiled: $($scenes.tag -join ', ')"

# ---- 2. Per-scene trigger test ----
$ORIGIN_X = 10; $DEST_X = 460; $BTN_Y = 80
$ORIGIN_CX = $ORIGIN_X + 50   # button center x at origin
$DEST_CX = $DEST_X + 50       # button center x at destination
$BTN_CY = 80 + 20             # button center y

foreach ($s in $scenes) {
    $tag = $s.tag
    if ($Mode -ne 'all' -and $Mode -ne $tag) { continue }
    $p = Start-Process -FilePath $exes[$tag] -WorkingDirectory $runRoot -PassThru `
         -RedirectStandardOutput "$runRoot\${tag}_stdout.log" `
         -RedirectStandardError "$runRoot\${tag}_stderr.log"
    $null = $p.Handle
    Start-Sleep -Seconds $SettleSeconds
    if ($p.MainWindowHandle -eq [IntPtr]::Zero) { Start-Sleep -Seconds 4 }
    $hwnd = $p.MainWindowHandle
    if ($hwnd -eq [IntPtr]::Zero -or $p.HasExited) {
        Write-Fail $tag 'LAUNCH_FAILED' "hwnd=$hwnd exited=$($p.HasExited)"
        if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
        continue
    }
    [RTG.W]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 300
    $wr = New-Object RTG.W+RECT
    [RTG.W]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
    $cr = New-Object RTG.W+RECT
    [RTG.W]::GetClientRect($hwnd, [ref]$cr) | Out-Null
    $w = $wr.R - $wr.L; $h = $wr.B - $wr.T
    $cw = $cr.R - $cr.L; $ch = $cr.B - $cr.T
    $bx = [int](($w - $cw) / 2); $ty = $h - $ch - $bx
    Write-Info "scene=$tag window=$($w)x$($h) client=${cw}x${ch} offset=($bx,$ty)"

    try {
        # input-layer precondition: view stable before triggering
        if (-not (Wait-Stable $hwnd $w $h $runRoot "$tag-pre" 4)) {
            Write-Fail $tag 'PRE_UNSTABLE' 'view never stabilised before trigger'
            continue
        }
        Shot $hwnd $w $h "$runRoot\${tag}_before.png"
        $oBefore = Sample-Client "$runRoot\${tag}_before.png" $ORIGIN_CX $BTN_CY $bx $ty
        Write-Info "scene=$tag origin pixel before: R$($oBefore.R) G$($oBefore.G) B$($oBefore.B) (button grey expected)"

        # ---- trigger injection (input layer) ----
        if ($tag -eq 'window' -or $tag -eq 'button') {
            # posted WM_LBUTTONDOWN/UP. window-click: click at (300,150) -
            # a non-button client area point. button-click: click the button
            # center (60,100).
            $cx = 300; $cy = 150
            if ($tag -eq 'button') { $cx = 60; $cy = 100 }
            $lp = [IntPtr](($cy -shl 16) -bor ($cx -band 0xFFFF))
            [RTG.W]::PostMessage($hwnd, 0x0201, [IntPtr]1, $lp) | Out-Null
            Start-Sleep -Milliseconds 200
            [RTG.W]::PostMessage($hwnd, 0x0202, [IntPtr]0, $lp) | Out-Null
        } else {
            # key-click "A": posted WM_KEYDOWN/UP VK_A (message path)
            [RTG.W]::PostMessage($hwnd, 0x0100, [IntPtr]0x41, [IntPtr]::Zero) | Out-Null
            Start-Sleep -Milliseconds 200
            [RTG.W]::PostMessage($hwnd, 0x0101, [IntPtr]0x41, [IntPtr]::Zero) | Out-Null
        }

        # ---- bounded wait for the 1000ms animation ----
        Start-Sleep -Milliseconds 2500

        Shot $hwnd $w $h "$runRoot\${tag}_after.png"

        # ---- presentation layer: origin vacated + destination occupied ----
        # NOTE: the pixel behind the button is the 3D render sky (dark
        # R17 G21 B25), NOT the white DIB clear color - the mesh/march
        # background overwrites the GDI fill before buttons are painted.
        $oAfter = Sample-Client "$runRoot\${tag}_after.png" $ORIGIN_CX $BTN_CY $bx $ty
        $dAfter = Sample-Client "$runRoot\${tag}_after.png" $DEST_CX $BTN_CY $bx $ty
        $isGrey = { $p = $args[0]; ([Math]::Abs($p.R - 128) -lt 25 -and [Math]::Abs($p.G - 128) -lt 25 -and [Math]::Abs($p.B - 128) -lt 25) }
        $originVacated = -not (& $isGrey $oAfter)
        $destOccupied = & $isGrey $dAfter

        # ---- state layer: motion completed -> view rests at final position ----
        $rested = Wait-Stable $hwnd $w $h $runRoot "$tag-post" 4

        if (-not $originVacated) {
            Write-Fail $tag 'ORIGIN_NOT_VACATED' "origin pixel after: R$($oAfter.R) G$($oAfter.G) B$($oAfter.B) - trigger likely not activated or animation broken"
        } elseif (-not $destOccupied) {
            Write-Fail $tag 'DEST_NOT_OCCUPIED' "destination pixel after: R$($dAfter.R) G$($dAfter.G) B$($dAfter.B)"
        } elseif (-not $rested) {
            Write-Fail $tag 'NOT_RESTING' 'view kept changing after the animation window (2.5s)'
        } else {
            Write-Info ("PASS  scene=$tag trigger activated; origin vacated (R$($oAfter.R) G$($oAfter.G) B$($oAfter.B)); destination occupied (R$($dAfter.R) G$($dAfter.G) B$($dAfter.B)); view at rest")
        }
    } finally {
        if (-not $p.HasExited) {
            [RTG.W]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
            if (-not $p.WaitForExit(8000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
        }
    }
}

Write-Info "artifacts: $runRoot"
if ($script:Failed) { Write-Info 'RESULT: FAILED'; exit 1 }
Write-Info 'RESULT: PASSED'
exit 0

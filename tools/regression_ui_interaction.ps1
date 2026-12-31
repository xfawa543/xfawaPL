# regression_ui_interaction.ps1 - UI interaction regression for xraphics (S6.5b).
#
# Verifies real UI interaction chains through injected clicks and posted
# messages, with REGION-SCOPED screenshot assertions:
#
#   T1  window_button_logic : click "Run logic"    -> print(7, logbox)
#       -> handler dispatch -> xr_append_box -> box repaint (logbox crop
#       must change; changes outside the box are recorded but not asserted).
#   T2  window_button_logic : click "Branch again" -> while { print(i, logbox) }
#       -> second handler + loop body -> logbox crop changes again.
#   T3  app_calculator      : click RND -> random value appended to display;
#       click CLR -> "0" appended -> display crop changes again (append
#       semantics: xr_append_box appends lines, it does NOT replace text).
#   T4  generated input_edit scene (temp file in the run directory):
#       click the input (focus -> "|" caret) -> posted WM_CHAR 'A','B' ->
#       text becomes "AB|"; posted WM_KEYDOWN VK_BACK -> "A|". Both steps
#       must visibly change the input crop. Posted delivery bypasses the OS
#       focus/IME chain (deterministic); focus itself is set by a real mouse
#       click. Physical typing was verified once manually (S6.2) and is IME
#       dependent.
#
# Method provenance (S6.3b/S6.4b/S6.5a): SetCursorPos + mouse_event clicks,
# PrintWindow(PW_RENDERFULLCONTENT) screenshots, stability gating (two
# consecutive identical screenshots before acting), PostMessage(WM_CLOSE)
# graceful close.
#
# Prerequisites: real Windows desktop session; compiler at
# build\Release\xfawac.exe (resolves internal\xraphics.lib next to itself).

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$XfawacPath = "",
    [string]$OutputRoot = "",
    [int]$SettleSeconds = 6,
    [string]$Mode = 'all',  # all | logic | calc | inputedit
    [switch]$ClickPhysical  # use real cursor+mouse_event instead of posted WM_LBUTTONDOWN
)

$ErrorActionPreference = 'Stop'

if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $XfawacPath) { $XfawacPath = Join-Path $RepoRoot 'build\Release\xfawac.exe' }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\regression_ui_interaction' }

Add-Type -AssemblyName System.Drawing
Add-Type -Namespace RUI -Name W -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, int data, UIntPtr extra);
[DllImport("user32.dll")] public static extern bool GetWindowRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool GetClientRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
[DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(POINT p);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);
[DllImport("user32.dll")] public static extern bool PrintWindow(System.IntPtr h, System.IntPtr dc, uint flags);
public struct RECT { public int L, T, R, B; }
public struct POINT { public int X, Y; }
'@

$script:Failed = $false
function Write-Info($msg)  { Write-Output "[ui-reg] $msg" }
function Write-Fail($test, $phase, $detail) {
    Write-Output "[ui-reg] FAIL  test=$test phase=$phase detail=$detail"
    $script:Failed = $true
}

function Shot([System.IntPtr]$hwnd, [int]$w, [int]$h, [string]$path) {
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [RUI.W]::PrintWindow($hwnd, $dc, 2) | Out-Null
    $g.ReleaseHdc($dc); $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
}

function ShotDiff([string]$p1, [string]$p2) {
    $a = [System.Drawing.Bitmap]::FromFile($p1)
    $b = [System.Drawing.Bitmap]::FromFile($p2)
    $diff = 0
    for ($y = 0; $y -lt $a.Height; $y += 1) {
        for ($x = 0; $x -lt $a.Width; $x += 1) {
            if ($a.GetPixel($x, $y).ToArgb() -ne $b.GetPixel($x, $y).ToArgb()) { $diff++ }
        }
    }
    $a.Dispose(); $b.Dispose()
    return $diff
}

# Region-scoped diff: compares a client-space crop between two full-window
# screenshots. $bx/$ty = bitmap offset of the client origin (window borders).
function CropDiff([string]$p1, [string]$p2, [int]$x, [int]$y, [int]$w, [int]$h, [int]$bx, [int]$ty) {
    $a = [System.Drawing.Bitmap]::FromFile($p1)
    $b = [System.Drawing.Bitmap]::FromFile($p2)
    $inDiff = 0; $outDiff = 0
    for ($yy = 0; $yy -lt $a.Height; $yy += 1) {
        for ($xx = 0; $xx -lt $a.Width; $xx += 1) {
            $same = $a.GetPixel($xx, $yy).ToArgb() -eq $b.GetPixel($xx, $yy).ToArgb()
            if (-not $same) {
                $inCrop = ($xx -ge ($x + $bx)) -and ($xx -lt ($x + $bx + $w)) -and `
                          ($yy -ge ($y + $ty)) -and ($yy -lt ($y + $ty + $h))
                if ($inCrop) { $inDiff++ } else { $outDiff++ }
            }
        }
    }
    $a.Dispose(); $b.Dispose()
    return @{ inDiff = $inDiff; outDiff = $outDiff }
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

function Click-Client($hwnd, $rL, $rT, $cx, $cy, $tag, [bool]$physical) {
    if (-not $physical) {
        # posted delivery (default): WM_LBUTTONDOWN/UP straight to the WndProc
        # with client coordinates in lParam. Deterministic - OS mouse routing
        # (focus/occlusion/foreground rules) is not the runtime's concern.
        # Verified to reach the handler and update the box (S6.5b).
        $lp = [IntPtr](($cy -shl 16) -bor ($cx -band 0xFFFF))
        [RUI.W]::PostMessage($hwnd, 0x0201, [IntPtr]1, $lp) | Out-Null
        Start-Sleep -Milliseconds 200
        [RUI.W]::PostMessage($hwnd, 0x0202, [IntPtr]0, $lp) | Out-Null
        return
    }
    # physical delivery (optional; goes to whatever window is under the cursor)
    $pt = New-Object RUI.W+POINT; $pt.X = $rL + $cx; $pt.Y = $rT + $cy
    $ok = [RUI.W]::SetCursorPos($pt.X, $pt.Y)
    Start-Sleep -Milliseconds 120
    $cur = New-Object RUI.W+POINT
    [RUI.W]::GetCursorPos([ref]$cur) | Out-Null
    $under = [RUI.W]::WindowFromPoint($cur)
    Write-Output "[ui-reg] DIAG $tag click=($($pt.X),$($pt.Y)) set=$ok cursor=($($cur.X),$($cur.Y)) under=$under target=$hwnd hit=$($under -eq $hwnd)"
    [RUI.W]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 100
    [RUI.W]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
}

# Shared launch: compile already done by caller; returns context hashtable.
function Start-Target($exe, $runRoot, $tag) {
    $p = Start-Process -FilePath $exe -WorkingDirectory $runRoot -PassThru `
         -RedirectStandardOutput "$runRoot\${tag}_stdout.log" `
         -RedirectStandardError "$runRoot\${tag}_stderr.log"
    $null = $p.Handle
    Start-Sleep -Seconds 5
    if ($p.MainWindowHandle -eq [IntPtr]::Zero) { Start-Sleep -Seconds 4 }
    $hwnd = $p.MainWindowHandle
    if ($hwnd -eq [IntPtr]::Zero -or $p.HasExited) {
        Write-Fail $tag 'LAUNCH_FAILED' "hwnd=$hwnd exited=$($p.HasExited)"
        if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
        return $null
    }
    [RUI.W]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 300
    $wr = New-Object RUI.W+RECT
    [RUI.W]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
    $cr = New-Object RUI.W+RECT
    [RUI.W]::GetClientRect($hwnd, [ref]$cr) | Out-Null
    $cw = $cr.R - $cr.L; $ch = $cr.B - $cr.T
    $bx = [int](($wr.R - $wr.L - $cw) / 2)          # left/right border
    $ty = ($wr.B - $wr.T) - $ch - $bx               # top chrome (title bar)
    return @{ p = $p; hwnd = $hwnd; w = ($wr.R - $wr.L); h = ($wr.B - $wr.T); cw = $cw; ch = $ch; bx = $bx; ty = $ty; rL = $wr.L; rT = $wr.T }
}

# ---- 0. Preflight ----
if (-not (Test-Path $XfawacPath)) { Write-Fail 'preflight' 'TOOLING_MISSING' "$XfawacPath"; exit 1 }
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"

# ---- 1. Compile targets ----
$targets = @()
foreach ($spec in @(@{ name = 'window_button_logic'; src = 'examples\window_button_logic.xf' },
                    @{ name = 'app_calculator';      src = 'examples\app_calculator.xf' })) {
    $exe = Join-Path $runRoot "$($spec.name).exe"
    $eapB = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    & $XfawacPath (Join-Path $RepoRoot $spec.src) -o $exe 2>&1 | Out-Null
    $ec = $LASTEXITCODE; $ErrorActionPreference = $eapB
    if ($ec -ne 0 -or -not (Test-Path $exe)) {
        Write-Fail $spec.name 'COMPILE_FAILED' "exit=$ec"; exit 1
    }
    $targets += @{ name = $spec.name; exe = $exe }
}
# T4: generated input-edit scene (isolated: written into the run directory).
# NOTE: written WITHOUT a BOM - the xfawa lexer does not skip a UTF-8 BOM
# (PS 5.1's Out-File -Encoding utf8 would emit one and break parsing).
$inputXf = Join-Path $runRoot 'input_edit.xf'
[System.IO.File]::WriteAllText($inputXf, @'
#input_edit {
    fn main() {
        window {
            width: 400
            height: 300
            title: "S65b input edit"

            input {
                id: edit1
                x: 40
                y: 40
                width: 300
                height: 40
            }
        }
    }
}
'@)
$exe4 = Join-Path $runRoot 'input_edit.exe'
$eapB = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
& $XfawacPath $inputXf -o $exe4 2>&1 | Out-Null
$ec = $LASTEXITCODE; $ErrorActionPreference = $eapB
if ($ec -ne 0 -or -not (Test-Path $exe4)) { Write-Fail 'inputedit' 'COMPILE_FAILED' "exit=$ec"; exit 1 }

# ---- 2. T1/T2: window_button_logic ----
if ($Mode -in 'all', 'logic') {
    $ctx = Start-Target (Join-Path $runRoot 'window_button_logic.exe') $runRoot 'logic'
    if ($ctx) {
        try {
            if (-not (Wait-Stable $ctx.hwnd $ctx.w $ctx.h $runRoot 'logic-pre' 4)) {
                Write-Fail 'T1' 'PRE_UNSTABLE' 'window never stabilised'
            } else {
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\logic_T1_before.png"
                # T1: "Run logic" at client (32,32,180x44) -> click (122,54)
                Click-Client $ctx.hwnd $ctx.rL $ctx.rT 122 54 'T1' $ClickPhysical
                Start-Sleep -Milliseconds 900
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\logic_T1_after.png"
                # logbox at client (280,32,200x180)
                $d = CropDiff "$runRoot\logic_T1_before.png" "$runRoot\logic_T1_after.png" 280 32 200 180 $ctx.bx $ctx.ty
                if ($d.inDiff -gt 0) { Write-Info "PASS  T1 Run logic: logbox inDiff=$($d.inDiff) (outside=$($d.outDiff))" }
                else { Write-Fail 'T1' 'NO_BOX_CHANGE' "logbox inDiff=0 (outside=$($d.outDiff)) - handler/print/append/repaint chain broken or click missed" }

                # T2: "Branch again" at client (32,96,220x44) -> click (142,118)
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\logic_T2_before.png"
                Click-Client $ctx.hwnd $ctx.rL $ctx.rT 142 118 'T2' $ClickPhysical
                Start-Sleep -Milliseconds 900
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\logic_T2_after.png"
                $d2 = CropDiff "$runRoot\logic_T2_before.png" "$runRoot\logic_T2_after.png" 280 32 200 180 $ctx.bx $ctx.ty
                if ($d2.inDiff -gt 0) { Write-Info "PASS  T2 Branch again: logbox inDiff=$($d2.inDiff) (outside=$($d2.outDiff))" }
                else { Write-Fail 'T2' 'NO_BOX_CHANGE' "logbox inDiff=0 (outside=$($d2.outDiff))" }
            }
        } finally {
            if (-not $ctx.p.HasExited) {
                [RUI.W]::PostMessage($ctx.hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
                if (-not $ctx.p.WaitForExit(8000)) { Stop-Process -Id $ctx.p.Id -Force -ErrorAction SilentlyContinue }
            }
        }
    }
}

# ---- 3. T3: app_calculator (RND then CLR, display box) ----
if ($Mode -in 'all', 'calc') {
    $ctx = Start-Target (Join-Path $runRoot 'app_calculator.exe') $runRoot 'calc'
    if ($ctx) {
        try {
            if (-not (Wait-Stable $ctx.hwnd $ctx.w $ctx.h $runRoot 'calc-pre' 4)) {
                Write-Fail 'T3' 'PRE_UNSTABLE' 'window never stabilised'
            } else {
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\calc_T3_before.png"
                # RND at client (25,110,70x50) -> click (60,135); random 1..100 appended
                Click-Client $ctx.hwnd $ctx.rL $ctx.rT 60 135 'T3r' $ClickPhysical
                Start-Sleep -Milliseconds 900
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\calc_T3_rnd.png"
                # CLR at client (265,110,60x50) -> click (295,135); appends "0"
                Click-Client $ctx.hwnd $ctx.rL $ctx.rT 295 135 'T3c' $ClickPhysical
                Start-Sleep -Milliseconds 900
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\calc_T3_clr.png"
                # display box at client (25,45,300x50)
                $dRnd = CropDiff "$runRoot\calc_T3_before.png" "$runRoot\calc_T3_rnd.png" 25 45 300 50 $ctx.bx $ctx.ty
                $dClr = CropDiff "$runRoot\calc_T3_rnd.png" "$runRoot\calc_T3_clr.png" 25 45 300 50 $ctx.bx $ctx.ty
                if ($dRnd.inDiff -le 0) {
                    Write-Fail 'T3' 'RND_NO_CHANGE' "display inDiff=0 after RND click"
                } elseif ($dClr.inDiff -le 0) {
                    Write-Fail 'T3' 'CLR_NO_CHANGE' "display inDiff=0 after CLR click"
                } else {
                    Write-Info "PASS  T3 calculator: RND inDiff=$($dRnd.inDiff), CLR inDiff=$($dClr.inDiff) (display box updated twice)"
                }
            }
        } finally {
            if (-not $ctx.p.HasExited) {
                [RUI.W]::PostMessage($ctx.hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
                if (-not $ctx.p.WaitForExit(8000)) { Stop-Process -Id $ctx.p.Id -Force -ErrorAction SilentlyContinue }
            }
        }
    }
}

# ---- 4. T4: input edit (generated scene; posted WM_CHAR / VK_BACK) ----
if ($Mode -in 'all', 'inputedit') {
    $ctx = Start-Target $exe4 $runRoot 'inputedit'
    if ($ctx) {
        try {
            if (-not (Wait-Stable $ctx.hwnd $ctx.w $ctx.h $runRoot 'ie-pre' 4)) {
                Write-Fail 'T4' 'PRE_UNSTABLE' 'window never stabilised'
            } else {
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\ie_T4_before.png"
                # click the input (client 40,40,300x40) -> focused (caret "|")
                Click-Client $ctx.hwnd $ctx.rL $ctx.rT 190 60 'T4' $ClickPhysical
                Start-Sleep -Milliseconds 600
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\ie_T4_focused.png"
                # posted WM_CHAR 'A','B' -> text "AB" (caret shown -> "AB|")
                [RUI.W]::PostMessage($ctx.hwnd, 0x0102, [IntPtr]0x41, [IntPtr]::Zero) | Out-Null
                Start-Sleep -Milliseconds 150
                [RUI.W]::PostMessage($ctx.hwnd, 0x0102, [IntPtr]0x42, [IntPtr]::Zero) | Out-Null
                Start-Sleep -Milliseconds 700
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\ie_T4_typed.png"
                # posted WM_KEYDOWN VK_BACK -> pop_back -> "A|"
                [RUI.W]::PostMessage($ctx.hwnd, 0x0100, [IntPtr]0x08, [IntPtr]::Zero) | Out-Null
                Start-Sleep -Milliseconds 700
                Shot $ctx.hwnd $ctx.w $ctx.h "$runRoot\ie_T4_back.png"
                # input crop at client (40,40,300,40)
                $dType = CropDiff "$runRoot\ie_T4_focused.png" "$runRoot\ie_T4_typed.png" 40 40 300 40 $ctx.bx $ctx.ty
                $dBack = CropDiff "$runRoot\ie_T4_typed.png" "$runRoot\ie_T4_back.png" 40 40 300 40 $ctx.bx $ctx.ty
                if ($dType.inDiff -le 0) {
                    Write-Fail 'T4' 'TYPING_NO_CHANGE' "input crop inDiff=0 after WM_CHAR A/B"
                } elseif ($dBack.inDiff -le 0) {
                    Write-Fail 'T4' 'BACKSPACE_NO_CHANGE' "input crop inDiff=0 after VK_BACK"
                } else {
                    Write-Info "PASS  T4 input edit: typing inDiff=$($dType.inDiff), backspace inDiff=$($dBack.inDiff)"
                }
            }
        } finally {
            if (-not $ctx.p.HasExited) {
                [RUI.W]::PostMessage($ctx.hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
                if (-not $ctx.p.WaitForExit(8000)) { Stop-Process -Id $ctx.p.Id -Force -ErrorAction SilentlyContinue }
            }
        }
    }
}

Write-Info "artifacts: $runRoot"
if ($script:Failed) { Write-Info 'RESULT: FAILED'; exit 1 }
Write-Info 'RESULT: PASSED'
exit 0

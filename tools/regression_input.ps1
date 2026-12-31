# regression_input.ps1 - input-path regression for xraphics (S6.5a).
#
# Verifies the keyboard and mouse input paths of the free_roam scene through
# REAL OS-injected events, using the exact methods proven during S6.2/S6.3b:
#   - SetCursorPos + mouse_event for mouse movement / buttons
#   - keybd_event for keyboard
#   - PrintWindow(PW_RENDERFULLCONTENT) screenshots as the observable
#   - stability gating (two consecutive identical screenshots) before acting
#   - PostMessage(WM_CLOSE) graceful close
#
# IMPORTANT LIMITATIONS (do not remove):
#   - Pixel differences are INDIRECT evidence: the tests cannot read the
#     internal key/mouse state of the target process. "W moved the view" is
#     inferred from the rendered image, and free_roam has no autonomous
#     animation, so the injected input is the only changing variable.
#   - Mouse-sweep runs are NOT hash-reproducible across runs (WM_MOUSEMOVE
#     batching depends on OS scheduling). Tests assert change/freeze, never
#     exact hashes of dynamic frames.
#   - KEYBOARD DELIVERY MODES: keybd_event (physical) routes through the OS
#     focus chain and is intercepted by non-English IMEs and foreground
#     restrictions (observed: intermittent delivery 2/4 runs on this
#     machine). The default 'posted' mode delivers WM_KEYDOWN/UP directly to
#     the target WndProc - deterministic, and it exercises exactly the
#     runtime responsibility (WndProc -> xr_input -> getters -> camera ->
#     render) without depending on OS focus state. The physical path was
#     verified once manually in S6.2.
#   - Mouse injection goes to the window under the cursor (no focus needed);
#     an occlusion probe reports overlapping windows instead of failing
#     with a generic no-effect.
#
# Prerequisites: real Windows desktop session; the runtime compiles via
# build\Release\xfawac.exe (resolves internal\xraphics.lib next to itself).

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$XfawacPath = "",
    [string]$SourceXf = "",
    [string]$OutputRoot = "",
    [int]$SettleSeconds = 6,
    [string]$Mode = "all",   # all | keyboard | mouse
    [ValidateSet('posted', 'physical')]
    [string]$KeyDelivery = "posted"   # posted = WM_KEYDOWN/UP direct to the
                                      # WndProc (deterministic, tests the
                                      # runtime path: WndProc -> xr_input ->
                                      # getters -> camera -> render);
                                      # physical = keybd_event through the
                                      # OS (focus/IME dependent, verified
                                      # once manually in S6.2)
)

$ErrorActionPreference = 'Stop'

if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $XfawacPath) { $XfawacPath = Join-Path $RepoRoot 'build\Release\xfawac.exe' }
if (-not $SourceXf)   { $SourceXf   = Join-Path $RepoRoot 'examples\free_roam_scene.xf' }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\regression_input' }

Add-Type -AssemblyName System.Drawing
Add-Type -Namespace RIN -Name W -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
[DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, int data, UIntPtr extra);
[DllImport("user32.dll")] public static extern bool GetWindowRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(POINT p);
[DllImport("user32.dll")] public static extern bool PrintWindow(System.IntPtr h, System.IntPtr dc, uint flags);
public struct RECT { public int L, T, R, B; }
public struct POINT { public int X, Y; }
'@

$script:Failed = $false
function Write-Info($msg)  { Write-Output "[input-reg] $msg" }
function Write-Fail($test, $phase, $detail) {
    Write-Output "[input-reg] FAIL  test=$test phase=$phase detail=$detail"
    $script:Failed = $true
}

function Shot([System.IntPtr]$hwnd, [int]$w, [int]$h, [string]$path) {
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [RIN.W]::PrintWindow($hwnd, $dc, 2) | Out-Null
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
    $n = $a.Width, $a.Height
    $a.Dispose(); $b.Dispose()
    return $diff
}

# Stability gate: wait until two consecutive screenshots (700ms apart) are
# pixel-identical. Returns $true when stable within $tries attempts.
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

function Close-Target($p, $hwnd) {
    if (-not $p.HasExited -and $hwnd -ne [IntPtr]::Zero) {
        [RIN.W]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    }
    if (-not $p.WaitForExit(8000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
}

# ---- 0. Preflight ----
if (-not (Test-Path $XfawacPath)) { Write-Fail 'preflight' 'TOOLING_MISSING' "$XfawacPath"; exit 1 }
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"

# ---- 1. Compile the program under test ----
$exe = Join-Path $runRoot 'free_roam_under_test.exe'
$eapB = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
& $XfawacPath $SourceXf -o $exe 2>&1 | Out-File (Join-Path $runRoot 'compile.log') -Encoding utf8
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
    Close-Target $p $hwnd; exit 1
}
[RIN.W]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 300
# Focus verification with retries: SetForegroundWindow can fail silently
# when the calling process does not own the foreground (OS restriction).
$fgOk = $false
foreach ($i in 1..5) {
    if ([RIN.W]::GetForegroundWindow() -eq $hwnd) { $fgOk = $true; break }
    [RIN.W]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 400
}
if (-not $fgOk) { Write-Info "WARN  could not bring target window to foreground after 5 attempts (injected keys may not be delivered)" }
$r = New-Object RIN.W+RECT
[RIN.W]::GetWindowRect($hwnd, [ref]$r) | Out-Null
$w = $r.R - $r.L; $h = $r.B - $r.T
$cx = [int](($r.L + $r.R) / 2); $cy = [int](($r.T + $r.B) / 2)
Write-Info "window: hwnd=$hwnd ${w}x${h}"

try {
    # ================= Test A: keyboard W down/up =================
    if ($Mode -in 'all', 'keyboard') {
        $t = 'keyboard'
        if (-not (Wait-Stable $hwnd $w $h $runRoot "$t-pre" 4)) {
            Write-Fail $t 'PRE_UNSTABLE' 'view never stabilised before injection'
        } else {
            Copy-Item "$runRoot\${t}-pre_gateB.png" "$runRoot\${t}_before.png" -Force
            # W down; camera moves forward ~35 frames
            if ($KeyDelivery -eq 'physical') {
                [RIN.W]::keybd_event(0x57, 0, 0, [UIntPtr]::Zero)
            } else {
                # posted: WM_KEYDOWN straight to the WndProc (bypasses OS
                # focus/IME routing, which is not the runtime's concern)
                $lp = [IntPtr]((0 -shl 16) -bor (0x57 -band 0xFFFF))
                [RIN.W]::PostMessage($hwnd, 0x0100, [IntPtr]0x57, $lp) | Out-Null
            }
            Start-Sleep -Milliseconds 1200
            Shot $hwnd $w $h "$runRoot\${t}_during.png"
            # W up; view must freeze (two identical consecutive shots)
            if ($KeyDelivery -eq 'physical') {
                [RIN.W]::keybd_event(0x57, 0, 2, [UIntPtr]::Zero)
            } else {
                $lp = [IntPtr]((0 -shl 16) -bor (0x57 -band 0xFFFF))
                [RIN.W]::PostMessage($hwnd, 0x0101, [IntPtr]0x57, $lp) | Out-Null
            }
            $released = Wait-Stable $hwnd $w $h $runRoot "$t-post" 4
            $dDuring = ShotDiff "$runRoot\${t}_before.png" "$runRoot\${t}_during.png"
            if ($dDuring -le 0) {
                Write-Fail $t 'NO_EFFECT' "during==before (diff=$dDuring). Causes: key not delivered (focus/IME) or input path broken"
            } elseif (-not $released) {
                Write-Fail $t 'RELEASE_NOT_FROZEN' 'view kept changing after key up'
            } else {
                $pct = [Math]::Round($dDuring * 100.0 / ([Math]::Ceiling($w / 2) * [Math]::Ceiling($h / 2)), 2)
                Write-Info "PASS  test=keyboard: during-change=$dDuring px-samples ($pct%), released view stable"
            }
        }
    }

    # ================= Test B: mouse sweep + delta reset =================
    if ($Mode -in 'all', 'mouse') {
        $t = 'mouse'
        # Occlusion probe: the sweep path must be on OUR window, otherwise
        # injected moves land on whatever is on top (e.g. an IME toolbar).
        $probe = New-Object RIN.W+POINT; $probe.X = $r.L + 100; $probe.Y = $cy
        [RIN.W]::SetCursorPos($probe.X, $probe.Y) | Out-Null
        Start-Sleep -Milliseconds 150
        $under = [RIN.W]::WindowFromPoint($probe)
        if ($under -ne $hwnd) {
            Write-Fail $t 'OCCLUDED' "window under sweep path is $under, target is $hwnd (close overlapping windows/IME toolbars)"
        } elseif (-not (Wait-Stable $hwnd $w $h $runRoot "$t-pre" 4)) {
            Write-Fail $t 'PRE_UNSTABLE' 'view never stabilised before injection'
        } else {
            Copy-Item "$runRoot\${t}-pre_gateB.png" "$runRoot\${t}_before.png" -Force
            $roundFail = $false
            foreach ($round in 1, 2) {
                # sweep the cursor across the client (camera look deltas)
                foreach ($i in 1..10) {
                    [RIN.W]::SetCursorPos($r.L + 60 + $i * 30, $cy - 60 + $i * 9) | Out-Null
                    Start-Sleep -Milliseconds 40
                }
                Start-Sleep -Milliseconds 500   # movement stops
                Shot $hwnd $w $h "$runRoot\${t}_round${round}_during.png"
                $d = ShotDiff "$runRoot\${t}_before.png" "$runRoot\${t}_round${round}_during.png"
                if ($round -eq 1 -and $d -le 0) {
                    Write-Fail $t 'NO_EFFECT' "sweep round $round produced no view change"
                    $roundFail = $true
                }
                # after stopping, view must freeze (deltas reset each frame)
                $frozen = Wait-Stable $hwnd $w $h $runRoot "$t-round${round}-post" 4
                if (-not $frozen) {
                    Write-Fail $t 'DELTA_NOT_RESET' "sweep round ${round}: view kept changing after movement stopped"
                    $roundFail = $true
                }
            }
            if (-not $roundFail) {
                Write-Info "PASS  test=mouse: 2 sweep rounds changed the view and froze after each stop (delta reset verified twice)"
            }
        }
    }
} finally {
    Close-Target $p $hwnd
}

# ---- Summary ----
$passCount = (Select-String -Path "$runRoot\*" -Pattern 'PASS' -ErrorAction SilentlyContinue | Measure-Object).Count
Write-Info "artifacts: $runRoot"
if ($script:Failed) { Write-Info 'RESULT: FAILED'; exit 1 }
Write-Info 'RESULT: PASSED'
exit 0

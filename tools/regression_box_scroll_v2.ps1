# regression_box_scroll_v2.ps1 - box wheel-scroll regression v2 (S6.5k).
#
# Purpose: rebuild the box wheel-scroll regression as a diagnosable,
# repeatable chain with explicit PASS/FAIL/NOT_VERIFIED per stage.
# Runtime source is NOT modified by this script.
#
# Design (layered):
#   A. Scene validity   - window created, box painted, FILL click accumulates
#                         distinct multi-line text (overflow precondition).
#   B. Message delivery - PostMessage only, recorded per delivery:
#                         WM_LBUTTONDOWN/UP lParam = CLIENT coords;
#                         WM_MOUSEWHEEL lParam = SCREEN coords (the runtime
#                         handler calls ScreenToClient, xfawa_winrt.cpp:1398).
#   C. State change     - no public scrollOffset accessor exists (audit fact),
#                         so state change is proven indirectly:
#                         pre-fill wheel must be a no-op (no overflow ->
#                         uiScrollBox returns false = negative control),
#                         post-fill wheel must move content (positive control)
#                         and must eventually clamp (two consecutive identical
#                         captures after further scrolling).
#   D. Final pixels     - region-scoped diffs on the box rect only, plus a
#                         full round-trip check: after clamping, scrolling up
#                         must return the box region to the exact pre-scroll
#                         capture (diff == 0).
#
# All runs write to an independent timestamped directory; nothing is deleted
# or overwritten. summary.json carries machine-readable results; the exit
# code is 0 only when every executed check passed.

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
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\regression_box_scroll_v2' }

Add-Type -AssemblyName System.Drawing
Add-Type -Namespace BSV2 -Name W -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);
[DllImport("user32.dll")] public static extern bool GetWindowRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool GetClientRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(System.IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);
[DllImport("user32.dll")] public static extern bool PrintWindow(System.IntPtr h, System.IntPtr dc, uint flags);
public struct RECT { public int L, T, R, B; }
public struct POINT { public int X, Y; }
'@

# ---- test scene geometry (must match the generated .xf below) ----
$script:BoxX = 40; $script:BoxY = 40; $script:BoxW = 300; $script:BoxH = 100
$script:BtnX = 40; $script:BtnY = 170; $script:BtnW = 120; $script:BtnH = 45
$script:WheelDelta = -120   # one notch down: uiScrollBox moves content up 20px

$script:Failed = $false
$script:Checks = New-Object System.Collections.Generic.List[object]
$script:Deliveries = New-Object System.Collections.Generic.List[object]

function Add-Check($id, $status, $detail) {
    $script:Checks.Add([pscustomobject]@{ check = $id; status = $status; detail = "$detail" })
    Write-Output "[bsv2] $status  $id  $detail"
    if ($status -eq 'FAIL') { $script:Failed = $true }
}
function Add-Delivery($method, $msg, $target, $cx, $cy, $sx, $sy, $delta, $count) {
    $script:Deliveries.Add([pscustomobject]@{
        method = $method; message = $msg; target = ("0x{0:X}" -f $target.ToInt64())
        clientX = $cx; clientY = $cy; screenX = $sx; screenY = $sy
        wheelDelta = $delta; repeat = $count; at = (Get-Date -Format 'HH:mm:ss.fff')
    })
}
function Write-Info($msg) { Write-Output "[bsv2] $msg" }

# Shared geometry defaults (overwritten after launch; used by early-exit summary).
$script:GeomHwnd = [IntPtr]::Zero
$script:GeomRect = 'n/a'
$script:GeomClient = 'n/a'
$script:GeomOffset = 'n/a'

function Write-SummaryAndExit([int]$code) {
    $failedCount = ($script:Checks | Where-Object { $_.status -eq 'FAIL' }).Count
    $notVerified = ($script:Checks | Where-Object { $_.status -eq 'NOT_VERIFIED' }).Count
    $result = if ($failedCount -gt 0) { 'FAILED' } elseif ($notVerified -gt 0) { 'INCONCLUSIVE' } else { 'PASSED' }
    $summary = [pscustomobject]@{
        test        = 'regression_box_scroll_v2'
        version     = 'S6.5k-v2'
        startedAt   = $script:RunStart
        finishedAt  = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
        compiler    = $XfawacPath
        scene       = $script:ScenePath
        window      = [pscustomobject]@{ hwnd = ("0x{0:X}" -f $script:GeomHwnd.ToInt64()); rect = $script:GeomRect; client = $script:GeomClient; clientOriginOffset = $script:GeomOffset }
        boxRect     = [pscustomobject]@{ x = $script:BoxX; y = $script:BoxY; w = $script:BoxW; h = $script:BoxH }
        deliveries  = $script:Deliveries
        checks      = $script:Checks
        failedCount = $failedCount
        notVerified = $notVerified
        result      = $result
    }
    $json = $summary | ConvertTo-Json -Depth 6
    [IO.File]::WriteAllText((Join-Path $script:RunRoot 'summary.json'), $json)
    Write-Info "artifacts: $($script:RunRoot)"
    Write-Info "RESULT: $result"
    exit $code
}

function Shot([System.IntPtr]$hwnd, [int]$w, [int]$h, [string]$path) {
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [BSV2.W]::PrintWindow($hwnd, $dc, 2) | Out-Null
    $g.ReleaseHdc($dc); $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
}

# Region diff: compare only the box rect (bitmap coords = client + border offset).
function Region-Diff([string]$p1, [string]$p2, [int]$rx, [int]$ry, [int]$rw, [int]$rh) {
    $a = [System.Drawing.Bitmap]::FromFile($p1)
    $b = [System.Drawing.Bitmap]::FromFile($p2)
    $maxX = [Math]::Min($rx + $rw, [Math]::Min($a.Width, $b.Width))
    $maxY = [Math]::Min($ry + $rh, [Math]::Min($a.Height, $b.Height))
    $diff = 0
    for ($y = $ry; $y -lt $maxY; $y++) {
        for ($x = $rx; $x -lt $maxX; $x++) {
            $pa = $a.GetPixel($x, $y); $pb = $b.GetPixel($x, $y)
            if ($pa.ToArgb() -ne $pb.ToArgb()) { $diff++ }
        }
    }
    $a.Dispose(); $b.Dispose()
    return $diff
}

function Wait-StableRegion($hwnd, $w, $h, $dir, $tag, [int]$tries, $rx, $ry, $rw, $rh) {
    foreach ($i in 1..$tries) {
        Shot $hwnd $w $h "$dir\${tag}_gateA.png"
        Start-Sleep -Milliseconds 700
        Shot $hwnd $w $h "$dir\${tag}_gateB.png"
        if ((Region-Diff "$dir\${tag}_gateA.png" "$dir\${tag}_gateB.png" $rx $ry $rw $rh) -eq 0) { return $true }
        Start-Sleep -Milliseconds 800
    }
    return $false
}

function Send-Click($hwnd, [int]$clientX, [int]$clientY) {
    $cpt = New-Object BSV2.W+POINT; $cpt.X = $clientX; $cpt.Y = $clientY
    [BSV2.W]::ClientToScreen($hwnd, [ref]$cpt) | Out-Null
    $lp = [IntPtr](($clientY -shl 16) -bor ($clientX -band 0xFFFF))
    $okD = [BSV2.W]::PostMessage($hwnd, 0x0201, [IntPtr]1, $lp)   # WM_LBUTTONDOWN, MK_LBUTTON
    Start-Sleep -Milliseconds 90
    $okU = [BSV2.W]::PostMessage($hwnd, 0x0202, [IntPtr]0, $lp)   # WM_LBUTTONUP
    Add-Delivery 'PostMessage' 'WM_LBUTTONDOWN/UP' $hwnd $clientX $clientY $cpt.X $cpt.Y 0 1
    return ($okD -and $okU)
}

function Send-Wheel($hwnd, [int]$clientX, [int]$clientY, [int]$delta, [int]$count) {
    # WM_MOUSEWHEEL lParam carries SCREEN coordinates (runtime ScreenToClient).
    $cpt = New-Object BSV2.W+POINT; $cpt.X = $clientX; $cpt.Y = $clientY
    [BSV2.W]::ClientToScreen($hwnd, [ref]$cpt) | Out-Null
    $lp = [IntPtr](($cpt.Y -shl 16) -bor ($cpt.X -band 0xFFFF))
    $wp = [IntPtr]($delta * 65536)
    $ok = $true
    foreach ($i in 1..$count) {
        $ok = $ok -and [BSV2.W]::PostMessage($hwnd, 0x020A, $wp, $lp)
        Start-Sleep -Milliseconds 160
    }
    Add-Delivery 'PostMessage' 'WM_MOUSEWHEEL' $hwnd $clientX $clientY $cpt.X $cpt.Y $delta $count
    return $ok
}

# ============================ main ============================
$script:RunStart = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'

if (-not (Test-Path $XfawacPath)) {
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $script:RunRoot = Join-Path $OutputRoot $stamp
    $script:ScenePath = 'n/a'
    New-Item -ItemType Directory -Force -Path $script:RunRoot | Out-Null
    Add-Check 'preflight' 'FAIL' "tooling missing: $XfawacPath"
    Write-SummaryAndExit 1
}
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$script:RunRoot = Join-Path $OutputRoot $stamp
$runRoot = $script:RunRoot
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"

# ---- 1. compile dedicated scene ----
$scenePath = Join-Path $runRoot 'box_scroll_v2.xf'
$script:ScenePath = $scenePath
$xf = "#box_scroll_v2 {`n    fn main() {`n        window {`n            width: 400`n            height: 300`n            title: `"Box Scroll V2`"`n`n            box {`n                id: log`n                x: $($script:BoxX)`n                y: $($script:BoxY)`n                width: $($script:BoxW)`n                height: $($script:BoxH)`n                text: `"TOP-MARKER`"`n            }`n`n            button {`n                x: $($script:BtnX)`n                y: $($script:BtnY)`n                width: $($script:BtnW)`n                height: $($script:BtnH)`n                text: `"FILL`"`n`n                print(`"LINE-01-alpha`", log)`n                print(`"LINE-02-bravo`", log)`n                print(`"LINE-03-charlie`", log)`n                print(`"LINE-04-delta`", log)`n                print(`"LINE-05-echo`", log)`n                print(`"LINE-06-foxtrot`", log)`n                print(`"LINE-07-golf`", log)`n                print(`"LINE-08-hotel`", log)`n            }`n        }`n    }`n}`n"
[IO.File]::WriteAllText($scenePath, $xf)

$exe = Join-Path $runRoot 'box_scroll_v2.exe'
$eapB = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
& $XfawacPath $scenePath -o $exe 2>&1 | Out-File (Join-Path $runRoot 'compile.log') -Encoding utf8
$compileExit = $LASTEXITCODE; $ErrorActionPreference = $eapB
if ($compileExit -ne 0 -or -not (Test-Path $exe)) {
    Add-Check 'compile' 'FAIL' "exit=$compileExit see compile.log"
    Write-SummaryAndExit 1
}
Add-Check 'compile' 'PASS' $exe

# ---- 2. launch ----
$p = Start-Process -FilePath $exe -WorkingDirectory $runRoot -PassThru `
     -RedirectStandardOutput (Join-Path $runRoot 'stdout.log') `
     -RedirectStandardError (Join-Path $runRoot 'stderr.log')
$null = $p.Handle
Start-Sleep -Seconds $SettleSeconds
if ($p.MainWindowHandle -eq [IntPtr]::Zero) { Start-Sleep -Seconds 4 }
$hwnd = $p.MainWindowHandle
if ($hwnd -eq [IntPtr]::Zero -or $p.HasExited) {
    Add-Check 'launch' 'FAIL' "hwnd=$hwnd exited=$($p.HasExited)"
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
    # downstream checks never ran
    Add-Check 'scene_validity' 'NOT_VERIFIED' 'launch failed'
    Add-Check 'prefill_noop_control' 'NOT_VERIFIED' 'launch failed'
    Add-Check 'fill_applied' 'NOT_VERIFIED' 'launch failed'
    Add-Check 'scroll_effective_down' 'NOT_VERIFIED' 'launch failed'
    Add-Check 'scroll_clamp_max' 'NOT_VERIFIED' 'launch failed'
    Add-Check 'scroll_effective_up' 'NOT_VERIFIED' 'launch failed'
    Add-Check 'scroll_return_top' 'NOT_VERIFIED' 'launch failed'
    Write-SummaryAndExit 1
}
Add-Check 'launch' 'PASS' "hwnd=$hwnd pid=$($p.Id)"
[BSV2.W]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 300

# ---- 3. geometry (dynamic, no border-width assumptions) ----
$wr = New-Object BSV2.W+RECT; [BSV2.W]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$cr = New-Object BSV2.W+RECT; [BSV2.W]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$org = New-Object BSV2.W+POINT; $org.X = 0; $org.Y = 0
[BSV2.W]::ClientToScreen($hwnd, [ref]$org) | Out-Null
$ox = $org.X - $wr.L; $oy = $org.Y - $wr.T   # bitmap offset of client (0,0)
$w = $wr.R - $wr.L; $h = $wr.B - $wr.T
$script:GeomHwnd = $hwnd
$script:GeomRect = "$($wr.L),$($wr.T) $($w)x$h"
$script:GeomClient = "$($cr.R - $cr.L)x$($cr.B - $cr.T)"
$script:GeomOffset = "+$ox,+$oy"
# box rect in bitmap coords
$rx = $script:BoxX + $ox; $ry = $script:BoxY + $oy
$rw = $script:BoxW;        $rh = $script:BoxH
# wheel target: box center (client coords)
$wcx = $script:BoxX + [int]($script:BoxW / 2)
$wcy = $script:BoxY + [int]($script:BoxH / 2)
# FILL button center (client coords)
$bcx = $script:BtnX + [int]($script:BtnW / 2)
$bcy = $script:BtnY + [int]($script:BtnH / 2)
Write-Info "window $($w)x$h clientOrigin(+${ox},+${oy}) boxRect=($rx,$ry ${rw}x${rh}) wheelPt=($wcx,$wcy) client"

try {
    # ---- 4. stage A: scene validity ----
    if (-not (Wait-StableRegion $hwnd $w $h $runRoot 'initial' 4 $rx $ry $rw $rh)) {
        Add-Check 'scene_validity' 'FAIL' 'box region never stabilised at startup'
    } else {
        Shot $hwnd $w $h "$runRoot\initial.png"
        # box interior painted? (paintBox fills RGB(240,240,240))
        $bi = [System.Drawing.Bitmap]::FromFile("$runRoot\initial.png")
        $px = $bi.GetPixel($rx + [int]($rw/2), $ry + 6)
        $bi.Dispose()
        if ([Math]::Abs($px.R - 240) -le 20 -and [Math]::Abs($px.G - 240) -le 20 -and [Math]::Abs($px.B - 240) -le 20) {
            Add-Check 'scene_validity' 'PASS' "box painted (sample R$($px.R) G$($px.G) B$($px.B))"
        } else {
            Add-Check 'scene_validity' 'FAIL' "box interior not light-gray (R$($px.R) G$($px.G) B$($px.B)) - scene/paint suspect"
        }

        # ---- 5. negative control: wheel before fill must be a no-op ----
        $null = Send-Wheel $hwnd $wcx $wcy $script:WheelDelta 2
        Start-Sleep -Milliseconds 900
        Shot $hwnd $w $h "$runRoot\prefill_wheel.png"
        $dNop = Region-Diff "$runRoot\initial.png" "$runRoot\prefill_wheel.png" $rx $ry $rw $rh
        if ($dNop -eq 0) {
            Add-Check 'prefill_noop_control' 'PASS' "no overflow yet -> wheel no-op confirmed (diff=0)"
        } else {
            Add-Check 'prefill_noop_control' 'FAIL' "unexpected change before fill (diff=$dNop) - scene polluted or scroll of short text moved pixels"
        }

        # ---- 6. fill: one click appends 8 distinct lines ----
        $null = Send-Click $hwnd $bcx $bcy
        Start-Sleep -Milliseconds 1200
        if (-not (Wait-StableRegion $hwnd $w $h $runRoot 'filled' 4 $rx $ry $rw $rh)) {
            Add-Check 'fill_applied' 'FAIL' 'box region never stabilised after FILL click'
        } else {
            Shot $hwnd $w $h "$runRoot\filled.png"
            $dFill = Region-Diff "$runRoot\prefill_wheel.png" "$runRoot\filled.png" $rx $ry $rw $rh
            if ($dFill -gt 0) {
                Add-Check 'fill_applied' 'PASS' "text accumulated (region diff=$dFill px); overflow expected (~9 lines vs visible 84px)"
            } else {
                Add-Check 'fill_applied' 'FAIL' 'FILL click produced no text change - click delivery or handler suspect; scroll checks below are inconclusive'
            }

            if ($dFill -gt 0) {
                # ---- 7. S1: one wheel-down notch must move content ----
                $null = Send-Wheel $hwnd $wcx $wcy $script:WheelDelta 1
                Start-Sleep -Milliseconds 900
                Shot $hwnd $w $h "$runRoot\down1.png"
                $dDown = Region-Diff "$runRoot\filled.png" "$runRoot\down1.png" $rx $ry $rw $rh
                if ($dDown -gt 0) {
                    Add-Check 'scroll_effective_down' 'PASS' "content moved after 1 notch (diff=$dDown px)"
                } else {
                    Add-Check 'scroll_effective_down' 'FAIL' 'no change after wheel-down despite overflow - scroll path suspect'
                }

                # ---- 8. S2: keep scrolling down until clamped (adaptive) ----
                $clamped = $false; $notches = 1
                $prev = "$runRoot\down1.png"
                for ($i = 1; $i -le 10; $i++) {
                    $null = Send-Wheel $hwnd $wcx $wcy $script:WheelDelta 2
                    Start-Sleep -Milliseconds 800
                    $cur = "$runRoot\clamp_$i.png"
                    Shot $hwnd $w $h $cur
                    $notches += 2
                    if ((Region-Diff $prev $cur $rx $ry $rw $rh) -eq 0) { $clamped = $true; break }
                    $prev = $cur
                }
                if ($clamped) {
                    Copy-Item $cur "$runRoot\clamped.png" -Force
                    Add-Check 'scroll_clamp_max' 'PASS' "clamped at maxScroll after ~$notches notches (offset stop changing)"
                } else {
                    Add-Check 'scroll_clamp_max' 'FAIL' "offset kept changing after $notches notches - clamp logic or hit-test suspect"
                }

                # ---- 9. S3: one wheel-up must move content back ----
                $null = Send-Wheel $hwnd $wcx $wcy 120 1
                Start-Sleep -Milliseconds 900
                Shot $hwnd $w $h "$runRoot\up1.png"
                $dUp = Region-Diff "$runRoot\clamped.png" "$runRoot\up1.png" $rx $ry $rw $rh
                if ($dUp -gt 0) {
                    Add-Check 'scroll_effective_up' 'PASS' "content moved back after 1 notch up (diff=$dUp px)"
                } else {
                    Add-Check 'scroll_effective_up' 'FAIL' 'no change after wheel-up from clamped state'
                }

                # ---- 10. S4: scroll back to top must reproduce filled.png exactly ----
                $backTop = $false
                $prevU = "$runRoot\up1.png"
                for ($i = 1; $i -le 10; $i++) {
                    $null = Send-Wheel $hwnd $wcx $wcy 120 2
                    Start-Sleep -Milliseconds 800
                    $curU = "$runRoot\up_$i.png"
                    Shot $hwnd $w $h $curU
                    if ((Region-Diff "$runRoot\filled.png" $curU $rx $ry $rw $rh) -eq 0) { $backTop = $true; break }
                    $prevU = $curU
                }
                if ($backTop) {
                    Add-Check 'scroll_return_top' 'PASS' 'round-trip: box region identical to pre-scroll filled state'
                } else {
                    $dTail = Region-Diff "$runRoot\filled.png" $prevU $rx $ry $rw $rh
                    Add-Check 'scroll_return_top' 'FAIL' "box region did not return to top state (residual diff=$dTail)"
                }
            } else {
                Add-Check 'scroll_effective_down' 'NOT_VERIFIED' 'fill failed'
                Add-Check 'scroll_clamp_max' 'NOT_VERIFIED' 'fill failed'
                Add-Check 'scroll_effective_up' 'NOT_VERIFIED' 'fill failed'
                Add-Check 'scroll_return_top' 'NOT_VERIFIED' 'fill failed'
            }
        }
    }
} finally {
    if (-not $p.HasExited) {
        [BSV2.W]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        if (-not $p.WaitForExit(8000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
    }
}

if ($p.ExitCode -ne 0 -and -not $script:Failed) {
    Add-Check 'close' 'FAIL' "app exit code $($p.ExitCode)"
}

# ---- 11. summary.json ----
Write-SummaryAndExit $(if (-not $script:Failed) { 0 } else { 1 })

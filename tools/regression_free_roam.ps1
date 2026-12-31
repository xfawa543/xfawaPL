# regression_free_roam.ps1 - automated rendering regression for xraphics (S5.1).
#
# Verifies the free_roam scene (examples/free_roam_scene.xf, window 960x640)
# across the three AA modes against the recorded baseline hashes, using the
# exact capture mechanism that has been verified since phase 1:
#   XFAWA_SAVE_FRAME=200 -> the GL backend captures the presented framebuffer
#   on the 200th Present() call (glReadPixels AFTER the AA pass) to
#   <tag>_200.bmp in the working directory.
#
# Capture-mechanism note (honest limitations, do not remove):
#   - "frame 200" means the 200th Present() call of the GL backend, NOT the
#     200th simulated/rasterized frame. Raster and present are decoupled by
#     the async PBO readback; the 200th present reliably shows the steady
#     -state image (verified byte-identical across phases 1-5).
#   - Frames 1..~5 sit in a documented startup transient (mesh pipeline init
#     racing early presents); early-frame captures are NOT deterministic and
#     are intentionally not used as a pass criterion.
#   - The window client area is 944x601 for a 960x640 window (standard chrome
#     at 100% DPI). All baseline hashes were captured at 944x601.
#   - If the process does not reach 200 presents before the settle window
#     elapses, no BMP is written: the script retries once and otherwise
#     reports CAPTURE_MISSING (never a silent pass).
#
# Baseline provenance: the three hashes below were extracted from the S5
# verification captures (free_roam_scene.xf compiled by build\Release\xfawac
# .exe + the S5 runtime, same modes, same capture flow); those captures in
# turn matched the phase-1 baseline byte-for-byte.
#
# The script never overwrites baselines. To update them, edit this file
# explicitly after a reviewed rendering-intentional change.

#requires -Version 5.1
param(
    [string]$RepoRoot = "",
    [string]$XfawacPath = "",
    [string]$SourceXf = "",
    [string]$OutputRoot = "",
    [int]$SettleSeconds = 12,
    [int]$MaxAttempts = 2,
    # Override ONLY to exercise the failure path (e.g. a deliberately wrong
    # hash). Production runs must use the embedded baselines. From a -File
    # command line use the string form "mode:64hexhash" (';'-separated);
    # hashtable form works when dot-sourced or via -Command.
    [object]$Baselines = $null,
    [int]$SaveFrame = 200
)

$ErrorActionPreference = 'Stop'

if (-not $RepoRoot)   { $RepoRoot   = (Split-Path -Parent $PSScriptRoot) }
if (-not $XfawacPath) { $XfawacPath = Join-Path $RepoRoot 'build\Release\xfawac.exe' }
if (-not $SourceXf)   { $SourceXf   = Join-Path $RepoRoot 'examples\free_roam_scene.xf' }
if (-not $OutputRoot) { $OutputRoot = Join-Path $RepoRoot 'test_results\regression_free_roam' }

# ---- Baselines (full SHA256 of the captured BMP; see provenance above) ----
# Override parsing happens after Write-FailKind is defined (see below).
$DefaultBaselines = @{
    'none' = 'AA8A28AF79727304D9A3594C62324F3411D1E3F570DE7040BD52F315AE1763AE'
    'xaa'  = '39C4C4C61D4A6CBAD5260D7F72184A95EF41AC720BDF140861A1F7EBE6524A9D'
    'xaa4' = '3D7D948167907F43BC195A53B46B9845C2DCE6250EF136FDB5E4061E6644CABA'
}

$script:Failed = $false

function Write-Info($msg)  { Write-Output "[regression] $msg" }
function Write-FailKind($mode, $kind, $detail) {
    Write-Output "[regression] FAIL  mode=$mode kind=$kind detail=$detail"
    $script:Failed = $true
}

# ---- Baseline override parsing (after Write-FailKind; supports both forms) ----
if ($Baselines -is [string]) {
    $parsed = @{}
    foreach ($pair in ($Baselines -split ';')) {
        if ($pair -match '^\s*([a-zA-Z0-9]+)\s*[:=]\s*([0-9a-fA-F]{64})\s*$') {
            $parsed[$Matches[1].ToLower()] = $Matches[2]
        } else {
            Write-Output "[regression] FAIL  mode=baselines kind=BAD_OVERRIDE detail=cannot parse '$pair' (expected mode:64hexhash, ';'-separated)"
            exit 1
        }
    }
    $Baselines = $parsed
}
if ($Baselines) {
    # Manual merge: hashtable '+' throws on overlapping keys (e.g. overriding
    # just one mode's baseline), so copy the defaults and overwrite.
    $merged = $DefaultBaselines.Clone()
    foreach ($k in @($Baselines.Keys)) { $merged[$k] = $Baselines[$k] }
    $Baselines = $merged
} else {
    $Baselines = $DefaultBaselines
}

Add-Type -Namespace Native -Name Win -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
'@ -ErrorAction SilentlyContinue

# Gracefully close the app: MainWindowHandle can take several seconds to
# resolve (observed ~7s on this machine), so poll for it, then post
# WM_CLOSE and wait. Returns $true when the process exited on its own.
function Close-Gracefully($p, [int]$timeoutMs) {
    for ($i = 0; $i -lt 20 -and -not $p.HasExited; $i++) {
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { break }
        Start-Sleep -Milliseconds 500
    }
    if ($p.HasExited) { return $true }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) {
        [Native.Win]::PostMessage($p.MainWindowHandle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    }
    if ($p.WaitForExit($timeoutMs)) { return $true }
    # One retry with a refreshed handle before giving up.
    $p.Refresh()
    if (-not $p.HasExited -and $p.MainWindowHandle -ne [IntPtr]::Zero) {
        [Native.Win]::PostMessage($p.MainWindowHandle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        if ($p.WaitForExit($timeoutMs)) { return $true }
    }
    return $false
}

# Structural BMP validation. Returns a hashtable with an 'error' field
# ('' = valid) instead of emitting failures, so the return value is never
# polluted by diagnostic output (function-output composition pitfall).
# Note: biSizeImage lives at absolute offset 34 (14-byte file header + 20).
function Test-BmpStructure([string]$path) {
    if (-not (Test-Path $path)) { return @{ error = 'file missing' } }
    $bytes = [System.IO.File]::ReadAllBytes($path)
    if ($bytes.Length -lt 54 -or $bytes[0] -ne 0x42 -or $bytes[1] -ne 0x4D) {
        return @{ error = 'not a BMP' }
    }
    $w = [BitConverter]::ToInt32($bytes, 18)
    $h = [BitConverter]::ToInt32($bytes, 22)
    $imgBytes = [BitConverter]::ToInt32($bytes, 34)
    if ($w -le 0 -or $h -le 0) {
        return @{ error = "bad dims w=$w h=$h" }
    }
    if ($imgBytes -ne 0 -and (54 + $imgBytes) -ne $bytes.Length) {
        return @{ error = "size mismatch declared=$imgBytes actual=$($bytes.Length)" }
    }
    return @{ error = ''; width = $w; height = $h; size = $bytes.Length }
}

# ---- 0. Preflight ----
foreach ($tool in @($XfawacPath)) {
    if (-not (Test-Path $tool)) {
        Write-FailKind 'preflight' 'TOOLING_MISSING' "compiler not found: $tool (build the project first)"
        exit 1
    }
}
if (-not (Test-Path $SourceXf)) {
    Write-FailKind 'preflight' 'SOURCE_MISSING' "scene source not found: $SourceXf"
    exit 1
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runRoot = Join-Path $OutputRoot $stamp
New-Item -ItemType Directory -Force -Path $runRoot | Out-Null
Write-Info "run dir: $runRoot"

# ---- 1. Compile the program under test (links the current runtime) ----
$exe = Join-Path $runRoot 'free_roam_under_test.exe'
$compileLog = Join-Path $runRoot 'compile.log'
# The compiler prints syntax warnings on stderr; they are informational and
# must not trip $ErrorActionPreference='Stop' (PS 5.1 native-stderr quirk).
$eapBackup = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
& $XfawacPath $SourceXf -o $exe 2>&1 | Out-File $compileLog -Encoding utf8
$compileExit = $LASTEXITCODE
$ErrorActionPreference = $eapBackup
if ($compileExit -ne 0 -or -not (Test-Path $exe)) {
    Write-FailKind 'compile' 'COMPILE_FAILED' "see $compileLog"
    exit 1
}
Write-Info "compiled: $exe"

# ---- 2. Per-mode runs ----
$results = @()
foreach ($mode in @('none', 'xaa', 'xaa4')) {
    $expected = $Baselines[$mode]
    $outcome = $null
    for ($attempt = 1; $attempt -le $MaxAttempts; $attempt++) {
        $tag = "${mode}_a$attempt"
        $workDir = Join-Path $runRoot $tag
        New-Item -ItemType Directory -Force -Path $workDir | Out-Null
        $stdoutLog = Join-Path $workDir 'stdout.log'
        $stderrLog = Join-Path $workDir 'stderr.log'

        $env:XFAWA_MESH_AA   = $mode
        $env:XFAWA_NO_VSYNC  = '1'
        $env:XFAWA_SAVE_FRAME = "$SaveFrame"
        $env:XFAWA_SAVE_TAG  = $tag
        try {
            $p = Start-Process -FilePath $exe -WorkingDirectory $workDir -PassThru `
                 -RedirectStandardOutput $stdoutLog -RedirectStandardError $stderrLog
            # Windows PowerShell 5.1 quirk: with redirected streams, ExitCode
            # stays null after exit unless the process handle is materialized
            # early. Touch it once (no-op elsewhere).
            $null = $p.Handle
            Start-Sleep -Seconds $SettleSeconds

            if (-not (Close-Gracefully $p 10000)) {
                Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
                $captureProbe = Join-Path $workDir "${tag}_${SaveFrame}.bmp"
                if ($attempt -lt $MaxAttempts -and -not (Test-Path $captureProbe)) {
                    Write-Info "mode=$mode attempt=$attempt no clean exit and no capture (startup timing), retrying"
                    continue
                }
                $outcome = @{ mode = $mode; exitCode = -1; kind = 'ABNORMAL_EXIT'; detail = 'did not exit after WM_CLOSE (killed)'; hash = ''; dims = ''; capture = '' }
                break
            }
            # PS 5.1/.NET: after the timeout overload returns true, call the
            # parameterless WaitForExit once so ExitCode is reliably populated.
            $p.WaitForExit() | Out-Null
            $exitCode = $p.ExitCode
            if ($null -eq $exitCode -or ($exitCode -isnot [int]) -or $exitCode -ne 0) {
                $outcome = @{ mode = $mode; exitCode = "$exitCode"; kind = 'ABNORMAL_EXIT'; detail = "exit code $exitCode"; hash = ''; dims = ''; capture = '' }
                break
            }

            $capture = Join-Path $workDir "${tag}_${SaveFrame}.bmp"
            if (-not (Test-Path $capture)) {
                if ($attempt -lt $MaxAttempts) {
                    Write-Info "mode=$mode attempt=$attempt capture missing (startup timing), retrying"
                    continue
                }
                $outcome = @{ mode = $mode; exitCode = $exitCode; kind = 'CAPTURE_MISSING'; detail = "no ${SaveFrame}-frame BMP after $MaxAttempts attempts"; hash = ''; dims = ''; capture = $capture }
                break
            }

            $bmp = Test-BmpStructure $capture
            if ($bmp.error) {
                $outcome = @{ mode = $mode; exitCode = $exitCode; kind = 'INVALID_IMAGE'; detail = $bmp.error; hash = ''; dims = ''; capture = $capture }
                break
            }

            $hash = (Get-FileHash $capture -Algorithm SHA256).Hash
            $kind = if ($hash -ne $expected) { 'HASH_MISMATCH' } else { 'PASS' }
            $detail = if ($kind -eq 'PASS') { "$($bmp.width)x$($bmp.height)" } else { "got $hash" }
            $outcome = @{ mode = $mode; exitCode = $exitCode; kind = $kind; detail = $detail; hash = $hash; dims = "$($bmp.width)x$($bmp.height)"; capture = $capture }
            break
        } finally {
            Remove-Item Env:\XFAWA_MESH_AA -ErrorAction SilentlyContinue
            Remove-Item Env:\XFAWA_NO_VSYNC -ErrorAction SilentlyContinue
            Remove-Item Env:\XFAWA_SAVE_FRAME -ErrorAction SilentlyContinue
            Remove-Item Env:\XFAWA_SAVE_TAG -ErrorAction SilentlyContinue
        }
    }
    if (-not $outcome) {
        $outcome = @{ mode = $mode; exitCode = -1; kind = 'CAPTURE_MISSING'; detail = 'attempts exhausted'; hash = ''; dims = ''; capture = '' }
    }
    $outcome.logs = @{ stdout = $stdoutLog; stderr = $stderrLog }
    if ($outcome.kind -ne 'PASS') { Write-FailKind $mode $outcome.kind $outcome.detail }
    else { Write-Info "PASS  mode=$($outcome.mode) hash=$($outcome.hash.Substring(0,12))... dims=$($outcome.dims) exit=$($outcome.exitCode)" }
    $results += $outcome
}

# ---- 3. Summary (per-run, timestamped; never touches baselines) ----
$summary = [pscustomobject]@{
    timestamp = $stamp
    program   = $exe
    source    = $SourceXf
    saveFrame = $SaveFrame
    results   = $results
}
$summary | ConvertTo-Json -Depth 5 | Out-File (Join-Path $runRoot 'summary.json') -Encoding utf8
foreach ($r in $results) {
    $line = "{0,-5} {1,-16} exit={2} hash={3} dims={4}" -f $r.mode, $r.kind, $r.exitCode, $r.hash, $r.dims
    Add-Content -Path (Join-Path $runRoot 'summary.txt') -Value $line
}
$passCount = @($results | Where-Object { $_.kind -eq 'PASS' }).Count
Write-Info "summary: $passCount/3 modes PASS; artifacts in $runRoot"
if ($script:Failed) { exit 1 }
exit 0



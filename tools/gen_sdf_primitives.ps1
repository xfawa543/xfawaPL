# gen_sdf_primitives.ps1 - regenerate SDFPrimitivesSource.h from sd_primitives.cl
#
# Single source of truth for SDF primitive formulas is the OpenCL C file
#   src/runtime/xraphics/renderer/opencl/kernels/sd_primitives.cl
# This script embeds its exact text as a raw string literal so OpenCLBackend.cpp
# compiles the identical source the CPU reference includes.
#
# Usage:
#   powershell -File tools/gen_sdf_primitives.ps1            # regenerate
#   powershell -File tools/gen_sdf_primitives.ps1 -Verify    # check in sync (exit 0/1)

param([switch]$Verify)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$clPath  = Join-Path $root "src\runtime\xraphics\renderer\opencl\kernels\sd_primitives.cl"
$hdrPath = Join-Path $root "src\runtime\xraphics\renderer\opencl\SDFPrimitivesSource.h"

if (-not (Test-Path -LiteralPath $clPath)) { Write-Error "Source not found: $clPath" }

$body = [System.IO.File]::ReadAllText($clPath)
$body = $body.TrimEnd("`r", "`n")

$header = @"
// SDFPrimitivesSource.h - GENERATED FILE, DO NOT EDIT BY HAND.
// Regenerate with: powershell -File tools/gen_sdf_primitives.ps1
// Source of truth: opencl/kernels/sd_primitives.cl (shared by CPU reference
// and OpenCL kernels; included directly by xfawa_winrt.cpp as C++).
#pragma once
static const char* SDF_PRIMITIVES_SOURCE = R"SDFPRIM(
$body
)SDFPRIM";
"@

if ($Verify) {
    $existing = if (Test-Path -LiteralPath $hdrPath) { [System.IO.File]::ReadAllText($hdrPath) } else { "" }
    if ($existing -eq $header) { Write-Output "OK: SDFPrimitivesSource.h is in sync with sd_primitives.cl" }
    else { Write-Error "DRIFT: SDFPrimitivesSource.h is out of date. Run tools/gen_sdf_primitives.ps1" }
    exit 0
}

[System.IO.File]::WriteAllText($hdrPath, $header)
Write-Output "Regenerated $hdrPath ($($header.Length) bytes)"

# gen_dc_extract.ps1 - regenerate DCExtractSource.h from dc_extract.cl
#
# Source of truth for the P4 OpenCL surface-extraction kernels is the OpenCL C
# file
#   src/runtime/xraphics/renderer/opencl/kernels/dc_extract.cl
# This script embeds its exact text as a raw string literal so the standalone
# CPU-vs-OpenCL test (test_dc_gpu.cpp) compiles the identical kernel source
# the runtime will later use (P6). Mirror of tools/gen_sdf_primitives.ps1.
#
# Usage:
#   powershell -File tools/gen_dc_extract.ps1            # regenerate
#   powershell -File tools/gen_dc_extract.ps1 -Verify    # check in sync (exit 0/1)

param([switch]$Verify)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$clPath  = Join-Path $root "src\runtime\xraphics\renderer\opencl\kernels\dc_extract.cl"
$hdrPath = Join-Path $root "src\runtime\xraphics\renderer\opencl\DCExtractSource.h"

if (-not (Test-Path -LiteralPath $clPath)) { Write-Error "Source not found: $clPath" }

$body = [System.IO.File]::ReadAllText($clPath)
$body = $body.TrimEnd("`r", "`n")

$header = @"
// DCExtractSource.h - GENERATED FILE, DO NOT EDIT BY HAND.
// Regenerate with: powershell -File tools/gen_dc_extract.ps1
// Source of truth: opencl/kernels/dc_extract.cl (P4 OpenCL surface extraction).
// The shared SDF formulas it calls come from SDF_PRIMITIVES_SOURCE, which must
// be prepended to this source when building the program.
#pragma once
static const char* DC_EXTRACT_SOURCE = R"DCEXTR(
$body
)DCEXTR";
"@

if ($Verify) {
    $existing = if (Test-Path -LiteralPath $hdrPath) { [System.IO.File]::ReadAllText($hdrPath) } else { "" }
    if ($existing -eq $header) { Write-Output "OK: DCExtractSource.h is in sync with dc_extract.cl" }
    else { Write-Error "DRIFT: DCExtractSource.h is out of date. Run tools/gen_dc_extract.ps1" }
    exit 0
}

[System.IO.File]::WriteAllText($hdrPath, $header)
Write-Output "Regenerated $hdrPath ($($header.Length) bytes)"

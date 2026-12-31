# make_importlibs.ps1 - Zig-style self-contained import libraries for xfawac.
#
# Generates MS-COFF import libraries for the system DLLs that compiled xfawa
# programs link against (kernel32 / user32 / gdi32 / advapi32 / opengl32),
# from the export tables of the DLLs installed on this machine:
#   dumpbin /exports <dll>  ->  <name>.def  ->  lib.exe /def -> <name>.lib
# Export name lists are factual data, so the generated .lib files carry no
# third-party licensing constraints (same approach mingw-w64 uses with its
# public-domain .def files). The compiler then prefers these bundled libs at
# link time (see linkExecutable in src/llvm/xfawa_llvm_codegen.cpp), so users
# do NOT need the Windows SDK installed to link generated programs.
#
# Output: internal/importlibs/<name>.lib
#         (release package ships them under bin/internal/importlibs/)
# Usage:  powershell -File tools\make_importlibs.ps1
#         powershell -File tools\make_importlibs.ps1 -Dlls kernel32,user32
param(
    [string[]]$Dlls = @('kernel32', 'user32', 'gdi32', 'advapi32', 'opengl32'),
    [string]$OutDir = (Join-Path $PSScriptRoot '..\internal\importlibs')
)

$ErrorActionPreference = 'Stop'
$OutputEncoding = [Console]::OutputEncoding = [System.Text.Encoding]::UTF8

# Locate the MSVC bin directory (dumpbin.exe / lib.exe) via vswhere,
# falling back to the known local installation.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msvcBin = $null
if (Test-Path $vswhere) {
    $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
    if ($install) {
        $latest = Get-ChildItem (Join-Path $install 'VC\Tools\MSVC') -Directory -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending | Select-Object -First 1
        if ($latest) { $msvcBin = Join-Path $latest.FullName 'bin\Hostx64\x64' }
    }
}
if (-not $msvcBin -or -not (Test-Path (Join-Path $msvcBin 'lib.exe'))) {
    $fallback = 'D:\Microsoft Visual Studio\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64'
    if (Test-Path (Join-Path $fallback 'lib.exe')) { $msvcBin = $fallback }
}
if (-not $msvcBin) { throw "MSVC bin directory (dumpbin.exe / lib.exe) not found" }
$dumpbin = Join-Path $msvcBin 'dumpbin.exe'
$libExe  = Join-Path $msvcBin 'lib.exe'

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$workDir = Join-Path ([System.IO.Path]::GetTempPath()) ("xfawa_importlibs_" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force -Path $workDir | Out-Null

foreach ($name in $Dlls) {
    $dllPath = Join-Path $env:SystemRoot "System32\$name.dll"
    if (-not (Test-Path $dllPath)) { throw "system DLL not found: $dllPath" }

    # Parse named exports. dumpbin lines look like:
    #     1    0 000ADB10 AcquireSRWLockExclusive
    # Forwarded exports have an empty RVA and a "(forwarded to ...)" suffix;
    # ordinal-only exports have no name and are skipped (imports are by name).
    $exports = & $dumpbin /nologo /exports $dllPath
    $names = @($exports | ForEach-Object {
        if ($_ -match '^\s*\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]*\s+([A-Za-z_?][^\s(]+)') { $Matches[1] }
    } | Sort-Object -Unique)
    if ($names.Count -eq 0) { throw "no named exports parsed from $dllPath" }

    $defPath = Join-Path $workDir "$name.def"
    Set-Content -Path $defPath -Value (@("LIBRARY $name.dll", "EXPORTS") + $names) -Encoding Ascii

    $libPath = Join-Path $OutDir "$name.lib"
    & $libExe /nologo /machine:x64 "/def:$defPath" "/out:$libPath" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "lib.exe failed for $name" }
    # lib.exe /def also emits a .exp file; it is only for EXE export tables and is not needed.
    $expPath = Join-Path $OutDir "$name.exp"
    if (Test-Path $expPath) { Remove-Item $expPath -Force }
    "{0,-10} {1,5} exports -> {2}  ({3:N0} bytes)" -f $name, $names.Count, $libPath, (Get-Item $libPath).Length
}

Remove-Item -Recurse -Force $workDir
"Done. Import libraries written to $OutDir"

# One-shot helper: split xfawa_llvm_codegen.cpp by function into parts.
$ErrorActionPreference = "Stop"
$f = "src\llvm\xfawa_llvm_codegen.cpp"
$codeLines = New-Object System.Collections.ArrayList
foreach ($srcLine in [System.IO.File]::ReadAllLines($f)) { [void]$codeLines.Add($srcLine) }

$nsStart = -1
for ($i = 0; $i -lt $codeLines.Count; $i++) { if ($codeLines[$i] -eq 'namespace xfawa {') { $nsStart = $i; break } }
if ($nsStart -lt 0) { throw "namespace open not found" }

# Locate every LLVMCodegen method signature line (they appear in order).
$sigs = New-Object System.Collections.ArrayList
for ($i = $nsStart + 1; $i -lt $codeLines.Count; $i++) {
    $line = $codeLines[$i]
    if ($line -match '^\s*//') { continue }
    if ($line -match 'LLVMCodegen::\w+\s*\(') {
        $name = [regex]::Match($line, 'LLVMCodegen::(\w+)\s*\(').Groups[1].Value
        $nodeType = ""
        if ($name -eq "codegen") {
            $nt = [regex]::Match($line, 'LLVMCodegen::codegen\s*\(\s*(?:const\s+)?(?:std::string&\s+)?([\w]+)')
            if ($nt.Success) { $nodeType = $nt.Groups[1].Value }
        }
        [void]$sigs.Add([pscustomobject]@{ name = $name; node = $nodeType; start = $i; end = -1 })
    }
}
"signatures: $($sigs.Count)"

# Block ends: next signature line - 1 (trailing blanks trimmed); the last one
# ends just before the file's closing namespace brace.
for ($si = 0; $si -lt $sigs.Count; $si++) {
    if ($si -lt $sigs.Count - 1) {
        $sigs[$si].end = $sigs[$si + 1].start - 1
    } else {
        $e = $codeLines.Count - 1
        while ($e -gt $sigs[$si].start -and ($codeLines[$e] -match '^\s*$' -or $codeLines[$e] -eq '} // namespace xfawa' -or $codeLines[$e] -eq '}')) { $e-- }
        $sigs[$si].end = $e
    }
    while ($sigs[$si].end -gt $sigs[$si].start -and $codeLines[$sigs[$si].end] -match '^\s*$') { $sigs[$si].end-- }
}

function RouteTo([string]$methodName, [string]$nodeType) {
    switch ($nodeType) {
        'NumberLiteral' { return 'expr' }
        'FloatLiteral' { return 'expr' }
        'BooleanLiteral' { return 'expr' }
        'StringLiteral' { return 'expr' }
        'VariableExpression' { return 'expr' }
        'UnaryOp' { return 'expr' }
        'BinaryOp' { return 'expr' }
        'CallExpression' { return 'expr' }
        'ConversionExpression' { return 'expr' }
        'UpdateExpression' { return 'expr' }
        'ArrayLiteral' { return 'expr' }
        'ArrayIndexExpression' { return 'expr' }
        'ArrayRangeExpression' { return 'expr' }
        'Expression' { return 'stmt' }
        'AssignmentStatement' { return 'stmt' }
        'ExpressionStatement' { return 'stmt' }
        'PrintStatement' { return 'stmt' }
        'ReturnStatement' { return 'stmt' }
        'IfStatement' { return 'stmt' }
        'WhileStatement' { return 'stmt' }
        'ForStatement' { return 'stmt' }
        'ForInStatement' { return 'stmt' }
        'LoopStatement' { return 'stmt' }
        'BreakStatement' { return 'stmt' }
        'ContinueStatement' { return 'stmt' }
        'ArrayElementAssignment' { return 'stmt' }
        'CompoundAssignment' { return 'stmt' }
        'WindowStatement' { return 'window' }
        'ButtonStatement' { return 'window' }
        'TextStatement' { return 'window' }
        'BoxStatement' { return 'window' }
        'InputStatement' { return 'window' }
        'XraphicsObjectStatement' { return 'window' }
    }
    switch ($methodName) {
        'getExpressionType' { return 'expr' }
        'getLLVMType' { return 'types' }
        'getArrayElementType' { return 'types' }
        'effectiveParamType' { return 'types' }
        'coerceValue' { return 'types' }
        'getFunctionReturnType' { return 'types' }
        'findCallArgTypes' { return 'types' }
        'getOrDeclareFunction' { return 'types' }
        'emitTypedStringParse' { return 'types' }
        'inferExprTypeWithDecls' { return 'types' }
        'inferParamTypeFromBody' { return 'types' }
        'inferParamTypeFromExpr' { return 'types' }
        'collectDeclaredTypes' { return 'types' }
        'collectCallArgTypesWithDecls' { return 'types' }
        'evalIntExpr' { return 'types' }
        'evalFloatExpr' { return 'types' }
        'createButtonHandler' { return 'window' }
        'getWindowCountGlobal' { return 'window' }
        'getWindowHandleGlobal' { return 'window' }
        'createWindowProc' { return 'window' }
        'createWindowRuntime' { return 'window' }
        'codegenXraphicsObject' { return 'window' }
    }
    return 'core'
}

$parts = @{}
$flags = New-Object 'System.Collections.Generic.HashSet[int]'
$moved = 0
$unrouted = New-Object System.Collections.ArrayList
foreach ($s in $sigs) {
    $target = RouteTo $s.name $s.node
    if ($target -eq 'core') { [void]$unrouted.Add($s.name); continue }
    if (-not $parts.ContainsKey($target)) { $parts[$target] = New-Object System.Collections.ArrayList }
    for ($k = $s.start; $k -le $s.end; $k++) { [void]$parts[$target].Add($codeLines[$k]); [void]$flags.Add($k) }
    [void]$parts[$target].Add('')
    $moved++
}
"blocks: $($sigs.Count)  moved: $moved"
"max end: $(($sigs | Measure-Object -Property end -Maximum).Maximum)  (file: $($codeLines.Count))"
"overlapping/unbounded blocks:"
foreach ($s in $sigs) { if ($s.end -ge $codeLines.Count - 2) { "  BAD: $($s.name) start=$($s.start) end=$($s.end)" } }
"unrouted(core): " + (($unrouted | Sort-Object -Unique) -join ', ')
foreach ($t in @('expr', 'stmt', 'window', 'types')) {
    if ($parts.ContainsKey($t)) { "$t : $($parts[$t].Count) lines" } else { "$t : MISSING" }
}

$includeBlock = $codeLines[0..($nsStart - 1)]
foreach ($t in @('expr', 'stmt', 'window', 'types')) {
    $out = New-Object System.Collections.ArrayList
    [void]$out.Add("// split from xfawa_llvm_codegen.cpp (part of LLVMCodegen)")
    foreach ($ln in $includeBlock) { [void]$out.Add($ln) }
    [void]$out.Add('#include "xfawa_llvm_codegen_internal.h"')
    [void]$out.Add('')
    [void]$out.Add('namespace xfawa {')
    [void]$out.Add('')
    foreach ($ln in $parts[$t]) { [void]$out.Add($ln) }
    [void]$out.Add('')
    [void]$out.Add('} // namespace xfawa')
    [System.IO.File]::WriteAllLines(("src\llvm\xfawa_codegen_$t.cpp"), $out)
    "wrote src\llvm\xfawa_codegen_$t.cpp ($($out.Count) lines)"
}

$coreOut = New-Object System.Collections.ArrayList
foreach ($ln in $includeBlock) { [void]$coreOut.Add($ln) }
[void]$coreOut.Add('#include "xfawa_llvm_codegen_internal.h"')
for ($k = $nsStart; $k -lt $codeLines.Count; $k++) {
    if ($flags.Contains($k)) { continue }
    [void]$coreOut.Add($codeLines[$k])
}
[System.IO.File]::WriteAllLines("src\llvm\xfawa_llvm_codegen.cpp", $coreOut)
"wrote core xfawa_llvm_codegen.cpp ($($coreOut.Count) lines)"

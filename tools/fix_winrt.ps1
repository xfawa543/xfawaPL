# One-shot: dedupe the 3D math / frustum block in xfawa_winrt.cpp.
$ErrorActionPreference = "Stop"
$f = "src\runtime\xfawa_winrt.cpp"
$L = New-Object System.Collections.ArrayList
foreach ($srcLine in [System.IO.File]::ReadAllLines($f)) { [void]$L.Add($srcLine) }

# locate the duplicated block
$a = -1
for ($i = 0; $i -lt $L.Count; $i++) { if ($L[$i] -match '--- 3D Math Library ---') { $a = $i; break } }
if ($a -lt 0) { throw "math block start not found" }
$b = -1
for ($i = $a; $i -lt $L.Count; $i++) { if ($L[$i] -match '^static bool boxInFrustum') { $b = $i; break } }
if ($b -lt 0) { throw "boxInFrustum not found" }
$e = -1
for ($i = $b; $i -lt $L.Count; $i++) { if ($L[$i] -eq '}') { $e = $i; break } }
if ($e -lt 0) { throw "boxInFrustum end not found" }
"dedupe range: $a..$e"

# remove from the end so indices stay valid
for ($k = $e; $k -ge $a; $k--) { $L.RemoveAt($k) }

# rewrite call sites to the rendercore/math API
$text = [string]::Join("`n", $L.ToArray())
$text = $text.Replace('frustumFromViewProj(', 'Frustum::fromViewProjection(')
$text = $text.Replace('sphereInFrustum(frustum, ', 'frustum.isSphereVisible(')
$text = $text.Replace('boxInFrustum(frustum, mesh.bounds)', 'frustum.isBoxVisible(mesh.bounds.min, mesh.bounds.max)')
$L = New-Object System.Collections.ArrayList
foreach ($l2 in $text -split "`n", 0, "SimpleMatch") { [void]$L.Add($l2.TrimEnd("`r")) }

# add the rendercore math includes after the diag_launch include
$diag = -1
for ($i = 0; $i -lt $L.Count; $i++) { if ($L[$i] -match 'rendercore/diag_launch\.h') { $diag = $i; break } }
if ($diag -ge 0 -and -not ($L | Select-String -Pattern 'rendercore/math/Mat4\.h' -SimpleMatch)) {
    $L.Insert($diag + 1, '#include "rendercore/math/Mat4.h"')
    $L.Insert($diag + 2, '#include "rendercore/math/Vec3.h"')
    $L.Insert($diag + 3, '#include "rendercore/math/Frustum.h"')
}

[System.IO.File]::WriteAllLines($f, $L)
"done; total $($L.Count) lines"

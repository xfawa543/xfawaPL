Add-Type -AssemblyName System.Drawing
function P([string]$f){
    $b = New-Object System.Drawing.Bitmap($f)
    $w = $b.Width; $h = $b.Height
    $r = New-Object System.Drawing.Rectangle(0, 0, $w, $h)
    $d = $b.LockBits($r, 'ReadOnly', [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $by = New-Object byte[] ($w * $h * 4)
    [System.Runtime.InteropServices.Marshal]::Copy($d.Scan0, $by, 0, $by.Length)
    $b.UnlockBits($d); $b.Dispose()
    return ,@($by, $w, $h)
}
function Lum($px, $w, $x, $y) {
    $i = ($y * $w + $x) * 4
    return 0.114 * $px[$i] + 0.587 * $px[$i + 1] + 0.299 * $px[$i + 2]
}
# Staircase index: fraction of strong-edge pixels whose dominant axis response
# is horizontal or vertical (axis-aligned) instead of diagonal.
# Plus: mean local contrast of edge pixels (how "hard" the remaining edges feel).
foreach ($f in (Get-ChildItem rx_*.bmp)) {
    $d = P $f.FullName; $px = $d[0]; $w = $d[1]; $h = $d[2]
    $hv = 0; $dg = 0; $hard = 0; $hardSum = 0.0; $edges = 0
    for ($y = 1; $y -lt $h - 1; $y++) {
        for ($x = 1; $x -lt $w - 1; $x++) {
            $lM = Lum $px $w $x $y
            $lN = Lum $px $w $x ($y-1); $lS = Lum $px $w $x ($y+1)
            $lW = Lum $px $w ($x-1) $y; $lE = Lum $px $w ($x+1) $y
            $rE0 = [math]::Abs($lN - $lS); $rE1 = [math]::Abs($lW - $lE)
            $lNW = Lum $px $w ($x-1) ($y-1); $lNE = Lum $px $w ($x+1) ($y-1)
            $lSW = Lum $px $w ($x-1) ($y+1); $lSE = Lum $px $w ($x+1) ($y+1)
            $rE2 = [math]::Abs($lNE - $lSW); $rE3 = [math]::Abs($lNW - $lSE)
            $es = [math]::Max([math]::Max($rE0, $rE1), [math]::Max($rE2, $rE3))
            if ($es -gt 60.0) {   # strong edge only
                $edges++
                if ([math]::Max($rE0, $rE1) -ge [math]::Max($rE2, $rE3)) { $hv++ } else { $dg++ }
                $hardSum += $es
            }
        }
    }
    $pct = if ($edges -gt 0) { [math]::Round(100.0 * $hv / ($hv + $dg), 1) } else { 0 }
    "${($f.Name)}: strongEdges=$edges  axis-aligned%=$pct  meanHardContrast=$([math]::Round($hardSum/[math]::Max($edges,1),1))"
}

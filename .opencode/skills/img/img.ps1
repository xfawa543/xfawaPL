[CmdletBinding()]
param(
  [Parameter(Mandatory=$true,Position=0)][string]$Cmd,
  [string]$Src,[string]$Other,
  [int]$X=-1,[int]$Y=-1,[int]$W=0,[int]$H=0,
  [int]$Scale=1,[string]$Out,
  [int]$Cols=48,[int]$Rows=0,
  [int]$Thr=12,[int]$Sample=0,[int]$Seed=42
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$CH=' .:-=+*#%@'

function Load-Img([string]$p){
  if(-not (Test-Path -LiteralPath $p)){ throw "not found: $p" }
  $fs=[IO.File]::Open($p,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
  try{
    $ms=New-Object IO.MemoryStream
    $fs.CopyTo($ms); $ms.Position=0
    $bmp=New-Object System.Drawing.Bitmap($ms)
    [pscustomobject]@{Bmp=$bmp;Ms=$ms}
  } finally { $fs.Dispose() }
}
function Free-Img([object]$o){ if($o){ $o.Bmp.Dispose(); $o.Ms.Dispose() } }
function Region-Of([System.Drawing.Bitmap]$b,[int]$x,[int]$y,[int]$w,[int]$h){
  if($x -lt 0){$x=0}
  if($y -lt 0){$y=0}
  if($w -le 0){$w=$b.Width-$x}
  if($h -le 0){$h=$b.Height-$y}
  if($x+$w -gt $b.Width){$w=$b.Width-$x}
  if($y+$h -gt $b.Height){$h=$b.Height-$y}
  if($w -le 0 -or $h -le 0){ throw "empty region ($x,$y,$w,$h) img $($b.Width)x$($b.Height)" }
  @($x,$y,$w,$h)
}
function Scale-Region([System.Drawing.Bitmap]$b,[int]$x,[int]$y,[int]$w,[int]$h,[int]$dw,[int]$dh,[bool]$nearest){
  $out=New-Object System.Drawing.Bitmap($dw,$dh)
  $g=[System.Drawing.Graphics]::FromImage($out)
  if($nearest){
    $g.InterpolationMode=[System.Drawing.Drawing2D.InterpolationMode]::NearestNeighbor
    $g.PixelOffsetMode=[System.Drawing.Drawing2D.PixelOffsetMode]::Half
  }else{
    $g.InterpolationMode=[System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode=[System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
  }
  $sr=New-Object System.Drawing.Rectangle($x,$y,$w,$h)
  $dr=New-Object System.Drawing.Rectangle(0,0,$dw,$dh)
  $g.DrawImage($b,$dr,$sr,[System.Drawing.GraphicsUnit]::Pixel)
  $g.Dispose()
  $out
}
function Pix-Of([System.Drawing.Bitmap]$b){
  $r=New-Object System.Drawing.Rectangle(0,0,$b.Width,$b.Height)
  $d=$b.LockBits($r,[System.Drawing.Imaging.ImageLockMode]::ReadOnly,[System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $n=$d.Stride*$b.Height
  $buf=New-Object byte[] $n
  [System.Runtime.InteropServices.Marshal]::Copy($d.Scan0,$buf,0,$n)
  $b.UnlockBits($d)
  [pscustomobject]@{B=$buf;Stride=$d.Stride;W=$b.Width;H=$b.Height}
}
function Hex3([int]$r,[int]$g,[int]$b){ '#{0:x2}{1:x2}{2:x2}' -f $r,$g,$b }
function Show-Ascii($p,[int]$cols,[int]$rows,[string]$label){
  "== ascii $label ($($p.W)x$($p.H)) =="
  for($cy=0;$cy -lt $rows;$cy++){
    $sb=New-Object Text.StringBuilder
    for($cx=0;$cx -lt $cols;$cx++){
      $i=$cy*$p.Stride+$cx*4
      $lum=(0.299*$p.B[$i+2]+0.587*$p.B[$i+1]+0.114*$p.B[$i])/255.0
      $ix=[Math]::Min(9,[int][Math]::Floor($lum*10.0))
      [void]$sb.Append($CH[$ix])
    }
    $sb.ToString()
  }
}
function Show-Grid($p,[int]$cols,[int]$rows,[string]$label){
  "== grid $label ($($p.W)x$($p.H)) =="
  $sb=New-Object Text.StringBuilder; [void]$sb.Append('    ')
  for($cx=0;$cx -lt $cols;$cx++){ [void]$sb.Append(('{0:x1}' -f ($cx % 16))) }
  $sb.ToString()
  for($cy=0;$cy -lt $rows;$cy++){
    $sb=New-Object Text.StringBuilder
    [void]$sb.Append(('r{0:x3} ' -f $cy))
    for($cx=0;$cx -lt $cols;$cx++){
      $i=$cy*$p.Stride+$cx*4
      [void]$sb.Append((Hex3 $p.B[$i+2] $p.B[$i+1] $p.B[$i]))
      [void]$sb.Append(' ')
    }
    $sb.ToString()
  }
}

switch($Cmd){
  'help' {
    "usage: img.ps1 <info|crop|grid|ascii|rgb|diff> -Src <img> [-Other <img2>] [-X n -Y n -W n -H n] [-Scale n] [-Out f.png] [-Cols n] [-Rows n] [-Thr n] [-Sample n] [-Seed n]"
    "  info  : dims/format/size"
    "  crop  : crop + nearest-neighbor scale -> PNG (prints ascii preview)"
    "  grid  : area-averaged mean-color #RRGGBB matrix"
    "  ascii : luminance ascii art"
    "  rgb   : exact point/region color (mean/min/max per channel)"
    "  diff  : A/B delta stats + heat grid + worst cells; -Sample n = full-res random pixels"
  }
  'info' {
    if(-not $Src){ throw 'info needs -Src' }
    $o=Load-Img $Src
    $fi=Get-Item -LiteralPath $Src
    "file : $((Resolve-Path -LiteralPath $Src).Path)"
    "dims : $($o.Bmp.Width)x$($o.Bmp.Height)   fmt: $($o.Bmp.PixelFormat)   size: $($fi.Length) B"
    Free-Img $o
  }
  'crop' {
    if(-not $Src){ throw 'crop needs -Src' }
    $o=Load-Img $Src
    $x,$y,$w,$h=Region-Of $o.Bmp $X $Y $W $H
    $outBmp=Scale-Region $o.Bmp $x $y $w $h ($w*$Scale) ($h*$Scale) $true
    if(-not $Out){ $Out=Join-Path ([IO.Path]::GetTempPath()) ("img_crop_{0}.png" -f (Get-Random)) }
    $outBmp.Save($Out,[System.Drawing.Imaging.ImageFormat]::Png)
    "crop($x,$y,$w,$h) x$Scale -> $Out  $($outBmp.Width)x$($outBmp.Height)  $((Get-Item -LiteralPath $Out).Length) B"
    $pc=[Math]::Min(96,[Math]::Max(16,$Cols))
    $pr=[Math]::Max(1,[int][Math]::Round($pc*$h/$w/2.0))
    Show-Ascii (Pix-Of $outBmp) $pc $pr 'preview'
    $outBmp.Dispose(); Free-Img $o
  }
  'grid' {
    if(-not $Src){ throw 'grid needs -Src' }
    $o=Load-Img $Src
    $x,$y,$w,$h=Region-Of $o.Bmp $X $Y $W $H
    $rows= if($Rows -gt 0){$Rows} else {[Math]::Max(1,[int][Math]::Round($Cols*$h/$w/2.0))}
    $rg=Scale-Region $o.Bmp $x $y $w $h $Cols $rows $false
    Show-Grid (Pix-Of $rg) $Cols $rows "src($x,$y,$w,$h) cell$([Math]::Round($w/$Cols,1))px"
    $rg.Dispose(); Free-Img $o
  }
  'ascii' {
    if(-not $Src){ throw 'ascii needs -Src' }
    $o=Load-Img $Src
    $x,$y,$w,$h=Region-Of $o.Bmp $X $Y $W $H
    $rows= if($Rows -gt 0){$Rows} else {[Math]::Max(1,[int][Math]::Round($Cols*$h/$w/2.0))}
    $rg=Scale-Region $o.Bmp $x $y $w $h $Cols $rows $false
    Show-Ascii (Pix-Of $rg) $Cols $rows "src($x,$y,$w,$h)"
    $rg.Dispose(); Free-Img $o
  }
  'rgb' {
    if(-not $Src){ throw 'rgb needs -Src' }
    $o=Load-Img $Src
    $rx,$ry,$rw,$rh=Region-Of $o.Bmp $X $Y $W $H
    $need=[long]$rw*$rh
    $rg=Scale-Region $o.Bmp $rx $ry $rw $rh ([Math]::Min($rw,64)) ([Math]::Min($rh,64)) $false
    $p=Pix-Of $rg
    $n=$p.W*$p.H
    $minR=255;$maxR=0;$minG=255;$maxG=0;$minB=255;$maxB=0;$sumR=0.0;$sumG=0.0;$sumB=0.0
    for($i=0;$i -lt $n;$i++){
      $bb=$p.B[$i*4];$gg=$p.B[$i*4+1];$rr=$p.B[$i*4+2]
      $sumB+=$bb;$sumG+=$gg;$sumR+=$rr
      if($rr -lt $minR){$minR=$rr}; if($rr -gt $maxR){$maxR=$rr}
      if($gg -lt $minG){$minG=$gg}; if($gg -gt $maxG){$maxG=$gg}
      if($bb -lt $minB){$minB=$bb}; if($bb -gt $maxB){$maxB=$bb}
    }
    "region($rx,$ry,$rw,$rh) n=$need mean=$(Hex3 ([int]($sumR/$n)) ([int]($sumG/$n)) ([int]($sumB/$n)))  R[$minR..$maxR] G[$minG..$maxG] B[$minB..$maxB]"
    $rg.Dispose(); $p.B=$null; Free-Img $o
  }
  'diff' {
    if(-not $Src -or -not $Other){ throw 'diff needs -Src and -Other' }
    $a=Load-Img $Src; $b=Load-Img $Other
    $W0=$a.Bmp.Width;$H0=$a.Bmp.Height
    if($W0 -ne $b.Bmp.Width -or $H0 -ne $b.Bmp.Height){ "WARN: size mismatch $($W0)x$H0 vs $($b.Bmp.Width)x$($b.Bmp.Height); downscale-compare" }
    $cols= if($Cols -gt 0){$Cols} else {64}
    $rows= if($Rows -gt 0){$Rows} else {[Math]::Max(1,[int][Math]::Round($cols*$H0/$W0))}
    $pa=Pix-Of (Scale-Region $a.Bmp 0 0 $W0 $H0 $cols $rows $false)
    $pb=Pix-Of (Scale-Region $b.Bmp 0 0 $b.Bmp.Width $b.Bmp.Height $cols $rows $false)
    $n=$cols*$rows
    $heat=New-Object byte[] $n
    $changed=0;$sum=0.0;$maxD=0;$mcx=-1;$mcy=-1;$minx=$cols;$miny=$rows;$maxx=-1;$maxy=-1
    for($cy=0;$cy -lt $rows;$cy++){
      for($cx=0;$cx -lt $cols;$cx++){
        $i=$cy*$pa.Stride+$cx*4
        $j=$cy*$pb.Stride+$cx*4
        $dR=[Math]::Abs($pa.B[$i+2]-$pb.B[$j+2])
        $dG=[Math]::Abs($pa.B[$i+1]-$pb.B[$j+1])
        $dB=[Math]::Abs($pa.B[$i]-$pb.B[$j])
        $d=$dR; if($dG -gt $d){$d=$dG}; if($dB -gt $d){$d=$dB}
        $heat[$cy*$cols+$cx]=$d
        $sum+=$d
        if($d -gt $maxD){$maxD=$d;$mcx=$cx;$mcy=$cy}
        if($d -gt $Thr){
          $changed++
          if($cx -lt $minx){$minx=$cx}; if($cx -gt $maxx){$maxx=$cx}
          if($cy -lt $miny){$miny=$cy}; if($cy -gt $maxy){$maxy=$cy}
        }
      }
    }
    "A=$Src"
    "B=$Other"
    "cell grid ${cols}x$rows (cell$([Math]::Round($W0/$cols,1))px) thr>$Thr : changed $changed/$n ($([Math]::Round(100.0*$changed/$n,3))%)  meanDelta=$([Math]::Round($sum/$n,2))  maxDelta=$maxD"
    if($maxx -ge 0){
      $sx=[int]($minx*$W0/$cols); $sy=[int]($miny*$H0/$rows)
      $sw=[int](($maxx-$minx+1)*$W0/$cols); $sh=[int](($maxy-$miny+1)*$H0/$rows)
      "bbox(thr): src($sx,$sy,$sw,$sh)"
    } else { "bbox(thr): none" }
    "--- heat (maxdelta bucket per cell) ---"
    for($cy=0;$cy -lt $rows;$cy++){
      $sb=New-Object Text.StringBuilder
      for($cx=0;$cx -lt $cols;$cx++){
        $d=$heat[$cy*$cols+$cx]
        $ix=[Math]::Min(9,[int][Math]::Floor($d*10.0/256.0))
        [void]$sb.Append($CH[$ix])
      }
      $sb.ToString()
    }
    "--- worst cells ---"
    $worst=@()
    for($cy=0;$cy -lt $rows;$cy++){
      for($cx=0;$cx -lt $cols;$cx++){
        $d=$heat[$cy*$cols+$cx]
        if($d -gt 0){ $worst+=[pscustomobject]@{D=$d;CX=$cx;CY=$cy} }
      }
    }
    $worst | Sort-Object D -Descending | Select-Object -First 12 | ForEach-Object {
      $sx=[int](($_.CX+0.5)*$W0/$cols); $sy=[int](($_.CY+0.5)*$H0/$rows)
      $ia=([int]$_.CY)*$pa.Stride+([int]$_.CX)*4
      $ib=([int]$_.CY)*$pb.Stride+([int]$_.CX)*4
      "cell($($_.CX),$($_.CY)) d=$($_.D) src($sx,$sy)  A=$(Hex3 $pa.B[$ia+2] $pa.B[$ia+1] $pa.B[$ia])  B=$(Hex3 $pb.B[$ib+2] $pb.B[$ib+1] $pb.B[$ib])"
    }
    if($Sample -gt 0){
      if($W0 -ne $b.Bmp.Width -or $H0 -ne $b.Bmp.Height){ "fullres sample skipped (size mismatch)" }
      else{
        $fa=Pix-Of $a.Bmp; $fb=Pix-Of $b.Bmp
        $rnd=New-Object Random($Seed)
        $ch2=0;$mx2=0;$wx=-1;$wy=-1
        for($k=0;$k -lt $Sample;$k++){
          $px=$rnd.Next($W0);$py=$rnd.Next($H0)
          $i=$py*$fa.Stride+$px*4
          $dR=[Math]::Abs($fa.B[$i+2]-$fb.B[$i+2]);$dG=[Math]::Abs($fa.B[$i+1]-$fb.B[$i+1]);$dB=[Math]::Abs($fa.B[$i]-$fb.B[$i])
          $d=$dR;if($dG -gt $d){$d=$dG};if($dB -gt $d){$d=$dB}
          if($d -gt $Thr){$ch2++}
          if($d -gt $mx2){$mx2=$d;$wx=$px;$wy=$py}
        }
        "fullres sample n=$Sample thr>$Thr : changed $ch2 ($([Math]::Round(100.0*$ch2/$Sample,3))%)  maxDelta=$mx2 at ($wx,$wy)"
        $fa.B=$null;$fb.B=$null
      }
    }
    $pa.B=$null;$pb.B=$null
    Free-Img $a; Free-Img $b
  }
  default {
    "unknown cmd '$Cmd'"
    "usage: img.ps1 <info|crop|grid|ascii|rgb|diff> -Src <img> [-Other <img2>] [-X -Y -W -H] [-Scale] [-Out] [-Cols] [-Rows] [-Thr] [-Sample]"
  }
}

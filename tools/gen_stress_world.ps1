param(
    [int]$CellsX = 64,
    [int]$CellsY = 4,
    [int]$CellsZ = 64,
    [string]$Out = "stress_world.xf"
)
$sb = New-Object System.Text.StringBuilder(1MB)
[void]$sb.AppendLine('#stress_world {')
[void]$sb.AppendLine('    fn main() {')
[void]$sb.AppendLine('        window {')
[void]$sb.AppendLine('            width: 960')
[void]$sb.AppendLine('            height: 640')
[void]$sb.AppendLine('            title: "XFAWA Stress World"')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('            class World {')
$camX = [int]($CellsX / 2)
$camZ = $CellsZ + 22
[void]$sb.AppendLine("                camera = x3d.camera(")
[void]$sb.AppendLine("                    position=($camX, 12, $camZ)")
[void]$sb.AppendLine('                    yaw=0')
[void]$sb.AppendLine('                    pitch=-20')
[void]$sb.AppendLine('                    fov=70')
[void]$sb.AppendLine('                )')
[void]$sb.AppendLine('')
$colors = @('#7A7A7A', '#8B0000', '#006400', '#1E3A8A', '#B8860B', '#4B0082')
$id = 0
for ($z = 0; $z -lt $CellsZ; $z++) {
    for ($y = 0; $y -lt $CellsY; $y++) {
        for ($x = 0; $x -lt $CellsX; $x++) {
            $c = $colors[($x + $y + $z) % $colors.Count]
            [void]$sb.Append("                b$id = x3d.box(").AppendLine('')
            [void]$sb.Append("                    position=($x, $y, $z)").AppendLine('')
            [void]$sb.Append("                    size=(1, 1, 1)").AppendLine('')
            [void]$sb.Append("                    color=$c").AppendLine('')
            [void]$sb.Append("                    rotation=0").AppendLine('')
            [void]$sb.Append("                )").AppendLine('')
            $id++
        }
    }
}
[void]$sb.AppendLine('            }')
[void]$sb.AppendLine('        }')
[void]$sb.AppendLine('    }')
[void]$sb.AppendLine('}')
[System.IO.File]::WriteAllText((Resolve-Path .).Path + "\$Out", $sb.ToString())
Write-Output "generated $Out with $id boxes"

# Velox のアイコンを作る。太い V の枠の中に緑の文字の行、左に薄くなる残像。
# 使い方: powershell -File assets/icon/make-icon.ps1 -OutIco velox.ico -OutPng velox.png -OutPreview sheet.png
param([string]$OutIco, [string]$OutPng, [string]$OutPreview)
Add-Type -AssemblyName System.Drawing
function Col($a, $r, $g, $b) { [System.Drawing.Color]::FromArgb($a, $r, $g, $b) }

# bold V letterform (256 grid): wide flat-topped arms, flat bottom
$VPTS = @(@(20, 40), @(104, 40), @(128, 118), @(152, 40), @(236, 40), @(166, 224), @(90, 224))

function New-VeloxBitmap([int]$s) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'; $g.PixelOffsetMode = 'HighQuality'; $g.Clear([System.Drawing.Color]::Transparent)
    $k = $s / 256.0
    $small = $s -lt 32
    function P([double]$x, [double]$y) { New-Object System.Drawing.PointF ([float]($x * $k)), ([float]($y * $k)) }
    function VPath([double]$dx, [double]$scale) {
        $p = New-Object System.Drawing.Drawing2D.GraphicsPath
        $pts = foreach ($v in $VPTS) { P (128 + ($v[0] - 128) * $scale + $dx) (132 + ($v[1] - 132) * $scale) }
        $p.AddPolygon([System.Drawing.PointF[]]$pts); return $p
    }

    # background
    $rect = New-Object System.Drawing.RectangleF (8*$k), (8*$k), (240*$k), (240*$k)
    $d = 112 * $k
    $bgPath = New-Object System.Drawing.Drawing2D.GraphicsPath
    $bgPath.AddArc($rect.X, $rect.Y, $d, $d, 180, 90)
    $bgPath.AddArc($rect.Right - $d, $rect.Y, $d, $d, 270, 90)
    $bgPath.AddArc($rect.Right - $d, $rect.Bottom - $d, $d, $d, 0, 90)
    $bgPath.AddArc($rect.X, $rect.Bottom - $d, $d, $d, 90, 90)
    $bgPath.CloseFigure()
    $g.FillPath((New-Object System.Drawing.Drawing2D.LinearGradientBrush $rect, (Col 255 0 0 0), (Col 255 0 0 0), 45.0), $bgPath)
    $g.SetClip($bgPath)

    $scale = if ($small) { 1.0 } else { 0.86 }
    $shift = if ($small) { 0 } else { 14 }

    # afterimages: filled V silhouettes trailing left, fading out
    if (-not $small) {
        foreach ($gh in @(@(64, 26), @(46, 48), @(29, 78), @(14, 118))) {
            $g.FillPath((New-Object System.Drawing.SolidBrush (Col $gh[1] 0 180 255)), (VPath ($shift - $gh[0]) $scale))
        }
    }

    $v = VPath $shift $scale
    if ($small) {
        $g.FillPath((New-Object System.Drawing.Drawing2D.LinearGradientBrush $rect, (Col 255 255 255 255), (Col 255 110 215 255), 90.0), $v)
    } else {
        # inside of the V: dark panel with text lines
        $g.FillPath((New-Object System.Drawing.SolidBrush (Col 255 6 10 20)), $v)
        $g.SetClip($v, [System.Drawing.Drawing2D.CombineMode]::Intersect)
        $palette = @((Col 255 60 255 120), (Col 255 40 220 100), (Col 255 90 255 150), (Col 255 30 190 90))
        # fine text: 1/3 of the previous spacing; each row is cut into short words
        $lineH = if ($s -lt 64) { 10 / 3 } elseif ($s -lt 128) { 2.0 } else { 1.5 }
        $barH = $lineH * 0.55
        $rng = New-Object System.Random 20261230
        $y = 48
        while ($y -lt 226) {
            $x = 22 + 6 * $rng.Next(0, 4)
            $end = 236 - 20 * $rng.NextDouble()
            while ($x -lt $end) {
                $wlen = 3 + 14 * $rng.NextDouble()
                $c = $palette[$rng.Next(0, $palette.Count)]
                $g.FillRectangle((New-Object System.Drawing.SolidBrush $c), [float]($x * $k), [float]($y * $k), [float]([Math]::Min($wlen, $end - $x) * $k), [float]($barH * $k))
                $x += $wlen + 2.5
            }
            $y += $lineH
        }        $g.ResetClip(); $g.SetClip($bgPath)
        # bold frame
        $frameBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush $rect, (Col 255 255 255 255), (Col 255 100 210 255), 90.0
        $pen = New-Object System.Drawing.Pen $frameBrush, ([float](15 * $k)); $pen.LineJoin = 'Round'
        $g.DrawPath($pen, $v); $pen.Dispose()
    }
    $g.Dispose()
    return $bmp
}

$sizes = 16, 24, 32, 48, 64, 128, 256
$pngs = @()
foreach ($s in $sizes) {
    $b = New-VeloxBitmap $s
    $ms = New-Object System.IO.MemoryStream
    $b.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    if ($s -eq 256) { $b.Save($OutPng, [System.Drawing.Imaging.ImageFormat]::Png) }
    $b.Dispose()
    $pngs += ,@($s, $ms.ToArray())
}
$sheet = New-Object System.Drawing.Bitmap 420, 260
$sg = [System.Drawing.Graphics]::FromImage($sheet); $sg.Clear((Col 255 240 240 240))
$x = 2
foreach ($s in 256, 48, 32, 16) {
    $img = [System.Drawing.Image]::FromStream((New-Object System.IO.MemoryStream (, ($pngs | Where-Object { $_[0] -eq $s })[1])))
    $sg.DrawImage($img, $x, 2, $s, $s); $x += $s + 20
}
$sg.Dispose(); $sheet.Save($OutPreview, [System.Drawing.Imaging.ImageFormat]::Png)

$fs = [System.IO.File]::Open($OutIco, 'Create')
$w = New-Object System.IO.BinaryWriter $fs
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$pngs.Count)
$offset = 6 + 16 * $pngs.Count
foreach ($p in $pngs) {
    $s = $p[0]; $data = $p[1]; $dim = if ($s -ge 256) { 0 } else { $s }
    $w.Write([byte]$dim); $w.Write([byte]$dim); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([uint16]1); $w.Write([uint16]32); $w.Write([uint32]$data.Length); $w.Write([uint32]$offset)
    $offset += $data.Length
}
foreach ($p in $pngs) { $w.Write([byte[]]$p[1]) }
$w.Close()
"wrote $OutIco"





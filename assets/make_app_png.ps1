# assets/make_app_png.ps1
# Regenerates assets/app.png, the picture the About dialog shows (scaled to
# 128x128) and the window/taskbar icon. 512x512 so a 128 px draw is a clean
# downscale and the 32/16 px icon sizes stay legible.
#
#   powershell -File assets\make_app_png.ps1
#
# The file is checked in, so a build never needs this script: run it only to
# change the artwork. CMake re-embeds whatever app.png holds (resources/app.rc
# reads it), and the About dialog's build date changes on every compile, so a
# rebuilt exe always shows the newer picture and the newer time.

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$size = 512
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$out = Join-Path $here 'app.png'

$bmp = New-Object System.Drawing.Bitmap($size, $size)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.Clear([System.Drawing.Color]::Transparent)

# Palette - the same colours the window is painted with (src/gui/Theme.h).
$bg      = [System.Drawing.Color]::FromArgb(255, 0x25, 0x25, 0x26)   # kPanel
$accent  = [System.Drawing.Color]::FromArgb(255, 0x0E, 0x63, 0x9C)   # kAccent
$accent2 = [System.Drawing.Color]::FromArgb(255, 0x11, 0x77, 0xBB)   # kAccentHover
$text    = [System.Drawing.Color]::FromArgb(255, 0xDC, 0xDC, 0xDC)   # kText

function Rounded-Path([int]$x, [int]$y, [int]$w, [int]$h, [int]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $r * 2
    $p.AddArc($x, $y, $d, $d, 180, 90)
    $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

# 1. The card: a rounded panel, the shape the window's own panels have.
$card = Rounded-Path 40 40 432 432 56
$cardBrush = New-Object System.Drawing.SolidBrush($bg)
$g.FillPath($cardBrush, $card)
$cardPen = New-Object System.Drawing.Pen($accent, 14)
$g.DrawPath($cardPen, $card)

# 2. A film strip across the middle: the library being organized.
$strip = Rounded-Path 74 168 364 176 20
$stripBrush = New-Object System.Drawing.SolidBrush($accent)
$g.FillPath($stripBrush, $strip)

#    Sprocket holes, top and bottom row, punched out in the card's colour.
$hole = New-Object System.Drawing.SolidBrush($bg)
for ($i = 0; $i -lt 5; $i++) {
    $hx = 96 + $i * 74
    $g.FillRectangle($hole, $hx, 186, 44, 30)
    $g.FillRectangle($hole, $hx, 296, 44, 30)
}

# 3. The frame line down the strip's middle: one file, two episodes.
$framePen = New-Object System.Drawing.Pen($bg, 10)
$g.DrawLine($framePen, 256, 236, 256, 276)

# 4. The play triangle in the right half: what the file is for.
$pts = @(
    (New-Object System.Drawing.PointF(292, 232)),
    (New-Object System.Drawing.PointF(292, 280)),
    (New-Object System.Drawing.PointF(338, 256))
)
$tri = New-Object System.Drawing.SolidBrush($text)
$g.FillPolygon($tri, $pts)

$g.Dispose()
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()

"saved $out"

# Genera icone e banner di Pebble Mouse (PNG) con System.Drawing.
# Uso: powershell -ExecutionPolicy Bypass -File tools\make-icons.ps1
# Disegno in uno spazio 48x48: sfondo arancione, freccia del mouse bianca, due onde di "tocco" sulla punta.
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root 'store'
New-Item -ItemType Directory -Force $out | Out-Null

$orange = [Drawing.Color]::FromArgb(255, 0xFF, 0x57, 0x22)
$orange2 = [Drawing.Color]::FromArgb(255, 0xE6, 0x40, 0x0C)
$dark = [Drawing.Color]::FromArgb(255, 0x21, 0x21, 0x21)

function Get-Arrow([float]$s, [float]$ox, [float]$oy) {
  # stessa freccia dell'icona Android (res/drawable/ic_launcher_fg.xml), spostata un po' a destra/in basso
  $pts = @(@(18,12), @(18,36), @(24,30.5), @(28,39.5), @(32,37.8), @(28,29), @(36,29))
  $p = New-Object Drawing.Drawing2D.GraphicsPath
  $pf = $pts | ForEach-Object { New-Object Drawing.PointF(($ox + $_[0] * $s), ($oy + $_[1] * $s)) }
  $p.AddPolygon([Drawing.PointF[]]$pf)
  return $p
}

function Draw-Mark($g, [float]$s, [float]$ox, [float]$oy, [bool]$waves) {
  $g.SmoothingMode = 'AntiAlias'
  if ($waves) {
    $pen = New-Object Drawing.Pen([Drawing.Color]::White, [float](2.2 * $s))
    $pen.StartCap = 'Round'; $pen.EndCap = 'Round'
    foreach ($r in @(5.5, 10)) {
      $g.DrawArc($pen, [float]($ox + (18 - $r) * $s), [float]($oy + (12 - $r) * $s), [float](2 * $r * $s), [float](2 * $r * $s), 190, 70)
    }
  }
  $a = Get-Arrow $s $ox $oy
  $g.FillPath((New-Object Drawing.SolidBrush([Drawing.Color]::White)), $a)
  $op = New-Object Drawing.Pen($dark, [float]([Math]::Max(1, 1.6 * $s)))
  $op.LineJoin = 'Round'
  $g.DrawPath($op, $a)
}

function Fill-RoundRect($g, $brush, [float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
  $p = New-Object Drawing.Drawing2D.GraphicsPath
  $p.AddArc($x, $y, 2*$r, 2*$r, 180, 90)
  $p.AddArc($x + $w - 2*$r, $y, 2*$r, 2*$r, 270, 90)
  $p.AddArc($x + $w - 2*$r, $y + $h - 2*$r, 2*$r, 2*$r, 0, 90)
  $p.AddArc($x, $y + $h - 2*$r, 2*$r, 2*$r, 90, 90)
  $p.CloseFigure()
  $g.FillPath($brush, $p)
}

function New-Icon([int]$size, [string]$file, [string]$shape) {
  $bmp = New-Object Drawing.Bitmap($size, $size, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = 'AntiAlias'
  $g.Clear([Drawing.Color]::Transparent)
  $s = $size / 48.0
  $br = New-Object Drawing.Drawing2D.LinearGradientBrush((New-Object Drawing.Point(0, 0)), (New-Object Drawing.Point(0, $size)), $orange, $orange2)
  if ($shape -eq 'circle') { $g.FillEllipse($br, 0, 0, $size - 1, $size - 1) }
  else { Fill-RoundRect $g $br 0 0 $size $size ($size * 0.22) }
  Draw-Mark $g $s 0 0 ($size -ge 48)
  $bmp.Save($file, [Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
  Write-Output "scritto $file"
}

New-Icon 144 (Join-Path $out 'icon-144.png') 'square'
New-Icon 80 (Join-Path $out 'icon-80.png') 'square'
New-Icon 512 (Join-Path $out 'icon-512.png') 'square'
# L'icona del menu (25x25, solo nero e trasparente) si disegna con design/icona-menu/disegna.pl

# Banner 720x320 per lo store Pebble
$W = 720; $H = 320
$bmp = New-Object Drawing.Bitmap($W, $H)
$g = [Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'AntiAliasGridFit'
$br = New-Object Drawing.Drawing2D.LinearGradientBrush((New-Object Drawing.Point(0, 0)), (New-Object Drawing.Point($W, $H)), $orange, $orange2)
$g.FillRectangle($br, 0, 0, $W, $H)
# icona a sinistra, su un riquadro più scuro
$ic = 176
$ix = 56; $iy = ($H - $ic) / 2
Fill-RoundRect $g (New-Object Drawing.SolidBrush([Drawing.Color]::FromArgb(60, 0, 0, 0))) ($ix + 4) ($iy + 6) $ic $ic ($ic * 0.22)
Fill-RoundRect $g (New-Object Drawing.SolidBrush($orange)) $ix $iy $ic $ic ($ic * 0.22)
Draw-Mark $g ($ic / 48.0) $ix $iy $true
$white = New-Object Drawing.SolidBrush([Drawing.Color]::White)
$soft = New-Object Drawing.SolidBrush([Drawing.Color]::FromArgb(235, 255, 255, 255))
$f1 = New-Object Drawing.Font('Segoe UI', 46, [Drawing.FontStyle]::Bold, [Drawing.GraphicsUnit]::Pixel)
$f2 = New-Object Drawing.Font('Segoe UI', 23, [Drawing.FontStyle]::Regular, [Drawing.GraphicsUnit]::Pixel)
$tx = $ix + $ic + 40
$g.DrawString('Pebble Mouse', $f1, $white, $tx, 92)
$g.DrawString('Your watch touchscreen', $f2, $soft, ($tx + 3), 160)
$g.DrawString('as a trackpad for Android', $f2, $soft, ($tx + 3), 190)
$bmp.Save((Join-Path $out 'banner-720x320.png'), [Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
Write-Output "scritto banner"

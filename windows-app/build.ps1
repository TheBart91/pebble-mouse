# Compila Pebble Mouse per Windows in dist\PebbleMouse-Windows.exe con il compilatore C# incluso in Windows.
# Uso: powershell -ExecutionPolicy Bypass -File windows-app\build.ps1
# -Out: altro file di uscita (per esempio se il programma in dist\ e' aperto).
param([string]$Out = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
$ico = Join-Path $env:TEMP 'PebbleMouse-build.ico'
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null

# Icona .ico (bitmap a 32 bit in varie misure) da store\icon-512.png
Add-Type -AssemblyName System.Drawing
$src = [Drawing.Image]::FromFile((Join-Path $root 'store\icon-512.png'))
$images = @()
$sizes = 16, 20, 24, 32, 40, 48, 64, 128
foreach ($n in $sizes) {
  $bmp = New-Object Drawing.Bitmap $n, $n, ([Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [Drawing.Graphics]::FromImage($bmp)
  $g.InterpolationMode = 'HighQualityBicubic'
  $g.PixelOffsetMode = 'HighQuality'
  $g.DrawImage($src, 0, 0, $n, $n)
  $g.Dispose()
  $ms = New-Object IO.MemoryStream
  $w = New-Object IO.BinaryWriter $ms
  $mask = [int]([Math]::Ceiling($n / 32) * 4 * $n)
  $w.Write([int]40); $w.Write([int]$n); $w.Write([int](2 * $n)); $w.Write([int16]1); $w.Write([int16]32)
  $w.Write([int]0); $w.Write([int](4 * $n * $n + $mask)); 1..4 | ForEach-Object { $w.Write([int]0) }
  for ($y = $n - 1; $y -ge 0; $y--) { for ($x = 0; $x -lt $n; $x++) { $w.Write([int]$bmp.GetPixel($x, $y).ToArgb()) } }
  $w.Write((New-Object byte[] $mask))
  $images += , $ms.ToArray()
  $bmp.Dispose()
}
$src.Dispose()
$bw = New-Object IO.BinaryWriter ([IO.File]::Create($ico))
$bw.Write([int16]0); $bw.Write([int16]1); $bw.Write([int16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
  $bw.Write([byte]$sizes[$i]); $bw.Write([byte]$sizes[$i]); $bw.Write([int16]0); $bw.Write([int16]1); $bw.Write([int16]32)
  $bw.Write([int]$images[$i].Length); $bw.Write([int]$offset)
  $offset += $images[$i].Length
}
foreach ($img in $images) { $bw.Write([byte[]]$img) }
$bw.Close()

$exe = if ($Out) { $Out } else { Join-Path $dist 'PebbleMouse-Windows.exe' }
& $csc /nologo /target:winexe /optimize+ /warn:4 /codepage:65001 /platform:anycpu "/out:$exe" "/win32icon:$ico" `
  "/r:$env:WINDIR\System32\WinMetadata\Windows.Media.winmd" "/r:$env:WINDIR\System32\WinMetadata\Windows.Foundation.winmd" `
  /r:System.Runtime.WindowsRuntime.dll /r:System.Runtime.dll `
  "/win32manifest:$PSScriptRoot\app.manifest" /r:System.Web.Extensions.dll /r:System.Windows.Forms.dll /r:System.Drawing.dll `
  "$PSScriptRoot\PebbleMouse.cs"
if ($LASTEXITCODE -ne 0) { throw 'compilazione non riuscita' }
Remove-Item $ico
"Scritto $exe"

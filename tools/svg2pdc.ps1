# Converte SVG semplici nel formato vettoriale di Pebble (PDC).
#   Un SVG  -> immagine  (.pdc, "PDCI")
#   Più SVG -> sequenza animata (.pdc, "PDCS"), un fotogramma per file, in ordine di nome.
#
# Uso:
#   .\svg2pdc.ps1 -Out puntatore.pdc puntatore.svg
#   .\svg2pdc.ps1 -Out tilt_seq.pdc -FrameMs 40 -PlayCount 1 frame_*.svg
#
# Supporta: polygon, polyline, line, rect (senza angoli arrotondati), circle,
# path con soli segmenti dritti (M L H V Z, assoluti e relativi).
# Stili: attributi fill/stroke/stroke-width, style="..." e classi definite in <style>.
# Niente curve, trasformazioni, sfumature, trasparenze o testo: se le trova si ferma con un errore.
# Formato: https://developer.repebble.com/guides/app-resources/pdc-format/
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory = $true)][string]$Out,
  [int]$FrameMs = 40,
  [int]$PlayCount = 1,
  [Parameter(Mandatory = $true, ValueFromRemainingArguments = $true)][string[]]$Files
)
$ErrorActionPreference = 'Stop'
$inv = [Globalization.CultureInfo]::InvariantCulture

function Get-PebbleColor([string]$c) {
  # Colore SVG -> byte Pebble 0bAARRGGBB (arrotondato alla tavolozza a 64 colori).
  if (-not $c -or $c -eq 'none' -or $c -eq 'transparent') { return 0 }
  $c = $c.Trim().ToLower()
  $named = @{ black = '#000000'; white = '#ffffff'; red = '#ff0000'; blue = '#0000ff'; lime = '#00ff00'; orange = '#ffa500' }
  if ($named.ContainsKey($c)) { $c = $named[$c] }
  if ($c -match '^#([0-9a-f])([0-9a-f])([0-9a-f])$') { $c = "#$($Matches[1])$($Matches[1])$($Matches[2])$($Matches[2])$($Matches[3])$($Matches[3])" }
  if ($c -notmatch '^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$') { throw "Colore non gestito: $c" }
  $q = { param($h) [int][Math]::Round([Convert]::ToInt32($h, 16) / 85.0) }
  return [byte](0xC0 -bor ((& $q $Matches[1]) -shl 4) -bor ((& $q $Matches[2]) -shl 2) -bor (& $q $Matches[3]))
}

function Read-Styles([xml]$doc) {
  $map = @{}
  foreach ($s in $doc.GetElementsByTagName('style')) {
    foreach ($m in [regex]::Matches($s.InnerText, '([^{}]+)\{([^}]*)\}')) {
      $props = @{}
      foreach ($p in $m.Groups[2].Value.Split(';')) { if ($p -match '^\s*([\w-]+)\s*:\s*(.+?)\s*$') { $props[$Matches[1]] = $Matches[2] } }
      foreach ($sel in $m.Groups[1].Value.Split(',')) {
        $sel = $sel.Trim()
        if ($sel.StartsWith('.')) { $map[$sel.Substring(1)] = $props }
      }
    }
  }
  return $map
}

function Get-Style($el, $classes) {
  # Proprietà effettive: classe < attributi < style="" (eredita fill/stroke dai gruppi).
  $st = @{ 'fill' = '#000000'; 'stroke' = 'none'; 'stroke-width' = '1' }
  $chain = @(); $e = $el
  while ($e -and $e.NodeType -eq 'Element') { $chain = , $e + $chain; $e = $e.ParentNode }
  foreach ($n in $chain) {
    foreach ($cls in ("" + $n.GetAttribute('class')).Split(' ', [StringSplitOptions]::RemoveEmptyEntries)) {
      if ($classes.ContainsKey($cls)) { foreach ($k in $classes[$cls].Keys) { $st[$k] = $classes[$cls][$k] } }
    }
    foreach ($k in 'fill', 'stroke', 'stroke-width', 'opacity', 'fill-opacity', 'stroke-opacity', 'transform', 'display') {
      if ($n.HasAttribute($k)) { $st[$k] = $n.GetAttribute($k) }
    }
    if ($n.HasAttribute('style')) {
      foreach ($p in $n.GetAttribute('style').Split(';')) { if ($p -match '^\s*([\w-]+)\s*:\s*(.+?)\s*$') { $st[$Matches[1]] = $Matches[2] } }
    }
    if ($n.HasAttribute('transform')) { throw "Trasformazione su <$($n.LocalName) id='$($n.GetAttribute('id'))'>: espandila prima di esportare." }
  }
  foreach ($k in 'opacity', 'fill-opacity', 'stroke-opacity') {
    if ($st.ContainsKey($k) -and [double]::Parse($st[$k], $inv) -lt 0.99) { throw "Trasparenza ($k) non supportata su <$($el.LocalName) id='$($el.GetAttribute('id'))'>." }
  }
  foreach ($k in 'fill', 'stroke') { if ($st[$k] -like 'url(*') { throw "Sfumature/pattern non supportati (<$($el.LocalName)>)." } }
  return $st
}

function Get-Num([string]$s) { return [double]::Parse($s, $inv) }

function Parse-Points([string]$s) {
  $n = [regex]::Matches($s, '-?\d*\.?\d+(?:e-?\d+)?') | ForEach-Object { Get-Num $_.Value }
  $pts = @(); for ($i = 0; $i + 1 -lt $n.Count; $i += 2) { $pts += , @($n[$i], $n[$i + 1]) }
  return , $pts
}

function Parse-Path([string]$d, $id) {
  # Restituisce una lista di sottotracciati: @{ Pts = ...; Closed = bool }
  $subs = @(); $cur = $null; $x = 0.0; $y = 0.0; $sx = 0.0; $sy = 0.0
  foreach ($m in [regex]::Matches($d, '([A-Za-z])([^A-Za-z]*)')) {
    $cmd = $m.Groups[1].Value
    $nums = @([regex]::Matches($m.Groups[2].Value, '-?\d*\.?\d+(?:e-?\d+)?') | ForEach-Object { Get-Num $_.Value })
    $rel = $cmd -cmatch '[a-z]'
    switch -regex ($cmd) {
      '^[Mm]$' {
        for ($i = 0; $i + 1 -lt $nums.Count; $i += 2) {
          $nx = $nums[$i]; $ny = $nums[$i + 1]; if ($rel) { $nx += $x; $ny += $y }
          $x = $nx; $y = $ny
          if ($i -eq 0) { if ($cur) { $subs += $cur }; $cur = @{ Pts = @(, @($x, $y)); Closed = $false }; $sx = $x; $sy = $y }
          else { $cur.Pts += , @($x, $y) }
        }
      }
      '^[Ll]$' { for ($i = 0; $i + 1 -lt $nums.Count; $i += 2) { $nx = $nums[$i]; $ny = $nums[$i + 1]; if ($rel) { $nx += $x; $ny += $y }; $x = $nx; $y = $ny; $cur.Pts += , @($x, $y) } }
      '^[Hh]$' { foreach ($a in $nums) { if ($rel) { $x += $a } else { $x = $a }; $cur.Pts += , @($x, $y) } }
      '^[Vv]$' { foreach ($a in $nums) { if ($rel) { $y += $a } else { $y = $a }; $cur.Pts += , @($x, $y) } }
      '^[Zz]$' { $cur.Closed = $true; $x = $sx; $y = $sy }
      default { throw "Il tracciato '$id' contiene una curva ($cmd): convertila in segmenti dritti." }
    }
  }
  if ($cur) { $subs += $cur }
  return , $subs
}

function New-Command([string]$type, $pts, [bool]$open, $st, [int]$radius = 0) {
  $w = [int][Math]::Round((Get-Num $st['stroke-width']))
  $stroke = Get-PebbleColor $st['stroke']
  if ($stroke -eq 0) { $w = 0 }
  return @{ Type = $type; Pts = $pts; Open = $open; Stroke = $stroke; Width = $w; Fill = (Get-PebbleColor $st['fill']); Radius = $radius }
}

function Read-Frame([string]$file) {
  [xml]$doc = Get-Content -Raw -Encoding UTF8 $file
  $svg = $doc.DocumentElement
  if ($svg.HasAttribute('viewBox')) { $vb = $svg.GetAttribute('viewBox').Split(' ,', [StringSplitOptions]::RemoveEmptyEntries) | ForEach-Object { Get-Num $_ } }
  else { $vb = @(0, 0, (Get-Num ($svg.GetAttribute('width') -replace 'px')), (Get-Num ($svg.GetAttribute('height') -replace 'px'))) }
  if ($vb[0] -ne 0 -or $vb[1] -ne 0) { throw "$file : il viewBox deve partire da 0 0." }
  $classes = Read-Styles $doc
  $cmds = @()
  foreach ($el in $doc.SelectNodes('//*')) {
    $tag = $el.LocalName
    if ($tag -in 'text', 'image', 'linearGradient', 'radialGradient', 'mask', 'clipPath', 'use', 'ellipse') { throw "$file : elemento <$tag> non supportato." }
    if ($tag -notin 'polygon', 'polyline', 'line', 'rect', 'circle', 'path') { continue }
    $st = Get-Style $el $classes
    if ($st['display'] -eq 'none') { continue }
    $id = $el.GetAttribute('id')
    switch ($tag) {
      'polygon' { $cmds += New-Command 'path' (Parse-Points $el.GetAttribute('points')) $false $st }
      'polyline' { $cmds += New-Command 'path' (Parse-Points $el.GetAttribute('points')) $true $st }
      'line' { $cmds += New-Command 'path' @(@((Get-Num $el.GetAttribute('x1')), (Get-Num $el.GetAttribute('y1'))), @((Get-Num $el.GetAttribute('x2')), (Get-Num $el.GetAttribute('y2')))) $true $st }
      'rect' {
        if (($el.HasAttribute('rx') -and (Get-Num $el.GetAttribute('rx')) -gt 0) -or ($el.HasAttribute('ry') -and (Get-Num $el.GetAttribute('ry')) -gt 0)) { throw "$file : rettangolo '$id' con angoli arrotondati: fallo con un tracciato a segmenti." }
        $x = Get-Num $el.GetAttribute('x'); $y = Get-Num $el.GetAttribute('y'); $w = Get-Num $el.GetAttribute('width'); $h = Get-Num $el.GetAttribute('height')
        $cmds += New-Command 'path' @(@($x, $y), @(($x + $w), $y), @(($x + $w), ($y + $h)), @($x, ($y + $h))) $false $st
      }
      'circle' {
        $cx = Get-Num $el.GetAttribute('cx'); $cy = Get-Num $el.GetAttribute('cy'); $r = Get-Num $el.GetAttribute('r')
        $cmds += New-Command 'circle' @(, @($cx, $cy)) $false $st ([int][Math]::Round($r))
      }
      'path' { foreach ($sp in (Parse-Path $el.GetAttribute('d') $id)) { $cmds += New-Command 'path' $sp.Pts (-not $sp.Closed) $st } }
    }
  }
  if ($cmds.Count -eq 0) { throw "$file : nessuna forma trovata." }
  return @{ W = [int][Math]::Round($vb[2]); H = [int][Math]::Round($vb[3]); Cmds = $cmds }
}

function Write-CommandList([IO.BinaryWriter]$bw, $cmds) {
  $bw.Write([uint16]$cmds.Count)
  foreach ($c in $cmds) {
    if ($c.Type -eq 'circle') {
      $bw.Write([byte]2); $bw.Write([byte]0); $bw.Write([byte]$c.Stroke); $bw.Write([byte]$c.Width); $bw.Write([byte]$c.Fill)
      $bw.Write([uint16]$c.Radius); $bw.Write([uint16]1)
      $bw.Write([int16][Math]::Round($c.Pts[0][0])); $bw.Write([int16][Math]::Round($c.Pts[0][1]))
    } else {
      # Tracciato "preciso": coordinate in virgola fissa 13.3 (1/8 di pixel).
      $bw.Write([byte]3); $bw.Write([byte]0); $bw.Write([byte]$c.Stroke); $bw.Write([byte]$c.Width); $bw.Write([byte]$c.Fill)
      $bw.Write([uint16]([int]$c.Open)); $bw.Write([uint16]$c.Pts.Count)
      foreach ($p in $c.Pts) { $bw.Write([int16][Math]::Round($p[0] * 8)); $bw.Write([int16][Math]::Round($p[1] * 8)) }
    }
  }
}

$paths = @()
foreach ($f in $Files) { $paths += Get-ChildItem -Path $f | Sort-Object Name | ForEach-Object { $_.FullName } }
if ($paths.Count -eq 0) { throw 'Nessun file SVG.' }
$frames = @($paths | ForEach-Object { Read-Frame $_ })
$W = $frames[0].W; $H = $frames[0].H
foreach ($i in 0..($frames.Count - 1)) { if ($frames[$i].W -ne $W -or $frames[$i].H -ne $H) { throw "$($paths[$i]) ha una tavola diversa dal primo fotogramma ($W x $H)." } }

$body = New-Object IO.MemoryStream; $bw = New-Object IO.BinaryWriter($body)
$bw.Write([byte]1); $bw.Write([byte]0); $bw.Write([int16]$W); $bw.Write([int16]$H)
if ($frames.Count -eq 1) {
  $magic = 'PDCI'; Write-CommandList $bw $frames[0].Cmds
} else {
  $magic = 'PDCS'; $bw.Write([uint16]$PlayCount); $bw.Write([uint16]$frames.Count)
  foreach ($fr in $frames) { $bw.Write([uint16]$FrameMs); Write-CommandList $bw $fr.Cmds }
}
$bw.Flush()
$outPath = [IO.Path]::GetFullPath((Join-Path (Get-Location) $Out))
$fs = [IO.File]::Create($outPath); $ow = New-Object IO.BinaryWriter($fs)
$ow.Write([Text.Encoding]::ASCII.GetBytes($magic)); $ow.Write([uint32]$body.Length); $ow.Write($body.ToArray()); $ow.Close()
$n = 0; $frames | ForEach-Object { $n += $_.Cmds.Count }
Write-Output ("{0}: {1} fotogrammi, {2} forme, tavola {3}x{4}, {5} byte" -f $magic, $frames.Count, $n, $W, $H, ($body.Length + 8))

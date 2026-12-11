# Aggiunge "companionApp" all'appinfo.json di un .pbw (CloudPebble non ha un campo per farlo).
# Serve perche' l'app Pebble consegni i messaggi dell'orologio anche all'app Android
# (PebbleKit Android 2), oltre che al PebbleKit JS.
# Con -Js sostituisce anche il nostro modulo JS (src/pkjs/index.js) nel pacchetto webpack
# del pbw, senza ricompilare su CloudPebble (vale solo se cambia solo il JS).
# Uso: powershell -ExecutionPolicy Bypass -File tools\add-companion.ps1 -In dist\pebble-mouse.pbw -Out dist\pebble-mouse-kit.pbw [-Js pebble-app\src\pkjs\index.js]
param(
  [Parameter(Mandatory)][string]$In,
  [Parameter(Mandatory)][string]$Out,
  [string]$Js = '',
  [string]$Package = 'it.bart.pebblemouse'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$utf8 = New-Object Text.UTF8Encoding($false)

function Read-Entry($zip, $name) {
  $r = New-Object IO.StreamReader($zip.GetEntry($name).Open())
  $t = $r.ReadToEnd(); $r.Close(); return $t
}
function Write-Entry($zip, $name, $text) {
  $old = $zip.GetEntry($name); if ($old) { $old.Delete() }
  $w = New-Object IO.StreamWriter($zip.CreateEntry($name).Open(), $utf8)
  $w.Write($text); $w.Close()
}

$In = (Resolve-Path $In).Path
$Out = [IO.Path]::GetFullPath($Out)
Copy-Item $In $Out -Force
$zip = [IO.Compression.ZipFile]::Open($Out, 'Update')
try {
  $info = Read-Entry $zip 'appinfo.json' | ConvertFrom-Json
  $companion = [pscustomobject]@{
    android = [pscustomobject]@{
      url      = 'https://github.com/TheBart91/pebble-mouse/releases/latest'
      required = $false
      apps     = @([pscustomobject]@{ package = $Package })
    }
  }
  $info | Add-Member -NotePropertyName companionApp -NotePropertyValue $companion -Force
  Write-Entry $zip 'appinfo.json' ($info | ConvertTo-Json -Depth 10)

  if ($Js) {
    $bundle = (Read-Entry $zip 'pebble-js-app.js') -replace "`r", ''
    $marker = "`t// Pebble Mouse - parte JS"
    $start = $bundle.IndexOf($marker)
    $end = $bundle.IndexOf("`n`n`n/***/ })", $start)
    if ($start -lt 0 -or $end -lt 0) { throw 'modulo index.js non trovato nel pbw' }
    $src = [IO.File]::ReadAllText((Resolve-Path $Js).Path) -replace "`r", ''
    $indented = ($src.TrimEnd("`n") -split "`n" | ForEach-Object { if ($_ -eq '') { '' } else { "`t" + $_ } }) -join "`n"
    $bundle = $bundle.Substring(0, $start) + $indented + $bundle.Substring($end)
    $bundle = $bundle -replace "`n//# sourceMappingURL=pebble-js-app.js.map", ''
    Write-Entry $zip 'pebble-js-app.js' $bundle
    $map = $zip.GetEntry('pebble-js-app.js.map'); if ($map) { $map.Delete() }
  }
} finally { $zip.Dispose() }
Write-Output "Scritto $Out"

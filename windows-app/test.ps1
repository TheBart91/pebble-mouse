# Prova il ricevitore Windows con comandi finti (solo 127.0.0.1, senza muovere il mouse vero).
param([string]$Exe = (Join-Path (Split-Path $PSScriptRoot) 'dist\PebbleMouse-Windows.exe'))
$ErrorActionPreference = 'Stop'
$dir = Join-Path $env:TEMP ('pm-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $dir | Out-Null
$cfg = "$dir\settings.txt"; $log = "$dir\log.txt"
[IO.File]::WriteAllLines($cfg, @('pin=123456', 'sensitivity=2', 'acceleration=0', 'port=18765'))
$p = Start-Process $exe -ArgumentList '--test', "`"$cfg`"", "`"$log`"" -PassThru
$script:fail = 0
function New-Client { $u = New-Object Net.Sockets.UdpClient; $u.Client.ReceiveTimeout = 1500; $u.Connect('127.0.0.1', 18765); $u }
function Send-Packet($u, $s) { $b = [Text.Encoding]::UTF8.GetBytes($s); [void]$u.Send($b, $b.Length) }
function Read-Packet($u) {
  $e = New-Object Net.IPEndPoint ([Net.IPAddress]::Any), 0
  try { [Text.Encoding]::UTF8.GetString($u.Receive([ref]$e)) } catch { '(nessuna risposta)' }
}
function Test-Equal($name, $got, $want) {
  if ($got -ceq $want) { "ok      $name" } else { $script:fail++; "ERRORE  $name`n  atteso:   $want`n  ricevuto: $got" }
}
function Read-Log { Start-Sleep -Milliseconds 150; if (Test-Path $log) { $t = [IO.File]::ReadAllText($log).Trim() -replace "`n", ' | '; Remove-Item $log; $t } else { '' } }
try {
  Start-Sleep -Milliseconds 1200
  $c = New-Client
  Send-Packet $c '{"k":"falsa","t":"tap"}'
  Test-Equal 'senza hello' (Read-Packet $c) '{"t":"err","msg":"auth"}'
  Send-Packet $c '{"t":"hello","pin":"000000"}'
  Test-Equal 'PIN sbagliato' (Read-Packet $c) '{"t":"err","msg":"pin"}'
  Send-Packet $c 'non json'; Send-Packet $c '[1,2]'; Send-Packet $c ''
  Test-Equal 'nessuna azione senza PIN' (Read-Log) ''
  Send-Packet $c '{"t":"hello","pin":"123456"}'
  $k = (Read-Packet $c | ConvertFrom-Json).k
  Test-Equal 'PIN giusto' ($k -match '^[0-9a-f]{32}$') $true
  Send-Packet $c "{`"k`":`"$k`",`"t`":`"ping`"}"
  Test-Equal 'ping' (Read-Packet $c) '{"t":"pong"}'

  $script:n = 0
  function Test-Cmd($name, $body, $want) {
    $script:n++
    Send-Packet $c "{$body,`"k`":`"$k`",`"n`":$($script:n)}"
    Test-Equal "conferma $name" (Read-Packet $c) "{`"t`":`"ack`",`"n`":$($script:n)}"
    Test-Equal $name (Read-Log) $want
  }
  Send-Packet $c "{`"t`":`"move`",`"dx`":3,`"dy`":-1.25,`"k`":`"$k`"}"
  Send-Packet $c "{`"t`":`"move`",`"dx`":0,`"dy`":-0.25,`"k`":`"$k`"}"
  Send-Packet $c "{`"t`":`"move`",`"dx`":9999,`"dy`":0,`"k`":`"$k`"}"
  Test-Equal 'move (frazioni e limite)' (Read-Log) 'move 6 -2 | move 0 -1 | move 400 0'
  Test-Cmd 'tap' '"t":"tap"' 'down Left | up Left'
  Send-Packet $c "{`"t`":`"tap`",`"k`":`"$k`",`"n`":$($script:n)}"; [void](Read-Packet $c)
  Test-Equal 'ritrasmissione scartata' (Read-Log) ''
  Test-Cmd 'long' '"t":"long"' 'down Right | up Right'
  Test-Cmd 'scroll su' '"t":"scroll","dir":"up"' 'wheel 2'
  Test-Cmd 'scroll destra' '"t":"scroll","dir":"right"' 'hwheel 2'
  Test-Cmd 'back' '"t":"back"' 'down Back | up Back'
  Test-Cmd 'home' '"t":"home"' 'keys 91'
  Test-Cmd 'recents' '"t":"recents"' 'keys 91+9'
  Test-Cmd 'play/pausa' '"t":"media","a":"play"' 'keys 179'
  Test-Cmd 'brano dopo' '"t":"media","a":"next"' 'keys 176'
  Test-Cmd 'brano prima' '"t":"media","a":"prev"' 'keys 177'
  Test-Cmd 'volume su' '"t":"media","a":"vup"' 'keys 175'
  Test-Cmd 'volume giu' '"t":"media","a":"vdown"' 'keys 174'
  Test-Cmd 'media sconosciuto' '"t":"media","a":"boh"' ''
  Test-Cmd 'punto del brano' '"t":"media","a":"seek:115"' 'seek 115'
  Test-Cmd 'punto non valido' '"t":"media","a":"seek:-5"' ''
  $script:n++; Send-Packet $c "{`"t`":`"player`",`"a`":`"on`",`"k`":`"$k`",`"n`":$($script:n)}"
  Test-Equal 'conferma player' (Read-Packet $c) "{`"t`":`"ack`",`"n`":$($script:n)}"
  Test-Equal 'brano in riproduzione' (Read-Packet $c) '{"t":"track","st":1,"pos":75,"dur":245,"seek":1,"title":"Prova","artist":"Artista"}'
  Test-Cmd 'player chiuso' '"t":"player","a":"off"' ''
  $e = [char]0xE8
  Test-Cmd 'testo' "`"t`":`"text`",`"s`":`"perch$e no?\ninvio`"" "type [perch$e no? invio]"
  Test-Cmd 'secondo testo' '"t":"text","s":"ciao"' 'type [ ciao]'
  Test-Cmd 'down' '"t":"down"' 'down Left'
  Test-Cmd 'tap durante il trascinamento' '"t":"tap"' 'up Left'
  Test-Cmd 'up senza down' '"t":"up"' ''
  Test-Cmd 'down di nuovo' '"t":"down"' 'down Left'

  $d = New-Client
  Send-Packet $d "{`"k`":`"$k`",`"t`":`"tap`"}"
  Test-Equal 'chiave usata da un altro client' (Read-Packet $d) '{"t":"err","msg":"auth"}'
  Start-Sleep -Seconds 12
  Test-Equal 'collegamento perso: pulsante rilasciato' (Read-Log) 'up Left'
  1..5 | ForEach-Object { Send-Packet $d '{"t":"hello","pin":"000000"}'; $r = Read-Packet $d }
  Test-Equal 'quinto PIN sbagliato' $r '{"t":"err","msg":"pin"}'
  Send-Packet $d '{"t":"hello","pin":"123456"}'
  Test-Equal 'bloccato dopo 5 errori' (Read-Packet $d) '{"t":"err","msg":"locked"}'
} finally {
  if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
  Start-Sleep -Milliseconds 300
  Remove-Item -Recurse -Force $dir
}
if ($script:fail) { "$($script:fail) prove non riuscite"; exit 1 } else { 'Tutte le prove riuscite' }

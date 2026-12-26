#!/bin/sh
# Prova il ricevitore Linux con comandi finti (solo 127.0.0.1, senza muovere
# il mouse vero). Uso: sh linux-app/test.sh
#
# Richiede python3 (base di Debian) per parlare UDP+JSON, come test.ps1 su
# Windows usa PowerShell.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
bin="$here/dist/pebble-mouse"
[ -x "$bin" ] || { echo "Compila prima: sh linux-app/build.sh" >&2; exit 1; }

dir=$(mktemp -d)
trap 'kill "$pid" 2>/dev/null || true; rm -rf "$dir"' EXIT
cfg="$dir/settings.txt"
log="$dir/log.txt"
printf 'pin=123456\nsensitivity=2\nacceleration=0\nport=18765\n' > "$cfg"
"$bin" --test "$cfg" "$log" &
pid=$!
sleep 1.2

PY_LOG="$log" PY_PID="$pid" python3 - <<'PY'
import json, os, socket, sys, time

LOG = os.environ["PY_LOG"]
fails = 0

def mkcli():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(1.5)
    s.connect(("127.0.0.1", 18765))
    return s

def send(s, obj):
    if isinstance(obj, str):
        data = obj.encode("utf-8")
    else:
        data = json.dumps(obj, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    s.send(data)

def recv(s):
    try:
        return s.recv(4096).decode("utf-8")
    except socket.timeout:
        return "(nessuna risposta)"

def check(name, got, want):
    global fails
    if got == want:
        print(f"ok      {name}")
    else:
        fails += 1
        print(f"ERRORE  {name}\n  atteso:   {want}\n  ricevuto: {got}")

def read_log():
    time.sleep(0.15)
    try:
        with open(LOG, "r", encoding="utf-8") as f:
            t = f.read().strip().replace("\n", " | ")
    except FileNotFoundError:
        return ""
    os.remove(LOG)
    return t

c = mkcli()
send(c, {"k": "falsa", "t": "tap"})
check("senza hello", recv(c), '{"t":"err","msg":"auth"}')
send(c, {"t": "hello", "pin": "000000"})
check("PIN sbagliato", recv(c), '{"t":"err","msg":"pin"}')
send(c, "non json"); send(c, "[1,2]"); send(c, "")
check("nessuna azione senza PIN", read_log(), "")
send(c, {"t": "hello", "pin": "123456"})
r = json.loads(recv(c))
k = r.get("k", "")
check("PIN giusto", bool(len(k) == 32 and all(ch in "0123456789abcdef" for ch in k)), True)
send(c, {"k": k, "t": "ping"})
check("ping", recv(c), '{"t":"pong"}')

n_counter = [0]
def tc(name, body, want):
    n_counter[0] += 1
    msg = dict(body); msg["k"] = k; msg["n"] = n_counter[0]
    send(c, msg)
    check(f"conferma {name}", recv(c), f'{{"t":"ack","n":{n_counter[0]}}}')
    check(name, read_log(), want)

# move: frazioni, limite e secondo movimento che somma il resto
send(c, {"t": "move", "dx": 3, "dy": -1.25, "k": k})
send(c, {"t": "move", "dx": 0, "dy": -0.25, "k": k})
send(c, {"t": "move", "dx": 9999, "dy": 0, "k": k})
check("move (frazioni e limite)", read_log(), "move 6 -2 | move 0 -1 | move 400 0")

tc("tap", {"t": "tap"}, "down Left | up Left")
# ritrasmissione: stessa n, stessa chiave → ack ma nessuna azione
send(c, {"t": "tap", "k": k, "n": n_counter[0]})
recv(c)
check("ritrasmissione scartata", read_log(), "")
tc("long", {"t": "long"}, "down Right | up Right")
tc("scroll su", {"t": "scroll", "dir": "up"}, "wheel 2")
tc("scroll destra", {"t": "scroll", "dir": "right"}, "hwheel 2")
tc("back", {"t": "back"}, "down Back | up Back")
tc("home", {"t": "home"}, "keys super")
tc("recents", {"t": "recents"}, "keys super+tab")
tc("testo", {"t": "text", "s": "perch\u00e8 no?\ninvio"}, "type [perch\u00e8 no? invio]")
tc("secondo testo", {"t": "text", "s": "ciao"}, "type [ ciao]")
tc("down", {"t": "down"}, "down Left")
tc("tap durante il trascinamento", {"t": "tap"}, "up Left")
tc("up senza down", {"t": "up"}, "")
tc("down di nuovo", {"t": "down"}, "down Left")

# un secondo client prova a usare la chiave del primo: deve essere rifiutato
d = mkcli()
send(d, {"k": k, "t": "tap"})
check("chiave usata da un altro client", recv(d), '{"t":"err","msg":"auth"}')

# timeout di sessione: dopo 10s deve rilasciare il pulsante
time.sleep(12)
check("collegamento perso: pulsante rilasciato", read_log(), "up Left")

# 5 PIN sbagliati → lockout
for _ in range(5):
    send(d, {"t": "hello", "pin": "000000"})
    last = recv(d)
check("quinto PIN sbagliato", last, '{"t":"err","msg":"pin"}')
send(d, {"t": "hello", "pin": "123456"})
check("bloccato dopo 5 errori", recv(d), '{"t":"err","msg":"locked"}')

sys.exit(1 if fails else 0)
PY
rc=$?

if [ $rc -eq 0 ]; then
    echo "Tutte le prove riuscite"
else
    echo "$rc prove non riuscite"
fi
exit $rc

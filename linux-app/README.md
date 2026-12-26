# Pebble Mouse per Linux

Riceve via Wi-Fi (UDP) i comandi che il telefono inoltra dall'orologio Pebble
e muove il mouse di Linux. Stesso protocollo del ricevitore Windows
(vedi `PROTOCOL.md`), stesse regole di sicurezza (PIN, blocco dopo 5 tentativi
sbagliati, conferma dei comandi numerati, scarto delle ritrasmissioni).

Funziona su X11 e su Wayland. Mouse e tastiera hanno due backend, scelti in
automatico all'avvio:

1. **`/dev/uinput`** (kernel): usato appena disponibile. Funziona con qualsiasi
   ambiente grafico (X11 o Wayland).
2. **XTEST** (X11): usato quando `/dev/uinput` non apre e c'è un server X11
   raggiungibile. Serve dove il kernel non espone `uinput` all'utente —
   per esempio dentro `proot-distro` + `termux-x11` su Android.

Il testo Unicode ha bisogno di `wtype` (Wayland) o `xdotool` (X11).

## Installazione (pacchetto .deb)

```sh
sh linux-app/build.sh
sudo apt install ./linux-app/dist/pebble-mouse_1.0.0_arm64.deb
# oppure, per x86_64, il .deb avrà "_amd64" al posto di "_arm64"
```

Il pacchetto installa:

- `/usr/bin/pebble-mouse` — il ricevitore
- `/usr/lib/udev/rules.d/99-pebble-mouse.rules` — permette a chi è nel gruppo
  `input` di aprire `/dev/uinput`
- `/usr/lib/systemd/user/pebble-mouse.service` — unit per avviarlo con la
  sessione utente
- `/usr/share/applications/pebble-mouse.desktop` — voce nel menu applicazioni

Per il testo Unicode:

```sh
sudo apt install wtype      # Wayland
sudo apt install xdotool    # X11
```

### Permessi su `/dev/uinput`

Il backend `uinput` scrive eventi di input a livello kernel, quindi serve
l'accesso al device `/dev/uinput`. Aggiungi l'utente al gruppo `input`:

```sh
sudo usermod -aG input "$USER"
```

Poi disconnetti la sessione e riconnettiti (o riavvia). La regola udev
installata dal pacchetto imposta `MODE=0660 GROUP=input` sul device.

Dove il kernel non espone `uinput` all'utente (es. su Android con
`proot-distro`), il ricevitore passa automaticamente al backend **XTEST**:
non servono gruppi né regole udev, basta che `$DISPLAY` sia impostato sulla
sessione X11 corrente (es. `termux-x11 :1`).

### Autostart

**Linux con systemd user session** (desktop standard, VM):
```sh
systemctl --user enable --now pebble-mouse.service
```

**Ambienti senza systemd user session** (es. `proot-distro` su Android,
contenitori leggeri): usa l'autostart del tuo ambiente grafico. Su XFCE:
```sh
mkdir -p ~/.config/autostart
cat > ~/.config/autostart/pebble-mouse.desktop <<'EOF'
[Desktop Entry]
Type=Application
Name=Pebble Mouse
Exec=pebble-mouse
Terminal=false
X-GNOME-Autostart-enabled=true
EOF
```

## Uso

Dopo l'installazione, da terminale:

```
$ pebble-mouse
Pebble Mouse per Linux in ascolto.
Scrivi questi dati nelle impostazioni di Pebble Mouse (app sul telefono), modalità Wi-Fi:
  Indirizzo IP: 192.168.1.42
  Porta:        8765
  PIN:          481937
Ctrl+C per uscire.
```

Inserisci IP e PIN nell'app Pebble Mouse sul telefono (modalità Wi-Fi) e la
connessione parte. Il PIN viene generato alla prima esecuzione e salvato in
`~/.config/pebble-mouse/settings.txt`; per cambiarlo, elimina il file o
modificalo a mano.

## Impostazioni

File: `$XDG_CONFIG_HOME/pebble-mouse/settings.txt` (predefinito
`~/.config/pebble-mouse/settings.txt`), stesso formato del client Windows:

| Chiave | Valori | Predefinito |
|---|---|---|
| `pin` | 6 cifre | generato |
| `sensitivity` | 0.5–6.0 | 2.0 |
| `acceleration` | 0 / 1 | 1 |
| `port` | 1024–65535 | 8765 |

Su schermi HiDPI, il ricevitore usa la variabile d'ambiente `GDK_SCALE` come
fattore di densità (stessa funzione del DPI su Windows). Esempio: con
`GDK_SCALE=2`, lo spostamento del cursore è raddoppiato.

## Build senza pacchetto

```sh
sh linux-app/build.sh --bin
./linux-app/dist/pebble-mouse
```

Senza installazione servono i permessi su `/dev/uinput`: eseguilo con
`sudo`, o aggiungi tu la regola udev di `linux-app/dist/pkg/usr/lib/udev/rules.d/`
(che il build.sh crea prima di impacchettarla).

## Prove

```sh
sh linux-app/test.sh
```

Il modo `--test` usato internamente ascolta solo su 127.0.0.1 e scrive le
azioni su un file di log invece di muovere il mouse — quindi le prove non
richiedono accesso a `/dev/uinput`. Serve `python3` (base di Debian).

## Dipendenze

- **Build**: compilatore C, `dpkg-deb`, `libx11-dev`, `libxtst-dev` (gli
  ultimi due per il backend XTEST). Su Debian:
  `sudo apt install build-essential libx11-dev libxtst-dev`.
- **Runtime**: `libc6`, `udev`, `libx11-6`, `libxtst6` (trascinati dal
  `.deb`). Il testo Unicode richiede `wtype` (Wayland) o `xdotool` (X11);
  senza, tutto il resto funziona ma il comando `text` dall'orologio è
  ignorato.

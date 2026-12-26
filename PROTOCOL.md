# Protocollo Pebble Mouse

Messaggi JSON di testo su WebSocket (`ws://<ip>:<porta>`, porta predefinita **8765**).
Un messaggio = un comando. Il campo `t` indica il tipo.

## Connessione e PIN

1. Il client apre il WebSocket.
2. Il **primo messaggio** deve essere entro 5 secondi:
   ```json
   {"t":"hello","pin":"123456"}
   ```
   Il PIN (6 cifre) è quello mostrato nell'app Android.
3. Il server risponde `{"t":"ok"}`, oppure `{"t":"err","msg":"pin"}` e chiude la connessione.

Prima del `hello` corretto ogni altro comando viene ignorato.

**Modalità Locale** (predefinita): il server accetta solo connessioni dallo stesso dispositivo (127.0.0.1).
**Modalità Remota**: interruttore "Accetta connessioni dalla rete" nell'app del dispositivo che riceve (il tablet).

Codici di chiusura:

| Codice | Significato |
|---|---|
| 4001 | PIN errato |
| 4003 | connessione dalla rete con la modalità Remota disattivata |
| 4008 | nessun `hello` entro 5 secondi |
| 4029 | troppi PIN sbagliati: indirizzo bloccato per 60 secondi (dopo 5 errori) |

## Comandi (client → server)

| Messaggio | Effetto |
|---|---|
| `{"t":"move","dx":12,"dy":-4}` | sposta il cursore. `dx`/`dy` sono spostamenti **relativi** (numeri, anche decimali), moltiplicati sul dispositivo per sensibilità × densità dello schermo. Ogni valore è limitato a ±200. |
| `{"t":"tap"}` | tocco nel punto del cursore |
| `{"t":"long"}` | pressione lunga (800 ms) nel punto del cursore |
| `{"t":"down"}` | inizia "tieni premuto e trascina": appoggia il dito e lo tiene fermo per `hold` ms (predefinito 600, opzionale: `{"t":"down","hold":300}`, max 3000), poi i `move` trascinano |
| `{"t":"up"}` | solleva il dito e termina il trascinamento |
| `{"t":"scroll","dir":"up"}` | scroll; `dir` = `up`, `down`, `left`, `right`. `up` = mostra il contenuto più in alto, come la rotella del mouse |
| `{"t":"back"}` | tasto "indietro" di Android |
| `{"t":"home"}` | schermata Home |
| `{"t":"recents"}` | app recenti |
| `{"t":"media","a":"play"}` | tasti multimediali: `play` (play/pausa), `next`, `prev` (brano successivo, precedente), `vup`, `vdown` (volume). Da Android 1.2.0 e Windows 1.1.0; le versioni prima lo ignorano. `seek:115` = vai al secondo 115 del brano (da Android 1.3.0 e Windows 1.2.0), solo se `track` ha detto `seek` 1 |
| `{"t":"text","s":"ciao a tutti"}` | scrive il testo nel punto del cursore come farebbe la tastiera (Android 13+; dopo l'eventuale selezione, con uno spazio davanti se serve). Se non c'è un campo con la tastiera attiva prova a scrivere nel campo con il focus, poi appunti + incolla. Senza un campo attivo il testo resta solo negli appunti. Max 1000 caratteri. |
| `{"t":"player","a":"on"}` | player aperto sull'orologio (`off` = chiuso): il dispositivo comincia a mandare `track`. L'orologio ripete `on` ogni 30 s, dopo 75 s senza il dispositivo smette |
| `{"t":"ping"}` | il server risponde `{"t":"pong"}` (per misurare la latenza e tenere viva la connessione) |

Note:
- Un `tap`, `long` o `scroll` ricevuto durante un trascinamento termina il trascinamento (come un `up`) e viene ignorato.
- Messaggi non validi o con `t` sconosciuto vengono ignorati.
- Conviene raggruppare i `move` (es. ogni 30–50 ms) invece di mandarne uno per ogni evento di tocco.

## Messaggi server → client

| Messaggio | Quando |
|---|---|
| `{"t":"ok"}` | PIN accettato (anche in risposta a un nuovo `hello`) |
| `{"t":"err","msg":"pin"}` | PIN errato, segue la chiusura 4001 |
| `{"t":"pong"}` | risposta a `ping` |
| `{"t":"track","st":1,"pos":75,"dur":245,"seek":1,"title":"...","artist":"..."}` | brano in riproduzione, solo dopo `player on`: `st` 0 = non si sa, 1 = in riproduzione, 2 = in pausa; tempi in secondi, `pos` -1 = non si sa; `seek` 1 = ci si può spostare nel brano (manca nelle versioni prima = no). A ogni cambio e comunque ogni 5 s. Vale anche in UDP (senza conferma). All'orologio il JS lo manda nella chiave `track` come `stato\nposizione\ndurata\ntitolo\nartista\nseek` |

## Esperimento: UDP e ricezione diretta (ramo `esperimento-udp`)

In questa versione i comandi dell'orologio arrivano direttamente all'app Android del
telefono (PebbleKit Android 2; il `.pbw` deve contenere `companionApp`, vedi
`tools/add-companion.ps1`). Il PebbleKit JS resta collegato al WebSocket locale e
dice solo dove mandarli:

```json
{"t":"route","mode":"local"}
{"t":"route","mode":"remote","host":"10.0.0.5","port":8765,"pin":"123456"}
```
Il server risponde `{"t":"route-ok"}` e poi manda lo stato per l'orologio con
`{"t":"status","c":"wifi-ok"}`. Accettato solo da 127.0.0.1.
Lo stato è un codice, che il JS traduce nella lingua del telefono: `phone-ok`, `wifi-wait`,
`wifi-ok`, `wifi-down`, `wifi-pin` (PIN sbagliato sull'altro dispositivo), `wifi-off`
("Anche via Wi-Fi" spento sull'altro), `wifi-locked` (troppi tentativi), `no-wifi-ip`.

Verso il tablet i comandi viaggiano in **UDP** sulla stessa porta (un pacchetto JSON ciascuno):

```json
{"t":"hello","pin":"123456"}                  -> {"t":"ok","k":"<chiave>"} | {"t":"err","msg":"pin|remote|locked"}
{"k":"<chiave>","t":"move","dx":3,"dy":-1}    (nessuna conferma)
{"k":"<chiave>","n":17,"t":"tap"}             -> {"t":"ack","n":17}  (ritrasmesso finché non confermato, duplicati scartati)
{"k":"<chiave>","t":"ping"}                   -> {"t":"pong"}
chiave sconosciuta                            -> {"t":"err","msg":"auth"}  (il client rifà hello)
```
Stesse regole di sicurezza del WebSocket: PIN, rete solo con "Anche dalla rete", blocco dopo 5 PIN sbagliati.

## Ricevitore per Windows (`windows-app/`)

Riceve solo in UDP, con lo stesso protocollo e le stesse regole (è sempre aperto alla rete: finché il
programma è acceso accetta chi conosce il PIN). Traduzione dei comandi:

| Comando | Su Windows |
|---|---|
| `move` | sposta il mouse (velocità × ingrandimento dello schermo, stessa accelerazione di Android) |
| `tap` | clic sinistro |
| `long` | clic destro |
| `down` / `up` | preme / rilascia il pulsante sinistro (`hold` ignorato); rilasciato anche se il collegamento cade |
| `scroll` | rotella, 2 scatti (orizzontale per `left` / `right`) |
| `back` | pulsante "indietro" del mouse |
| `home` | tasto Windows (menu Start) |
| `recents` | Windows + Tab (visualizzazione attività) |
| `media` | tasti multimediali della tastiera |
| `player` | manda il brano in riproduzione (dati di Windows, gli stessi del riquadro del volume) |
| `text` | digita il testo; gli "a capo" diventano spazi |

## Ricevitore per Linux (`linux-app/`)

Stesso protocollo, stesse regole, stessa traduzione dei comandi. Due backend,
scelti in automatico: **uinput** (kernel, funziona anche su Wayland) oppure
**XTEST** (X11, usato dove `/dev/uinput` è bloccato, es. `termux-x11` su Android).

| Comando | Via uinput | Via XTEST |
|---|---|---|
| `move` | `EV_REL` (velocità × `GDK_SCALE`, stessa accelerazione di Android) | `XTestFakeRelativeMotionEvent` (idem) |
| `tap` | `BTN_LEFT` giù/su | pulsante X 1 giù/su |
| `long` | `BTN_RIGHT` giù/su | pulsante X 3 giù/su |
| `down` / `up` | `BTN_LEFT` tenuto (`hold` ignorato); rilasciato anche se il collegamento cade | idem col pulsante X 1 |
| `scroll` | `REL_WHEEL` / `REL_HWHEEL` (e `*_HI_RES`), 2 scatti | pulsanti X 4/5 (verticale) o 6/7 (orizzontale), 2 pressioni |
| `back` | `BTN_SIDE` giù/su | pulsante X 8 giù/su |
| `home` | `KEY_LEFTMETA` | `XK_Super_L` |
| `recents` | `KEY_LEFTMETA` + `KEY_TAB` | `XK_Super_L` + `XK_Tab` |
| `text` | `wtype` (Wayland) o `xdotool` (X11) — gli "a capo" diventano spazi | `xdotool` — idem |

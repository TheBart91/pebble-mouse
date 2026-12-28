# Pebble Mouse

**Usa il touchscreen del Pebble Time 2 come trackpad per Android, Windows e Linux.**
Muovi il cursore, fai tap, pressioni lunghe, trascinamenti, scroll, "indietro" e perfino dettatura, dal polso.
Il cursore può comparire sul telefono abbinato all'orologio oppure su un altro dispositivo sulla stessa rete Wi-Fi: un tablet o un secondo telefono Android, un PC Windows o un PC Linux.

[English](README.md) · [Sostieni il progetto su Ko-fi](https://ko-fi.com/thebart91)

## Cosa serve

- Un **Pebble Time 2** (touchscreen) con l'app Pebble di Core Devices su un telefono Android.
- **Android 11 o successivo** sul telefono e su ogni dispositivo Android da comandare; **Windows 10 o 11** per un PC Windows; una distribuzione **Linux** recente (provato su Debian) per un PC Linux.
- I programmi, tutti gratuiti:
  - l'**app per l'orologio** Pebble Mouse (Pebble Appstore, oppure il file `.pbw` nelle [Release](https://github.com/TheBart91/pebble-mouse/releases/latest));
  - l'**app Android** Pebble Mouse (`.apk` nelle [Release](https://github.com/TheBart91/pebble-mouse/releases/latest)), sul telefono abbinato all'orologio **e** su ogni altro dispositivo Android da comandare;
  - solo per comandare un PC Windows: il **programma per Windows** `PebbleMouse-Windows.exe` nelle [Release](https://github.com/TheBart91/pebble-mouse/releases/latest);
  - solo per comandare un PC Linux: il **pacchetto Linux** `pebble-mouse_*.deb` nelle [Release](https://github.com/TheBart91/pebble-mouse/releases/latest) (oppure compilato dai sorgenti, vedi `linux-app/`).

## Installazione

1. **Installa l'app Android** dal file `.apk`: aprilo sul dispositivo e, se richiesto, consenti l'installazione di app dal browser o dal gestore file.
2. **Attiva il servizio**: apri Pebble Mouse → *Apri impostazioni accessibilità* → *App installate* → *Pebble Mouse* → attiva.
   Se l'interruttore è grigio ("Impostazione con restrizioni"): torna nell'app, tocca *Apri Info app*, poi i tre puntini in alto a destra → *Consenti impostazioni con restrizioni*, e riprova.
3. (Consigliato) Tocca *Escludi dall'ottimizzazione batteria*.
4. **Installa l'app per l'orologio** e apri le impostazioni: app Pebble sul telefono → Pebble Mouse → ingranaggio.
   - **Questo telefono**: il PIN di 6 cifre mostrato dall'app Android sul telefono. Serve sempre.
   - **Su questo telefono** (Locale): il cursore compare sul telefono.
   - **Via Wi-Fi** (altro dispositivo): nell'app Android di quel dispositivo scegli *Anche via Wi-Fi*, poi inserisci qui l'indirizzo IP e il PIN che mostra.
5. La prima volta l'app Pebble chiede di permettere a Pebble Mouse l'uso della **rete locale** e la comunicazione con l'app Android: consenti entrambi.

Apri Pebble Mouse sull'orologio: il bollino verde accanto all'icona del telefono (o del Wi-Fi) vuol dire che sei collegato.

## PC Windows

Il PC fa da dispositivo *Via Wi-Fi*. Sul telefono serve comunque l'app Android, impostata come sopra.

1. Scarica `PebbleMouse-Windows.exe` e aprilo: non c'è niente da installare. Non ha una firma digitale, quindi Windows può mostrare "PC protetto da Windows": scegli *Ulteriori informazioni* → *Esegui comunque*.
2. Quando Windows lo chiede, consenti l'accesso alla rete. Se il tuo Wi-Fi in Windows è impostato come rete *Pubblica*, vanno consentite anche le reti pubbliche.
3. Nelle impostazioni dell'app per l'orologio scegli *Via Wi-Fi* e scrivi l'indirizzo IP e il PIN mostrati nella finestra. Telefono e PC devono essere sulla stessa rete; una VPN può dare fastidio.

| Comando | Su Windows |
|---|---|
| tap / pressione lunga | clic sinistro / clic destro |
| tieni premuto e trascina | trascina col pulsante sinistro |
| scroll | rotella del mouse |
| indietro | pulsante "indietro" del mouse (browser, cartelle) |
| Home / app recenti | menu Start / Visualizzazione attività |
| dettatura | scrive nel campo attivo |
| play/pausa, brani, volume | tasti multimediali della tastiera |

Chiudendo la finestra il programma resta attivo vicino all'orologio di Windows; per spegnerlo, tasto destro sull'icona → *Esci*. Velocità, accelerazione e *Avvia con Windows* si regolano nella finestra.

Limiti: nelle impostazioni dell'orologio c'è posto per **un solo dispositivo Wi-Fi alla volta**, quindi per passare dal tablet al PC si cambiano lì indirizzo IP e PIN. Windows non permette al programma di fare clic sulle finestre aperte come amministratore.

## PC Linux

Il PC fa da dispositivo *Via Wi-Fi*. Sul telefono serve comunque l'app Android, impostata come sopra.

1. Installa il pacchetto: `sudo apt install ./pebble-mouse_*.deb` (oppure compila dai sorgenti, vedi `linux-app/README.md`).
2. Serve che l'utente possa aprire `/dev/uinput`: `sudo usermod -aG input "$USER"`, poi disconnetti e riconnetti la sessione. Il pacchetto installa una regola udev che permette il gruppo `input`.
3. Per la dettatura in Unicode installa `wtype` (Wayland) o `xdotool` (X11). Tutto il resto funziona anche senza.
4. In un terminale lancia `pebble-mouse`. Il programma stampa l'indirizzo IP, la porta e il PIN da usare.
5. Nelle impostazioni dell'app per l'orologio scegli *Via Wi-Fi* e scrivi quegli IP e PIN. Telefono e PC devono essere sulla stessa rete; una VPN può dare fastidio.

| Comando | Su Linux |
|---|---|
| tap / pressione lunga | clic sinistro / clic destro |
| tieni premuto e trascina | trascina col pulsante sinistro |
| scroll | rotella del mouse |
| indietro | pulsante "indietro" del mouse (browser, cartelle) |
| Home / app recenti | Super (attività/panoramica) / Super+Tab |
| dettatura | scrive nel campo attivo (serve `wtype` o `xdotool`) |

Autostart con la sessione: `systemctl --user enable --now pebble-mouse.service`. Velocità del cursore, accelerazione e porta si regolano in `~/.config/pebble-mouse/settings.txt`.

Limiti: nelle impostazioni dell'orologio c'è posto per un solo dispositivo Wi-Fi alla volta. Gli eventi vengono iniettati tramite `/dev/uinput` (a livello kernel, va su X11 e Wayland); dove quel device non è raggiungibile (es. Android con `proot-distro` e `termux-x11`), il programma passa in automatico a XTEST sul display X11 della sessione.

## Comandi

| Sull'orologio | Azione |
|---|---|
| Trascina sul touch | muove il cursore |
| Tocco breve | tap |
| Tieni fermo ~0,4 s (vibra) e solleva | pressione lunga |
| Tieni fermo ~0,4 s (vibra) e trascina | tieni premuto e trascina (icone, selezione testo, slider) |
| SU / GIÙ | scroll in alto / in basso (continuo se tenuti premuti) |
| Dito sul touch + SU / GIÙ | scroll a sinistra / destra |
| Dito sul touch + SELECT | dettatura: parli, confermi sull'orologio e il testo viene scritto nel campo attivo (col dito appoggiato, nella barra dei tasti compare un microfono) |
| SELECT / 2 volte / tenuto | tap / app recenti / Home |
| SELECT 3 volte | player musicale |
| Dito + BACK | inclinazione sì/no: muovi il cursore inclinando il polso |
| BACK / tenuto | indietro / esci dall'app |
| BACK 2 volte | passa dal telefono al dispositivo Wi-Fi e viceversa |
| SU + GIÙ insieme | mostra l'aiuto (la prima volta si apre da solo) |

Questi sono i comandi di base. Nelle impostazioni (*Tasti* → *Personalizzati*) si può dare un'altra azione a ogni tasto e combinazione, tranne *BACK tenuto*, che esce sempre. C'è anche una combinazione libera: *3 tocchi*. Azioni: clic, pressione lunga, indietro, Home, app recenti, scroll nelle quattro direzioni, inclinazione, cambia dispositivo, dettatura, aiuto, chiudi l'app, play/pausa, brano successivo o precedente, volume, oppure niente. L'aiuto sull'orologio segue le scelte fatte.

**Player musicale.** Con *Centrale* 3 volte il mouse diventa un player; per tornare al mouse premi Indietro, tocca la freccina in alto o trascina il dito verso il basso. Tocca l'icona grande per play/pausa; tieni premuta un attimo la barra del tempo e trascinala per spostarti nel brano (per annullare, alza il dito verso l'alto prima di lasciare): serve un'app che lo permetta. Funziona come il player del Pebble: *Su* / *Giù* = brano precedente / successivo (tenuti: volume), *Centrale* = mostra i tasti del volume, due volte (o tenuto) mette in pausa, poi una volta fa ripartire. Comanda il dispositivo su cui stai usando il mouse. Per vedere titolo, artista e tempo dai "accesso alle notifiche" all'app Pebble Mouse su quel dispositivo (sezione *Player sull'orologio*): serve solo per la musica, e i controlli funzionano anche senza. Su Windows non serve nessun permesso.

**Gesti (sperimentali, spenti di base).** Si accendono con l'interruttore nella sezione *Gesti* delle impostazioni. Funzionano con Pebble Mouse aperta, ognuno con un'azione a scelta:

- *Palmo sullo schermo* (di base niente): con la luce dello schermo accesa, appoggia il palmo dell'altra mano sull'orologio. Se la luce è spenta, tocca prima lo schermo. Serve PebbleOS 4.48 o successivo.
- *Doppio e triplo pizzico* pollice-indice (di base clic e pressione lunga), con la mano che porta l'orologio. Consumano più batteria, e un colpo sul tavolo a volte può sembrare un gesto.

Nell'app Android si regolano velocità e accelerazione del cursore, si può tenere il cursore sempre visibile (altrimenti si nasconde dopo 10 secondi senza movimento), e con un monitor collegato (Samsung DeX) il cursore può andare sullo schermo esterno.
Nelle impostazioni dell'app per l'orologio si scelgono anche i colori (sfondo telefono, sfondo dispositivo, puntatore premuto, testi e icone), *Risposta rapida* o *Risparmio batteria*, la vibrazione sì/no (al cambio di dispositivo e di inclinazione) e la lingua (automatica, inglese, italiano).

Consiglio: se l'altro dispositivo usa l'hotspot del telefono, meglio la banda **5 GHz**: a 2,4 GHz il Wi-Fi si divide la radio col Bluetooth dell'orologio e il cursore è un po' meno pronto.

## Privacy e sicurezza

- Pebble Mouse usa il servizio di accessibilità di Android solo per disegnare il cursore, eseguire i gesti fatti sull'orologio e scrivere il testo dettato nel campo attivo. Non salva né invia il contenuto dello schermo.
- Ogni connessione richiede il PIN di 6 cifre; dopo 5 tentativi sbagliati l'indirizzo viene bloccato per un minuto.
- Su Android di base si accetta solo il dispositivo stesso; gli altri solo con *Anche via Wi-Fi* acceso. I programmi per Windows e per Linux, finché sono accesi, accettano chi ha il PIN giusto. Tutto resta nella rete di casa: nessun server su Internet.
- Spegnendo il servizio di accessibilità si spegne tutto.

## Compilare dai sorgenti

Vedi la sezione *Building from source* del [README in inglese](README.md#building-from-source) e [PROTOCOL.md](PROTOCOL.md).

## Sostegno

Pebble Mouse è gratuito e open source. Se ti è utile, puoi [offrirmi un caffè su Ko-fi](https://ko-fi.com/thebart91) ☕.
Segnalazioni e idee: [GitHub issues](https://github.com/TheBart91/pebble-mouse/issues).

## Licenza

[MIT](LICENSE). Pebble è un marchio dei rispettivi proprietari; questo è un progetto indipendente.

L'animazione "inviato" mostrata dopo la dettatura viene da [pebble-examples/pdc-sequence](https://github.com/pebble-examples/pdc-sequence) (MIT, © 2015 Pebble Technology).

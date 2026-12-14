# Pebble Mouse

**Usa il touchscreen del Pebble Time 2 come trackpad per Android.**
Muovi il cursore, fai tap, pressioni lunghe, trascinamenti, scroll, "indietro" e perfino dettatura, dal polso.
Il cursore può comparire sul telefono abbinato all'orologio oppure su un altro dispositivo Android (tablet, secondo telefono) sulla stessa rete Wi-Fi.

[English](README.md) · [Sostieni il progetto su Ko-fi](https://ko-fi.com/thebart91)

## Cosa serve

- Un **Pebble Time 2** (touchscreen) con l'app Pebble di Core Devices su un telefono Android.
- **Android 11 o successivo** su ogni dispositivo da comandare.
- Due programmi, entrambi gratuiti:
  - l'**app per l'orologio** Pebble Mouse (Pebble Appstore, oppure il file `.pbw` nelle [Release](https://github.com/TheBart91/pebble-mouse/releases/latest));
  - l'**app Android** Pebble Mouse (`.apk` nelle [Release](https://github.com/TheBart91/pebble-mouse/releases/latest)), sul telefono abbinato all'orologio **e** su ogni altro dispositivo da comandare.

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
| SELECT 3 volte | inclinazione sì/no: muovi il cursore inclinando il polso |
| BACK / tenuto | indietro / esci dall'app |
| BACK 2 volte | passa dal telefono al dispositivo Wi-Fi e viceversa |
| SU + GIÙ insieme | mostra l'aiuto (la prima volta si apre da solo) |

Questi sono i comandi di base. Nelle impostazioni (*Tasti* → *Personalizzati*) si può dare un'altra azione a ogni tasto e combinazione, tranne *BACK tenuto*, che esce sempre. Ci sono anche due combinazioni libere: *3 tocchi* e *Dito + BACK*. Azioni: clic, pressione lunga, indietro, Home, app recenti, scroll nelle quattro direzioni, inclinazione, cambia dispositivo, dettatura, aiuto, chiudi l'app, oppure niente. L'aiuto sull'orologio segue le scelte fatte.

Nell'app Android si regolano velocità e accelerazione del cursore, si può tenere il cursore sempre visibile (altrimenti si nasconde dopo 10 secondi senza movimento), e con un monitor collegato (Samsung DeX) il cursore può andare sullo schermo esterno.
Nelle impostazioni dell'app per l'orologio si scelgono anche i colori (sfondo telefono, sfondo dispositivo, puntatore premuto, testi e icone), *Risposta rapida* o *Risparmio batteria*, la vibrazione sì/no (al cambio di dispositivo e di inclinazione) e la lingua (automatica, inglese, italiano).

Consiglio: se l'altro dispositivo usa l'hotspot del telefono, meglio la banda **5 GHz**: a 2,4 GHz il Wi-Fi si divide la radio col Bluetooth dell'orologio e il cursore è un po' meno pronto.

## Privacy e sicurezza

- Pebble Mouse usa il servizio di accessibilità di Android solo per disegnare il cursore, eseguire i gesti fatti sull'orologio e scrivere il testo dettato nel campo attivo. Non salva né invia il contenuto dello schermo.
- Ogni connessione richiede il PIN di 6 cifre; dopo 5 tentativi sbagliati l'indirizzo viene bloccato per un minuto.
- Di base si accetta solo il dispositivo stesso; gli altri solo con *Anche via Wi-Fi* acceso. Tutto resta nella rete di casa: nessun server su Internet.
- Spegnendo il servizio di accessibilità si spegne tutto.

## Compilare dai sorgenti

Vedi la sezione *Building from source* del [README in inglese](README.md#building-from-source) e [PROTOCOL.md](PROTOCOL.md).

## Sostegno

Pebble Mouse è gratuito e open source. Se ti è utile, puoi [offrirmi un caffè su Ko-fi](https://ko-fi.com/thebart91) ☕.
Segnalazioni e idee: [GitHub issues](https://github.com/TheBart91/pebble-mouse/issues).

## Licenza

[MIT](LICENSE). Pebble è un marchio dei rispettivi proprietari; questo è un progetto indipendente.

L'animazione "inviato" mostrata dopo la dettatura viene da [pebble-examples/pdc-sequence](https://github.com/pebble-examples/pdc-sequence) (MIT, © 2015 Pebble Technology).

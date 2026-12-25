// Pebble Mouse - parte JS che gira dentro l'app Pebble sul telefono.
// Si collega all'app "Pebble Mouse" di questo telefono (WebSocket 127.0.0.1), che riceve
// i comandi direttamente dall'orologio e li manda al cursore del telefono o, via Wi-Fi, a un altro dispositivo.
// Protocollo: vedi PROTOCOL.md nella radice del progetto.
//
// Impostazioni: app Pebble sul telefono -> Pebble Mouse -> ingranaggio.
// Si salvano nel localStorage di questa app.

var STORAGE_KEY = 'pebble-mouse-settings';

var DEFAULTS = {
  mode: 'local',        // 'local' = cursore sul telefono, 'remote' = su un altro dispositivo via Wi-Fi
  localPort: 8765,
  localPin: '',
  remoteHost: '',
  remotePort: 8765,
  remotePin: '',
  fast: 'on',           // Bluetooth veloce sull'orologio: 'on' (risposta rapida) o 'off' (risparmio)
  lang: 'auto',         // lingua: 'auto' (quella del telefono), 'en' o 'it'
  // Colori dell'orologio (tra i 64 del Pebble: ogni canale 00, 55, AA o FF)
  col_phone: '#FF5500', // sfondo quando il cursore è sul telefono
  col_wifi: '#00AAFF',  // sfondo quando il cursore è sull'altro dispositivo
  col_press: '#FFFF00', // interno del puntatore mentre tocchi
  col_text: 'auto',     // scritte e icone piccole: 'auto' = nero o bianco secondo lo sfondo
  vibe: 'on',           // vibrazione al cambio di dispositivo e di tilt
  // Azioni dei tasti: una lettera per posto (vedi KEY_SLOTS), 'a' + numero dell'azione (vedi ACTIONS)
  keys: 'ghijbfkedlaamn',
  shake: 'on',          // una scossa del polso apre e chiude il player: off, light, on (normale), hard
  // Gesti (sperimentali): pizzichi pollice-indice, spenti di base
  gest: 'off',
  gsens: '2',           // sensibilità dei pizzichi: '1' bassa, '2' normale, '3' alta
  gdouble: 'p',         // azioni, con le stesse lettere dei tasti: doppio pizzico = play/pausa,
  gtriple: 'q'          // triplo pizzico = brano successivo
};

// Posti personalizzabili, nello stesso ordine dell'orologio (K_... in main.c).
var KEY_SLOTS = ['up', 'down', 'fup', 'fdown', 'sel', 'sel2', 'sel3', 'selhold', 'back', 'back2', 'tap3', 'fback', 'fsel', 'updown'];
// Azioni, nello stesso ordine dell'orologio (A_... in main.c).
var ACTIONS = ['none', 'tap', 'long', 'back', 'home', 'recents', 'sup', 'sdown', 'sleft', 'sright', 'tilt', 'mode', 'dict', 'help', 'close',
  'play', 'next', 'prev', 'vup', 'vdown', 'player'];

function cleanKeys(v) {
  return new RegExp('^[a-' + String.fromCharCode(96 + ACTIONS.length) + ']{' + KEY_SLOTS.length + '}$').test(String(v)) ? String(v) : DEFAULTS.keys;
}

/** Lettera di un'azione valida, altrimenti [fallback]. */
function cleanAction(v, fallback) {
  var n = String(v).length === 1 ? String(v).charCodeAt(0) - 97 : -1;
  return n >= 0 && n < ACTIONS.length ? String(v) : fallback;
}

// Quanto forte va scosso il polso (SHAKE_LEVEL in main.c).
var SHAKE_CODE = { off: '0', on: '1', light: '2', hard: '3' };
function cleanShake(v) { return SHAKE_CODE.hasOwnProperty(v) ? v : 'on'; }

/** I gesti come li vuole l'orologio (vedi s_gest in main.c): sensibilità ('0' = spenti), due azioni, scossa. */
function gestString() {
  var sens = settings.gest !== 'on' ? '0' : /^[1-3]$/.test(String(settings.gsens)) ? String(settings.gsens) : DEFAULTS.gsens;
  return sens + cleanAction(settings.gdouble, DEFAULTS.gdouble) + cleanAction(settings.gtriple, DEFAULTS.gtriple) +
    SHAKE_CODE[cleanShake(settings.shake)];
}

// ------------------------------------------------------------------ lingue
// Inglese di base, italiano se il telefono è in italiano (o se scelto nelle impostazioni).
// I testi di stato sull'orologio arrivano da qui: l'app Android manda solo dei codici.

var TEXTS = {
  en: {
    'no-phone-pin': 'Phone PIN missing',
    'no-wifi-ip': 'Wi-Fi IP missing',
    'no-wifi-pin': 'Wi-Fi PIN missing',
    'phone-wait': 'Connecting to phone...',
    'phone-ok': 'Connected: phone',
    'phone-down': 'Not connected: phone',
    'wifi-wait': 'Connecting over Wi-Fi...',
    'wifi-ok': 'Connected: Wi-Fi',
    'wifi-down': 'Not connected: Wi-Fi',
    'wifi-pin': 'Wrong Wi-Fi PIN',
    'wifi-off': 'Wi-Fi off on the other device',
    'wifi-locked': 'Too many attempts',
    'pin': 'Wrong PIN',
    'pin-missing': 'PIN not sent',
    'locked': 'Too many attempts',
    'error': 'Error: ',
    // pagina delle impostazioni
    'p.where': 'Where should the cursor appear?',
    'p.local': 'On this phone',
    'p.local.sub': 'Local',
    'p.remote': 'Over Wi-Fi',
    'p.remote.sub': 'another device',
    'p.phone': 'This phone',
    'p.phone.pin': 'PIN (shown by the Pebble Mouse app on this phone)',
    'p.phone.hint': 'Always needed: even &laquo;Over Wi-Fi&raquo;, commands go through the Pebble Mouse app on this phone.',
    'p.port': 'Port',
    'p.dev': 'Device over Wi-Fi',
    'p.dev.ip': 'IP address of the device',
    'p.dev.ip.ph': 'e.g. 192.168.1.20',
    'p.dev.hint': 'You find it in the Pebble Mouse app on the device to control, where &laquo;Also over Wi-Fi&raquo; must be selected. It must be on the same Wi-Fi network (or hotspot) as this phone.',
    'p.dev.pin': 'PIN (shown by the Pebble Mouse app on the device)',
    'p.watch': 'Watch',
    'p.colors': 'Watch colors',
    'p.col.phone': 'Background: phone',
    'p.col.wifi': 'Background: Wi-Fi device',
    'p.col.press': 'Pointer while touching',
    'p.col.text': 'Text and icons',
    'p.def': 'Default',
    'p.custom': 'Custom',
    'p.fast': 'Fast response',
    'p.fast.sub': 'the cursor starts at once',
    'p.save': 'Battery saver',
    'p.save.sub': 'starts a bit slowly',
    'p.fast.hint': 'With &laquo;Fast response&raquo; Bluetooth stays fast while Pebble Mouse is open: it uses a little more watch battery, only while the app is open.',
    'p.vibe': 'Vibration',
    'p.vibe.sub': 'when switching device or tilt',
    'p.vibe.on': 'On',
    'p.vibe.off': 'Off',
    'p.keys': 'Buttons',
    'p.keys.hint': 'Holding Back always closes the app. If no button opens the help, it is shown only the first time.',
    'k.up': 'UP', 'k.down': 'DOWN', 'k.fup': 'Finger + UP', 'k.fdown': 'Finger + DOWN',
    'k.sel': 'Middle', 'k.sel2': 'Middle 2 times', 'k.sel3': 'Middle 3 times', 'k.selhold': 'Hold middle',
    'k.back': 'Back', 'k.back2': 'Back 2 times', 'k.tap3': '3 taps on the screen', 'k.fback': 'Finger + Back', 'k.fsel': 'Finger + Middle', 'k.updown': 'UP + DOWN together',
    'a.none': 'Nothing', 'a.tap': 'Click', 'a.long': 'Long press', 'a.back': 'Back', 'a.home': 'Home', 'a.recents': 'Recent apps',
    'a.sup': 'Scroll up', 'a.sdown': 'Scroll down', 'a.sleft': 'Scroll left', 'a.sright': 'Scroll right',
    'a.tilt': 'Tilt on/off', 'a.mode': 'Switch device (phone / Wi-Fi)', 'a.dict': 'Dictation', 'a.help': 'Help on the watch', 'a.close': 'Close the app',
    'a.play': 'Play / pause', 'a.next': 'Next track', 'a.prev': 'Previous track', 'a.vup': 'Volume up', 'a.vdown': 'Volume down', 'a.player': 'Open the music player',
    'p.player': 'Music player', 'p.shake': 'Shake your wrist to open and close it',
    'p.shake.light': 'Light', 'p.shake.on': 'Normal', 'p.shake.hard': 'Firm',
    'p.shake.hint': 'Light: one quick flick, but it may open by accident when you move your arm.',
    'p.player.hint': 'Works like the Pebble music app: UP / DOWN = previous / next track, hold them for the volume. Middle = volume buttons, hold it for play / pause. Back returns to the mouse. If you turn the shake off, you can give &laquo;Open the music player&raquo; to a button. For the title and time, allow them in the Pebble Mouse app on the device.',
    'p.gest': 'Gestures (experimental)',
    'p.gest.hint': 'Pinch: quickly touch thumb and index finger together, 2 or 3 times, with the hand that wears the watch. It works only while Pebble Mouse is open and uses more watch battery. A bump on the table can sometimes be taken for a gesture.',
    'p.gest.sens': 'Pinch sensitivity', 'p.gest.sens.hint': 'If it misses pinches choose High, if it reacts by itself choose Low.',
    'p.gest.1': 'Low', 'p.gest.2': 'Normal', 'p.gest.3': 'High',
    'g.gdouble': 'Double pinch', 'g.gtriple': 'Triple pinch',
    'p.media.hint': 'Play / pause, tracks and volume need Pebble Mouse 1.2.0 for Android or 1.1.0 for Windows.',
    'p.lang': 'Language',
    'p.lang.auto': 'Automatic',
    'p.cancel': 'Cancel',
    'p.ok': 'Save',
    'e.ip': 'Enter the IP address of the device.',
    'e.pin': 'The phone PIN must have 6 digits.',
    'e.rpin': 'The device PIN must have 6 digits.'
  },
  it: {
    'no-phone-pin': 'Manca PIN del telefono',
    'no-wifi-ip': 'Manca IP Wi-Fi',
    'no-wifi-pin': 'Manca PIN Wi-Fi',
    'phone-wait': 'Connessione telefono...',
    'phone-ok': 'Connesso: telefono',
    'phone-down': 'Non connesso: telefono',
    'wifi-wait': 'Connessione Wi-Fi...',
    'wifi-ok': 'Connesso: Wi-Fi',
    'wifi-down': 'Non connesso: Wi-Fi',
    'wifi-pin': 'PIN Wi-Fi errato',
    'wifi-off': "Wi-Fi spento sull'altro",
    'wifi-locked': 'Troppi tentativi',
    'pin': 'PIN errato',
    'pin-missing': 'PIN non inviato',
    'locked': 'Troppi tentativi',
    'error': 'Errore: ',
    'p.where': 'Dove deve comparire il cursore?',
    'p.local': 'Su questo telefono',
    'p.local.sub': 'Locale',
    'p.remote': 'Via Wi-Fi',
    'p.remote.sub': 'altro dispositivo',
    'p.phone': 'Questo telefono',
    'p.phone.pin': "PIN (lo mostra l'app Pebble Mouse sul telefono)",
    'p.phone.hint': "Serve sempre: anche &laquo;Via Wi-Fi&raquo; i comandi passano dall'app Pebble Mouse di questo telefono.",
    'p.port': 'Porta',
    'p.dev': 'Dispositivo via Wi-Fi',
    'p.dev.ip': 'Indirizzo IP del dispositivo',
    'p.dev.ip.ph': 'es. 192.168.1.20',
    'p.dev.hint': "Lo trovi nell'app Pebble Mouse sul dispositivo da comandare, dove va scelto &laquo;Anche via Wi-Fi&raquo;. Deve stare sulla stessa rete Wi-Fi (o sull'hotspot) di questo telefono.",
    'p.dev.pin': "PIN (lo mostra l'app Pebble Mouse sul dispositivo)",
    'p.watch': 'Orologio',
    'p.colors': "Colori dell'orologio",
    'p.col.phone': 'Sfondo: telefono',
    'p.col.wifi': 'Sfondo: dispositivo via Wi-Fi',
    'p.col.press': 'Puntatore mentre tocchi',
    'p.col.text': 'Testi e icone',
    'p.def': 'Predefiniti',
    'p.custom': 'Personalizzati',
    'p.fast': 'Risposta rapida',
    'p.fast.sub': 'il cursore parte subito',
    'p.save': 'Risparmio batteria',
    'p.save.sub': "parte un po' piano",
    'p.fast.hint': "Con &laquo;Risposta rapida&raquo; il Bluetooth resta sempre veloce mentre Pebble Mouse è aperta: consuma un po' più batteria dell'orologio, solo finché l'app è aperta.",
    'p.vibe': 'Vibrazione',
    'p.vibe.sub': 'al cambio di dispositivo e di tilt',
    'p.vibe.on': 'Accesa',
    'p.vibe.off': 'Spenta',
    'p.keys': 'Tasti',
    'p.keys.hint': 'Indietro tenuto chiude sempre l\'app. Se nessun tasto apre l\'aiuto, si vede solo la prima volta.',
    'k.up': 'SU', 'k.down': 'GI&Ugrave;', 'k.fup': 'Dito + SU', 'k.fdown': 'Dito + GI&Ugrave;',
    'k.sel': 'Centrale', 'k.sel2': 'Centrale 2 volte', 'k.sel3': 'Centrale 3 volte', 'k.selhold': 'Centrale tenuto',
    'k.back': 'Indietro', 'k.back2': 'Indietro 2 volte', 'k.tap3': '3 tocchi sullo schermo', 'k.fback': 'Dito + Indietro', 'k.fsel': 'Dito + Centrale', 'k.updown': 'SU + GI&Ugrave; insieme',
    'a.none': 'Niente', 'a.tap': 'Clic', 'a.long': 'Pressione lunga', 'a.back': 'Indietro', 'a.home': 'Home', 'a.recents': 'App recenti',
    'a.sup': 'Scorri su', 'a.sdown': 'Scorri gi&ugrave;', 'a.sleft': 'Scorri a sinistra', 'a.sright': 'Scorri a destra',
    'a.tilt': 'Tilt acceso/spento', 'a.mode': 'Cambia dispositivo (telefono / Wi-Fi)', 'a.dict': 'Dettatura', 'a.help': 'Aiuto sull\'orologio', 'a.close': 'Chiudi l\'app',
    'a.play': 'Play / pausa', 'a.next': 'Brano successivo', 'a.prev': 'Brano precedente', 'a.vup': 'Alza il volume', 'a.vdown': 'Abbassa il volume', 'a.player': 'Apri il player musicale',
    'p.player': 'Player musicale', 'p.shake': 'Scuoti il polso per aprirlo e chiuderlo',
    'p.shake.light': 'Leggera', 'p.shake.on': 'Normale', 'p.shake.hard': 'Decisa',
    'p.shake.hint': 'Leggera: basta un colpo di polso, ma pu&ograve; aprirsi per sbaglio quando muovi il braccio.',
    'p.player.hint': 'Funziona come il player del Pebble: SU / GI&Ugrave; = brano precedente / successivo, tenuti cambiano il volume. Centrale = tasti del volume, tenuto &egrave; play / pausa. Indietro torna al mouse. Se spegni la scossa puoi dare &laquo;Apri il player musicale&raquo; a un tasto. Per vedere titolo e tempo, consentili nell\'app Pebble Mouse del dispositivo.',
    'p.gest': 'Gesti (sperimentali)',
    'p.gest.hint': "Pizzico: tocca veloce pollice e indice, 2 o 3 volte, con la mano che porta l'orologio. Funziona solo con Pebble Mouse aperta e consuma pi&ugrave; batteria dell'orologio. Un colpo sul tavolo a volte pu&ograve; sembrare un gesto.",
    'p.gest.sens': 'Sensibilit&agrave; dei pizzichi', 'p.gest.sens.hint': 'Se perde dei pizzichi scegli Alta, se parte da solo scegli Bassa.',
    'p.gest.1': 'Bassa', 'p.gest.2': 'Normale', 'p.gest.3': 'Alta',
    'g.gdouble': 'Doppio pizzico', 'g.gtriple': 'Triplo pizzico',
    'p.media.hint': 'Play / pausa, brani e volume richiedono Pebble Mouse 1.2.0 per Android o 1.1.0 per Windows.',
    'p.lang': 'Lingua / Language',
    'p.lang.auto': 'Automatica',
    'p.cancel': 'Annulla',
    'p.ok': 'Salva',
    'e.ip': "Scrivi l'indirizzo IP del dispositivo.",
    'e.pin': 'Il PIN del telefono deve avere 6 cifre.',
    'e.rpin': 'Il PIN del dispositivo deve avere 6 cifre.'
  }
};

/** Lingua del telefono ('it' o 'en'), se si riesce a leggerla. */
function phoneLang() {
  var l = '';
  try { l = String(navigator.language || navigator.userLanguage || ''); } catch (e) {}
  return /^it/i.test(l) ? 'it' : 'en';
}

function lang() {
  return settings.lang === 'it' || settings.lang === 'en' ? settings.lang : phoneLang();
}

function tr(k) {
  var l = TEXTS[lang()];
  return l[k] !== undefined ? l[k] : (TEXTS.en[k] !== undefined ? TEXTS.en[k] : k);
}

var settings = loadSettings();

var ws = null;
var authed = false;
var retryDelay = 1000;
var retryTimer = null;
var lastStatus = '';

function log(s) {
  console.log('[pebble-mouse] ' + s);
}

// ------------------------------------------------------------------ impostazioni

function loadSettings() {
  var s = {};
  try { s = JSON.parse(localStorage.getItem(STORAGE_KEY)) || {}; } catch (e) { s = {}; }
  var out = {};
  for (var k in DEFAULTS) out[k] = (s[k] !== undefined && s[k] !== null) ? s[k] : DEFAULTS[k];
  return out;
}

function saveSettings() {
  localStorage.setItem(STORAGE_KEY, JSON.stringify(settings));
}

function cleanPort(v, fallback) {
  var p = parseInt(v, 10);
  return (p >= 1 && p <= 65535) ? p : fallback;
}

/** Un colore '#RRGGBB' fra i 64 del Pebble, altrimenti [fallback]. */
function cleanColor(v, fallback) {
  if (v === 'auto') return v;
  return /^#(00|55|AA|FF){3}$/i.test(String(v)) ? String(v).toUpperCase() : fallback;
}

/** Colore '#RRGGBB' -> byte GColor del Pebble (0b11RRGGBB). */
function pebbleColor(hex) {
  var n = parseInt(hex.slice(1), 16);
  return 0xC0 | (Math.round((n >> 16 & 255) / 85) << 4) | (Math.round((n >> 8 & 255) / 85) << 2) | Math.round((n & 255) / 85);
}

function cleanPin(v) {
  return String(v || '').replace(/\D/g, '').slice(0, 6);
}

/** Dove collegarsi con le impostazioni attuali, o null se manca qualcosa. */
// Il JS si collega sempre all'app Pebble Mouse di questo telefono, che riceve i comandi
// direttamente dall'orologio (PebbleKit Android 2) e li manda al cursore del telefono o,
// via Wi-Fi (UDP), all'altro dispositivo. Il JS le dice solo dove mandarli ("route")
// e mostra lo stato sull'orologio.
function target() {
  if (!settings.localPin) return { error: 'no-phone-pin' };
  var t = { host: '127.0.0.1', port: settings.localPort, pin: settings.localPin, name: 'telefono' };
  if (settings.mode === 'remote') {
    if (!settings.remoteHost) return { error: 'no-wifi-ip' };
    if (!settings.remotePin) return { error: 'no-wifi-pin' };
    t.name = 'Wi-Fi';
    t.route = { t: 'route', mode: 'remote', host: settings.remoteHost, port: settings.remotePort, pin: settings.remotePin };
  } else {
    t.route = { t: 'route', mode: 'local' };
  }
  return t;
}

var relay = false;   // true = l'app Android riceve i comandi dall'orologio: il JS non li inoltra

// Pagina di configurazione: HTML autonomo aperto come indirizzo data:, così
// funziona anche senza Internet. Al salvataggio torna all'app Pebble con
// pebblejs://close#<impostazioni in JSON>.
function configPage() {
  // Scelta Predefiniti / Personalizzati: con Personalizzati si apre l'elenco sotto.
  function defCustom(name) {
    return '<div class="modes">' +
      '<label><input type="radio" name="' + name + '" value="def">' + T('p.def') + '</label>' +
      '<label><input type="radio" name="' + name + '" value="custom">' + T('p.custom') + '</label></div>';
  }
  var json = JSON.stringify(settings).replace(/</g, '\\x3c');
  var msgs = JSON.stringify({ ip: tr('e.ip'), pin: tr('e.pin'), rpin: tr('e.rpin') }).replace(/</g, '\\x3c');
  var T = tr;
  // Tendina con tutte le azioni.
  function actionSelect(id, label) {
    return '<label for="' + id + '">' + label + '</label><select id="' + id + '">' +
      ACTIONS.map(function (a, n) { return '<option value="' + String.fromCharCode(97 + n) + '">' + T('a.' + a) + '</option>'; }).join('') + '</select>';
  }
  return '<!DOCTYPE html><html lang="' + lang() + '"><head><meta charset="utf-8">' +
    '<meta name="viewport" content="width=device-width,initial-scale=1">' +
    '<title>Pebble Mouse</title><style>' +
    'body{font-family:sans-serif;margin:0;padding:16px;background:#f4f4f4;color:#222}' +
    'h1{font-size:22px;margin:0 0 4px}p.sub{margin:0 0 16px;color:#666;font-size:14px}' +
    '.card{background:#fff;border-radius:12px;padding:14px;margin-bottom:14px;box-shadow:0 1px 3px rgba(0,0,0,.1)}' +
    '.card h2{font-size:16px;margin:0 0 10px;color:#e05000}' +
    'label{display:block;font-size:14px;margin:10px 0 4px;color:#444}' +
    'input[type=text],input[type=number]{width:100%;box-sizing:border-box;font-size:18px;padding:10px;border:1px solid #ccc;border-radius:8px}' +
    '.modes{display:flex;gap:8px}.modes label{flex:1;margin:0;text-align:center;padding:12px 4px;border:2px solid #ccc;border-radius:10px;font-size:15px;color:#222}' +
    '.modes input{display:none}.modes label.on{border-color:#ff5500;background:#fff1e8;font-weight:bold}' +
    '.hint{font-size:13px;color:#777;margin-top:6px}.err{color:#c00;font-size:14px;min-height:18px;margin:6px 0}' +
    '.btns{display:flex;gap:10px}button{flex:1;font-size:17px;padding:14px;border:0;border-radius:10px}' +
    '#save{background:#ff5500;color:#fff;font-weight:bold}#cancel{background:#ddd}' +
    '.hidden{display:none}' +
    '.crow{display:flex;align-items:center;justify-content:space-between;margin:10px 0 4px;font-size:15px;color:#444}' +
    '.sw{width:56px;height:34px;border-radius:8px;border:2px solid #222;cursor:pointer}' +
    '.grid{display:grid;grid-template-columns:repeat(8,1fr);gap:4px;margin:6px 0 10px}' +
    '.grid div{aspect-ratio:1;border-radius:6px;border:1px solid #bbb}.grid div.on{border:3px solid #222}.grid.hidden{display:none}' +
    '.box{margin-top:6px}' +
    'select{width:100%;box-sizing:border-box;font-size:16px;padding:8px;border:1px solid #ccc;border-radius:8px;background:#fff}' +
    '</style></head><body>' +
    '<h1>Pebble Mouse</h1><p class="sub">' + T('p.where') + '</p>' +
    '<div class="card"><div class="modes" data-name="mode">' +
    '<label><input type="radio" name="mode" value="local">' + T('p.local') + '<br><small>' + T('p.local.sub') + '</small></label>' +
    '<label><input type="radio" name="mode" value="remote">' + T('p.remote') + '<br><small>' + T('p.remote.sub') + '</small></label>' +
    '</div></div>' +
    '<div class="card" id="c-local"><h2>' + T('p.phone') + '</h2>' +
    '<label for="localPin">' + T('p.phone.pin') + '</label>' +
    '<input type="text" id="localPin" inputmode="numeric" maxlength="6" autocomplete="off">' +
    '<div class="hint">' + T('p.phone.hint') + '</div>' +
    '<label for="localPort">' + T('p.port') + '</label><input type="number" id="localPort" min="1" max="65535">' +
    '</div>' +
    '<div class="card" id="c-remote"><h2>' + T('p.dev') + '</h2>' +
    '<label for="remoteHost">' + T('p.dev.ip') + '</label>' +
    '<input type="text" id="remoteHost" inputmode="decimal" autocomplete="off" placeholder="' + T('p.dev.ip.ph') + '">' +
    '<div class="hint">' + T('p.dev.hint') + '</div>' +
    '<label for="remotePin">' + T('p.dev.pin') + '</label>' +
    '<input type="text" id="remotePin" inputmode="numeric" maxlength="6" autocomplete="off">' +
    '<label for="remotePort">' + T('p.port') + '</label><input type="number" id="remotePort" min="1" max="65535">' +
    '</div>' +
    '<div class="card"><h2>' + T('p.watch') + '</h2>' +
    '<div class="modes">' +
    '<label><input type="radio" name="fast" value="on">' + T('p.fast') + '<br><small>' + T('p.fast.sub') + '</small></label>' +
    '<label><input type="radio" name="fast" value="off">' + T('p.save') + '<br><small>' + T('p.save.sub') + '</small></label>' +
    '</div>' +
    '<div class="hint">' + T('p.fast.hint') + '</div>' +
    '<label>' + T('p.vibe') + ' <small>(' + T('p.vibe.sub') + ')</small></label><div class="modes">' +
    '<label><input type="radio" name="vibe" value="on">' + T('p.vibe.on') + '</label>' +
    '<label><input type="radio" name="vibe" value="off">' + T('p.vibe.off') + '</label>' +
    '</div></div>' +
    '<div class="card"><h2>' + T('p.keys') + '</h2>' + defCustom('keymode') + '<div class="box" id="keybox">' +
    KEY_SLOTS.map(function (k, i) { return actionSelect('key' + i, T('k.' + k)); }).join('') +
    '<div class="hint">' + T('p.keys.hint') + ' ' + T('p.media.hint') + '</div>' +
    '</div></div>' +
    '<div class="card"><h2>' + T('p.player') + '</h2><label>' + T('p.shake') + '</label><div class="modes">' +
    '<label><input type="radio" name="shake" value="off">' + T('p.vibe.off') + '</label>' +
    '<label><input type="radio" name="shake" value="light">' + T('p.shake.light') + '</label>' +
    '<label><input type="radio" name="shake" value="on">' + T('p.shake.on') + '</label>' +
    '<label><input type="radio" name="shake" value="hard">' + T('p.shake.hard') + '</label></div>' +
    '<div class="hint">' + T('p.shake.hint') + '</div>' +
    '<div class="hint">' + T('p.player.hint') + '</div></div>' +
    '<div class="card"><h2>' + T('p.gest') + '</h2><div class="modes">' +
    '<label><input type="radio" name="gest" value="off">' + T('p.vibe.off') + '</label>' +
    '<label><input type="radio" name="gest" value="on">' + T('p.vibe.on') + '</label></div>' +
    '<div class="box" id="gestbox"><div class="hint">' + T('p.gest.hint') + '</div>' +
    ['gdouble', 'gtriple'].map(function (g) { return actionSelect(g, T('g.' + g)); }).join('') +
    '<div class="hint">' + T('p.media.hint') + '</div>' +
    '<label for="gsens">' + T('p.gest.sens') + '</label><select id="gsens">' +
    ['1', '2', '3'].map(function (n) { return '<option value="' + n + '">' + T('p.gest.' + n) + '</option>'; }).join('') + '</select>' +
    '<div class="hint">' + T('p.gest.sens.hint') + '</div></div></div>' +
    '<div class="card"><h2>' + T('p.colors') + '</h2>' + defCustom('colmode') + '<div class="box" id="colbox">' +
    ['phone', 'wifi', 'press', 'text'].map(function (k) {
      return '<div class="crow"><span>' + T('p.col.' + k) + '</span><div class="sw" id="sw-' + k + '"></div></div>' +
        '<div class="grid hidden" id="gr-' + k + '"></div>';
    }).join('') +
    '</div></div>' +
    '<div class="card"><h2>' + T('p.lang') + '</h2><div class="modes">' +
    '<label><input type="radio" name="lang" value="auto">' + T('p.lang.auto') + '</label>' +
    '<label><input type="radio" name="lang" value="en">English</label>' +
    '<label><input type="radio" name="lang" value="it">Italiano</label>' +
    '</div></div>' +
    '<div class="err" id="err"></div>' +
    '<div class="btns"><button id="cancel">' + T('p.cancel') + '</button><button id="save">' + T('p.ok') + '</button></div>' +
    '<script>' +
    'var s=' + json + ',M=' + msgs + ';' +
    'function $(i){return document.getElementById(i)}' +
    'var fields=["localPin","localPort","remoteHost","remotePin","remotePort"];' +
    'fields.forEach(function(f){$(f).value=s[f]});' +
    // Gruppi di scelte: evidenzia quella attiva; per "mode" mostra o nasconde la scheda Wi-Fi.
    'function val(n){var r=document.querySelector("input[name="+n+"]:checked");return r?r.value:""}' +
    'function paint(n){Array.prototype.forEach.call(document.querySelectorAll("input[name="+n+"]"),function(r){r.parentNode.className=r.checked?"on":""});' +
    'if(n=="mode")$("c-remote").className="card"+(val("mode")=="remote"?"":" hidden");' +
    'if(n=="keymode")$("keybox").className=val(n)=="custom"?"box":"box hidden";' +
    'if(n=="gest")$("gestbox").className=val(n)=="on"?"box":"box hidden";' +
    'if(n=="colmode")$("colbox").className=val(n)=="custom"?"box":"box hidden"}' +
    'var start={shake:{off:1,light:1,hard:1}[s.shake]?s.shake:"on",gest:s.gest=="on"?"on":"off",mode:s.mode=="remote"?"remote":"local",fast:s.fast=="off"?"off":"on",vibe:s.vibe=="off"?"off":"on",lang:s.lang=="en"||s.lang=="it"?s.lang:"auto",' +
    'keymode:s.keys=="' + DEFAULTS.keys + '"?"def":"custom",' +
    'colmode:s.col_phone=="' + DEFAULTS.col_phone + '"&&s.col_wifi=="' + DEFAULTS.col_wifi + '"&&s.col_press=="' + DEFAULTS.col_press + '"&&s.col_text=="' + DEFAULTS.col_text + '"?"def":"custom"};' +
    '["mode","fast","vibe","lang","shake","gest","keymode","colmode"].forEach(function(n){' +
    'document.querySelector("input[name="+n+"][value="+start[n]+"]").checked=true;' +
    'Array.prototype.forEach.call(document.querySelectorAll("input[name="+n+"]"),function(r){r.onchange=function(){paint(n)}});paint(n)});' +
    // Selettori colore: un riquadro col colore scelto; toccandolo si apre la griglia dei 64 colori.
    'var LV=["00","55","AA","FF"],ALL=[],DEF=' + JSON.stringify({ phone: DEFAULTS.col_phone, wifi: DEFAULTS.col_wifi, press: DEFAULTS.col_press, text: DEFAULTS.col_text }) + ';' +
    'for(var r=0;r<4;r++)for(var g=0;g<4;g++)for(var b=0;b<4;b++)ALL.push([r,g,b]);' +
    // ordinati per tinta (prima i grigi), poi dal più scuro al più chiaro
    'function hue(c){var mx=Math.max(c[0],c[1],c[2]),mn=Math.min(c[0],c[1],c[2]),d=mx-mn;if(!d)return -1;var h=mx==c[0]?(c[1]-c[2])/d:mx==c[1]?2+(c[2]-c[0])/d:4+(c[0]-c[1])/d;return Math.round((h+6)%6*2)%12}' +
    'ALL.sort(function(a,b){return hue(a)-hue(b)||(a[0]+a[1]+a[2])-(b[0]+b[1]+b[2])});' +
    'ALL=ALL.map(function(c){return "#"+LV[c[0]]+LV[c[1]]+LV[c[2]]});' +
    // "auto" (solo per testi e icone) = nero o bianco secondo lo sfondo: riquadro mezzo nero e mezzo bianco
    'var HALF="linear-gradient(135deg,#000 50%,#fff 50%)";' +
    'function cpaint(k){var c=s["col_"+k];$("sw-"+k).style.background=c=="auto"?HALF:c;' +
    'Array.prototype.forEach.call($("gr-"+k).children,function(e){e.className=e.title==c?"on":""})}' +
    '["phone","wifi","press","text"].forEach(function(k){var gr=$("gr-"+k);' +
    '(k=="text"?["auto"].concat(ALL):ALL).forEach(function(c){var e=document.createElement("div");e.title=c;e.style.background=c=="auto"?HALF:c;' +
    'e.onclick=function(){s["col_"+k]=c;cpaint(k);gr.className="grid hidden"};gr.appendChild(e)});' +
    '$("sw-"+k).onclick=function(){gr.className=gr.className=="grid"?"grid hidden":"grid"};cpaint(k)});' +
    'var NK=' + KEY_SLOTS.length + ',DK="' + DEFAULTS.keys + '";' +
    'function kset(v){for(var i=0;i<NK;i++)$("key"+i).value=v.charAt(i)}kset(s.keys);' +
    'function kget(){var v="";for(var i=0;i<NK;i++)v+=$("key"+i).value;return v}' +
    'var GF=["gsens","gdouble","gtriple"];GF.forEach(function(f){$(f).value=s[f]});' +
    'function done(d){location.href="pebblejs://close#"+(d?encodeURIComponent(JSON.stringify(d)):"")}' +
    '$("cancel").onclick=function(){done(null)};' +
    '$("save").onclick=function(){var d={mode:val("mode"),fast:val("fast"),vibe:val("vibe"),keys:kget(),lang:val("lang"),col_phone:s.col_phone,col_wifi:s.col_wifi,col_press:s.col_press,col_text:s.col_text};fields.forEach(function(f){d[f]=$(f).value.trim()});d.gest=val("gest");d.shake=val("shake");GF.forEach(function(f){d[f]=$(f).value});' +
    'if(val("keymode")=="def")d.keys=DK;' +
    'if(val("colmode")=="def")["phone","wifi","press","text"].forEach(function(k){d["col_"+k]=DEF[k]});' +
    'if(d.mode=="remote"&&!/^[A-Za-z0-9.:\\-]+$/.test(d.remoteHost)){$("err").textContent=M.ip;return}' +
    'if(!/^\\d{6}$/.test(d.localPin)){$("err").textContent=M.pin;return}' +
    'if(d.mode=="remote"&&!/^\\d{6}$/.test(d.remotePin)){$("err").textContent=M.rpin;return}' +
    'done(d)};' +
    '</script></body></html>';
}

Pebble.addEventListener('showConfiguration', function () {
  Pebble.openURL('data:text/html;charset=utf-8,' + encodeURIComponent(configPage()));
});

Pebble.addEventListener('webviewclosed', function (e) {
  if (!e || !e.response) { log('impostazioni: annullato'); return; }
  var d;
  try { d = JSON.parse(decodeURIComponent(e.response)); } catch (err) {
    try { d = JSON.parse(e.response); } catch (err2) { log('impostazioni non valide'); return; }
  }
  settings = {
    mode: d.mode === 'remote' ? 'remote' : 'local',
    localPort: cleanPort(d.localPort, settings.localPort),
    localPin: cleanPin(d.localPin),
    remoteHost: String(d.remoteHost || '').replace(/[^A-Za-z0-9.:\-]/g, ''),
    remotePort: cleanPort(d.remotePort, settings.remotePort),
    remotePin: cleanPin(d.remotePin),
    fast: d.fast === 'off' ? 'off' : 'on',
    lang: d.lang === 'it' || d.lang === 'en' ? d.lang : 'auto',
    col_phone: cleanColor(d.col_phone, DEFAULTS.col_phone),
    col_wifi: cleanColor(d.col_wifi, DEFAULTS.col_wifi),
    col_press: cleanColor(d.col_press, DEFAULTS.col_press),
    col_text: cleanColor(d.col_text, DEFAULTS.col_text),
    vibe: d.vibe === 'off' ? 'off' : 'on',
    keys: cleanKeys(d.keys),
    gest: d.gest === 'on' ? 'on' : 'off',
    gsens: /^[1-3]$/.test(String(d.gsens)) ? String(d.gsens) : DEFAULTS.gsens,
    gdouble: cleanAction(d.gdouble, DEFAULTS.gdouble),
    gtriple: cleanAction(d.gtriple, DEFAULTS.gtriple),
    shake: cleanShake(d.shake)
  };
  saveSettings();
  log('impostazioni salvate: modalita ' + settings.mode + (settings.mode === 'remote' ? ' ' + settings.remoteHost + ':' + settings.remotePort : ''));
  reconnectNow();
});

// ------------------------------------------------------------------ connessione

/** [code] = chiave di TEXTS (es. 'wifi-ok'); [extra] = testo aggiunto (messaggio d'errore). */
function setStatus(code, extra) {
  var s = (tr(code) + (extra ? String(extra) : '')).slice(0, 40);
  log(code + ': ' + s);
  // Insieme al testo vanno: collegato o no (bollino), dispositivo comandato (icona),
  // Bluetooth veloce, lingua, colori, vibrazione, azioni dei tasti e gesti.
  var conn = code === 'phone-ok' || code === 'wifi-ok' ? 1 : 0;
  var target = settings.mode === 'remote' ? 1 : 0;
  var fast = settings.fast === 'off' ? 0 : 1;
  var en = lang() === 'en' ? 1 : 0;
  // I tre colori viaggiano insieme nella chiave "theme" (prima era il tema scuro):
  // byte 0 = sfondo telefono, byte 1 = sfondo Wi-Fi, byte 2 = puntatore premuto,
  // byte 3 = testi e icone (0 = automatico).
  var colors = pebbleColor(settings.col_phone) | (pebbleColor(settings.col_wifi) << 8) | (pebbleColor(settings.col_press) << 16) |
    (settings.col_text === 'auto' ? 0 : pebbleColor(settings.col_text) << 24);
  var vibe = settings.vibe === 'off' ? 0 : 1;
  var keys = cleanKeys(settings.keys);
  var pinch = gestString();
  var key = s + '|' + conn + '|' + target + '|' + fast + '|' + en + '|' + colors + '|' + vibe + '|' + keys + '|' + pinch;
  if (key === lastStatus) return;
  lastStatus = key;
  statusOut = { status: s, conn: conn, target: target, fast: fast, lang: en, theme: colors, vibe: vibe, keys: keys, pinch: pinch };
  flushStatus();
}

// Un solo messaggio di stato in viaggio alla volta; se l'orologio lo rifiuta
// (occupato, app appena aperta) si riprova, sempre con l'ultimo stato.
var statusOut = null, statusBusy = false, statusRetry = null;
function flushStatus() {
  if (statusBusy || statusRetry || !(statusOut || trackOut)) return;
  var isTrack = !statusOut;   // prima lo stato, poi il brano
  var msg = statusOut || trackOut;
  if (isTrack) trackOut = null; else statusOut = null;
  statusBusy = true;
  Pebble.sendAppMessage(msg, function () {
    statusBusy = false;
    flushStatus();
  }, function () {
    statusBusy = false;
    // se nel frattempo ne è arrivato uno nuovo, vale quello
    if (isTrack) { if (!trackOut) trackOut = msg; } else if (!statusOut) statusOut = msg;
    statusRetry = setTimeout(function () { statusRetry = null; flushStatus(); }, 500);
  });
}

/** Accorcia [s] a [max] byte UTF-8 senza spezzare un carattere (l'orologio ha poco spazio). */
function cutText(s, max) {
  var n = 0, out = '', cut = false;
  s = String(s || '').replace(/[\x00-\x1f]+/g, ' ');
  for (var i = 0; i < s.length; i++) {
    var c = s.charCodeAt(i), ch = s.charAt(i);
    var size = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
    if (c >= 0xD800 && c < 0xDC00) { ch += s.charAt(++i); size = 4; }
    n += size;
    if (n > max) { cut = true; break; }
    out += ch;
  }
  return cut ? out.replace(/\s+$/, '') + '\u2026' : out;
}

// Brano in riproduzione (solo col player aperto sull'orologio). Il dispositivo lo ripete ogni
// pochi secondi: all'orologio va solo se è cambiato qualcosa o se il tempo non torna.
var trackOut = null, lastTrack = null, rawTrack = null, rawAt = 0;
function sendTrack(m) {
  rawTrack = m;
  rawAt = Date.now();
  var st = m.st === 1 || m.st === 2 ? m.st : 0;
  var num = function (v, min) { v = Math.round(Number(v)); return v >= min && v < 360000 ? v : min; };
  var t = { st: st, pos: num(m.pos, -1), dur: num(m.dur, 0), text: cutText(m.title, 88) + '\n' + cutText(m.artist, 56), at: Date.now() };
  var l = lastTrack;
  if (l && l.st === t.st && l.dur === t.dur && l.text === t.text) {
    var expected = l.pos + (l.st === 1 && l.pos >= 0 ? (t.at - l.at) / 1000 : 0);
    if ((l.pos < 0 && t.pos < 0) || (l.pos >= 0 && t.pos >= 0 && Math.abs(expected - t.pos) <= 2)) return;
  }
  lastTrack = t;
  trackOut = { track: [t.st, t.pos, t.dur, t.text].join('\n') };
  flushStatus();
}

function scheduleReconnect() {
  if (retryTimer) return;
  retryTimer = setTimeout(function () {
    retryTimer = null;
    connect();
  }, retryDelay);
  retryDelay = Math.min(retryDelay * 2, 15000);
}

/** Chiude la connessione attuale e riparte subito (dopo un cambio di impostazioni). */
function reconnectNow() {
  if (retryTimer) { clearTimeout(retryTimer); retryTimer = null; }
  retryDelay = 1000;
  var old = ws;
  ws = null;
  authed = false;
  relay = false;
  if (old) {
    old.onclose = null;
    try { old.close(); } catch (e) {}
  }
  connect();
}

var CLOSE_REASONS = {
  4001: 'pin',
  4003: 'wifi-off',
  4008: 'pin-missing',
  4029: 'locked'
};

function connect() {
  var t = target();
  if (t.error) {
    setStatus(t.error);   // si riprova quando arrivano nuove impostazioni
    return;
  }
  var url = 'ws://' + t.host + ':' + t.port;
  setStatus(t.name === 'Wi-Fi' ? 'wifi-wait' : 'phone-wait');
  var sock;
  try {
    sock = new WebSocket(url);
  } catch (e) {
    setStatus('error', e.message);
    scheduleReconnect();
    return;
  }
  ws = sock;
  authed = false;

  sock.onopen = function () {
    log('aperto ' + url);
    sock.send(JSON.stringify({ t: 'hello', pin: t.pin }));
  };

  sock.onmessage = function (ev) {
    var m;
    try { m = JSON.parse(ev.data); } catch (e) { return; }
    if (ws !== sock) return;
    if (m.t === 'ok') {
      authed = true;
      retryDelay = 1000;
      sock.send(JSON.stringify(t.route));
      if (t.name === 'telefono') setStatus('phone-ok');
      else setStatus('wifi-wait');
    } else if (m.t === 'route-ok') {
      relay = true;
      log('comandi gestiti dall\'app Android (' + t.route.mode + ')');
    } else if (m.t === 'track') {
      sendTrack(m);
    } else if (m.t === 'status' && typeof m.c === 'string' && TEXTS.en[m.c] !== undefined) {
      setStatus(m.c);
    }
  };

  sock.onclose = function (ev) {
    if (ws !== sock) return;   // connessione vecchia, già sostituita
    ws = null;
    authed = false;
    relay = false;
    var reason = CLOSE_REASONS[ev.code];
    if (reason) {
      retryDelay = 15000;   // inutile riprovare subito con il PIN sbagliato
      setStatus(reason);
    } else {
      setStatus(t.name === 'Wi-Fi' ? 'wifi-down' : 'phone-down');
    }
    scheduleReconnect();
  };

  sock.onerror = function () {
    log('errore WebSocket verso ' + url);
  };
}

function send(msg) {
  if (ws && authed) ws.send(JSON.stringify(msg));
}

Pebble.addEventListener('ready', function () {
  log('pronto, lingua del telefono: ' + (typeof navigator !== 'undefined' ? navigator.language : '?') + ' -> ' + lang());
  connect();
  setInterval(function () { send({ t: 'ping' }); }, 10000);
});

Pebble.addEventListener('appmessage', function (e) {
  var p = e.payload;
  if (!p.cmd) return;
  if (p.cmd === 'mode') {   // BACK 2 volte: passa da telefono a Wi-Fi e viceversa
    settings.mode = settings.mode === 'remote' ? 'local' : 'remote';
    saveSettings();
    log('modalita cambiata dall\'orologio: ' + settings.mode);
    reconnectNow();
    return;
  }
  if (p.cmd === 'player') {
    // L'orologio (ri)apre il player: gli serve tutto da capo (la risposta può essere già arrivata).
    lastTrack = null;
    if (p.dir === 'on' && rawTrack && Date.now() - rawAt < 1500) sendTrack(rawTrack);
    return;
  }
  if (relay) return;   // ci pensa l'app Android
  var msg = { t: p.cmd };
  if (p.cmd === 'move') {
    msg.dx = p.dx || 0;
    msg.dy = p.dy || 0;
  } else if (p.cmd === 'scroll') {
    msg.dir = p.dir || 'down';
  } else if (p.cmd === 'media') {
    msg.a = p.dir || '';
  } else if (p.cmd === 'text') {   // testo dettato sull'orologio (3 tap)
    msg.s = String(p.text || '').slice(0, 1000);
    if (!msg.s) return;
  }
  if (p.cmd === 'text') log('-> testo dettato (' + msg.s.length + ' caratteri)' + (authed ? '' : ' (non connesso, scartato)'));
  else if (p.cmd !== 'move') log('-> ' + JSON.stringify(msg) + (authed ? '' : ' (non connesso, scartato)'));
  send(msg);
});

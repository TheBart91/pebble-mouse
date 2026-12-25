// Pebble Mouse - app per Pebble Time 2 (emery).
//
// Comandi di base (tutti i tasti si cambiano dalle impostazioni, tranne BACK tenuto):
// Touch: trascinamento = muovi cursore, tap = click,
//        tieni fermo ~0,4 s (vibra) e poi solleva = pressione lunga,
//        tieni fermo ~0,4 s (vibra) e poi trascina = tieni premuto e trascina.
// Pulsanti: SU/GIU = scroll in alto/in basso (continuo se tenuti premuti);
//           con un dito appoggiato sul touch = scroll a sinistra/destra,
//           dito appoggiato + SELECT = dettatura (il testo va nel campo attivo),
//           SELECT = click, SELECT doppio = app recenti, SELECT lungo = Home,
//           SELECT 3 volte = player musicale,
//           dito + BACK = accende/spegne l'inclinazione: il cursore si muove
//           inclinando il polso, come una pallina (fermo mentre tocchi lo schermo),
//           BACK = "indietro" di Android, BACK tenuto premuto = esci dall'app
//           (senza mandare "indietro" al telefono),
//           BACK 2 volte = cambia dispositivo (cursore sul telefono / via Wi-Fi),
//           SU+GIU insieme = aiuto (si apre da solo la prima volta).
//
// I comandi vanno alla parte JS sul telefono (src/pkjs/index.js) via AppMessage.

#include <pebble.h>
#include "pinch.h"

#define SEND_INTERVAL_MS 40   // ogni quanto inviare i movimenti accumulati
#define TAP_MAX_MOVE 6        // pixel di tolleranza per considerarlo un tap
#define TAP_MAX_MS 350
#define HOLD_MS 400           // tocco fermo per pressione lunga / trascinamento
#define MAX_DELTA 200
#define QUEUE_SIZE 16
#define MULTI_TAP_MS 450      // tempo massimo tra un tap e il successivo per contarli insieme
#define TEXT_MAX 400          // lunghezza massima del testo dettato

// Inclinazione (accelerometro, 1000 = 1 g)
#define TILT_DEADZONE 70      // inclinazione ignorata attorno alla posizione di partenza
#define TILT_DIV 160          // velocità = eccesso^2 / TILT_DIV centesimi di pixel per invio

// ------------------------------------------------------------------ coda comandi

typedef struct {
  char cmd[8];
  char dir[14];
  int16_t dx, dy;
} Cmd;

static Cmd s_queue[QUEUE_SIZE];
static int s_q_head, s_q_len;
static int32_t s_acc_dx, s_acc_dy;   // movimento non ancora inviato
static bool s_outbox_busy;

static Window *s_window;
static Layer *s_canvas;
static char s_status[48] = "";
static bool s_conn;          // collegato (lo dice il JS con la chiave "conn")
static bool s_conn_shown;    // collegato, come lo mostra lo schermo (scollegato solo se dura)
static AppTimer *s_conn_timer;
#define CONN_GRACE_MS 1500
static bool s_en;            // testi in inglese (lingua del telefono, chiave "lang")
#define TR(it, en) (s_en ? (en) : (it))
#define PERSIST_LANG 3
static bool s_target_wifi;   // dispositivo comandato: via Wi-Fi (true) o telefono
#define PERSIST_THEME 1        // non piu usato (c'era il tema scuro)
#define PERSIST_COLORS 5       // colori scelti nelle impostazioni
// Colori (byte GColor 0b11RRGGBB): byte 0 = sfondo telefono, 1 = sfondo Wi-Fi,
// 2 = puntatore premuto, 3 = testi e icone (0 = automatico).
// Predefiniti: Orange, VividCerulean, Yellow, automatico.
#define DEFAULT_COLORS 0xFCCBF4
static uint32_t s_colors = DEFAULT_COLORS;
#define PERSIST_FAST 2    // Bluetooth veloce (risposta rapida) o risparmio batteria
static bool s_fast = true;
#define PERSIST_VIBE 6    // vibrazione al cambio di dispositivo e di tilt
static bool s_vibe = true;

// Tasti personalizzabili: per ogni "posto" (tasto o combinazione) un'azione.
// Dalle impostazioni arriva una stringa con una lettera per posto ('a' + azione).
// Fisso solo INDIETRO tenuto (esce, lo fa PebbleOS).
enum { A_NONE, A_TAP, A_LONG, A_BACK, A_HOME, A_RECENTS, A_SUP, A_SDOWN, A_SLEFT, A_SRIGHT,
       A_TILT, A_MODE, A_DICT, A_HELP, A_CLOSE,
       A_PLAY, A_NEXT, A_PREV, A_VUP, A_VDOWN, A_PLAYER, A_COUNT };
enum { K_UP, K_DOWN, K_F_UP, K_F_DOWN, K_SEL, K_SEL2, K_SEL3, K_SEL_HOLD, K_BACK, K_BACK2,
       K_TAP3, K_F_BACK, K_F_SEL, K_UPDOWN, K_COUNT };
// Di base: Dito + Centrale = dettatura, Dito + Indietro = tilt, 3 tocchi = niente (tre clic), SU+GIU = aiuto.
#define DEFAULT_KEYS "ghijbfuedlakmn"
#define PERSIST_KEYS 7
static char s_keys[K_COUNT + 1] = DEFAULT_KEYS;
static int key_action(int k) { return s_keys[k] - 'a'; }
static bool keys_valid(const char *s) {
  if (strlen(s) != K_COUNT) return false;
  for (int i = 0; i < K_COUNT; i++) if (s[i] < 'a' || s[i] >= 'a' + A_COUNT) return false;
  return true;
}
static void keys_changed(void);

// Gesti sperimentali, spenti di base (vedi pinch.h e light_changed). Dalle impostazioni arrivano
// 4 caratteri: sensibilità dei pizzichi ('0' = gesti spenti, '1' bassa, '2' normale, '3' alta) e
// le azioni ('a' + azione) di doppio pizzico, triplo pizzico e palmo sullo schermo.
enum { G_DOUBLE = 1, G_TRIPLE, G_PALM, G_LEN };
#define PERSIST_GEST 9    // 8 era usato dalle prove dei gesti
static char s_gest[G_LEN + 1] = "0aaa";
static bool gest_valid(const char *s) {
  if (strlen(s) != G_LEN || s[0] < '0' || s[0] > '3') return false;
  for (int i = 1; i < G_LEN; i++) if (s[i] < 'a' || s[i] >= 'a' + A_COUNT) return false;
  return true;
}
static int gest_action(int g) { return s_gest[0] == '0' ? A_NONE : s_gest[g] - 'a'; }
static bool pinch_on(void) { return gest_action(G_DOUBLE) != A_NONE || gest_action(G_TRIPLE) != A_NONE; }
static int palm_action(void) { return gest_action(G_PALM); }
static int pinch_threshold(void) {
  static const int16_t th[] = { 0, 500, 350, 250 };
  return th[s_gest[0] - '0'];
}
static void accel_update(void);

static bool s_player;   // pagina del player musicale aperta (sezione "player")
static void player_set(bool on);
static void player_feedback(int action);
static void player_toggled(void);
static void player_ask(void);
static void player_track(const char *s);
static void player_touch(const TouchEvent *e);
static uint64_t now_ms(void);

// Bluetooth veloce: il collegamento con il telefono non rallenta quando
// l'orologio sta fermo, cosi' il cursore non parte piano. Consuma di piu',
// ma solo finche' l'app e' aperta (all'uscita PebbleOS torna al normale).
static void apply_fast(void) {
  app_comm_set_sniff_interval(s_fast ? SNIFF_INTERVAL_REDUCED : SNIFF_INTERVAL_NORMAL);
}
static bool s_touch_ok;
static char s_dict_msg[160];   // esito della dettatura da mostrare (vuoto = niente)
static char s_text[TEXT_MAX + 1];   // testo dettato da inviare
static bool s_text_pending;

static void redraw(void) {
  if (s_canvas) layer_mark_dirty(s_canvas);
}

// Grafica e animazioni (sezione "grafica" più in basso).
static void anim_kick(void);
static void ui_tilt_changed(void);
static void ui_target_changed(void);
static void ui_mode_pressed(void);
static void ui_sent(void);
static void ui_flash(void);
static void help_open(void);
static bool help_eats(void);
static bool help_shown(void);
static bool ui_player_ready(void);
static void ui_player_changed(void);

static int16_t clamp_delta(int32_t v) {
  if (v > MAX_DELTA) return MAX_DELTA;
  if (v < -MAX_DELTA) return -MAX_DELTA;
  return (int16_t)v;
}

static void push(const char *cmd, const char *dir, int16_t dx, int16_t dy) {
  if (s_q_len >= QUEUE_SIZE) return;   // coda piena: si scarta
  Cmd *c = &s_queue[(s_q_head + s_q_len) % QUEUE_SIZE];
  strncpy(c->cmd, cmd, sizeof(c->cmd) - 1);
  c->cmd[sizeof(c->cmd) - 1] = '\0';
  strncpy(c->dir, dir ? dir : "", sizeof(c->dir) - 1);
  c->dir[sizeof(c->dir) - 1] = '\0';
  c->dx = dx;
  c->dy = dy;
  s_q_len++;
}

// Il movimento accumulato finora entra in coda prima del comando,
// così l'ordine è rispettato (es. muovi e poi tap).
static void enqueue(const char *cmd, const char *dir) {
  if (s_acc_dx || s_acc_dy) {
    push("move", NULL, clamp_delta(s_acc_dx), clamp_delta(s_acc_dy));
    s_acc_dx = s_acc_dy = 0;
  }
  push(cmd, dir, 0, 0);
}

static void pump(void) {
  if (s_outbox_busy) return;

  // Testo dettato: messaggio a parte (non entra nella coda dei comandi).
  if (s_text_pending && s_q_len == 0) {
    DictionaryIterator *ti;
    if (app_message_outbox_begin(&ti) != APP_MSG_OK) return;
    dict_write_cstring(ti, MESSAGE_KEY_cmd, "text");
    dict_write_cstring(ti, MESSAGE_KEY_text, s_text);
    if (app_message_outbox_send() != APP_MSG_OK) return;
    s_outbox_busy = true;
    s_text_pending = false;
    return;
  }

  Cmd c;
  if (s_q_len > 0) {
    c = s_queue[s_q_head];
  } else if (s_acc_dx || s_acc_dy) {
    strcpy(c.cmd, "move");
    c.dir[0] = '\0';
    c.dx = clamp_delta(s_acc_dx);
    c.dy = clamp_delta(s_acc_dy);
  } else {
    return;
  }

  DictionaryIterator *it;
  if (app_message_outbox_begin(&it) != APP_MSG_OK) return;
  dict_write_cstring(it, MESSAGE_KEY_cmd, c.cmd);
  if (c.dir[0]) dict_write_cstring(it, MESSAGE_KEY_dir, c.dir);
  if (strcmp(c.cmd, "move") == 0) {
    dict_write_int16(it, MESSAGE_KEY_dx, c.dx);
    dict_write_int16(it, MESSAGE_KEY_dy, c.dy);
  }
  if (app_message_outbox_send() != APP_MSG_OK) return;

  s_outbox_busy = true;
  if (s_q_len > 0) {
    s_q_head = (s_q_head + 1) % QUEUE_SIZE;
    s_q_len--;
  } else {
    s_acc_dx -= c.dx;
    s_acc_dy -= c.dy;
  }
}

// ------------------------------------------------------------------ inclinazione

static bool s_tilt_on, s_tilt_need_base, s_touching;
static int16_t s_tilt_x, s_tilt_y, s_base_x, s_base_y;
static int32_t s_tilt_rx, s_tilt_ry;   // resto in centesimi di pixel

static bool s_dictating;   // dettatura aperta: i gesti non contano

static void do_action(int a, bool button);

// Tasti e tocchi scuotono l'orologio proprio come un pizzico (giù e su): per
// 0,4 secondi il riconoscimento ricomincia da capo.
static uint64_t s_lit_ms;   // ultima cosa che ha riacceso la luce: tasto, tocco (vedi light_changed)
static void pinch_quiet(void) {
  s_lit_ms = now_ms();
  pinch_mute(40);
}

static void gesture(int action) {
  if (action == A_NONE || s_dictating || help_shown()) return;
  if (!s_player) ui_flash();   // il puntatore si colora: conferma senza vibrare
  do_action(action, true);
}

// Cursore del tilt fermo durante un gesto: dopo un colpetto (così il clic cade dove si
// stava puntando).
static bool tilt_frozen(void) {
  return pinch_on() && s_p_freeze > 0;
}

// Palmo che accende il tilt: si aspetta che il polso si fermi (8 letture quasi uguali, 0,3 s;
// al massimo 1,5 s), così il punto di partenza non cade a metà del movimento.

#define ARM_STILL 8
#define ARM_MAX 38
#define ARM_NEAR 150          // milli-g, somma dei tre assi

static bool s_arm;
static int s_arm_n, s_arm_still;
static AccelData s_arm_ref;

static int32_t dist1(int32_t a, int32_t b) { return a > b ? a - b : b - a; }
static bool arm_sample(const AccelData *d) {
  s_arm_n++;
  if (dist1(d->x, s_arm_ref.x) + dist1(d->y, s_arm_ref.y) + dist1(d->z, s_arm_ref.z) < ARM_NEAR) {
    s_arm_still++;
  } else {
    s_arm_still = 0;
    s_arm_ref = *d;
  }
  return s_arm_still >= ARM_STILL || s_arm_n >= ARM_MAX;
}

static void accel_update(void);
static void touch_drop(void);

static void palm_gesture(int a) {
  if (a == A_NONE || s_dictating || help_shown()) return;
  if (a == A_TILT && !s_tilt_on) {
    if (s_player) return;
    s_arm = true;
    s_arm_n = s_arm_still = 0;
    accel_update();
    ui_flash();   // gesto sentito: il tilt parte a polso fermo
  } else if (a == A_TILT || a == A_PLAYER) {
    do_action(a, false);
  } else {
    gesture(a);
  }
}

// Palmo sullo schermo. PebbleOS (dalla 4.48) lo riconosce e spegne la luce, ma alle app non lo
// dice; dice però quando la luce si spegne. Da sola si spegne almeno 3 secondi dopo l'ultimo tasto
// o tocco: se succede prima, è stato il palmo. Lo spegnimento arriva prima del "dito sollevato",
// quindi si fa in tempo a scartare il tocco finto del palmo. Se la luce non si accende (molta luce
// attorno, o spenta nelle impostazioni del Pebble) il gesto non si sente.
#define PALM_MAX_MS 2500
static void light_changed(bool on) {
  const uint64_t t = now_ms();
  if (on) {
    s_lit_ms = t;
  } else if (palm_action() != A_NONE && t - s_lit_ms < PALM_MAX_MS) {
    touch_drop();
    palm_gesture(palm_action());
  }
}

static int s_accel_rate;   // letture al secondo, 0 = spento
static bool s_accel_group; // letture a gruppi di 5

static void gestures_feed(AccelData *data, uint32_t n) {
  if (!pinch_on() && !s_arm) return;
  int pinches = 0;
  bool still = false;
  for (uint32_t i = 0; i < n; i++) {
    const bool noise = data[i].did_vibrate || s_touching;
    if (noise) pinch_mute(20);
    if (pinch_on()) {
      const int c = pinch_sample(data[i].x, data[i].y, data[i].z, pinch_threshold());
      if (c) pinches = c;
    }
    static uint8_t skip;   // qui bastano 25 letture al secondo
    if (s_arm && (s_accel_rate == 25 || (++skip & 3) == 0) && arm_sample(&data[i])) still = true;
  }
  if (still) {
    s_arm = false;
    if (!s_tilt_on && !s_player && !s_dictating && !help_shown()) do_action(A_TILT, false);
    else accel_update();
  } else if (pinches) {
    gesture(gest_action(pinches == 3 ? G_TRIPLE : G_DOUBLE));
  }
}

static void accel_handler(AccelData *data, uint32_t n) {
  gestures_feed(data, n);
  if (!s_tilt_on || n == 0 || data[n - 1].did_vibrate) return;
  s_tilt_x = data[n - 1].x;
  s_tilt_y = data[n - 1].y;
  if (s_tilt_need_base) {
    s_base_x = s_tilt_x;
    s_base_y = s_tilt_y;
    s_tilt_need_base = false;
  }
}

// Eccesso oltre la zona morta, elevato al quadrato (col segno): piccole
// inclinazioni = movimenti lenti e precisi, grandi = veloci.
static int32_t tilt_speed(int32_t e) {
  int32_t a = e < 0 ? -e : e;
  if (a <= TILT_DEADZONE) return 0;
  a -= TILT_DEADZONE;
  if (a > 700) a = 700;
  int32_t v = a * a / TILT_DIV;
  return e < 0 ? -v : v;
}

// Chiamata a ogni invio: aggiunge il movimento dovuto all'inclinazione.
// Asse x verso le ore 3, y verso le ore 12: abbassare il lato destro
// sposta il cursore a destra, abbassare il lato delle 12 lo sposta in su.
static void tilt_step(void) {
  if (!s_tilt_on || s_tilt_need_base || s_touching || s_player || tilt_frozen()) {
    s_tilt_rx = s_tilt_ry = 0;
    return;
  }
  s_tilt_rx += tilt_speed(s_tilt_x - s_base_x);
  s_tilt_ry -= tilt_speed(s_tilt_y - s_base_y);
  s_acc_dx += s_tilt_rx / 100;
  s_acc_dy += s_tilt_ry / 100;
  s_tilt_rx %= 100;
  s_tilt_ry %= 100;
}

// Accende l'accelerometro solo se serve: 100 letture al secondo per i pizzichi, 25 per
// il tilt. A gruppi di 5 (l'orologio si sveglia meno), tranne per il solo tilt.
// Se è già giusto non si tocca niente: un pizzico può accendere il tilt mentre si stanno
// ancora leggendo i suoi dati.
static void accel_update(void) {
  const bool fast = pinch_on();
  const int rate = fast ? 100 : (s_tilt_on || s_arm ? 25 : 0);
  const bool group = fast || !s_tilt_on;
  if (rate == s_accel_rate && group == s_accel_group) return;
  if (s_accel_rate) accel_data_service_unsubscribe();
  s_accel_rate = rate;
  s_accel_group = group;
  if (!rate) return;

  pinch_mute(60);
  accel_data_service_subscribe(group ? 5 : 1, accel_handler);
  accel_service_set_sampling_rate(fast ? ACCEL_SAMPLING_100HZ : ACCEL_SAMPLING_25HZ);
}

static void tilt_set(bool on) {
  s_arm = false;
  if (on == s_tilt_on) return;
  s_tilt_on = on;
  if (on) {
    s_tilt_need_base = true;   // la posizione attuale del polso è il "fermo"
    accel_update();
    static const uint32_t segs[] = { 60, 80, 60 };
    VibePattern pat = { .durations = segs, .num_segments = 3 };
    if (s_vibe) vibes_enqueue_custom_pattern(pat);
  } else {
    accel_update();
    if (s_vibe) vibes_short_pulse();
  }
  ui_tilt_changed();
}

static void send_timer_cb(void *ctx) {
  tilt_step();
  pump();
  app_timer_register(SEND_INTERVAL_MS, send_timer_cb, NULL);
}

static void outbox_sent(DictionaryIterator *it, void *ctx) {
  s_outbox_busy = false;
  pump();
}

static void outbox_failed(DictionaryIterator *it, AppMessageResult reason, void *ctx) {
  s_outbox_busy = false;
}

static void conn_lost_cb(void *data) {
  s_conn_timer = NULL;
  if (!s_conn) {
    s_conn_shown = false;
    redraw();
  }
}

static void inbox_received(DictionaryIterator *it, void *ctx) {
  Tuple *t = dict_find(it, MESSAGE_KEY_status);
  if (t && t->type == TUPLE_CSTRING) {
    strncpy(s_status, t->value->cstring, sizeof(s_status) - 1);
    s_status[sizeof(s_status) - 1] = '\0';
    redraw();
  }
  t = dict_find(it, MESSAGE_KEY_conn);     // 1 = collegato (bollino verde)
  if (t) {
    s_conn = t->value->int32 != 0;
    // Cambiando dispositivo il telefono dice "connessione..." per qualche decimo
    // di secondo: lo sfondo grigio (e il messaggio) si mostrano solo se dura.
    if (s_conn) {
      if (s_conn_timer) { app_timer_cancel(s_conn_timer); s_conn_timer = NULL; }
      s_conn_shown = true;
      if (s_player) player_ask();
    } else if (s_conn_shown && !s_conn_timer) {
      s_conn_timer = app_timer_register(CONN_GRACE_MS, conn_lost_cb, NULL);
    }
    redraw();
  }
  t = dict_find(it, MESSAGE_KEY_lang);     // 0 = italiano, 1 = inglese (lingua del telefono)
  if (t) {
    s_en = t->value->int32 != 0;
    persist_write_bool(PERSIST_LANG, s_en);
    redraw();
  }
  t = dict_find(it, MESSAGE_KEY_target);   // 0 = telefono, 1 = via Wi-Fi
  if (t) {
    s_target_wifi = t->value->int32 != 0;
    ui_target_changed();
  }
  t = dict_find(it, MESSAGE_KEY_fast);     // 1 = risposta rapida, 0 = risparmio batteria
  if (t) {
    s_fast = t->value->int32 != 0;
    persist_write_bool(PERSIST_FAST, s_fast);
    apply_fast();
  }
  t = dict_find(it, MESSAGE_KEY_theme);    // i colori (vedi s_colors)
  if (t && (uint32_t)t->value->int32 >= 256 && (uint32_t)t->value->int32 != s_colors) {
    s_colors = (uint32_t)t->value->int32;
    persist_write_int(PERSIST_COLORS, (int32_t)s_colors);
    redraw();
  }
  t = dict_find(it, MESSAGE_KEY_vibe);     // 1 = vibra al cambio di dispositivo e di tilt
  if (t && (t->value->int32 != 0) != s_vibe) {
    s_vibe = t->value->int32 != 0;
    persist_write_bool(PERSIST_VIBE, s_vibe);
  }
  t = dict_find(it, MESSAGE_KEY_keys);     // azioni dei tasti (vedi s_keys)
  if (t && t->type == TUPLE_CSTRING && keys_valid(t->value->cstring) &&
      strcmp(t->value->cstring, s_keys) != 0) {
    strcpy(s_keys, t->value->cstring);
    persist_write_string(PERSIST_KEYS, s_keys);
    keys_changed();
  }
  t = dict_find(it, MESSAGE_KEY_track);    // brano in riproduzione
  if (t && t->type == TUPLE_CSTRING) player_track(t->value->cstring);
  t = dict_find(it, MESSAGE_KEY_pinch);    // gesti (vedi s_gest)
  if (t && t->type == TUPLE_CSTRING && gest_valid(t->value->cstring) &&
      strcmp(t->value->cstring, s_gest) != 0) {
    strcpy(s_gest, t->value->cstring);
    persist_write_string(PERSIST_GEST, s_gest);
    accel_update();
  }
}

// ------------------------------------------------------------------ touch

static bool s_moved, s_hold_ready, s_dragging;
static bool s_touch_used;   // dito usato per lo scroll orizzontale: al rilascio niente tap
static int16_t s_start_x, s_start_y, s_last_x, s_last_y;
static uint64_t s_down_ms;
static AppTimer *s_hold_timer;
static int s_tap_count;     // tap consecutivi (3 = dettatura)
static bool s_touch_ignored;   // tocco con l'aiuto aperto: non vale come comando
static uint64_t s_last_tap_ms;

static void start_dictation(void);

// Non torna mai indietro, nemmeno quando l'orologio corregge l'ora: le differenze sono sempre >= 0.
static uint64_t now_ms(void) {
  static uint64_t last, back;
  time_t sec;
  uint16_t ms;
  time_ms(&sec, &ms);
  uint64_t t = (uint64_t)sec * 1000 + ms + back;
  if (t < last) {
    back += last - t;
    t = last;
  }
  last = t;
  return t;
}

static void hold_timer_cb(void *ctx) {
  s_hold_timer = NULL;
  if (s_touching && !s_moved) {
    s_hold_ready = true;
    static const uint32_t segs[] = { 40 };
    VibePattern pat = { .durations = segs, .num_segments = 1 };
    vibes_enqueue_custom_pattern(pat);
  }
}

static void cancel_hold_timer(void) {
  if (s_hold_timer) {
    app_timer_cancel(s_hold_timer);
    s_hold_timer = NULL;
  }
}

static int16_t iabs(int16_t v) { return v < 0 ? -v : v; }

// Azioni che si ripetono tenendo premuto il tasto: scroll e volume.
static bool is_repeat(int a) { return (a >= A_SUP && a <= A_SRIGHT) || a == A_VUP || a == A_VDOWN; }

// Esegue l'azione scelta nelle impostazioni per un tasto o un gesto.
// [button] = viene da un tasto (il clic fa lampeggiare il puntatore).
static void do_action(int a, bool button) {
  static const char *const dirs[] = { "up", "down", "left", "right" };
  static const char *const media[] = { "play", "next", "prev", "vup", "vdown" };
  switch (a) {
    case A_TAP:     if (button) ui_flash(); enqueue("tap", NULL); break;
    case A_LONG:    enqueue("long", NULL); break;
    case A_BACK:    enqueue("back", NULL); break;
    case A_HOME:    enqueue("home", NULL); break;
    case A_RECENTS: enqueue("recents", NULL); break;
    case A_SUP: case A_SDOWN: case A_SLEFT: case A_SRIGHT:
      enqueue("scroll", dirs[a - A_SUP]);
      break;
    case A_TILT:    if (!s_player) tilt_set(!s_tilt_on); break;
    case A_MODE:
      // Cambia dispositivo (telefono / Via Wi-Fi): lo fa la parte JS sul telefono.
      if (s_vibe) vibes_short_pulse();
      ui_mode_pressed();
      enqueue("mode", NULL);
      break;
    case A_DICT:    start_dictation(); break;
    case A_HELP:    if (!help_shown() && !s_player) help_open(); break;
    case A_CLOSE:   window_stack_pop_all(true); break;
    case A_PLAY: case A_NEXT: case A_PREV: case A_VUP: case A_VDOWN:
      enqueue("media", media[a - A_PLAY]);
      if (s_player) {
        if (a == A_PLAY) player_toggled();
        player_feedback(a);
      }
      break;
    case A_PLAYER:  player_set(!s_player); break;
    default: break;
  }
  pump();
}

// Un dito appoggiato sul touch (senza trascinare) mentre si preme un tasto:
// vale la combinazione "Dito + tasto" e il tocco non conta più come tap.
static bool finger_on(void) { return s_touching && !s_dragging; }
static void use_finger(void) {
  s_touch_used = true;
  cancel_hold_timer();
  s_hold_ready = false;
}

// Il tocco in corso non vale più (era il palmo).
static void player_touch_end(void);
static void touch_drop(void) {
  cancel_hold_timer();
  if (s_player) player_touch_end();
  if (s_dragging) enqueue("up", NULL);
  s_touching = s_dragging = s_hold_ready = s_touch_used = false;
  s_acc_dx = s_acc_dy = 0;
  s_tap_count = 0;
  pump();
  anim_kick();
}

static void touch_handler(const TouchEvent *e, void *ctx) {
  s_lit_ms = now_ms();
  if (e->type != TouchEvent_PositionUpdate) pinch_quiet();
  if (s_player) {
    player_touch(e);
    return;
  }
  switch (e->type) {
    case TouchEvent_Touchdown:
      if (help_shown()) {   // il touch non chiude l'aiuto: serve un tasto
        s_touch_ignored = true;
        break;
      }
      s_touching = true;
      s_moved = s_hold_ready = s_dragging = s_touch_used = false;
      s_start_x = s_last_x = e->x;
      s_start_y = s_last_y = e->y;
      s_down_ms = now_ms();
      if (s_dict_msg[0]) { s_dict_msg[0] = '\0'; redraw(); }
      cancel_hold_timer();
      s_hold_timer = app_timer_register(HOLD_MS, hold_timer_cb, NULL);
      anim_kick();   // puntatore giallo, frecce di lato, pallina al centro
      break;

    case TouchEvent_PositionUpdate: {
      if (!s_touching || s_touch_ignored) break;
      int16_t dx = e->x - s_last_x;
      int16_t dy = e->y - s_last_y;
      s_last_x = e->x;
      s_last_y = e->y;
      if (s_touch_used) break;
      if (!s_moved && iabs(e->x - s_start_x) + iabs(e->y - s_start_y) > TAP_MAX_MOVE) {
        s_moved = true;
        cancel_hold_timer();
        if (s_hold_ready) {
          s_dragging = true;
          enqueue("down", NULL);
          redraw();   // trascinamento: le frecce tornano su/giu
        }
      }
      if (s_moved) {
        s_acc_dx += dx;
        s_acc_dy += dy;
      }
      break;
    }

    case TouchEvent_Liftoff:
      if (s_touch_ignored) {
        s_touch_ignored = false;
        break;
      }
      if (!s_touching) break;
      cancel_hold_timer();
      if (s_touch_used) {
        s_tap_count = 0;
      } else if (s_dragging) {
        enqueue("up", NULL);
      } else if (s_hold_ready && !s_moved) {
        enqueue("long", NULL);
      } else if (!s_moved && now_ms() - s_down_ms < TAP_MAX_MS) {
        // Tap: i primi due partono subito (il primo mette il cursore nel campo),
        // il terzo di fila non viene mandato e fa l'azione dei "3 tocchi" (di base la dettatura).
        uint64_t t = now_ms();
        s_tap_count = (s_tap_count > 0 && t - s_last_tap_ms < MULTI_TAP_MS) ? s_tap_count + 1 : 1;
        s_last_tap_ms = t;
        if (s_tap_count >= 3 && key_action(K_TAP3) != A_NONE) {
          s_tap_count = 0;
          do_action(key_action(K_TAP3), false);
        } else {
          enqueue("tap", NULL);
        }
      }
      if (s_moved || s_hold_ready) s_tap_count = 0;
      s_touching = s_dragging = s_hold_ready = s_touch_used = false;
      pump();
      anim_kick();
      break;
  }
}

// ------------------------------------------------------------------ dettatura
//
// 3 tap sul touch avviano la dettatura del Pebble (con conferma del testo
// sull'orologio); il testo va alla parte JS e da lì al dispositivo, che lo
// scrive nel campo attivo.

static DictationSession *s_dict;
static AppTimer *s_dict_msg_timer;

static const char *dict_error(DictationSessionStatus st) {
  switch (st) {
    case DictationSessionStatusFailureTranscriptionRejected: return TR("annullata", "cancelled");
    case DictationSessionStatusFailureTranscriptionRejectedWithError: return TR("annullata con errore", "cancelled with error");
    case DictationSessionStatusFailureSystemAborted: return TR("interrotta dal sistema", "stopped by the system");
    case DictationSessionStatusFailureNoSpeechDetected: return TR("nessuna voce", "no speech");
    case DictationSessionStatusFailureConnectivityError: return TR("errore di connessione", "connection error");
    case DictationSessionStatusFailureDisabled: return TR("disattivata", "disabled");
    case DictationSessionStatusFailureInternalError: return TR("errore interno", "internal error");
    case DictationSessionStatusFailureRecognizerError: return TR("errore del riconoscimento", "recognizer error");
    default: return TR("errore sconosciuto", "unknown error");
  }
}

static void dict_msg_clear_cb(void *ctx) {
  s_dict_msg_timer = NULL;
  s_dict_msg[0] = '\0';
  redraw();
}

// Mostra un messaggio al posto dello stato per qualche secondo.
static void show_dict_msg(void) {
  if (s_dict_msg_timer) app_timer_cancel(s_dict_msg_timer);
  s_dict_msg_timer = app_timer_register(4000, dict_msg_clear_cb, NULL);
  redraw();
}

static void dictation_cb(DictationSession *session, DictationSessionStatus status,
                         char *transcription, void *ctx) {
  s_dictating = false;
  if (status == DictationSessionStatusSuccess && transcription && transcription[0]) {
    strncpy(s_text, transcription, TEXT_MAX);
    s_text[TEXT_MAX] = '\0';
    s_text_pending = true;
    pump();
    s_dict_msg[0] = '\0';
    ui_sent();   // animazione "inviato" di PebbleOS
    return;
  }
  snprintf(s_dict_msg, sizeof(s_dict_msg), TR("Dettatura %s", "Dictation %s"), dict_error(status));
  show_dict_msg();
}

static void start_dictation(void) {
  if (!s_dict) s_dict = dictation_session_create(TEXT_MAX, dictation_cb, NULL);
  if (!s_dict) {
    strcpy(s_dict_msg, TR("Dettatura non disponibile", "Dictation unavailable"));
    show_dict_msg();
    return;
  }
  DictationSessionStatus st = dictation_session_start(s_dict);
  s_dictating = st == DictationSessionStatusSuccess;
  if (!s_dictating) {
    snprintf(s_dict_msg, sizeof(s_dict_msg), TR("Dettatura: %s", "Dictation: %s"), dict_error(st));
    show_dict_msg();
  }
}

// ------------------------------------------------------------------ pulsanti

#define BACK_DELAY_MS 350

static AppTimer *s_back_timer;
static int s_back_action;      // azione in attesa del ritardo di INDIETRO
static bool s_up_held, s_down_held, s_combo;   // SU+GIU insieme = aiuto

// SU/GIU (di base scroll verticale); con un dito appoggiato sul touch valgono
// "Dito + SU/GIU" (di base scroll orizzontale: SU = sinistra, GIU = destra) e il
// tocco allora non vale più come tap, pressione lunga o movimento.
// Tenendo premuto il tasto si ripetono solo scroll e volume.
static void updown_click(ClickRecognizerRef r, bool up) {
  if (s_combo || help_eats()) return;
  const bool finger = finger_on();
  const int a = key_action(finger ? (up ? K_F_UP : K_F_DOWN) : (up ? K_UP : K_DOWN));
  if (click_recognizer_is_repeating(r) && !is_repeat(a)) return;
  if (finger) use_finger();
  do_action(a, true);
}
static void up_click(ClickRecognizerRef r, void *ctx) { updown_click(r, true); }
static void down_click(ClickRecognizerRef r, void *ctx) { updown_click(r, false); }

// SU e GIU premuti insieme: di base aprono l'aiuto (se Ã¨ aperto, lo chiudono). I clic dei due tasti
// vengono ignorati finché non si rilasciano entrambi.
static void combo_check(void) {
  if (s_up_held && s_down_held && !s_combo) {
    s_combo = true;
    if (!help_eats()) do_action(key_action(K_UPDOWN), true);
  }
}
static void up_raw_down(ClickRecognizerRef r, void *ctx) { pinch_quiet(); s_up_held = true; combo_check(); }
static void down_raw_down(ClickRecognizerRef r, void *ctx) { pinch_quiet(); s_down_held = true; combo_check(); }
static void select_raw(ClickRecognizerRef r, void *ctx) { pinch_quiet(); }
static void up_raw_up(ClickRecognizerRef r, void *ctx) {
  pinch_quiet();
  s_up_held = false;
  if (!s_down_held) s_combo = false;
}
static void down_raw_up(ClickRecognizerRef r, void *ctx) {
  pinch_quiet();
  s_down_held = false;
  if (!s_up_held) s_combo = false;
}

// SELECT: singolo, 2 volte, 3 volte, tenuto. Col dito sul touch qualsiasi
// pressione vale "Dito + Centrale". Il doppio/triplo clic si ascolta solo se
// gli è stata data un'azione: altrimenti il clic singolo parte senza attesa.
static bool select_finger(void) {
  if (!finger_on()) return false;
  use_finger();
  do_action(key_action(K_F_SEL), true);
  return true;
}
static void select_click(ClickRecognizerRef r, void *ctx) {
  if (help_eats() || select_finger()) return;
  do_action(key_action(K_SEL), true);
}
static void select_multi(ClickRecognizerRef r, void *ctx) {
  if (help_eats() || select_finger()) return;
  do_action(key_action(click_number_of_clicks_counted(r) >= 3 ? K_SEL3 : K_SEL2), true);
}
static void select_long(ClickRecognizerRef r, void *ctx) {
  if (help_eats() || select_finger()) return;
  do_action(key_action(K_SEL_HOLD), true);
}

// BACK: tenuto premuto, è PebbleOS stesso a chiudere l'app, ma al rilascio
// arriva comunque il clic singolo. Per non far partire anche l'azione, questa
// parte con un piccolo ritardo: se nel frattempo l'app si chiude, il timer
// muore con lei e al telefono non arriva niente.
static void back_send_cb(void *ctx) {
  s_back_timer = NULL;
  if (s_player) return;   // nel frattempo si è aperto il player
  do_action(s_back_action, true);
}
static void back_later(int a) {
  s_back_action = a;
  s_back_timer = app_timer_register(BACK_DELAY_MS, back_send_cb, NULL);
}

// Secondo clic mentre il primo è ancora in attesa = doppio BACK (di base cambia
// dispositivo). Se al doppio non è data un'azione, i due clic valgono come due singoli.
static void back_click(ClickRecognizerRef r, void *ctx) {
  pinch_quiet();
  if (help_eats()) return;
  if (finger_on()) {
    use_finger();
    if (!s_back_timer) back_later(key_action(K_F_BACK));
    return;
  }
  if (s_back_timer) {
    app_timer_cancel(s_back_timer);
    s_back_timer = NULL;
    if (key_action(K_BACK2) != A_NONE) {
      do_action(key_action(K_BACK2), true);
      return;
    }
    do_action(s_back_action, true);
  }
  back_later(key_action(K_BACK));
}

static void click_config(void *ctx) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 250, up_click);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 250, down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  const bool sel3 = key_action(K_SEL3) != A_NONE;
  if (sel3 || key_action(K_SEL2) != A_NONE) {
    window_multi_click_subscribe(BUTTON_ID_SELECT, 2, sel3 ? 3 : 2, 0, true, select_multi);
  }
  window_long_click_subscribe(BUTTON_ID_SELECT, 500, select_long, NULL);
  window_single_click_subscribe(BUTTON_ID_BACK, back_click);
  window_raw_click_subscribe(BUTTON_ID_SELECT, select_raw, select_raw, NULL);
  window_raw_click_subscribe(BUTTON_ID_UP, up_raw_down, up_raw_up, NULL);
  window_raw_click_subscribe(BUTTON_ID_DOWN, down_raw_down, down_raw_up, NULL);
}

// Nuove azioni dei tasti: si rifà la configurazione dei clic (il doppio/triplo
// clic di SELECT dipende dalle scelte) e si ridisegna l'aiuto.
static void keys_changed(void) {
  if (s_window && !s_player) window_set_click_config_provider(s_window, click_config);
  redraw();
}

// ------------------------------------------------------------------ player
//
// Pagina coi controlli musicali, con gli stessi tasti del player di PebbleOS
// (pebble/apps/normal/system/music.c): SU/GIU = brano precedente/successivo, tenuti =
// volume; SELECT = i tre puntini, che per qualche secondo trasformano SU/GIU in volume e
// SELECT in play/pausa; SELECT tenuto = play/pausa. BACK torna al mouse. Si apre con SELECT
// 3 volte (o con l'azione "player" data a un altro tasto o gesto). Col touch: tocco sull'icona =
// play/pausa, barra del tempo tenuta e trascinata = va in quel punto, freccia in alto o dito
// trascinato verso il basso = torna al mouse.

#define PLAYER_VOL_REPEAT_MS 400   // tempi del player di PebbleOS
#define PLAYER_BAR_MS 2000         // durata dei tasti del volume dopo i puntini
#define PLAYER_MSG_MS 2000         // durata della scritta e dell'altoparlante
#define PLAYER_ANIM_MS 500         // icona che cambia

enum { PB_SKIP, PB_VOLUME, PB_HOLD };   // barra: brani, volume, tasto tenuto
static int s_pbar;
static AppTimer *s_pbar_timer, *s_pvol_timer;
static bool s_pvol_up;
static int s_pact = A_NONE;     // ultima azione, da mostrare
static uint64_t s_pact_t0;

// Brano in riproduzione, se il dispositivo lo dice ("stato\nsecondi\ndurata\ntitolo\nartista").
enum { TR_UNKNOWN, TR_PLAYING, TR_PAUSED };
#define PLAYER_ASK_MS 30000        // il telefono smette di mandarlo se non lo si richiede
static int s_tr_state, s_tr_pos, s_tr_dur;   // tempi in secondi, posizione -1 = non si sa
static char s_tr_title[96], s_tr_artist[64];
static uint64_t s_tr_t0;                     // quando è arrivata la posizione
static AppTimer *s_ask_timer;
static bool s_tr_seek;                       // il dispositivo sa andare a un punto del brano

// Dito sul player.
#define SEEK_HOLD_MS 200      // dito fermo sulla barra per questo tempo = barra presa
#define SEEK_TOP 172          // da qui in giù il dito prende la barra
#define SEEK_CANCEL_Y 140     // dito più in alto di così = si annulla
#define SWIPE_MIN 45          // dito verso il basso di almeno tanto = torna al mouse
#define TIME_X 10             // barra del tempo
#define TIME_W 150
enum { PT_NONE, PT_DOWN, PT_BAR, PT_SEEK };
static int s_pt;
static bool s_pt_moved, s_seek_off;
static int16_t s_pt_x, s_pt_y, s_pt_lx, s_pt_ly;
static uint64_t s_pt_ms, s_seek_until;
static int s_seek_pos, s_seek_from;
static AppTimer *s_pt_timer;

// La barra presa sale sopra il dito, altrimenti il pallino resterebbe nascosto.
#define LIFT_H 76             // di quanto sale
#define LIFT_MS 170           // in quanto tempo
static uint64_t s_lift_t0;
static bool lift_moving(void) { return s_lift_t0 && now_ms() - s_lift_t0 < LIFT_MS + 60; }

static void player_touch_end(void) {
  if (s_pt_timer) { app_timer_cancel(s_pt_timer); s_pt_timer = NULL; }
  const bool lifted = s_pt == PT_SEEK;
  s_pt = PT_NONE;
  if (lifted) {
    s_lift_t0 = now_ms();
    anim_kick();
  }
  redraw();
}

static void player_ask_cb(void *ctx) {
  s_ask_timer = NULL;
  player_ask();
}
static void player_ask(void) {
  if (s_ask_timer) app_timer_cancel(s_ask_timer);
  s_ask_timer = app_timer_register(PLAYER_ASK_MS, player_ask_cb, NULL);
  enqueue("player", "on");
  pump();
}

static void player_forget(void) {
  s_tr_state = TR_UNKNOWN;
  s_tr_pos = -1;
  s_tr_dur = 0;
  s_tr_seek = false;
  s_seek_until = 0;
  s_tr_title[0] = s_tr_artist[0] = '\0';
  player_touch_end();
}

static const char *player_field(const char *s, char *out, size_t size) {
  const char *e = strchr(s, '\n');
  size_t n = e ? (size_t)(e - s) : strlen(s);
  if (n >= size) n = size - 1;   // il JS manda testi già abbastanza corti
  memcpy(out, s, n);
  out[n] = '\0';
  return e ? e + 1 : s + strlen(s);
}
static int player_pos(void);
static void player_track(const char *s) {
  if (!s_player) return;
  char num[12], was[sizeof(s_tr_title)];
  strcpy(was, s_tr_title);
  const int was_pos = player_pos();
  s = player_field(s, num, sizeof(num));
  s_tr_state = num[0] == '1' ? TR_PLAYING : num[0] == '2' ? TR_PAUSED : TR_UNKNOWN;
  s = player_field(s, num, sizeof(num));
  s_tr_pos = atoi(num);
  s = player_field(s, num, sizeof(num));
  s_tr_dur = atoi(num);
  s = player_field(s, s_tr_title, sizeof(s_tr_title));
  s = player_field(s, s_tr_artist, sizeof(s_tr_artist));
  player_field(s, num, sizeof(num));
  s_tr_seek = num[0] == '1' && s_tr_dur > 0 && s_tr_pos >= 0;
  s_tr_t0 = now_ms();
  const bool same = strcmp(was, s_tr_title) == 0;
  // Appena spostato il punto, può arrivare ancora la posizione di prima: si tiene quella scelta.
  if (same && s_tr_t0 < s_seek_until && dist1(s_tr_pos, was_pos) > 3) s_tr_pos = was_pos;
  if (s_pt == PT_SEEK && (!same || !s_tr_seek)) player_touch_end();
  redraw();
}

// Secondo del brano adesso: tra un avviso e l'altro lo conta l'orologio.
static int player_pos(void) {
  if (s_tr_pos < 0) return -1;
  int p = s_tr_pos + (s_tr_state == TR_PLAYING ? (int)((now_ms() - s_tr_t0) / 1000) : 0);
  return s_tr_dur > 0 && p > s_tr_dur ? s_tr_dur : p;
}

// Play/pausa premuto: l'icona cambia subito, senza aspettare la conferma del dispositivo.
static void player_toggled(void) {
  if (s_tr_state == TR_UNKNOWN) return;
  s_tr_pos = player_pos();
  s_tr_t0 = now_ms();
  s_tr_state = s_tr_state == TR_PLAYING ? TR_PAUSED : TR_PLAYING;
}

static void player_clicks(void *ctx);
static void player_vol_clicks(void *ctx);

static void player_bar(int state) {
  if (s_pbar_timer) { app_timer_cancel(s_pbar_timer); s_pbar_timer = NULL; }
  const bool vol = state == PB_VOLUME, was_vol = s_pbar == PB_VOLUME;
  s_pbar = state;
  if (s_player && vol != was_vol) {
    window_set_click_config_provider(s_window, vol ? player_vol_clicks : player_clicks);
  }
  redraw();
}

static void player_bar_cb(void *ctx) {
  s_pbar_timer = NULL;
  player_bar(PB_SKIP);
}

static void player_bar_keep(void) {
  if (s_pbar_timer) app_timer_reschedule(s_pbar_timer, PLAYER_BAR_MS);
}

static void player_feedback(int a) {
  s_pact = a;
  s_pact_t0 = now_ms();
  anim_kick();
}

static void player_buzz(void) {
  static const uint32_t segs[] = { 25 };
  VibePattern pat = { .durations = segs, .num_segments = 1 };
  if (s_vibe) vibes_enqueue_custom_pattern(pat);
}

static void player_skip_click(ClickRecognizerRef r, void *ctx) {
  do_action(click_recognizer_get_button_id(r) == BUTTON_ID_UP ? A_PREV : A_NEXT, true);
}
static void player_dots_click(ClickRecognizerRef r, void *ctx) {
  if (s_tr_state == TR_PAUSED) {   // in pausa al posto dei puntini c'è play
    do_action(A_PLAY, true);
    return;
  }
  player_bar(PB_VOLUME);
  s_pbar_timer = app_timer_register(PLAYER_BAR_MS, player_bar_cb, NULL);
}
static void player_play_click(ClickRecognizerRef r, void *ctx) {
  do_action(A_PLAY, true);
  player_bar(PB_SKIP);   // fatto: via i tasti del volume, senza aspettare
}
static void player_vol_click(ClickRecognizerRef r, void *ctx) {
  player_bar_keep();
  do_action(click_recognizer_get_button_id(r) == BUTTON_ID_UP ? A_VUP : A_VDOWN, true);
}

static void player_vol_cb(void *ctx) {
  s_pvol_timer = app_timer_register(PLAYER_VOL_REPEAT_MS, player_vol_cb, NULL);
  do_action(s_pvol_up ? A_VUP : A_VDOWN, true);
}
static void player_vol_stop(void) {
  if (s_pvol_timer) { app_timer_cancel(s_pvol_timer); s_pvol_timer = NULL; }
}
static void player_vol_hold(ClickRecognizerRef r, void *ctx) {
  player_vol_stop();
  s_pvol_up = click_recognizer_get_button_id(r) == BUTTON_ID_UP;
  player_buzz();
  player_bar(PB_HOLD);
  player_vol_cb(NULL);
}
static void player_play_hold(ClickRecognizerRef r, void *ctx) {
  player_buzz();
  player_bar(PB_HOLD);
  do_action(A_PLAY, true);
}
static void player_hold_end(ClickRecognizerRef r, void *ctx) {
  player_vol_stop();
  if (s_player) player_bar(PB_SKIP);
}
static void player_back(ClickRecognizerRef r, void *ctx) { player_set(false); }

static void player_seek_at(int16_t x, int16_t y) {
  int32_t p = (int32_t)((int64_t)s_tr_dur * (x - TIME_X - 2) / (TIME_W - 4));
  if (p > s_tr_dur - 1) p = s_tr_dur - 1;
  s_seek_pos = p < 0 ? 0 : p;
  s_seek_off = y < SEEK_CANCEL_Y;
  redraw();
}

static void player_hold_cb(void *ctx) {
  s_pt_timer = NULL;
  if (s_pt != PT_BAR || !s_tr_seek) return;
  s_pt = PT_SEEK;
  s_seek_from = player_pos();
  s_lift_t0 = now_ms();
  anim_kick();
  player_buzz();
  player_seek_at(s_pt_lx, s_pt_ly);
}

static void player_seek_send(void) {
  char dir[14];
  snprintf(dir, sizeof(dir), "seek:%d", s_seek_pos);
  enqueue("media", dir);
  pump();
  s_tr_pos = s_seek_pos;
  s_tr_t0 = now_ms();
  s_seek_until = s_tr_t0 + 1800;
  // Dopo un attimo si richiede il punto vero: qualche app potrebbe non aver ubbidito.
  if (s_ask_timer) app_timer_cancel(s_ask_timer);
  s_ask_timer = app_timer_register(2000, player_ask_cb, NULL);
}

static void player_touch(const TouchEvent *e) {
  if (e->type == TouchEvent_Touchdown) {
    player_touch_end();
    if (!ui_player_ready()) return;   // mentre scorre
    s_pt_x = s_pt_lx = e->x;
    s_pt_y = s_pt_ly = e->y;
    s_pt_ms = now_ms();
    s_pt_moved = false;
    s_pt = PT_DOWN;
    if (s_tr_seek && e->y >= SEEK_TOP && e->x < PBL_DISPLAY_WIDTH - 30) {
      s_pt = PT_BAR;
      s_pt_timer = app_timer_register(SEEK_HOLD_MS, player_hold_cb, NULL);
    }
    return;
  }
  if (s_pt == PT_NONE) return;   // il dito c'era già quando si è aperto il player
  if (e->type == TouchEvent_PositionUpdate) {
    s_pt_lx = e->x;
    s_pt_ly = e->y;
    if (s_pt == PT_SEEK) {
      player_seek_at(e->x, e->y);
    } else if (iabs(e->x - s_pt_x) + iabs(e->y - s_pt_y) > (s_pt == PT_BAR ? 14 : TAP_MAX_MOVE)) {
      s_pt_moved = true;
      if (s_pt_timer) { app_timer_cancel(s_pt_timer); s_pt_timer = NULL; }
    }
    return;
  }
  // Dito sollevato.
  const int was = s_pt;
  const int16_t dx = iabs(s_pt_lx - s_pt_x), dy = s_pt_ly - s_pt_y;
  player_touch_end();
  if (was == PT_SEEK) {
    if (!s_seek_off) player_seek_send();
    return;
  }
  if (s_pt_moved) {
    if (dy >= SWIPE_MIN && dy > dx) player_set(false);
    return;
  }
  if (now_ms() - s_pt_ms >= TAP_MAX_MS) return;
  const int cx = (PBL_DISPLAY_WIDTH - 30) / 2, cy = s_tr_title[0] ? 63 : 108;
  if (s_pt_y < 28 || (s_pt_x < 40 && s_pt_y < 80)) {
    player_set(false);
  } else if (iabs(s_pt_x - cx) <= 45 && iabs(s_pt_y - cy) <= 42) {
    do_action(A_PLAY, true);
    player_bar(PB_SKIP);
  }
}

static void player_raw_clicks(void) {
  for (int b = BUTTON_ID_UP; b <= BUTTON_ID_DOWN; b++) window_raw_click_subscribe(b, select_raw, select_raw, NULL);
  window_single_click_subscribe(BUTTON_ID_BACK, player_back);
}
static void player_clicks(void *ctx) {
  player_raw_clicks();
  window_single_click_subscribe(BUTTON_ID_UP, player_skip_click);
  window_single_click_subscribe(BUTTON_ID_DOWN, player_skip_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, player_dots_click);
  window_long_click_subscribe(BUTTON_ID_UP, 0, player_vol_hold, player_hold_end);
  window_long_click_subscribe(BUTTON_ID_DOWN, 0, player_vol_hold, player_hold_end);
  window_long_click_subscribe(BUTTON_ID_SELECT, 0, player_play_hold, player_hold_end);
}
static void player_vol_clicks(void *ctx) {
  player_raw_clicks();
  window_single_repeating_click_subscribe(BUTTON_ID_UP, PLAYER_VOL_REPEAT_MS, player_vol_click);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, PLAYER_VOL_REPEAT_MS, player_vol_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, player_play_click);
}

// Ogni secondo mentre suona (barra del tempo), altrimenti solo per l'ora in alto.
static void player_second(struct tm *t, TimeUnits u) {
  if (t->tm_sec == 0 || s_tr_state == TR_PLAYING) redraw();
}

// Il tilt acceso resta in pausa finché il player è aperto.
static void player_set(bool on) {
  if (on == s_player || !ui_player_ready()) return;
  if (on) {
    cancel_hold_timer();
    if (s_dragging) enqueue("up", NULL);
    s_touching = s_dragging = s_hold_ready = s_touch_ignored = false;
    s_tap_count = 0;
    tick_timer_service_subscribe(SECOND_UNIT, player_second);
    player_forget();
    player_ask();
  } else {
    if (s_ask_timer) { app_timer_cancel(s_ask_timer); s_ask_timer = NULL; }
    enqueue("player", "off");
    player_vol_stop();
    tick_timer_service_unsubscribe();
    s_tilt_need_base = true;
  }
  s_arm = false;
  player_touch_end();
  s_pact = A_NONE;
  player_bar(PB_SKIP);
  s_player = on;
  s_up_held = s_down_held = s_combo = false;
  window_set_click_config_provider(s_window, on ? player_clicks : click_config);
  if (s_vibe) vibes_short_pulse();
  ui_player_changed();
}

// ------------------------------------------------------------------ grafica
//
// Stile PebbleOS: sfondo verde (cursore sul telefono) o blu (via Wi-Fi),
// grigio se non collegato; in alto a sinistra, accanto a INDIETRO, la piccola
// icona del dispositivo; al centro l'icona grande (puntatore, giallo mentre
// premi, oppure il piatto del tilt con la pallina che segue il polso); a destra
// la barra dei pulsanti. Il passaggio puntatore <-> tilt è un'animazione PDC
// disegnata da Bart (resources/data/puntatore_tilt.pdc); il cambio di
// dispositivo e l'aiuto si aprono col "foglio che si dispiega" di PebbleOS.

#define BAR_W 30          // barra dei pulsanti a destra
#define Y_UP 40           // altezza dei pulsanti BACK e SU
#define Y_SEL 114         // SELECT
#define Y_DOWN 190        // GIU
#define ICON_CY 108       // centro dell'icona grande
#define BALL_MAX 26       // spostamento massimo della pallina dal centro del piatto
#define SHEET_MS 400      // durata del foglio che si apre o si chiude (12 fotogrammi)
#define TICK_MS 33        // passo delle animazioni
#define SLIDE_TICK_MS 20  // passo mentre il player scorre
// Il player scorre dentro dal basso e, all'uscita, torna giù. Ogni elemento parte con un piccolo
// ritardo (millisecondi) e si muove per SLIDE_IN / SLIDE_OUT millisecondi.
#define SLIDE_IN 330
#define SLIDE_OUT 270
#define SLIDE_BACK 700    // quanto supera la posizione prima di fermarsi (0 = niente, 1700 = molto)
enum { P_CLOCK, P_ARROW, P_ICON, P_TITLE, P_TIME, P_BAR, P_COUNT };
enum { M_TEXT, M_ICON, M_DEVICE, M_BAR, M_COUNT };
static const int16_t P_DELAY[P_COUNT] = { 0, 110, 20, 50, 80, 0 };
static const int16_t M_DELAY[M_COUNT] = { 0, 30, 60, 0 };
static int s_oy_p[P_COUNT], s_oy_m[M_COUNT];   // spostamento verticale di ogni elemento
#define BTN_N 8           // frecce della barra: 8 righe, larghe 16 px
#define DOT_D 14          // pallino centrale: 14 px
#define HELP_TOP 2        // spazio vuoto sopra le lettere GOTHIC_14 (per centrare l'aiuto)
#define STATUS_BASE 17    // dall'alto della scritta GOTHIC_18_BOLD alla sua ultima riga di pixel (misurato)
#define SENT_HOLD_MS 500  // l'animazione "inviato" resta ferma un attimo alla fine
#define FLASH_MS 160      // puntatore giallo dopo un clic di SELECT
#define PERSIST_HELP 4    // aiuto già visto (la prima volta si apre da solo)

static GDrawCommandSequence *s_morph_seq, *s_sent_seq;
static bool s_shown_wifi, s_target_known;   // colore mostrato (cambia a fine foglio)
typedef enum { SHEET_NONE, SHEET_MODE, SHEET_HELP_OPEN, SHEET_HELP_CLOSE, SHEET_PLAYER } SheetKind;
static SheetKind s_sheet;
static uint64_t s_sheet_t0;
static bool s_help;
static bool s_morph_on, s_morph_to_tilt;
static uint64_t s_morph_t0;
static bool s_sent_on;
static uint64_t s_sent_t0;
static uint64_t s_flash_until;
static int16_t s_ball_x, s_ball_y;
static AppTimer *s_anim_timer;

static GColor color_byte(int i) { return (GColor){ .argb = (uint8_t)(s_colors >> (8 * i)) }; }
static GColor accent(bool wifi) { return color_byte(wifi ? 1 : 0); }
static GColor press_color(void) { return color_byte(2); }
static int lum(GColor c) { return 2 * c.r + 4 * c.g + c.b; }   // luminosita 0..21
static GColor s_fg = { .argb = GColorBlackARGB8 };   // colore di scritte e icone sullo sfondo attuale
static GColor fg_color(void) { return s_fg; }
// Titoli dell'aiuto (su bianco): il colore dello sfondo, scurito se troppo chiaro.
static GColor head_color(GColor c) {
  while (lum(c) > 10) {
    c.r = c.r ? c.r - 1 : 0;
    c.g = c.g ? c.g - 1 : 0;
    c.b = c.b ? c.b - 1 : 0;
  }
  return c;
}
static bool all_ok(void) { return s_conn_shown && s_touch_ok; }

static uint32_t seq_total(GDrawCommandSequence *s) {
  return s ? gdraw_command_sequence_get_total_duration(s) : 0;
}

static int32_t isqrt(int32_t v) {
  int32_t r = 0;
  while ((r + 1) * (r + 1) <= v) r++;
  return r;
}

// Pallina del tilt: segue l'inclinazione (stessa direzione del cursore),
// torna al centro mentre tocchi lo schermo. Ritorna true se si è mossa.
static bool ball_update(void) {
  int32_t tx = 0, ty = 0;
  if (s_tilt_on && !s_touching && !s_tilt_need_base) {
    tx = (s_tilt_x - s_base_x) / 10;
    ty = -(s_tilt_y - s_base_y) / 10;
    int32_t d2 = tx * tx + ty * ty;
    if (d2 > BALL_MAX * BALL_MAX) {
      int32_t d = isqrt(d2);
      tx = tx * BALL_MAX / d;
      ty = ty * BALL_MAX / d;
    }
  }
  int32_t nx = s_ball_x + (tx - s_ball_x) / 3, ny = s_ball_y + (ty - s_ball_y) / 3;
  if (nx == s_ball_x && tx != s_ball_x) nx += tx > s_ball_x ? 1 : -1;
  if (ny == s_ball_y && ty != s_ball_y) ny += ty > s_ball_y ? 1 : -1;
  bool moved = nx != s_ball_x || ny != s_ball_y;
  s_ball_x = nx;
  s_ball_y = ny;
  return moved;
}

static uint8_t *s_snap;   // copia della schermata nuova durante il foglio (200x228 byte)

static uint32_t sheet_ms(void) {
  if (s_sheet != SHEET_PLAYER) return SHEET_MS;
  return s_player ? SLIDE_IN + P_DELAY[P_ARROW] : SLIDE_OUT + M_DELAY[M_DEVICE];
}

static void sheet_done(void) {
  if (s_sheet == SHEET_MODE) s_shown_wifi = s_target_wifi;
  else if (s_sheet == SHEET_HELP_OPEN) s_help = true;
  s_sheet = SHEET_NONE;
  if (s_snap) {
    free(s_snap);
    s_snap = NULL;
  }
}

// Se non c'è memoria per la copia, il foglio salta direttamente alla fine.
static void sheet_start(SheetKind k) {
  if (!s_snap) s_snap = malloc(PBL_DISPLAY_WIDTH * PBL_DISPLAY_HEIGHT);
  s_sheet = k;
  s_sheet_t0 = 0;   // il tempo parte dal primo fotogramma disegnato, così non salta l'inizio
  anim_kick();
}

static void anim_tick(void *ctx) {
  s_anim_timer = NULL;
  uint64_t t = now_ms();
  bool dirty = false;
  if (s_sheet != SHEET_NONE) {
    dirty = true;
    if (s_sheet_t0 && t - s_sheet_t0 >= sheet_ms()) sheet_done();
  }
  if (s_morph_on) {
    dirty = true;
    if (t - s_morph_t0 >= seq_total(s_morph_seq)) s_morph_on = false;
  }
  if (s_sent_on) {
    dirty = true;
    if (t - s_sent_t0 >= seq_total(s_sent_seq) + SENT_HOLD_MS) s_sent_on = false;
  }
  if (s_flash_until && t >= s_flash_until) {
    s_flash_until = 0;
    dirty = true;
  }
  bool player = false;
  if (s_player && s_pact != A_NONE) {
    // Animazione dell'icona, poi solo l'attesa per togliere la scritta.
    player = true;
    if (t - s_pact_t0 < PLAYER_ANIM_MS + 2 * TICK_MS) dirty = true;
    if (t - s_pact_t0 >= PLAYER_MSG_MS) {
      s_pact = A_NONE;
      player = false;
      dirty = true;
    }
  }
  if (s_player && lift_moving()) player = dirty = true;
  if (ball_update()) dirty = true;
  if (dirty) redraw();
  if (s_sheet != SHEET_NONE || s_morph_on || s_sent_on || s_flash_until || player ||
      (!s_player && (s_tilt_on || s_ball_x || s_ball_y))) {
    s_anim_timer = app_timer_register(s_sheet == SHEET_PLAYER ? SLIDE_TICK_MS : TICK_MS, anim_tick, NULL);
  }
}

static void anim_kick(void) {
  if (!s_anim_timer) s_anim_timer = app_timer_register(TICK_MS, anim_tick, NULL);
  redraw();
}

static void ui_tilt_changed(void) {
  if (!s_morph_seq) return;
  uint64_t t = now_ms();
  uint32_t total = seq_total(s_morph_seq);
  if (s_morph_on) {
    // Cambio a metà animazione: si riparte dal punto in cui si era, all'indietro.
    uint32_t el = t - s_morph_t0;
    if (el > total) el = total;
    s_morph_t0 = t - (total - el);
  } else {
    s_morph_t0 = t;
  }
  s_morph_on = true;
  s_morph_to_tilt = s_tilt_on;
  anim_kick();
}

static void ui_target_changed(void) {
  if (s_player && s_target_wifi != s_shown_wifi) player_forget();   // altro dispositivo, altro brano
  if (!s_target_known || s_help || s_player || (s_sheet != SHEET_NONE && s_sheet != SHEET_MODE)) {
    s_shown_wifi = s_target_wifi;
    s_target_known = true;
    redraw();
    return;
  }
  if (s_sheet == SHEET_MODE) return;   // già in corso: alla fine mostra s_target_wifi
  if (s_target_wifi == s_shown_wifi) return;
  sheet_start(SHEET_MODE);
}

// BACK 2 volte: l'animazione parte subito, senza aspettare la risposta del
// telefono; se il telefono dice altro, quando arriva "target" si torna indietro.
static void ui_mode_pressed(void) {
  if (!s_target_known || s_sheet != SHEET_NONE || s_help) return;
  s_target_wifi = !s_target_wifi;
  ui_target_changed();
}

// Il player scorre dentro dal basso e torna giù (non mentre si muove un foglio).
static bool ui_player_ready(void) { return s_sheet == SHEET_NONE && !s_help; }
static void ui_player_changed(void) {
  s_sheet = SHEET_PLAYER;
  s_sheet_t0 = 0;
  anim_kick();
}

static void ui_sent(void) {
  if (!s_sent_seq) return;
  s_sent_on = true;
  s_sent_t0 = now_ms();
  anim_kick();
}

static void ui_flash(void) {
  s_flash_until = now_ms() + FLASH_MS;
  anim_kick();
}

static void help_open(void) {
  if (s_help || s_sheet == SHEET_HELP_OPEN) return;
  if (s_sheet == SHEET_MODE) s_shown_wifi = s_target_wifi;
  sheet_start(SHEET_HELP_OPEN);
}

static void help_close(void) {
  if (!s_help && s_sheet != SHEET_HELP_OPEN) return;
  s_help = false;
  persist_write_bool(PERSIST_HELP, true);
  sheet_start(SHEET_HELP_CLOSE);
}

static bool help_shown(void) {
  return s_help || s_sheet == SHEET_HELP_OPEN || s_sheet == SHEET_HELP_CLOSE;
}

// Con l'aiuto aperto (o mentre si apre/chiude) i tasti servono solo a
// chiuderlo: niente comandi al dispositivo. Il touch viene ignorato.
static bool help_eats(void) {
  if (s_help || s_sheet == SHEET_HELP_OPEN) {
    help_close();
    return true;
  }
  return s_sheet == SHEET_HELP_CLOSE;
}

// --- disegno

static GFont font(const char *key) { return fonts_get_system_font(key); }

static void draw_text(GContext *ctx, const char *s, const char *f, GRect r, GTextAlignment a) {
  graphics_draw_text(ctx, s, font(f), r, GTextOverflowModeWordWrap, a, NULL);
}

static int text_h(const char *s, const char *f, int w) {
  return graphics_text_layout_get_content_size(s, font(f), GRect(0, 0, w, 300),
                                               GTextOverflowModeWordWrap, GTextAlignmentLeft).h;
}

// Triangolo pieno centrato in (cx, cy): dir 0 = su, 1 = giu, 2 = sinistra, 3 = destra.
// n righe, largo 2n pixel (da cx - n a cx + n - 1, come il pallino).
static void draw_tri(GContext *ctx, int cx, int cy, int dir, int n) {
  for (int i = 0; i < n; i++) {
    int k = (dir == 0 || dir == 2) ? i : n - 1 - i;   // la punta verso dir
    if (dir >= 2) {
      int x = cx - n / 2 + i;
      graphics_draw_line(ctx, GPoint(x, cy - k - 1), GPoint(x, cy + k));
    } else {
      int y = cy - n / 2 + i;
      graphics_draw_line(ctx, GPoint(cx - k - 1, y), GPoint(cx + k, y));
    }
  }
}

// Spicchio d'arco da -45 a +45 gradi attorno alla verticale sopra (cx, cy).
static void draw_arc45(GContext *ctx, int cx, int cy, int r) {
  GRect b = GRect(cx - r, cy - r, 2 * r + 1, 2 * r + 1);
  graphics_draw_arc(ctx, b, GOvalScaleModeFitCircle, DEG_TO_TRIGANGLE(315), DEG_TO_TRIGANGLE(360));
  graphics_draw_arc(ctx, b, GOvalScaleModeFitCircle, 0, DEG_TO_TRIGANGLE(45));
}

// Piccola icona del dispositivo comandato (solo contorno), centrata in (cx, cy).
static void draw_device(GContext *ctx, int cx, int cy, bool wifi, GColor c) {
  graphics_context_set_stroke_color(ctx, c);
  graphics_context_set_fill_color(ctx, c);
  graphics_context_set_stroke_width(ctx, 2);
  if (wifi) {
    // vicino al bordo sinistro, centrato in altezza come il telefono
    graphics_context_set_stroke_width(ctx, 3);
    draw_arc45(ctx, cx + 1, cy + 8, 15);
    draw_arc45(ctx, cx + 1, cy + 8, 9);
    graphics_fill_circle(ctx, GPoint(cx + 1, cy + 6), 3);
  } else {
    graphics_draw_round_rect(ctx, GRect(cx - 6, cy - 11, 13, 22), 3);
    graphics_draw_line(ctx, GPoint(cx - 1, cy - 7), GPoint(cx + 1, cy - 7));
  }
  graphics_context_set_stroke_width(ctx, 1);
}

// Colori dei comandi di un fotogramma: forma principale (puntatore o piatto)
// e pallina. Il PDC è condiviso, quindi si reimpostano a ogni disegno.
static void paint_frame(GDrawCommandFrame *f, GColor stroke, GColor fill, bool hide_ball) {
  GDrawCommandList *l = gdraw_command_frame_get_command_list(f);
  uint32_t n = gdraw_command_list_get_num_commands(l);
  for (uint32_t i = 0; i < n; i++) {
    GDrawCommand *c = gdraw_command_list_get_command(l, i);
    if (i == 0) {
      gdraw_command_set_stroke_color(c, stroke);
      gdraw_command_set_fill_color(c, fill);
    } else {
      gdraw_command_set_fill_color(c, GColorBlack);
      gdraw_command_set_hidden(c, hide_ball);
    }
  }
}

static void draw_big_icon(GContext *ctx, int cx, int cy) {
  uint64_t t = now_ms();
  if (s_sent_on && s_sent_seq) {
    uint32_t el = t - s_sent_t0, total = seq_total(s_sent_seq);
    if (el >= total) el = total - 1;
    GDrawCommandFrame *f = gdraw_command_sequence_get_frame_by_elapsed(s_sent_seq, el);
    GSize sz = gdraw_command_sequence_get_bounds_size(s_sent_seq);
    if (f) gdraw_command_frame_draw(ctx, s_sent_seq, f, GPoint(cx - sz.w / 2, cy - sz.h / 2));
    return;
  }
  if (!s_morph_seq) return;
  GSize sz = gdraw_command_sequence_get_bounds_size(s_morph_seq);
  GPoint o = GPoint(cx - sz.w / 2, cy - sz.h / 2);
  GDrawCommandFrame *f;
  bool steady_tilt = false;
  if (s_morph_on) {
    uint32_t total = seq_total(s_morph_seq), el = t - s_morph_t0;
    if (el >= total) el = total - 1;
    if (!s_morph_to_tilt) el = total - 1 - el;
    f = gdraw_command_sequence_get_frame_by_elapsed(s_morph_seq, el);
  } else {
    uint32_t n = gdraw_command_sequence_get_num_frames(s_morph_seq);
    f = gdraw_command_sequence_get_frame_by_index(s_morph_seq, s_tilt_on ? n - 1 : 0);
    steady_tilt = s_tilt_on;
  }
  if (!f) return;
  // Col tilt acceso si colora solo per il clic (tasto o gesto).
  bool pressed = !s_morph_on && (s_flash_until || (s_touching && !s_tilt_on));
  paint_frame(f, GColorBlack,   // contorno del puntatore sempre nero
              pressed ? press_color() : GColorWhite, steady_tilt);
  gdraw_command_frame_draw(ctx, s_morph_seq, f, o);
  if (steady_tilt) {
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_circle(ctx, GPoint(cx + s_ball_x, cy + s_ball_y), 11);
  }
}

static const char *status_text(bool wifi) {
  if (s_dict_msg[0]) return s_dict_msg;
  if (!s_touch_ok) return TR("Touch non disponibile", "Touch unavailable");
  if (!s_conn_shown) return s_status[0] ? s_status : TR("Avvio...", "Starting...");
  return wifi ? TR("Dispositivo collegato", "Device connected") : TR("Telefono collegato", "Phone connected");
}


// Barra dei pulsanti, sopra a tutto. Con un dito sul touch SU/GIU scorrono di lato.
// Microfono bianco centrato in (cx, cy), alto 15 px: col dito appoggiato sul
// touch indica i tasti che avviano la dettatura.
static void draw_mic(GContext *ctx, int cx, int cy) {
  graphics_fill_rect(ctx, GRect(cx - 3, cy - 7, 7, 10), 3, GCornersAll);
  graphics_context_set_stroke_width(ctx, 2);
  graphics_draw_arc(ctx, GRect(cx - 6, cy - 6, 13, 12), GOvalScaleModeFitCircle,
                    DEG_TO_TRIGANGLE(95), DEG_TO_TRIGANGLE(265));
  graphics_context_set_stroke_width(ctx, 1);
  graphics_draw_line(ctx, GPoint(cx, cy + 6), GPoint(cx, cy + 7));
  graphics_draw_line(ctx, GPoint(cx - 3, cy + 7), GPoint(cx + 3, cy + 7));
}

static void draw_bar_bg(GContext *ctx, GRect b) {
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, GRect(b.size.w - BAR_W, 0, BAR_W, b.size.h), 0, GCornerNone);
}

static void draw_bar_icons(GContext *ctx, GRect b, int oy) {
  const int cw = b.size.w - BAR_W;
  graphics_context_set_stroke_width(ctx, 1);   // il PDC del puntatore lascia lo spessore cambiato
  graphics_context_set_stroke_color(ctx, GColorWhite);
  graphics_context_set_fill_color(ctx, GColorWhite);
  const bool side = s_touching && !s_dragging;
  const int bx = cw + BAR_W / 2;
  if (side && key_action(K_F_UP) == A_DICT) draw_mic(ctx, bx, Y_UP + oy);
  else draw_tri(ctx, bx, Y_UP + oy, side ? 2 : 0, BTN_N);
  if (side && key_action(K_F_SEL) == A_DICT) draw_mic(ctx, bx, Y_SEL + oy);
  else graphics_fill_rect(ctx, GRect(bx - DOT_D / 2, Y_SEL + oy - DOT_D / 2, DOT_D, DOT_D), DOT_D / 2, GCornersAll);
  if (side && key_action(K_F_DOWN) == A_DICT) draw_mic(ctx, bx, Y_DOWN + oy);
  else draw_tri(ctx, bx, Y_DOWN + oy, side ? 3 : 1, BTN_N);
}

static void draw_bar(GContext *ctx, GRect b) {
  draw_bar_bg(ctx, b);
  draw_bar_icons(ctx, b, 0);
}

// Sfondo del colore del dispositivo; sceglie anche il colore di scritte e icone.
static void draw_bg(GContext *ctx, GRect b, bool wifi) {
  const GColor bg = all_ok() ? accent(wifi) : GColorLightGray;
  // Testi e icone piccole (il contorno del puntatore resta nero): il colore scelto, o (automatico) bianco
  // sugli sfondi scuri e nero sugli altri.
  const uint8_t txt_byte = (uint8_t)(s_colors >> 24);
  s_fg = txt_byte ? (GColor){ .argb = txt_byte } : (lum(bg) < 9 ? GColorWhite : GColorBlack);
  graphics_context_set_fill_color(ctx, bg);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
}

static void draw_main_items(GContext *ctx, GRect b, bool wifi) {
  const int cw = b.size.w - BAR_W;
  draw_device(ctx, 18, Y_UP + s_oy_m[M_DEVICE], wifi, fg_color());
  draw_big_icon(ctx, cw / 2, ICON_CY + s_oy_m[M_ICON]);

  // Scritta di stato: la linea di base dell'ultima riga alla punta della freccia GIU.
  const char *txt = status_text(wifi);
  const int tw = cw - 12;
  const int one = text_h("A", FONT_KEY_GOTHIC_18_BOLD, tw), all = text_h(txt, FONT_KEY_GOTHIC_18_BOLD, tw);
  const int tip = Y_DOWN - BTN_N / 2 + BTN_N - 1 + s_oy_m[M_TEXT];
  graphics_context_set_text_color(ctx, fg_color());
  draw_text(ctx, txt, FONT_KEY_GOTHIC_18_BOLD, GRect(6, tip - STATUS_BASE - (all - one), tw, all + 4),
            GTextAlignmentCenter);
}

static void draw_main(GContext *ctx, GRect b, bool wifi) {
  draw_bg(ctx, b, wifi);
  draw_main_items(ctx, b, wifi);
  draw_bar(ctx, b);
}

// Foglio che si dispiega: la stessa animazione delle notifiche di PebbleOS
// ("SpiderStretchExpandToApp", 12 fotogrammi). I vertici vengono dai disegni
// ufficiali (design/pebble-ufficiali/pebbleos/modal_expand_to_app, schermo
// 144x168, in mezzi pixel). Dentro la forma si vede già la schermata nuova,
// fuori quella vecchia; il bordo è nero e spesso.
typedef struct { int16_t p[4][2]; uint8_t stroke; } SheetKey;
static const SheetKey SHEET_KEYS[] = {
  { { {145, 169}, {137, 174}, {156, 184}, {145, 169} }, 12 },   // 2: macchia
  { { {144, 168}, {129, 190}, {209, 252}, {144, 168} }, 14 },   // 3
  { { {144, 168}, { 56, 293}, {215, 260}, {144, 168} }, 8 },    // 4
  { { {142, 171}, { 47, 306}, {203, 249}, {142, 171} }, 8 },    // 5
  { { {141, 167}, { 44, 310}, {199, 244}, {141, 167} }, 8 },    // 6
  { { { 34,  42}, { 49, 284}, {199, 245}, {145, 167} }, 8 },    // 7
  { { {  1,   1}, { 49, 285}, {199, 245}, {153, 160} }, 8 },    // 8
  { { { -6,  -5}, { 49, 285}, {200, 246}, {282,   6} }, 4 },    // 9
  { { { -7,  -8}, { 47, 286}, {200, 246}, {296, -12} }, 4 },    // 10
  { { { -8,  -7}, { 41, 295}, {204, 249}, {294,  -7} }, 4 },    // 11
};
#define SHEET_FRAMES 12
#define SCR_PHONE 0
#define SCR_WIFI 1
#define SCR_HELP 2     // da qui in poi le schermate coprono anche la barra dei pulsanti
#define SCR_PLAYER 3

static void draw_help(GContext *ctx, GRect b);
static const char *act_name(int a);

// --- player: icone della barra (bianche, circa 16x16, centrate in cx, cy)

static void draw_skip(GContext *ctx, int cx, int cy, bool next) {
  draw_tri(ctx, next ? cx - 2 : cx + 2, cy, next ? 3 : 2, 8);
  graphics_fill_rect(ctx, GRect(next ? cx + 4 : cx - 7, cy - 8, 3, 16), 0, GCornerNone);
}
static void draw_dots(GContext *ctx, int cx, int cy) {
  for (int i = -1; i <= 1; i++) graphics_fill_rect(ctx, GRect(cx + 7 * i - 2, cy - 2, 4, 4), 1, GCornersAll);
}
static void draw_playpause(GContext *ctx, int cx, int cy) {
  if (s_tr_state == TR_PLAYING) {   // si sa cosa farà il tasto
    graphics_fill_rect(ctx, GRect(cx - 6, cy - 7, 4, 14), 0, GCornerNone);
    graphics_fill_rect(ctx, GRect(cx + 2, cy - 7, 4, 14), 0, GCornerNone);
    return;
  }
  if (s_tr_state == TR_PAUSED) {
    draw_tri(ctx, cx, cy, 3, 9);
    return;
  }
  draw_tri(ctx, cx - 5, cy, 3, 7);
  graphics_fill_rect(ctx, GRect(cx + 1, cy - 7, 3, 14), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(cx + 6, cy - 7, 3, 14), 0, GCornerNone);
}
static void draw_vol(GContext *ctx, int cx, int cy, bool up) {
  graphics_fill_rect(ctx, GRect(cx - 9, cy - 3, 4, 6), 0, GCornerNone);
  draw_tri(ctx, cx - 4, cy, 2, 7);
  graphics_fill_rect(ctx, GRect(cx + 2, cy - 1, 7, 2), 0, GCornerNone);
  if (up) graphics_fill_rect(ctx, GRect(cx + 5, cy - 4, 2, 8), 0, GCornerNone);
}

static void draw_player_bar_icons(GContext *ctx, GRect b, int oy) {
  const int cw = b.size.w - BAR_W, bx = cw + BAR_W / 2;
  graphics_context_set_stroke_width(ctx, 1);
  graphics_context_set_stroke_color(ctx, GColorWhite);
  graphics_context_set_fill_color(ctx, GColorWhite);
  if (s_pbar == PB_SKIP) {
    draw_skip(ctx, bx, Y_UP + oy, false);
    if (s_tr_state == TR_PAUSED) draw_playpause(ctx, bx, Y_SEL + oy);
    else draw_dots(ctx, bx, Y_SEL + oy);
    draw_skip(ctx, bx, Y_DOWN + oy, true);
  } else {
    draw_vol(ctx, bx, Y_UP + oy, true);
    draw_playpause(ctx, bx, Y_SEL + oy);
    draw_vol(ctx, bx, Y_DOWN + oy, false);
  }
}

// Icone grandi del player: bianche col bordo nero, spesso come quello del puntatore (puntatore_tilt.pdc).
#define ICON_STROKE 5

// Rimbalzo a ogni pressione, in millesimi: si rimpicciolisce, supera un po' la misura giusta e torna.
static int press_scale(void) {
  static const struct { int16_t ms, k; } STEP[] = { { 0, 1000 }, { 70, 800 }, { 190, 1090 }, { 300, 1000 } };
  const int64_t el = (int64_t)(now_ms() - s_pact_t0);
  if (s_pact == A_NONE) return 1000;
  for (int i = 1; i < (int)ARRAY_LENGTH(STEP); i++) {
    if (el < STEP[i].ms) {
      return STEP[i - 1].k + (STEP[i].k - STEP[i - 1].k) * ((int)el - STEP[i - 1].ms) / (STEP[i].ms - STEP[i - 1].ms);
    }
  }
  return 1000;
}

static int scaled(int v, int k) { return (v * k + (v < 0 ? -500 : 500)) / 1000; }

// Forma chiusa: punti rispetto al centro (cx, cy), grandezza k millesimi. Il bordo non cambia spessore.
static void draw_shape(GContext *ctx, const GPoint *src, int n, int cx, int cy, int k) {
  GPoint pts[6];
  for (int i = 0; i < n; i++) pts[i] = GPoint(cx + scaled(src[i].x, k), cy + scaled(src[i].y, k));
  GPathInfo info = { .num_points = n, .points = pts };
  GPath *p = gpath_create(&info);
  if (!p) return;
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_context_set_stroke_width(ctx, ICON_STROKE);
  gpath_draw_filled(ctx, p);
  gpath_draw_outline(ctx, p);
  gpath_destroy(p);
  graphics_context_set_stroke_width(ctx, 1);
}

// Altoparlante grande: due onde per alzare, una per abbassare.
static void draw_speaker(GContext *ctx, int cx, int cy, bool up, int k) {
  static const GPoint PTS[] = { { -44, -14 }, { -26, -14 }, { -2, -34 }, { -2, 34 }, { -26, 14 }, { -44, 14 } };
  draw_shape(ctx, PTS, 6, cx, cy, k);
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_context_set_stroke_width(ctx, ICON_STROKE);
  for (int i = 20; i <= (up ? 38 : 20); i += 18) {
    const int r = scaled(i, k);
    graphics_draw_arc(ctx, GRect(cx - r, cy - r, 2 * r + 1, 2 * r + 1), GOvalScaleModeFitCircle,
                      DEG_TO_TRIGANGLE(50), DEG_TO_TRIGANGLE(130));
  }
  graphics_context_set_stroke_width(ctx, 1);
}

static void draw_play(GContext *ctx, int cx, int cy, int k) {
  static const GPoint PTS[] = { { -20, -28 }, { 28, 0 }, { -20, 28 } };
  draw_shape(ctx, PTS, 3, cx, cy, k);
}

// Due barre bianche 12x52 con gli angoli morbidi e lo stesso bordo delle altre icone.
static void draw_pause(GContext *ctx, int cx, int cy, int k) {
  const int w = scaled(12, k), h = scaled(26, k), gap = scaled(9, k), b = ICON_STROKE;
  for (int i = 0; i < 2; i++) {
    const int x = i ? cx + gap : cx - gap - w;
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, GRect(x - b, cy - h - b, w + 2 * b, 2 * (h + b)), 6, GCornersAll);
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_rect(ctx, GRect(x, cy - h, w, 2 * h), 2, GCornersAll);
  }
}

static void player_time(char *buf, size_t size, int s) {
  if (s >= 3600) snprintf(buf, size, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  else snprintf(buf, size, "%d:%02d", s / 60, s % 60);
}

static void draw_line(GContext *ctx, const char *s, const char *f, GRect r, GTextAlignment a) {
  graphics_draw_text(ctx, s, font(f), r, GTextOverflowModeTrailingEllipsis, a, NULL);
}

static int slide_ease(int el, int delay, int dur);
static int seek_lift(void) {
  const uint64_t el = s_lift_t0 ? now_ms() - s_lift_t0 : LIFT_MS;
  const int p = LIFT_H * slide_ease(el > LIFT_MS ? LIFT_MS : (int)el, 0, LIFT_MS) / 1000;
  return s_pt == PT_SEEK ? p : LIFT_H - p;
}

// Titolo (al massimo due righe), artista, barra del tempo.
static void draw_track(GContext *ctx, int cw) {
  const int lift = seek_lift();
  const bool seek = s_pt == PT_SEEK;
  const int tw = cw - 12, pos = seek && !s_seek_off ? s_seek_pos : player_pos();
  const bool bar = pos >= 0 && s_tr_dur > 0;
  const char *const tf = FONT_KEY_GOTHIC_24_BOLD, *const af = FONT_KEY_GOTHIC_18;
  const int one = text_h("A", tf, tw), ah = s_tr_artist[0] ? text_h("A", af, tw) : 0;
  int th = text_h(s_tr_title, tf, tw);
  if (th > 2 * one) th = 2 * one;
  const int top = 100, h = (bar ? 184 : 216) - top;
  const int y = top + (h - th - ah) / 2 - 3 + s_oy_p[P_TITLE];
  graphics_context_set_text_color(ctx, fg_color());
  if (lift < 8) {   // la barra sollevata prende il posto di titolo e artista
    draw_line(ctx, s_tr_title, tf, GRect(6, y, tw, th + 4), GTextAlignmentCenter);
    if (ah) draw_line(ctx, s_tr_artist, af, GRect(6, y + th, tw, ah + 4), GTextAlignmentCenter);
  }
  if (!bar) return;
  const int bw = TIME_W, by = 190 + s_oy_p[P_TIME] - lift, big = seek ? 2 : 0;   // presa: barra più alta e pallino
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, GRect(TIME_X, by - big, bw, 10 + 2 * big), 5 + big, GCornersAll);
  const int fw = (int)((int64_t)(bw - 4) * pos / s_tr_dur);
  graphics_context_set_fill_color(ctx, press_color());
  if (fw > 0) graphics_fill_rect(ctx, GRect(TIME_X + 2, by + 2 - big, fw < 6 ? 6 : fw, 6 + 2 * big), 3 + big, GCornersAll);
  if (seek) {
    const GPoint knob = GPoint(TIME_X + 2 + fw, by + 5);
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_circle(ctx, knob, 11);
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_circle(ctx, knob, 7);
  }
  char buf[12];
  player_time(buf, sizeof(buf), pos);
  draw_line(ctx, buf, FONT_KEY_GOTHIC_14_BOLD, GRect(10, by + 9, bw / 2, 18), GTextAlignmentLeft);
  player_time(buf, sizeof(buf), s_tr_dur);
  draw_line(ctx, buf, FONT_KEY_GOTHIC_14_BOLD, GRect(10 + bw / 2, by + 9, bw / 2, 18), GTextAlignmentRight);
}

// Barra presa: al posto dell'icona, il punto in cui si arriverà e di quanto ci si sposta.
static void draw_seek(GContext *ctx, int cw) {
  char buf[24];
  const int pos = s_seek_off ? player_pos() : s_seek_pos;
  player_time(buf, sizeof(buf), pos);
  graphics_context_set_text_color(ctx, fg_color());
  draw_line(ctx, buf, pos >= 3600 ? FONT_KEY_LECO_32_BOLD_NUMBERS : FONT_KEY_LECO_38_BOLD_NUMBERS,
            GRect(0, 28, cw, 46), GTextAlignmentCenter);
  if (s_seek_off) {
    snprintf(buf, sizeof(buf), "%s", TR("Lascia: annulla", "Release: cancel"));
  } else {
    const int d = s_seek_pos - s_seek_from;
    char t[12];
    player_time(t, sizeof(t), d < 0 ? -d : d);
    snprintf(buf, sizeof(buf), "%s%s", d < 0 ? "-" : "+", t);
  }
  draw_line(ctx, buf, FONT_KEY_GOTHIC_18_BOLD, GRect(0, 72, cw, 24), GTextAlignmentCenter);
}

// Freccia in su, al posto dell'icona del dispositivo: toccandola si torna al mouse.
static void draw_up_arrow(GContext *ctx, int cx, int cy, GColor c) {
  graphics_context_set_stroke_color(ctx, c);
  graphics_context_set_stroke_width(ctx, 3);
  graphics_draw_line(ctx, GPoint(cx, cy - 8), GPoint(cx, cy + 8));
  graphics_draw_line(ctx, GPoint(cx, cy - 8), GPoint(cx - 7, cy - 1));
  graphics_draw_line(ctx, GPoint(cx, cy - 8), GPoint(cx + 7, cy - 1));
  graphics_context_set_stroke_width(ctx, 1);
}

static void draw_player_items(GContext *ctx, GRect b) {
  const int cw = b.size.w - BAR_W;
  char clock[10];
  clock_copy_time_string(clock, sizeof(clock));
  graphics_context_set_text_color(ctx, fg_color());
  draw_text(ctx, clock, FONT_KEY_GOTHIC_18_BOLD, GRect(0, s_oy_p[P_CLOCK], cw, 22), GTextAlignmentCenter);
  draw_up_arrow(ctx, 18, Y_UP + s_oy_p[P_ARROW], fg_color());

  const bool track = all_ok() && s_tr_title[0];
  const int cy = (track ? 63 : ICON_CY) + s_oy_p[P_ICON];   // col titolo l'icona sale
  const bool vol = s_pact == A_VUP || s_pact == A_VDOWN;
  if (s_pt == PT_SEEK) {
    draw_seek(ctx, cw);
  } else if (vol) {
    draw_speaker(ctx, cw / 2, cy, s_pact == A_VUP, press_scale());
  } else {
    // Cambio brano: l'icona esce da un lato e rientra dall'altro.
    int off = 0;
    const int32_t el = (int32_t)(now_ms() - s_pact_t0);
    if ((s_pact == A_NEXT || s_pact == A_PREV) && el < PLAYER_ANIM_MS) {
      const int32_t half = PLAYER_ANIM_MS / 2, far = cw / 2 + 60;
      if (el < half) off = -(far * el / half * el / half);
      else off = far * (PLAYER_ANIM_MS - el) / half * (PLAYER_ANIM_MS - el) / half;
      if (s_pact == A_PREV) off = -off;
    }
    if (s_tr_state == TR_PAUSED) draw_pause(ctx, cw / 2 + off, cy, press_scale());
    else draw_play(ctx, cw / 2 + off, cy, press_scale());
  }
  if (track) {
    draw_track(ctx, cw);
    return;
  }

  const char *txt = !all_ok() ? status_text(s_shown_wifi) : s_pact == A_NONE ? TR("Player", "Music") : act_name(s_pact);
  const int tw = cw - 12;
  const int one = text_h("A", FONT_KEY_GOTHIC_18_BOLD, tw), all = text_h(txt, FONT_KEY_GOTHIC_18_BOLD, tw);
  const int tip = Y_DOWN - BTN_N / 2 + BTN_N - 1 + s_oy_p[P_TITLE];
  graphics_context_set_text_color(ctx, fg_color());
  draw_text(ctx, txt, FONT_KEY_GOTHIC_18_BOLD, GRect(6, tip - STATUS_BASE - (all - one), tw, all + 4),
            GTextAlignmentCenter);
}

static void draw_player(GContext *ctx, GRect b) {
  draw_bg(ctx, b, s_shown_wifi);
  draw_player_items(ctx, b);
  draw_bar_bg(ctx, b);
  draw_player_bar_icons(ctx, b, 0);
}

// Punto raggiunto da 0 a 1000: parte veloce, supera di poco l'arrivo e ci torna.
static int slide_ease(int el, int delay, int dur) {
  const int t = el - delay;
  if (t <= 0) return 0;
  if (t >= dur) return 1000;
  const int u = t * 1000 / dur - 1000, u2 = u * u / 1000, u3 = u2 * u / 1000;
  return 1000 + ((1000 + SLIDE_BACK) * u3 + SLIDE_BACK * u2) / 1000;
}

// Il mouse sta sopra e il player sotto, come su un foglio lungo: lo sfondo è lo stesso e
// scorrono solo gli elementi. Quelli che escono vanno insieme, quelli che entrano sono sfalsati.
static void draw_slide(GContext *ctx, GRect b, int el) {
  const int h = b.size.h, dur = s_player ? SLIDE_IN : SLIDE_OUT, all = slide_ease(el, 0, dur);
  for (int i = 0; i < P_COUNT; i++) {
    s_oy_p[i] = s_player ? h - h * slide_ease(el, P_DELAY[i], dur) / 1000 : h * all / 1000;
  }
  for (int i = 0; i < M_COUNT; i++) {
    s_oy_m[i] = s_player ? -h * all / 1000 : -h + h * slide_ease(el, M_DELAY[i], dur) / 1000;
  }
  draw_bg(ctx, b, s_shown_wifi);
  if (all < 1000) {   // la schermata che esce
    if (s_player) draw_main_items(ctx, b, s_shown_wifi);
    else draw_player_items(ctx, b);
  }
  if (s_player) draw_player_items(ctx, b);
  else draw_main_items(ctx, b, s_shown_wifi);
  draw_bar_bg(ctx, b);
  draw_player_bar_icons(ctx, b, s_oy_p[P_BAR]);
  draw_bar_icons(ctx, b, s_oy_m[M_BAR]);
  memset(s_oy_p, 0, sizeof(s_oy_p));
  memset(s_oy_m, 0, sizeof(s_oy_m));
}

static void draw_screen(GContext *ctx, GRect b, int scr) {
  if (scr == SCR_HELP) draw_help(ctx, b);
  else if (scr == SCR_PLAYER) draw_player(ctx, b);
  else draw_main(ctx, b, scr == SCR_WIFI);
}

static bool snap_frame(GContext *ctx, GRect b, bool save) {
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  if (!fb) return false;
  for (int y = 0; y < b.size.h; y++) {
    GBitmapDataRowInfo ri = gbitmap_get_data_row_info(fb, y);
    if (save) memcpy(s_snap + y * b.size.w, ri.data, b.size.w);
  }
  graphics_release_frame_buffer(ctx, fb);
  return true;
}

// Copia nel framebuffer, dalla schermata salvata, i pixel dentro il poligono.
static void paste_inside(GContext *ctx, GRect b, const GPoint *pt) {
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  if (!fb) return;
  const int w = b.size.w;
  for (int y = 0; y < b.size.h; y++) {
    int32_t yc = y * 16 + 8, xs[4];
    int n = 0;
    for (int i = 0; i < 4; i++) {
      GPoint a = pt[i], c = pt[(i + 1) % 4];
      int32_t ay = a.y * 16, cy = c.y * 16;
      if ((ay <= yc && yc < cy) || (cy <= yc && yc < ay)) {
        xs[n++] = (a.x * 16 + (yc - ay) * (c.x - a.x) * 16 / (cy - ay)) / 16;
      }
    }
    for (int i = 1; i < n; i++) {   // ordina (al massimo 4 valori)
      for (int j = i; j > 0 && xs[j - 1] > xs[j]; j--) { int32_t t = xs[j]; xs[j] = xs[j - 1]; xs[j - 1] = t; }
    }
    GBitmapDataRowInfo ri = gbitmap_get_data_row_info(fb, y);
    for (int i = 0; i + 1 < n; i += 2) {
      int x0 = xs[i] < 0 ? 0 : xs[i], x1 = xs[i + 1] > w ? w : xs[i + 1];
      if (x1 > x0) memcpy(ri.data + x0, s_snap + y * w + x0, x1 - x0);
    }
  }
  graphics_release_frame_buffer(ctx, fb);
}

// Disegna il fotogramma f (0..11) del passaggio dalla schermata out a quella in.
static void draw_sheet(GContext *ctx, GRect b, int f, int in, int out) {
  const int w = b.size.w, h = b.size.h;
  if (f >= SHEET_FRAMES - 1 || !s_snap) {
    draw_screen(ctx, b, in);
    return;
  }
  if (f >= 2) {
    draw_screen(ctx, b, in);
    snap_frame(ctx, b, true);
  }
  draw_screen(ctx, b, out);
  if (f == 0) {   // 1: punto nero al centro
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_circle(ctx, GPoint(w / 2, h / 2), 9);
    if (in < SCR_HELP) draw_bar(ctx, b);
    return;
  }
  const SheetKey *k = &SHEET_KEYS[f - 1];
  static GPoint pts[4];
  for (int i = 0; i < 4; i++) {
    pts[i] = GPoint(k->p[i][0] * w / 288, k->p[i][1] * h / 336);
  }
  if (f >= 2) paste_inside(ctx, b, pts);
  GPathInfo info = { .num_points = 4, .points = pts };
  GPath *path = gpath_create(&info);
  graphics_context_set_stroke_color(ctx, GColorBlack);
  if (f == 1) {
    graphics_context_set_fill_color(ctx, GColorBlack);
    gpath_draw_filled(ctx, path);
  }
  graphics_context_set_stroke_width(ctx, k->stroke * w / 144);
  gpath_draw_outline(ctx, path);
  graphics_context_set_stroke_width(ctx, 1);
  gpath_destroy(path);
  if (in < SCR_HELP) draw_bar(ctx, b);   // aiuto e player coprono la barra
}

// Nomi brevi delle azioni per l'aiuto.
static const char *act_name(int a) {
  switch (a) {
    case A_TAP:     return TR("clic", "click");
    case A_LONG:    return TR("press. lunga", "long press");
    case A_BACK:    return TR("indietro", "back");
    case A_HOME:    return "Home";
    case A_RECENTS: return TR("recenti", "recents");
    case A_SUP:     return TR("scorri su", "scroll up");
    case A_SDOWN:   return TR("scorri gi\xc3\xb9", "scroll down");
    case A_SLEFT:   return TR("a sinistra", "scroll left");
    case A_SRIGHT:  return TR("a destra", "scroll right");
    case A_TILT:    return "tilt";
    case A_MODE:    return TR("cambia dispositivo", "switch device");
    case A_DICT:    return TR("detta", "dictate");
    case A_HELP:    return TR("aiuto", "help");
    case A_CLOSE:   return TR("chiudi app", "close app");
    case A_PLAY:    return TR("play/pausa", "play/pause");
    case A_NEXT:    return TR("successivo", "next track");
    case A_PREV:    return TR("precedente", "previous track");
    case A_VUP:     return "volume +";
    case A_VDOWN:   return "volume -";
    case A_PLAYER:  return TR("player", "music");
    default:        return "";
  }
}

#define HELP_ROWS 18
#define HELP_LEN 64
static char s_help_txt[HELP_ROWS][HELP_LEN];
static const char *s_help_rows[HELP_ROWS + 1];
static int s_help_n;

static void help_row(const char *s) {
  if (s_help_n >= HELP_ROWS) return;
  strncpy(s_help_txt[s_help_n], s, HELP_LEN - 1);
  s_help_txt[s_help_n][HELP_LEN - 1] = '\0';
  s_help_rows[s_help_n] = s_help_txt[s_help_n];
  s_help_n++;
}

// Aggiunge "[pre]azione" a [buf] (separata da " · "), se l'azione c'è.
static void help_part(char *buf, const char *pre, int a) {
  if (a == A_NONE) return;
  size_t n = strlen(buf);
  if (n && buf[n - 1] != ' ') strncat(buf, " \xc2\xb7 ", HELP_LEN - 1 - strlen(buf));
  strncat(buf, pre, HELP_LEN - 1 - strlen(buf));
  strncat(buf, act_name(a), HELP_LEN - 1 - strlen(buf));
}

// "Etichetta: a · b": la riga si aggiunge solo se c'è almeno un'azione.
static void help_pair(const char *label, const char *pre1, int a1, const char *pre2, int a2) {
  if (a1 == A_NONE && a2 == A_NONE) return;
  char buf[HELP_LEN];
  snprintf(buf, sizeof(buf), "%s: ", label);
  help_part(buf, pre1, a1);
  help_part(buf, pre2, a2);
  help_row(buf);
}

// Righe dell'aiuto secondo le azioni scelte per i tasti.
static void help_build(void) {
  s_help_n = 0;
  char buf[HELP_LEN];
  help_row("#Touch");
  help_row(TR("Scorri: muovi il cursore", "Slide: move the cursor"));
  snprintf(buf, sizeof(buf), "%s", TR("Tocca: clic", "Touch: click"));
  help_part(buf, TR("3 tocchi: ", "3 taps: "), key_action(K_TAP3));
  help_row(buf);
  help_row(TR("Tieni e solleva: pressione lunga", "Hold and lift: long press"));
  help_row(TR("Tieni e scorri: trascina", "Hold and slide: drag"));
  help_row(TR("#Tasti", "#Buttons"));
  const int up = key_action(K_UP), dn = key_action(K_DOWN);
  if (up == A_SUP && dn == A_SDOWN) help_row(TR("SU/GI\xc3\x99: scorri", "UP/DOWN: scroll"));
  else help_pair(TR("SU", "UP"), "", up, TR("GI\xc3\x99: ", "DOWN: "), dn);
  const int fup = key_action(K_F_UP), fdn = key_action(K_F_DOWN);
  if (fup == A_SLEFT && fdn == A_SRIGHT) help_row(TR("Dito + SU/GI\xc3\x99: di lato", "Finger + UP/DOWN: sideways"));
  else help_pair(TR("Dito + SU", "Finger + UP"), "", fup, TR("GI\xc3\x99: ", "DOWN: "), fdn);
  snprintf(buf, sizeof(buf), "%s", TR("Centrale: ", "Middle: "));
  help_part(buf, "", key_action(K_SEL));
  help_part(buf, "2x ", key_action(K_SEL2));
  help_part(buf, "3x ", key_action(K_SEL3));
  if (buf[strlen(buf) - 1] != ' ') help_row(buf);
  help_pair(TR("Centrale tenuto", "Hold middle"), "", key_action(K_SEL_HOLD), "", A_NONE);
  const int bk = key_action(K_BACK), bk2 = key_action(K_BACK2);
  if (bk == A_BACK) help_pair(TR("Indietro 2x", "Back 2x"), "", bk2, "", A_NONE);
  else help_pair(TR("Indietro", "Back"), "", bk, "2x ", bk2);
  help_pair(TR("Dito + Indietro", "Finger + Back"), "", key_action(K_F_BACK), "", A_NONE);
  help_pair(TR("Dito + Centrale", "Finger + Middle"), "", key_action(K_F_SEL), "", A_NONE);
  help_row(TR("Indietro tenuto: esci", "Hold Back: exit"));
  help_pair(TR("Palmo sullo schermo", "Palm on the screen"), "", palm_action(), "", A_NONE);
  if (key_action(K_UPDOWN) == A_HELP)
    help_row(TR("SU+GI\xc3\x99: aiuto \xc2\xb7 un tasto lo chiude", "UP+DOWN: help \xc2\xb7 any key closes"));
  else
    help_pair(TR("SU+GI\xc3\x99", "UP+DOWN"), "", key_action(K_UPDOWN), "", A_NONE);
  s_help_rows[s_help_n] = NULL;
}

static void draw_help(GContext *ctx, GRect b) {
  const int w = b.size.w;
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorBlack);
  help_build();
  const char *const *rows = s_help_rows;
  // Prima si misura tutto, poi si centra in altezza (se non ci sta, righe più strette).
  int total = 0, gap = 2;
  for (int pass = 0; pass < 2; pass++) {
    total = 0;
    for (int i = 0; rows[i]; i++) {
      const bool head = rows[i][0] == '#';
      const char *f = head ? FONT_KEY_GOTHIC_14_BOLD : FONT_KEY_GOTHIC_14;
      total += text_h(head ? rows[i] + 1 : rows[i], f, w - 12) + (head ? 0 : gap);
    }
    if (total <= b.size.h - 4) break;
    gap = 0;
  }
  int y = (b.size.h - total) / 2 - HELP_TOP;
  if (y < -HELP_TOP) y = -HELP_TOP;
  const GColor hc = head_color(accent(s_target_wifi));
  for (int i = 0; rows[i]; i++) {
    const bool head = rows[i][0] == '#';
    const char *s = head ? rows[i] + 1 : rows[i];
    const char *f = head ? FONT_KEY_GOTHIC_14_BOLD : FONT_KEY_GOTHIC_14;
    graphics_context_set_text_color(ctx, head ? hc : GColorBlack);
    int th = text_h(s, f, w - 12);
    draw_text(ctx, s, f, GRect(6, y, w - 12, th + 4), GTextAlignmentLeft);
    y += th + (head ? 0 : gap);
  }
}

static void canvas_update(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  if (s_help && s_sheet == SHEET_NONE) {
    draw_help(ctx, b);
    return;
  }
  const int main_scr = s_shown_wifi ? SCR_WIFI : SCR_PHONE;
  if (s_sheet == SHEET_NONE) {
    draw_screen(ctx, b, s_player ? SCR_PLAYER : main_scr);
    return;
  }
  if (!s_sheet_t0) s_sheet_t0 = now_ms();
  if (s_sheet == SHEET_PLAYER) {
    draw_slide(ctx, b, (int)(now_ms() - s_sheet_t0));
    return;
  }
  int f = (int)((now_ms() - s_sheet_t0) * SHEET_FRAMES / SHEET_MS);
  if (f > SHEET_FRAMES - 1) f = SHEET_FRAMES - 1;
  if (s_sheet == SHEET_MODE) {
    // Il Wi-Fi è un livello sopra il telefono: verso il Wi-Fi il foglio si apre
    // (come l'aiuto), tornando al telefono si richiude.
    if (s_target_wifi) draw_sheet(ctx, b, f, SCR_WIFI, SCR_PHONE);
    else draw_sheet(ctx, b, SHEET_FRAMES - 1 - f, SCR_WIFI, SCR_PHONE);
  } else if (s_sheet == SHEET_HELP_OPEN) {
    draw_sheet(ctx, b, f, SCR_HELP, main_scr);
  } else {   // chiusura dell'aiuto: lo stesso foglio all'indietro
    draw_sheet(ctx, b, SHEET_FRAMES - 1 - f, SCR_HELP, main_scr);
  }
}

static void window_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  window_set_background_color(w, GColorWhite);
  s_canvas = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_canvas, canvas_update);
  layer_add_child(root, s_canvas);
}

static void window_unload(Window *w) {
  layer_destroy(s_canvas);
  s_canvas = NULL;
}

static void init(void) {
  // Lingua: quella detta dal telefono l'ultima volta; la prima volta quella dell'orologio.
  if (persist_exists(PERSIST_COLORS)) s_colors = (uint32_t)persist_read_int(PERSIST_COLORS);
  if (persist_exists(PERSIST_LANG)) s_en = persist_read_bool(PERSIST_LANG);
  else s_en = strncmp(i18n_get_system_locale(), "it", 2) != 0;
  s_fast = persist_exists(PERSIST_FAST) ? persist_read_bool(PERSIST_FAST) : true;
  s_vibe = persist_exists(PERSIST_VIBE) ? persist_read_bool(PERSIST_VIBE) : true;
  if (persist_exists(PERSIST_KEYS)) {
    char k[K_COUNT + 2];
    persist_read_string(PERSIST_KEYS, k, sizeof(k));
    if (keys_valid(k)) strcpy(s_keys, k);
  }
  if (persist_exists(PERSIST_GEST)) {
    char g[G_LEN + 2];
    persist_read_string(PERSIST_GEST, g, sizeof(g));
    if (gest_valid(g)) strcpy(s_gest, g);
  }
  apply_fast();
  app_message_register_inbox_received(inbox_received);
  app_message_register_outbox_sent(outbox_sent);
  app_message_register_outbox_failed(outbox_failed);
  app_message_open(256, 640);   // stato + colori + tasti

  s_morph_seq = gdraw_command_sequence_create_with_resource(RESOURCE_ID_PUNTATORE_TILT);
  s_sent_seq = gdraw_command_sequence_create_with_resource(RESOURCE_ID_SENT_SEQUENCE);

  s_window = window_create();
  window_set_click_config_provider(s_window, click_config);
  window_set_window_handlers(s_window, (WindowHandlers) {
    .load = window_load,
    .unload = window_unload,
  });
  window_stack_push(s_window, true);


  s_touch_ok = touch_service_is_enabled();
  if (s_touch_ok) {
    touch_service_subscribe(touch_handler, NULL);
    backlight_service_subscribe(light_changed);
  }
  redraw();
  accel_update();
  if (!persist_exists(PERSIST_HELP)) help_open();   // la prima volta si mostra l'aiuto

  app_timer_register(SEND_INTERVAL_MS, send_timer_cb, NULL);
}

static void deinit(void) {
  if (s_touch_ok) touch_service_unsubscribe();
  if (s_accel_rate) accel_data_service_unsubscribe();
  if (s_dict) dictation_session_destroy(s_dict);
  window_destroy(s_window);
  if (s_morph_seq) gdraw_command_sequence_destroy(s_morph_seq);
  if (s_sent_seq) gdraw_command_sequence_destroy(s_sent_seq);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}

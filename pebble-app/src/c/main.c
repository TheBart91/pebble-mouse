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
//           SELECT 3 volte = accende/spegne l'inclinazione: il cursore si muove
//           inclinando il polso, come una pallina (fermo mentre tocchi lo schermo),
//           BACK = "indietro" di Android, BACK tenuto premuto = esci dall'app
//           (senza mandare "indietro" al telefono),
//           BACK 2 volte = cambia dispositivo (cursore sul telefono / via Wi-Fi),
//           SU+GIU insieme = aiuto (si apre da solo la prima volta).
//
// I comandi vanno alla parte JS sul telefono (src/pkjs/index.js) via AppMessage.

#include <pebble.h>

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
  char dir[6];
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
       A_TILT, A_MODE, A_DICT, A_HELP, A_CLOSE, A_COUNT };
enum { K_UP, K_DOWN, K_F_UP, K_F_DOWN, K_SEL, K_SEL2, K_SEL3, K_SEL_HOLD, K_BACK, K_BACK2,
       K_TAP3, K_F_BACK, K_F_SEL, K_UPDOWN, K_COUNT };
// Di base: Dito + Centrale = dettatura, 3 tocchi = niente (tre clic), SU+GIU = aiuto.
#define DEFAULT_KEYS "ghijbfkedlaamn"
#define PERSIST_KEYS 7
static char s_keys[K_COUNT + 1] = DEFAULT_KEYS;
static int key_action(int k) { return s_keys[k] - 'a'; }
static bool keys_valid(const char *s) {
  if (strlen(s) != K_COUNT) return false;
  for (int i = 0; i < K_COUNT; i++) if (s[i] < 'a' || s[i] >= 'a' + A_COUNT) return false;
  return true;
}
static void keys_changed(void);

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

static void accel_handler(AccelData *data, uint32_t n) {
  if (n == 0 || data[n - 1].did_vibrate) return;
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
  if (!s_tilt_on || s_tilt_need_base || s_touching) {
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

static void tilt_set(bool on) {
  if (on == s_tilt_on) return;
  s_tilt_on = on;
  if (on) {
    s_tilt_need_base = true;   // la posizione attuale del polso è il "fermo"
    accel_data_service_subscribe(1, accel_handler);
    accel_service_set_sampling_rate(ACCEL_SAMPLING_25HZ);
    static const uint32_t segs[] = { 60, 80, 60 };
    VibePattern pat = { .durations = segs, .num_segments = 3 };
    if (s_vibe) vibes_enqueue_custom_pattern(pat);
  } else {
    accel_data_service_unsubscribe();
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

static uint64_t now_ms(void) {
  time_t sec;
  uint16_t ms;
  time_ms(&sec, &ms);
  return (uint64_t)sec * 1000 + ms;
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

static bool is_scroll(int a) { return a >= A_SUP && a <= A_SRIGHT; }

// Esegue l'azione scelta nelle impostazioni per un tasto o un gesto.
// [button] = viene da un tasto (il clic fa lampeggiare il puntatore).
static void do_action(int a, bool button) {
  static const char *const dirs[] = { "up", "down", "left", "right" };
  switch (a) {
    case A_TAP:     if (button) ui_flash(); enqueue("tap", NULL); break;
    case A_LONG:    enqueue("long", NULL); break;
    case A_BACK:    enqueue("back", NULL); break;
    case A_HOME:    enqueue("home", NULL); break;
    case A_RECENTS: enqueue("recents", NULL); break;
    case A_SUP: case A_SDOWN: case A_SLEFT: case A_SRIGHT:
      enqueue("scroll", dirs[a - A_SUP]);
      break;
    case A_TILT:    tilt_set(!s_tilt_on); break;
    case A_MODE:
      // Cambia dispositivo (telefono / Via Wi-Fi): lo fa la parte JS sul telefono.
      if (s_vibe) vibes_short_pulse();
      ui_mode_pressed();
      enqueue("mode", NULL);
      break;
    case A_DICT:    start_dictation(); break;
    case A_HELP:    if (!help_shown()) help_open(); break;
    case A_CLOSE:   window_stack_pop_all(true); break;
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

static void touch_handler(const TouchEvent *e, void *ctx) {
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
  if (st != DictationSessionStatusSuccess) {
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
// Tenendo premuto il tasto si ripete solo lo scroll.
static void updown_click(ClickRecognizerRef r, bool up) {
  if (s_combo || help_eats()) return;
  const bool finger = finger_on();
  const int a = key_action(finger ? (up ? K_F_UP : K_F_DOWN) : (up ? K_UP : K_DOWN));
  if (click_recognizer_is_repeating(r) && !is_scroll(a)) return;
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
static void up_raw_down(ClickRecognizerRef r, void *ctx) { s_up_held = true; combo_check(); }
static void down_raw_down(ClickRecognizerRef r, void *ctx) { s_down_held = true; combo_check(); }
static void up_raw_up(ClickRecognizerRef r, void *ctx) {
  s_up_held = false;
  if (!s_down_held) s_combo = false;
}
static void down_raw_up(ClickRecognizerRef r, void *ctx) {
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
  do_action(s_back_action, true);
}
static void back_later(int a) {
  s_back_action = a;
  s_back_timer = app_timer_register(BACK_DELAY_MS, back_send_cb, NULL);
}

// Secondo clic mentre il primo è ancora in attesa = doppio BACK (di base cambia
// dispositivo). Se al doppio non è data un'azione, i due clic valgono come due singoli.
static void back_click(ClickRecognizerRef r, void *ctx) {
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
  window_raw_click_subscribe(BUTTON_ID_UP, up_raw_down, up_raw_up, NULL);
  window_raw_click_subscribe(BUTTON_ID_DOWN, down_raw_down, down_raw_up, NULL);
}

// Nuove azioni dei tasti: si rifà la configurazione dei clic (il doppio/triplo
// clic di SELECT dipende dalle scelte) e si ridisegna l'aiuto.
static void keys_changed(void) {
  if (s_window) window_set_click_config_provider(s_window, click_config);
  redraw();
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
#define BTN_N 8           // frecce della barra: 8 righe, larghe 16 px
#define DOT_D 14          // pallino centrale: 14 px
#define HELP_TOP 2        // spazio vuoto sopra le lettere GOTHIC_14 (per centrare l'aiuto)
#define STATUS_BASE 17    // dall'alto della scritta GOTHIC_18_BOLD alla sua ultima riga di pixel (misurato)
#define SENT_HOLD_MS 500  // l'animazione "inviato" resta ferma un attimo alla fine
#define FLASH_MS 160      // puntatore giallo dopo un clic di SELECT
#define PERSIST_HELP 4    // aiuto già visto (la prima volta si apre da solo)

static GDrawCommandSequence *s_morph_seq, *s_sent_seq;
static bool s_shown_wifi, s_target_known;   // colore mostrato (cambia a fine foglio)
typedef enum { SHEET_NONE, SHEET_MODE, SHEET_HELP_OPEN, SHEET_HELP_CLOSE } SheetKind;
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
    if (s_sheet_t0 && t - s_sheet_t0 >= SHEET_MS) sheet_done();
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
  if (ball_update()) dirty = true;
  if (dirty) redraw();
  if (s_sheet != SHEET_NONE || s_morph_on || s_sent_on || s_flash_until || s_tilt_on || s_ball_x || s_ball_y) {
    s_anim_timer = app_timer_register(TICK_MS, anim_tick, NULL);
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
  if (!s_target_known || s_help || s_sheet == SHEET_HELP_OPEN || s_sheet == SHEET_HELP_CLOSE) {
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
  bool pressed = !s_tilt_on && !s_morph_on && (s_touching || s_flash_until);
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

static void draw_bar(GContext *ctx, GRect b) {
  const int w = b.size.w, h = b.size.h, cw = w - BAR_W;
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, GRect(cw, 0, BAR_W, h), 0, GCornerNone);
  graphics_context_set_stroke_width(ctx, 1);   // il PDC del puntatore lascia lo spessore cambiato
  graphics_context_set_stroke_color(ctx, GColorWhite);
  graphics_context_set_fill_color(ctx, GColorWhite);
  const bool side = s_touching && !s_dragging;
  const int bx = cw + BAR_W / 2;
  if (side && key_action(K_F_UP) == A_DICT) draw_mic(ctx, bx, Y_UP);
  else draw_tri(ctx, bx, Y_UP, side ? 2 : 0, BTN_N);
  if (side && key_action(K_F_SEL) == A_DICT) draw_mic(ctx, bx, Y_SEL);
  else graphics_fill_rect(ctx, GRect(bx - DOT_D / 2, Y_SEL - DOT_D / 2, DOT_D, DOT_D), DOT_D / 2, GCornersAll);
  if (side && key_action(K_F_DOWN) == A_DICT) draw_mic(ctx, bx, Y_DOWN);
  else draw_tri(ctx, bx, Y_DOWN, side ? 3 : 1, BTN_N);
}

static void draw_main(GContext *ctx, GRect b, bool wifi) {
  const int w = b.size.w, cw = w - BAR_W;
  const GColor bg = all_ok() ? accent(wifi) : GColorLightGray;
  // Testi e icone piccole (il contorno del puntatore resta nero): il colore scelto, o (automatico) bianco
  // sugli sfondi scuri e nero sugli altri.
  const uint8_t txt_byte = (uint8_t)(s_colors >> 24);
  s_fg = txt_byte ? (GColor){ .argb = txt_byte } : (lum(bg) < 9 ? GColorWhite : GColorBlack);
  graphics_context_set_fill_color(ctx, bg);
  graphics_fill_rect(ctx, b, 0, GCornerNone);

  draw_device(ctx, 18, Y_UP, wifi, fg_color());
  draw_big_icon(ctx, cw / 2, ICON_CY);

  // Scritta di stato: la linea di base dell'ultima riga alla punta della freccia GIU.
  const char *txt = status_text(wifi);
  const int tw = cw - 12;
  const int one = text_h("A", FONT_KEY_GOTHIC_18_BOLD, tw), all = text_h(txt, FONT_KEY_GOTHIC_18_BOLD, tw);
  const int tip = Y_DOWN - BTN_N / 2 + BTN_N - 1;
  graphics_context_set_text_color(ctx, fg_color());
  draw_text(ctx, txt, FONT_KEY_GOTHIC_18_BOLD, GRect(6, tip - STATUS_BASE - (all - one), tw, all + 4),
            GTextAlignmentCenter);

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
#define SCR_HELP 2

static void draw_help(GContext *ctx, GRect b);

static void draw_screen(GContext *ctx, GRect b, int scr) {
  if (scr == SCR_HELP) draw_help(ctx, b);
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
    if (in != SCR_HELP) draw_bar(ctx, b);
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
  if (in != SCR_HELP) draw_bar(ctx, b);   // solo l'aiuto copre la barra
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
    draw_screen(ctx, b, main_scr);
    return;
  }
  if (!s_sheet_t0) s_sheet_t0 = now_ms();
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
  }
  redraw();
  if (!persist_exists(PERSIST_HELP)) help_open();   // la prima volta si mostra l'aiuto

  app_timer_register(SEND_INTERVAL_MS, send_timer_cb, NULL);
}

static void deinit(void) {
  if (s_touch_ok) touch_service_unsubscribe();
  if (s_tilt_on) accel_data_service_unsubscribe();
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

// Pebble Mouse - app per Pebble Time 2 (emery).
//
// Touch: trascinamento = muovi cursore, tap = click,
//        3 tap di fila = dettatura (il testo va nel campo attivo del dispositivo),
//        tieni fermo ~0,4 s (vibra) e poi solleva = pressione lunga,
//        tieni fermo ~0,4 s (vibra) e poi trascina = tieni premuto e trascina.
// Pulsanti: SU/GIU = scroll in alto/in basso (continuo se tenuti premuti);
//           con un dito appoggiato sul touch = scroll a sinistra/destra,
//           SELECT = click, SELECT doppio = app recenti, SELECT lungo = Home,
//           SELECT 3 volte = cambia modalità (cursore sul telefono / via Wi-Fi),
//           BACK = "indietro" di Android, BACK tenuto premuto = esci dall'app
//           (senza mandare "indietro" al telefono),
//           BACK 2 volte = accende/spegne l'inclinazione: il cursore si muove
//           inclinando il polso, come una pallina (fermo mentre tocchi lo schermo).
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
static bool s_en;            // testi in inglese (lingua del telefono, chiave "lang")
#define TR(it, en) (s_en ? (en) : (it))
#define PERSIST_LANG 3
static bool s_target_wifi;   // dispositivo comandato: via Wi-Fi (true) o telefono
static bool s_theme_dark;      // tema scuro (salvato sull orologio)
#define PERSIST_THEME 1
#define PERSIST_FAST 2    // Bluetooth veloce (risposta rapida) o risparmio batteria
static bool s_fast = true;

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
    vibes_enqueue_custom_pattern(pat);
  } else {
    accel_data_service_unsubscribe();
    vibes_short_pulse();
  }
  redraw();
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
    redraw();
  }
  t = dict_find(it, MESSAGE_KEY_fast);     // 1 = risposta rapida, 0 = risparmio batteria
  if (t) {
    s_fast = t->value->int32 != 0;
    persist_write_bool(PERSIST_FAST, s_fast);
    apply_fast();
  }
  t = dict_find(it, MESSAGE_KEY_theme);    // 0 = chiaro, 1 = scuro
  if (t) {
    s_theme_dark = t->value->int32 != 0;
    persist_write_bool(PERSIST_THEME, s_theme_dark);
    redraw();
  }
}

// ------------------------------------------------------------------ touch

static bool s_moved, s_hold_ready, s_dragging;
static bool s_touch_used;   // dito usato per lo scroll orizzontale: al rilascio niente tap
static int16_t s_start_x, s_start_y, s_last_x, s_last_y;
static uint64_t s_down_ms;
static AppTimer *s_hold_timer;
static int s_tap_count;     // tap consecutivi (3 = dettatura)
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

static void touch_handler(const TouchEvent *e, void *ctx) {
  switch (e->type) {
    case TouchEvent_Touchdown:
      s_touching = true;
      s_moved = s_hold_ready = s_dragging = s_touch_used = false;
      s_start_x = s_last_x = e->x;
      s_start_y = s_last_y = e->y;
      s_down_ms = now_ms();
      if (s_dict_msg[0]) { s_dict_msg[0] = '\0'; redraw(); }
      cancel_hold_timer();
      s_hold_timer = app_timer_register(HOLD_MS, hold_timer_cb, NULL);
      break;

    case TouchEvent_PositionUpdate: {
      if (!s_touching) break;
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
        }
      }
      if (s_moved) {
        s_acc_dx += dx;
        s_acc_dy += dy;
      }
      break;
    }

    case TouchEvent_Liftoff:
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
        // il terzo di fila non viene mandato e avvia la dettatura.
        uint64_t t = now_ms();
        s_tap_count = (s_tap_count > 0 && t - s_last_tap_ms < MULTI_TAP_MS) ? s_tap_count + 1 : 1;
        s_last_tap_ms = t;
        if (s_tap_count >= 3) {
          s_tap_count = 0;
          start_dictation();
        } else {
          enqueue("tap", NULL);
        }
      }
      if (s_moved || s_hold_ready) s_tap_count = 0;
      s_touching = s_dragging = s_hold_ready = s_touch_used = false;
      pump();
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

// Mostra un messaggio sopra la legenda del touch per qualche secondo.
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
    snprintf(s_dict_msg, sizeof(s_dict_msg), TR("Scritto: %s", "Typed: %s"), transcription);
  } else {
    snprintf(s_dict_msg, sizeof(s_dict_msg), TR("Dettatura %s", "Dictation %s"), dict_error(status));
  }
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

// SU/GIU: scroll verticale; con un dito appoggiato sul touch, orizzontale
// (SU = sinistra, GIU = destra). Il tocco allora non vale più come tap,
// pressione lunga o movimento.
static void scroll_btn(bool up) {
  if (s_touching && !s_dragging) {
    s_touch_used = true;
    cancel_hold_timer();
    s_hold_ready = false;
    enqueue("scroll", up ? "left" : "right");
  } else {
    enqueue("scroll", up ? "up" : "down");
  }
  pump();
}

static void up_click(ClickRecognizerRef r, void *ctx) { scroll_btn(true); }
static void down_click(ClickRecognizerRef r, void *ctx) { scroll_btn(false); }
static void select_click(ClickRecognizerRef r, void *ctx) { enqueue("tap", NULL); pump(); }
// SELECT premuto 2 volte = app recenti, 3 volte = cambia modalità Locale/Remota
// (lo fa la parte JS sul telefono; qui solo una vibrazione di conferma).
static void select_multi(ClickRecognizerRef r, void *ctx) {
  if (click_number_of_clicks_counted(r) >= 3) {
    vibes_short_pulse();
    enqueue("mode", NULL);
  } else {
    enqueue("recents", NULL);
  }
  pump();
}
static void select_long(ClickRecognizerRef r, void *ctx) { enqueue("home", NULL); pump(); }

// BACK: tenuto premuto, è PebbleOS stesso a chiudere l'app, ma al rilascio
// arriva comunque il clic singolo. Per non mandare anche "indietro" il comando
// parte con un piccolo ritardo: se nel frattempo l'app si chiude, il timer
// muore con lei e al telefono non arriva niente.
static void back_send_cb(void *ctx) {
  s_back_timer = NULL;
  enqueue("back", NULL);
  pump();
}

// Secondo clic mentre il primo è ancora in attesa = doppio BACK:
// niente "indietro", si accende o spegne l'inclinazione.
static void back_click(ClickRecognizerRef r, void *ctx) {
  if (s_back_timer) {
    app_timer_cancel(s_back_timer);
    s_back_timer = NULL;
    tilt_set(!s_tilt_on);
    return;
  }
  s_back_timer = app_timer_register(BACK_DELAY_MS, back_send_cb, NULL);
}

static void click_config(void *ctx) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 250, up_click);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 250, down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  window_multi_click_subscribe(BUTTON_ID_SELECT, 2, 3, 0, true, select_multi);
  window_long_click_subscribe(BUTTON_ID_SELECT, 500, select_long, NULL);
  window_single_click_subscribe(BUTTON_ID_BACK, back_click);
}

// ------------------------------------------------------------------ finestra
//
// Schermata: accanto a ogni pulsante fisico la sua funzione (con una tacca
// arancione sul bordo); in alto al centro il dispositivo comandato (telefono o
// simbolo Wi-Fi) con un pallino verde/rosso per la connessione; in basso a sinistra
// i gesti del touch meno ovvi. Tema chiaro o scuro, scelto nelle impostazioni.

#define Y_UP 40      // altezza dei pulsanti BACK e SU
#define Y_DEV 32     // icona del dispositivo (in alto al centro)
#define Y_SEL 114    // SELECT
#define Y_DOWN 190   // GIU
#define ROW_H 16     // altezza di una riga della legenda

typedef struct {
  GColor bg, fg, sub, frame, title, tilt, err, ok;
} Theme;

static Theme theme(void) {
  if (s_theme_dark) {
    return (Theme){ GColorBlack, GColorWhite, GColorLightGray, GColorDarkGray,
                    GColorOrange, GColorVividCerulean, GColorMelon, GColorGreen };
  }
  return (Theme){ GColorWhite, GColorBlack, GColorDarkGray, GColorLightGray,
                  GColorOrange, GColorCobaltBlue, GColorDarkCandyAppleRed, GColorIslamicGreen };
}

static GFont font(const char *key) { return fonts_get_system_font(key); }

static void draw_text(GContext *ctx, const char *s, const char *f, GRect r, GTextAlignment a) {
  graphics_draw_text(ctx, s, font(f), r, GTextOverflowModeTrailingEllipsis, a, NULL);
}

static int text_w(const char *s, const char *f) {
  return graphics_text_layout_get_content_size(s, font(f), GRect(0, 0, 200, 30),
                                               GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft).w;
}

// Testo con il centro verticale in cy. I font Gothic hanno spazio vuoto sopra
// le lettere: lo spostamento compensa (14 px -> 9, 18 px -> 12).
static void text_at(GContext *ctx, const char *s, const char *f, int x, int cy, GTextAlignment a, int w) {
  int up = (strcmp(f, FONT_KEY_GOTHIC_18_BOLD) == 0) ? 12 : 9;
  GRect r = (a == GTextAlignmentRight) ? GRect(x - w, cy - up, w, 24) : GRect(x, cy - up, w, 24);
  draw_text(ctx, s, f, r, a);
}

// Tacca sul bordo sinistro (left = true) o destro, centrata su y.
static void draw_tab(GContext *ctx, int w, int y, bool left) {
  graphics_context_set_fill_color(ctx, GColorOrange);
  if (left) {
    graphics_fill_rect(ctx, GRect(0, y - 11, 4, 22), 2, GCornersRight);
  } else {
    graphics_fill_rect(ctx, GRect(w - 4, y - 11, 4, 22), 2, GCornersLeft);
  }
}

// Triangolo pieno di 5 righe centrato in (cx, cy): dir 0 = su, 1 = giu, 2 = sinistra.
static void draw_tri(GContext *ctx, int cx, int cy, int dir, int n) {
  for (int i = 0; i < n; i++) {
    int k = (dir == 0) ? i : n - 1 - i;          // su: la punta in alto
    if (dir == 2) {
      graphics_draw_line(ctx, GPoint(cx - n / 2 + i, cy - i), GPoint(cx - n / 2 + i, cy + i));
    } else {
      int y = cy - n / 2 + i;
      graphics_draw_line(ctx, GPoint(cx - k, y), GPoint(cx + k, y));
    }
  }
}

// Riquadro 12x12 con la H centrata (= tieni premuto). (x, cy) = bordo sinistro, centro.
static void draw_hold(GContext *ctx, int x, int cy, const Theme *t) {
  int y = cy - 6;
  graphics_context_set_fill_color(ctx, t->fg);
  graphics_fill_rect(ctx, GRect(x, y, 12, 12), 2, GCornersAll);
  graphics_context_set_fill_color(ctx, t->bg);
  graphics_fill_rect(ctx, GRect(x + 3, y + 3, 2, 6), 0, GCornerNone);   // asta sinistra
  graphics_fill_rect(ctx, GRect(x + 7, y + 3, 2, 6), 0, GCornerNone);   // asta destra
  graphics_fill_rect(ctx, GRect(x + 5, y + 5, 2, 2), 0, GCornerNone);   // traversa
}

// Spicchio d'anello di raggio esterno rad e spessore th, da -45 a +45 gradi
// attorno alla verticale sopra (bx, by): una fascia del ventaglio Wi-Fi
// (con th = rad diventa lo spicchio pieno in basso).
static void draw_wave(GContext *ctx, int bx, int by, int rad, int th) {
  GRect r = GRect(bx - rad, by - rad, 2 * rad + 1, 2 * rad + 1);
  graphics_fill_radial(ctx, r, GOvalScaleModeFitCircle, th, DEG_TO_TRIGANGLE(315), DEG_TO_TRIGANGLE(360));
  graphics_fill_radial(ctx, r, GOvalScaleModeFitCircle, th, 0, DEG_TO_TRIGANGLE(45));
}

// Icona del dispositivo comandato, centrata in (cx, cy), con il pallino di connessione.
static void draw_device(GContext *ctx, int cx, int cy, bool connected, const Theme *t) {
  GPoint dot;
  if (s_target_wifi) {
    // Simbolo Wi-Fi a ventaglio: tre fasce piene, alto come l'icona del telefono.
    const int bx = cx, by = cy + 9;
    graphics_context_set_fill_color(ctx, t->fg);
    draw_wave(ctx, bx, by, 5, 5);
    draw_wave(ctx, bx, by, 11, 4);
    draw_wave(ctx, bx, by, 17, 4);
    dot = GPoint(cx + 13, cy - 9);
  } else {
    GRect r = GRect(cx - 6, cy - 10, 13, 21);
    graphics_context_set_stroke_color(ctx, t->fg);
    graphics_context_set_stroke_width(ctx, 1);
    graphics_draw_round_rect(ctx, r, 3);
    graphics_draw_round_rect(ctx, grect_inset(r, GEdgeInsets(1)), 2);
    dot = GPoint(r.origin.x + r.size.w - 1, r.origin.y + 1);
  }
  graphics_context_set_fill_color(ctx, t->bg);
  graphics_fill_circle(ctx, dot, 6);
  graphics_context_set_fill_color(ctx, connected ? t->ok : GColorRed);
  graphics_fill_circle(ctx, dot, 4);
}

static void canvas_update(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  const int w = b.size.w, h = b.size.h;
  const Theme t = theme();
  const bool connected = s_conn;

  graphics_context_set_fill_color(ctx, t.bg);
  graphics_fill_rect(ctx, b, 0, GCornerNone);

  draw_tab(ctx, w, Y_UP, true);
  draw_tab(ctx, w, Y_UP, false);
  draw_tab(ctx, w, Y_SEL, false);
  draw_tab(ctx, w, Y_DOWN, false);

  graphics_context_set_text_color(ctx, t.fg);
  graphics_context_set_stroke_color(ctx, t.fg);
  graphics_context_set_stroke_width(ctx, 1);

  // BACK
  draw_tri(ctx, 12, Y_UP - 3, 2, 5);
  text_at(ctx, TR("Indietro", "Back"), FONT_KEY_GOTHIC_18_BOLD, 19, Y_UP - 3, GTextAlignmentLeft, 80);
  if (s_tilt_on) graphics_context_set_text_color(ctx, t.tilt);
  else graphics_context_set_text_color(ctx, t.sub);
  text_at(ctx, s_tilt_on ? TR("inclina ON", "tilt ON") : TR("2x inclina", "2x tilt"), s_tilt_on ? FONT_KEY_GOTHIC_14_BOLD : FONT_KEY_GOTHIC_14,
          9, Y_UP + 13, GTextAlignmentLeft, 80);

  // SU
  graphics_context_set_text_color(ctx, t.fg);
  draw_tri(ctx, w - 14, Y_UP - 3, 0, 5);
  text_at(ctx, "Scroll", FONT_KEY_GOTHIC_18_BOLD, w - 21, Y_UP - 3, GTextAlignmentRight, 80);

  // Dispositivo e connessione
  draw_device(ctx, w / 2, Y_DEV, connected, &t);
  if (!connected || !s_touch_ok) {
    graphics_context_set_text_color(ctx, t.err);
    text_at(ctx, s_touch_ok ? (s_status[0] ? s_status : TR("Avvio...", "Starting...")) : TR("Touch non disponibile", "Touch unavailable"), FONT_KEY_GOTHIC_14,
            4, Y_DEV + 38, GTextAlignmentCenter, w - 8);
  }

  // SELECT
  graphics_context_set_text_color(ctx, t.fg);
  graphics_context_set_fill_color(ctx, t.fg);
  graphics_fill_circle(ctx, GPoint(w - 14, Y_SEL - 3), 3);
  text_at(ctx, "Tap", FONT_KEY_GOTHIC_18_BOLD, w - 21, Y_SEL - 3, GTextAlignmentRight, 80);
  graphics_context_set_text_color(ctx, t.sub);
  const int rx = w - 9;
  int cy = Y_SEL + 15;
  int hw = text_w("Home", FONT_KEY_GOTHIC_14);
  text_at(ctx, "Home", FONT_KEY_GOTHIC_14, rx, cy, GTextAlignmentRight, 80);
  draw_hold(ctx, rx - hw - 16, cy, &t);
  text_at(ctx, TR("2x recenti", "2x recents"), FONT_KEY_GOTHIC_14, rx, cy + ROW_H, GTextAlignmentRight, 100);
  text_at(ctx, s_target_wifi ? TR("3x telefono", "3x phone") : "3x Wi-Fi", FONT_KEY_GOTHIC_14, rx, cy + 2 * ROW_H,
          GTextAlignmentRight, 100);

  // GIU
  graphics_context_set_text_color(ctx, t.fg);
  draw_tri(ctx, w - 14, Y_DOWN - 3, 1, 5);
  text_at(ctx, "Scroll", FONT_KEY_GOTHIC_18_BOLD, w - 21, Y_DOWN - 3, GTextAlignmentRight, 80);

  // Legenda del touch: riquadro arrotondato che contiene tutte le righe.
  const char *r2 = TR("+ scorri: trascina", "+ slide: drag");
  int inner = text_w(r2, FONT_KEY_GOTHIC_14) + 16;
  const char *r1 = TR("3 tocchi: detta", "3 taps: dictate");
  int w1 = text_w(r1, FONT_KEY_GOTHIC_14);
  if (w1 > inner) inner = w1;
  const int bx = 6, bh = 4 * ROW_H + 10, by = h - 6 - bh, bw = inner + 16;
  graphics_context_set_stroke_color(ctx, t.frame);
  graphics_context_set_stroke_width(ctx, 2);
  graphics_draw_round_rect(ctx, GRect(bx, by, bw, bh), 7);
  graphics_context_set_stroke_width(ctx, 1);
  const int tx = bx + 8;
  int ry = by + 5 + ROW_H / 2;
  graphics_context_set_text_color(ctx, t.title);
  text_at(ctx, "Touchpad", FONT_KEY_GOTHIC_14_BOLD, tx, ry, GTextAlignmentLeft, 100);
  graphics_context_set_text_color(ctx, t.fg);
  ry += ROW_H;
  text_at(ctx, r1, FONT_KEY_GOTHIC_14, tx, ry, GTextAlignmentLeft, 120);
  ry += ROW_H;
  draw_hold(ctx, tx, ry, &t);
  text_at(ctx, r2, FONT_KEY_GOTHIC_14, tx + 16, ry, GTextAlignmentLeft, 120);
  ry += ROW_H;
  draw_hold(ctx, tx, ry, &t);
  int pw = text_w("+ ", FONT_KEY_GOTHIC_14);
  text_at(ctx, "+", FONT_KEY_GOTHIC_14, tx + 16, ry, GTextAlignmentLeft, 20);
  graphics_context_set_stroke_color(ctx, t.fg);
  draw_tri(ctx, tx + 16 + pw + 3, ry, 0, 4);
  draw_tri(ctx, tx + 16 + pw + 12, ry + 1, 1, 4);
  text_at(ctx, TR(": lato", ": side"), FONT_KEY_GOTHIC_14, tx + 16 + pw + 16, ry, GTextAlignmentLeft, 60);

  // Esito della dettatura: copre per qualche secondo la legenda del touch.
  if (s_dict_msg[0]) {
    GRect box = GRect(bx, by, w - 2 * bx, bh);
    graphics_context_set_fill_color(ctx, GColorPastelYellow);
    graphics_fill_rect(ctx, box, 7, GCornersAll);
    graphics_context_set_text_color(ctx, GColorBlack);
    draw_text(ctx, s_dict_msg, FONT_KEY_GOTHIC_18, GRect(bx + 6, by + 2, box.size.w - 12, bh - 4),
              GTextAlignmentLeft);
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
  s_theme_dark = persist_read_bool(PERSIST_THEME);
  // Lingua: quella detta dal telefono l'ultima volta; la prima volta quella dell'orologio.
  if (persist_exists(PERSIST_LANG)) s_en = persist_read_bool(PERSIST_LANG);
  else s_en = strncmp(i18n_get_system_locale(), "it", 2) != 0;
  s_fast = persist_exists(PERSIST_FAST) ? persist_read_bool(PERSIST_FAST) : true;
  apply_fast();
  app_message_register_inbox_received(inbox_received);
  app_message_register_outbox_sent(outbox_sent);
  app_message_register_outbox_failed(outbox_failed);
  app_message_open(128, 640);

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

  app_timer_register(SEND_INTERVAL_MS, send_timer_cb, NULL);
}

static void deinit(void) {
  if (s_touch_ok) touch_service_unsubscribe();
  if (s_tilt_on) accel_data_service_unsubscribe();
  if (s_dict) dictation_session_destroy(s_dict);
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}

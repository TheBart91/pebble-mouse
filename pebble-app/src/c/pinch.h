// Riconoscimento di doppio e triplo pizzico (pollice e indice) e della scossa del
// polso dall'accelerometro a 100 Hz.
//
// Ogni pizzico fa arrivare al polso un colpetto di pochi centesimi di secondo.
// Si guarda la "seconda differenza" dell'accelerazione, che sente i colpetti e
// ignora l'inclinazione. Doppio pizzico = due colpetti sopra la soglia, distanti
// 110-300 ms, con quiete prima del primo e dopo il secondo (così gesti, passi e
// colpi sul tavolo di solito non contano). Regolato sulle registrazioni di Bart:
// vedi prove/pinch-test (rileva.pl fa lo stesso calcolo, test-c.ps1 li confronta).
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define PINCH_BUF 128        // campioni ricordati (potenza di 2)
#define PINCH_NEAR 6         // un picco è il massimo entro +-60 ms
#define PINCH_GAP_MIN 11     // distanza tra i due colpetti, in campioni da 10 ms
#define PINCH_GAP_MAX 30
#define PINCH_PRE 30         // quiete prima del primo
#define PINCH_POST 30        // attesa dopo l'ultimo colpetto (ne arriva un altro?): è il ritardo del clic
#define PINCH_SKIP 9         // vibrazione residua attorno a un colpetto
#define PINCH_FREEZE 34      // cursore fermo dopo un colpetto

static uint16_t s_pe[PINCH_BUF];
static uint32_t s_pi = PINCH_BUF, s_p_last;
static int32_t s_p1x, s_p1y, s_p1z, s_p2x, s_p2y, s_p2z;
static int32_t s_p_mute, s_p_freeze;

static uint32_t pinch_sqrt(uint32_t v) {
  uint32_t r = 0, b = 1u << 30;
  while (b > v) b >>= 2;
  while (b != 0) {
    if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
    else r >>= 1;
    b >>= 2;
  }
  return r;
}

static int32_t pinch_max(uint32_t from, uint32_t to) {
  int32_t m = 0;
  for (uint32_t k = from; k <= to; k++) {
    if (s_pe[k % PINCH_BUF] > m) m = s_pe[k % PINCH_BUF];
  }
  return m;
}

static bool pinch_peak(uint32_t k, int32_t th) {
  int32_t e = s_pe[k % PINCH_BUF];
  return e >= th && e == pinch_max(k - PINCH_NEAR, k + PINCH_NEAR);
}

// Dimentica quello che c'è stato e ignora i prossimi n campioni (tasti, tocchi, vibrazione).
static void pinch_mute(int32_t n) {
  for (int32_t k = 0; k < PINCH_BUF; k++) s_pe[k] = 0;
  if (n > s_p_mute) s_p_mute = n;
  s_p_freeze = 0;
}

// Il colpetto precedente a quello in k, o 0 se non c'è.
static uint32_t pinch_prev(uint32_t k, int32_t th) {
  for (uint32_t g = PINCH_NEAR + 1; g <= PINCH_GAP_MAX; g++) {
    if (pinch_peak(k - g, th)) return k - g;
  }
  return 0;
}

// Un campione nuovo (milli-g), th = soglia. Ritorna 2 o 3 quando ha appena
// riconosciuto un doppio o un triplo pizzico, altrimenti 0.
static int32_t pinch_sample(int32_t x, int32_t y, int32_t z, int32_t th) {
  int32_t dx = x - 2 * s_p1x + s_p2x, dy = y - 2 * s_p1y + s_p2y, dz = z - 2 * s_p1z + s_p2z;
  s_p2x = s_p1x; s_p2y = s_p1y; s_p2z = s_p1z;
  s_p1x = x; s_p1y = y; s_p1z = z;
  uint32_t i = s_pi++;
  int32_t e = 0;
  if (s_p_mute > 0) s_p_mute--;
  else e = (int32_t)pinch_sqrt((uint32_t)(dx * dx + dy * dy + dz * dz));
  s_pe[i % PINCH_BUF] = (uint16_t)e;
  if (e >= th) s_p_freeze = PINCH_FREEZE;
  else if (s_p_freeze > 0) s_p_freeze--;

  uint32_t last = i - PINCH_POST;   // forse l'ultimo colpetto della serie
  if (!pinch_peak(last, th)) return 0;
  uint32_t k = last;
  int32_t count = 1, hi = s_pe[last % PINCH_BUF], lo = hi;
  for (uint32_t p = pinch_prev(k, th); p != 0; p = pinch_prev(k, th)) {
    if (k - p < PINCH_GAP_MIN || ++count > 3) return 0;
    k = p;
    int32_t v = s_pe[k % PINCH_BUF];
    if (v > hi) hi = v;
    if (v < lo) lo = v;
  }
  if (count < 2 || lo * 6 < hi) return 0;
  if (pinch_max(k - PINCH_PRE, k - PINCH_SKIP) * 20 > hi * 9) return 0;   // quiete = sotto il 45%
  if (pinch_max(last + PINCH_SKIP, last + PINCH_POST) * 20 > hi * 9) return 0;
  if (last - s_p_last <= 40) return 0;
  s_p_last = last;
  return count;
}

// Scossa: su uno stesso asse, [swings] strattoni oltre [th] milli-g in versi alternati, uno
// entro SHAKE_GAP campioni dall'altro. L'inclinazione lenta viene tolta con una media.
// Bastano 25 campioni al secondo (a 100 Hz se ne passa uno ogni 4): consuma meno.

#define SHAKE_GAP 6
#define SHAKE_REST 25        // pausa dopo una scossa riconosciuta (1 secondo)

static int32_t s_sh_avg[3], s_sh_dir[3], s_sh_n[3], s_sh_age[3];
static int32_t s_sh_rest;

static bool shake_axis(int32_t k, int32_t v, int32_t th, int32_t swings) {
  s_sh_avg[k] += v - s_sh_avg[k] / 8;            // media x 8
  int32_t d = v - s_sh_avg[k] / 8;
  int32_t dir = d > th ? 1 : (d < -th ? -1 : 0);
  if (++s_sh_age[k] > SHAKE_GAP) { s_sh_n[k] = 0; s_sh_dir[k] = 0; }
  if (dir != 0) {
    if (dir != s_sh_dir[k]) { s_sh_dir[k] = dir; s_sh_n[k]++; }
    s_sh_age[k] = 0;
  }
  return s_sh_n[k] >= swings;
}

static bool shake_sample(int32_t x, int32_t y, int32_t z, int32_t th, int32_t swings) {
  bool hx = shake_axis(0, x, th, swings), hy = shake_axis(1, y, th, swings), hz = shake_axis(2, z, th, swings);
  if (s_sh_rest > 0) { s_sh_rest--; return false; }
  if (!hx && !hy && !hz) return false;
  s_sh_rest = SHAKE_REST;
  return true;
}

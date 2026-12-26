/* Pebble Mouse per Linux: riceve via Wi-Fi (UDP) i comandi che il telefono
 * inoltra dall'orologio e muove il mouse di Linux. Protocollo: PROTOCOL.md,
 * sezione UDP. Si compila con build.sh (gcc/clang, nessuna libreria esterna).
 *
 * Mouse e tastiera: due backend, scelti automaticamente a seconda dell'ambiente.
 *   1. /dev/uinput (kernel): funziona con qualsiasi ambiente grafico, serve
 *      l'utente nel gruppo "input" o la regola udev inclusa.
 *   2. XTEST (X11): funziona dove uinput non è raggiungibile ma c'è un server
 *      X11 (es. termux-x11 su Android, server X annidati, container). Attivato
 *      quando uinput fallisce e $DISPLAY è impostato.
 * Testo Unicode: wtype (Wayland) o xdotool (X11), fork+exec. Senza nessuno dei
 * due, il comando "text" dall'orologio è ignorato.
 */

#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* ---------------------------------------------------------------- utilità */

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void random_bytes(void *buf, size_t n) {
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "/dev/urandom: %s\n", strerror(errno)); exit(1); }
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, (char*)buf + got, n - got);
        if (r <= 0) { fprintf(stderr, "/dev/urandom: lettura breve\n"); exit(1); }
        got += r;
    }
    close(fd);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* ------------------------------------------------------------ impostazioni

   File di testo chiave=valore in $XDG_CONFIG_HOME/pebble-mouse (fallback
   ~/.config/pebble-mouse). Stesso formato del client Windows. */

typedef struct {
    char path[512];
    char pin[7];            /* 6 cifre + NUL */
    float sensitivity;
    int acceleration;
    int port;
    int traytip;            /* ignorato, conservato per compatibilità */
} Settings;

static void settings_default_path(char out[512]) {
    const char *cfg = getenv("XDG_CONFIG_HOME");
    if (cfg && cfg[0]) {
        snprintf(out, 512, "%s/pebble-mouse/settings.txt", cfg);
    } else {
        const char *home = getenv("HOME");
        if (!home || !home[0]) home = "/tmp";
        snprintf(out, 512, "%s/.config/pebble-mouse/settings.txt", home);
    }
}

static void settings_new_pin(Settings *s) {
    uint32_t v;
    do {
        random_bytes(&v, 4);
    } while (v >= 4294000000u);
    snprintf(s->pin, sizeof(s->pin), "%06u", v % 1000000);
}

static int settings_save(const Settings *s) {
    char dir[512];
    strncpy(dir, s->path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = 0;
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        char buf[512];
        size_t len = strlen(dir);
        for (size_t i = 1; i <= len; i++) {
            if (dir[i] == '/' || dir[i] == 0) {
                memcpy(buf, dir, i);
                buf[i] = 0;
                mkdir(buf, 0700);
            }
        }
    }
    FILE *f = fopen(s->path, "w");
    if (!f) return 0;
    fprintf(f, "pin=%s\n", s->pin);
    fprintf(f, "sensitivity=%g\n", s->sensitivity);
    fprintf(f, "acceleration=%d\n", s->acceleration ? 1 : 0);
    fprintf(f, "port=%d\n", s->port);
    fprintf(f, "traytip=%d\n", s->traytip ? 1 : 0);
    fclose(f);
    return 1;
}

static void settings_load(Settings *s, const char *path) {
    memset(s, 0, sizeof(*s));
    strncpy(s->path, path, sizeof(s->path) - 1);
    s->sensitivity = 2.0f;
    s->acceleration = 1;
    s->port = 8765;
    FILE *f = fopen(path, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            char *val = eq + 1;
            size_t vl = strlen(val);
            while (vl > 0 && (val[vl - 1] == '\n' || val[vl - 1] == '\r')) val[--vl] = 0;
            if (!strcmp(line, "pin") && vl == 6) {
                int ok = 1;
                for (int i = 0; i < 6; i++) if (val[i] < '0' || val[i] > '9') { ok = 0; break; }
                if (ok) memcpy(s->pin, val, 7);
            } else if (!strcmp(line, "sensitivity")) {
                float v = strtof(val, NULL);
                if (v >= 0.5f && v <= 6.0f) s->sensitivity = v;
            } else if (!strcmp(line, "acceleration")) {
                s->acceleration = strcmp(val, "0") != 0;
            } else if (!strcmp(line, "port")) {
                int v = atoi(val);
                if (v > 1023 && v < 65536) s->port = v;
            } else if (!strcmp(line, "traytip")) {
                s->traytip = !strcmp(val, "1");
            }
        }
        fclose(f);
    }
    if (s->pin[0] == 0) {
        settings_new_pin(s);
        settings_save(s);
    }
}

/* ---------------------------------------------------------------- parser JSON

   Oggetto piatto. Chiavi conosciute: t, pin, k, dir, s (stringhe),
   n (intero), dx, dy (numeri). Altre chiavi vengono saltate. */

typedef struct {
    char t[16];
    char pin[16];
    char k[48];
    char dir[8];
    char s[1024];
    int has_n, n;
    int has_dx, has_dy;
    float dx, dy;
} Msg;

static void j_skip_ws(const char **pp, const char *end) {
    while (*pp < end && (**pp == ' ' || **pp == '\t' || **pp == '\n' || **pp == '\r')) (*pp)++;
}

static int j_match(const char **pp, const char *end, char c) {
    j_skip_ws(pp, end);
    if (*pp < end && **pp == c) { (*pp)++; return 1; }
    return 0;
}

static int j_string(const char **pp, const char *end, char *out, int outlen) {
    j_skip_ws(pp, end);
    if (*pp >= end || **pp != '"') return 0;
    (*pp)++;
    int i = 0;
    while (*pp < end && **pp != '"') {
        if (**pp == '\\') {
            (*pp)++;
            if (*pp >= end) return 0;
            char c = *(*pp)++;
            int uc;
            switch (c) {
                case '"': case '\\': case '/':
                    if (i < outlen - 1) out[i++] = c;
                    break;
                case 'b': if (i < outlen - 1) out[i++] = '\b'; break;
                case 'f': if (i < outlen - 1) out[i++] = '\f'; break;
                case 'n': if (i < outlen - 1) out[i++] = '\n'; break;
                case 'r': if (i < outlen - 1) out[i++] = '\r'; break;
                case 't': if (i < outlen - 1) out[i++] = '\t'; break;
                case 'u':
                    if (end - *pp < 4) return 0;
                    uc = 0;
                    for (int j = 0; j < 4; j++) {
                        uc <<= 4;
                        char h = (*pp)[j];
                        if (h >= '0' && h <= '9') uc |= h - '0';
                        else if (h >= 'a' && h <= 'f') uc |= h - 'a' + 10;
                        else if (h >= 'A' && h <= 'F') uc |= h - 'A' + 10;
                        else return 0;
                    }
                    *pp += 4;
                    if (uc < 0x80) {
                        if (i < outlen - 1) out[i++] = uc;
                    } else if (uc < 0x800) {
                        if (i + 2 < outlen) {
                            out[i++] = 0xC0 | (uc >> 6);
                            out[i++] = 0x80 | (uc & 0x3F);
                        }
                    } else {
                        if (i + 3 < outlen) {
                            out[i++] = 0xE0 | (uc >> 12);
                            out[i++] = 0x80 | ((uc >> 6) & 0x3F);
                            out[i++] = 0x80 | (uc & 0x3F);
                        }
                    }
                    break;
                default: return 0;
            }
        } else {
            unsigned char c = *(*pp)++;
            if (i < outlen - 1) out[i++] = c;
        }
    }
    if (*pp >= end || **pp != '"') return 0;
    (*pp)++;
    out[i] = 0;
    return 1;
}

static int j_number(const char **pp, const char *end, double *out) {
    j_skip_ws(pp, end);
    char tmp[64];
    int i = 0;
    while (*pp < end && i < 63 && strchr("-+0123456789.eE", **pp)) {
        tmp[i++] = *(*pp)++;
    }
    if (i == 0) return 0;
    tmp[i] = 0;
    char *endp;
    double d = strtod(tmp, &endp);
    if (endp == tmp) return 0;
    *out = d;
    return 1;
}

static int j_skip_str(const char **pp, const char *end) {
    if (*pp >= end || **pp != '"') return 0;
    (*pp)++;
    while (*pp < end && **pp != '"') {
        if (**pp == '\\') {
            (*pp)++;
            if (*pp < end) (*pp)++;
        } else (*pp)++;
    }
    if (*pp >= end) return 0;
    (*pp)++;
    return 1;
}

static int j_skip_value(const char **pp, const char *end) {
    j_skip_ws(pp, end);
    if (*pp >= end) return 0;
    char c = **pp;
    if (c == '"') return j_skip_str(pp, end);
    if (c == '{' || c == '[') {
        (*pp)++;
        int depth = 1;
        while (*pp < end && depth > 0) {
            if (**pp == '"') { if (!j_skip_str(pp, end)) return 0; continue; }
            if (**pp == '{' || **pp == '[') depth++;
            else if (**pp == '}' || **pp == ']') depth--;
            (*pp)++;
        }
        return depth == 0;
    }
    while (*pp < end && **pp != ',' && **pp != '}' && **pp != ']'
           && **pp != ' ' && **pp != '\t' && **pp != '\n' && **pp != '\r') (*pp)++;
    return 1;
}

static int parse_msg(const char *buf, int len, Msg *out) {
    memset(out, 0, sizeof(*out));
    const char *p = buf, *end = buf + len;
    if (!j_match(&p, end, '{')) return 0;
    j_skip_ws(&p, end);
    if (p < end && *p == '}') return 1;
    for (;;) {
        char key[32];
        if (!j_string(&p, end, key, sizeof(key))) return 0;
        if (!j_match(&p, end, ':')) return 0;
        double d;
        if (!strcmp(key, "t")) { if (!j_string(&p, end, out->t, sizeof(out->t))) return 0; }
        else if (!strcmp(key, "pin")) { if (!j_string(&p, end, out->pin, sizeof(out->pin))) return 0; }
        else if (!strcmp(key, "k")) { if (!j_string(&p, end, out->k, sizeof(out->k))) return 0; }
        else if (!strcmp(key, "dir")) { if (!j_string(&p, end, out->dir, sizeof(out->dir))) return 0; }
        else if (!strcmp(key, "s")) { if (!j_string(&p, end, out->s, sizeof(out->s))) return 0; }
        else if (!strcmp(key, "n")) { if (!j_number(&p, end, &d)) return 0; out->n = (int)d; out->has_n = 1; }
        else if (!strcmp(key, "dx")) { if (!j_number(&p, end, &d)) return 0; out->dx = (float)d; out->has_dx = 1; }
        else if (!strcmp(key, "dy")) { if (!j_number(&p, end, &d)) return 0; out->dy = (float)d; out->has_dy = 1; }
        else { if (!j_skip_value(&p, end)) return 0; }
        j_skip_ws(&p, end);
        if (p < end && *p == ',') { p++; continue; }
        if (p < end && *p == '}') return 1;
        return 0;
    }
}

/* ---------------------------------------------------------------- output

   Due implementazioni:
   - LogOutput per il modo --test: scrive le azioni in un file.
   - UinputOutput: mouse e tastiera veri via /dev/uinput; il testo Unicode va
     a wtype (Wayland) o xdotool (X11), fork+exec senza attendere. */

typedef enum { BTN_LEFT_, BTN_RIGHT_, BTN_BACK_ } Btn;

typedef struct Output {
    float density;
    void (*move)(struct Output *o, int dx, int dy);
    void (*button)(struct Output *o, Btn b, int down);
    void (*wheel)(struct Output *o, int notches, int horizontal);
    void (*keys_super)(struct Output *o, int with_tab);
    void (*type_text)(struct Output *o, const char *s);
    void (*close)(struct Output *o);
} Output;

/* --- LogOutput --- */

typedef struct {
    Output base;
    char path[512];
} LogOutput;

static const char *btn_name(Btn b) {
    return b == BTN_LEFT_ ? "Left" : b == BTN_RIGHT_ ? "Right" : "Back";
}

/* Open-append-close a ogni riga: così il test può cancellare il file tra
 * un'operazione e la successiva senza perdere le scritture (come fa
 * File.AppendAllText di .NET nel ricevitore Windows). */
static void log_line(LogOutput *l, const char *fmt, ...) {
    FILE *f = fopen(l->path, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void log_move(Output *o, int dx, int dy) {
    log_line((LogOutput *)o, "move %d %d", dx, dy);
}
static void log_button(Output *o, Btn b, int down) {
    log_line((LogOutput *)o, "%s %s", down ? "down" : "up", btn_name(b));
}
static void log_wheel(Output *o, int n, int h) {
    log_line((LogOutput *)o, "%s %d", h ? "hwheel" : "wheel", n);
}
static void log_keys_super(Output *o, int with_tab) {
    log_line((LogOutput *)o, "keys super%s", with_tab ? "+tab" : "");
}
static void log_type(Output *o, const char *s) {
    log_line((LogOutput *)o, "type [%s]", s);
}
static void log_close(Output *o) { (void)o; }

static int log_output_init(LogOutput *l, const char *path) {
    memset(l, 0, sizeof(*l));
    strncpy(l->path, path, sizeof(l->path) - 1);
    /* azzero l'eventuale contenuto precedente */
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fclose(f);
    l->base.density = 1.0f;
    l->base.move = log_move;
    l->base.button = log_button;
    l->base.wheel = log_wheel;
    l->base.keys_super = log_keys_super;
    l->base.type_text = log_type;
    l->base.close = log_close;
    return 1;
}

/* --- UinputOutput --- */

typedef struct {
    Output base;
    int fd;
    const char *text_cmd;   /* "wtype" o "xdotool", NULL se nessuno disponibile */
} UinputOutput;

static int ui_emit(int fd, uint16_t type, uint16_t code, int32_t val) {
    struct input_event e = {0};
    e.type = type;
    e.code = code;
    e.value = val;
    return write(fd, &e, sizeof(e)) == (ssize_t)sizeof(e);
}
static int ui_syn(int fd) { return ui_emit(fd, EV_SYN, SYN_REPORT, 0); }

static void uinput_move(Output *o, int dx, int dy) {
    UinputOutput *u = (UinputOutput *)o;
    if (dx) ui_emit(u->fd, EV_REL, REL_X, dx);
    if (dy) ui_emit(u->fd, EV_REL, REL_Y, dy);
    ui_syn(u->fd);
}

static void uinput_button(Output *o, Btn b, int down) {
    UinputOutput *u = (UinputOutput *)o;
    int code = b == BTN_LEFT_ ? BTN_LEFT : b == BTN_RIGHT_ ? BTN_RIGHT : BTN_SIDE;
    ui_emit(u->fd, EV_KEY, code, down ? 1 : 0);
    ui_syn(u->fd);
}

static void uinput_wheel(Output *o, int notches, int horizontal) {
    UinputOutput *u = (UinputOutput *)o;
    /* Ogni "scatto" = 1 unità ad alto livello, 120 unità ad alto rapporto. Mandiamo
     * entrambi: _HI_RES è letto dalle applicazioni che vogliono scroll più fine. */
    ui_emit(u->fd, EV_REL, horizontal ? REL_HWHEEL : REL_WHEEL, notches);
    ui_emit(u->fd, EV_REL, horizontal ? REL_HWHEEL_HI_RES : REL_WHEEL_HI_RES, notches * 120);
    ui_syn(u->fd);
}

static void uinput_keys_super(Output *o, int with_tab) {
    UinputOutput *u = (UinputOutput *)o;
    ui_emit(u->fd, EV_KEY, KEY_LEFTMETA, 1); ui_syn(u->fd);
    if (with_tab) {
        ui_emit(u->fd, EV_KEY, KEY_TAB, 1); ui_syn(u->fd);
        ui_emit(u->fd, EV_KEY, KEY_TAB, 0); ui_syn(u->fd);
    }
    ui_emit(u->fd, EV_KEY, KEY_LEFTMETA, 0); ui_syn(u->fd);
}

static void uinput_type(Output *o, const char *s) {
    UinputOutput *u = (UinputOutput *)o;
    if (!u->text_cmd) return;
    pid_t pid = fork();
    if (pid == 0) {
        /* child: nessun output in console; redirezione a /dev/null */
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) { dup2(devnull, 0); dup2(devnull, 1); dup2(devnull, 2); close(devnull); }
        if (!strcmp(u->text_cmd, "wtype")) {
            execlp("wtype", "wtype", "-s", "0", "--", s, (char*)NULL);
        } else {
            execlp("xdotool", "xdotool", "type", "--clearmodifiers", "--", s, (char*)NULL);
        }
        _exit(127);
    }
    /* non aspettiamo: SIGCHLD è SA_NOCLDWAIT. */
}

static void uinput_close(Output *o) {
    UinputOutput *u = (UinputOutput *)o;
    if (u->fd >= 0) {
        ioctl(u->fd, UI_DEV_DESTROY);
        close(u->fd);
        u->fd = -1;
    }
}

/* Ritorna 0 in silenzio se non è disponibile: sarà il chiamante a decidere se
 * provare un backend alternativo (XTEST) o stampare un errore. */
static int uinput_output_init(UinputOutput *u, float density) {
    memset(u, 0, sizeof(*u));
    u->fd = -1;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return 0;
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
    ioctl(fd, UI_SET_KEYBIT, BTN_SIDE);
    ioctl(fd, UI_SET_KEYBIT, BTN_EXTRA);
    ioctl(fd, UI_SET_KEYBIT, KEY_LEFTMETA);
    ioctl(fd, UI_SET_KEYBIT, KEY_TAB);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    ioctl(fd, UI_SET_RELBIT, REL_X);
    ioctl(fd, UI_SET_RELBIT, REL_Y);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
    ioctl(fd, UI_SET_RELBIT, REL_HWHEEL);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL_HI_RES);
    ioctl(fd, UI_SET_RELBIT, REL_HWHEEL_HI_RES);
    struct uinput_setup us;
    memset(&us, 0, sizeof(us));
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x1d6b;
    us.id.product = 0x0001;
    us.id.version = 1;
    strncpy(us.name, "Pebble Mouse", UINPUT_MAX_NAME_SIZE - 1);
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return 0;
    }
    u->fd = fd;
    u->base.density = density;
    u->base.move = uinput_move;
    u->base.button = uinput_button;
    u->base.wheel = uinput_wheel;
    u->base.keys_super = uinput_keys_super;
    u->base.type_text = uinput_type;
    u->base.close = uinput_close;
    /* Auto-rileva il comando per il testo. */
    if (getenv("WAYLAND_DISPLAY")) {
        if (!access("/usr/bin/wtype", X_OK) || !access("/usr/local/bin/wtype", X_OK)) u->text_cmd = "wtype";
    }
    if (!u->text_cmd && getenv("DISPLAY")) {
        if (!access("/usr/bin/xdotool", X_OK) || !access("/usr/local/bin/xdotool", X_OK)) u->text_cmd = "xdotool";
    }
    if (!u->text_cmd) {
        /* fallback: cerca in PATH */
        if (getenv("WAYLAND_DISPLAY")) u->text_cmd = "wtype";
        else if (getenv("DISPLAY")) u->text_cmd = "xdotool";
    }
    return 1;
}

/* --- XtestOutput ----------------------------------------------------------

   Backend X11/XTEST per quando /dev/uinput non è raggiungibile ma c'è un
   display X11 (termux-x11, Xephyr, container…). Si connette al display di
   $DISPLAY e manda gli eventi via l'estensione XTest. */

typedef struct {
    Output base;
    Display *dpy;
    KeyCode kc_super;
    KeyCode kc_tab;
    const char *text_cmd;
} XtestOutput;

static void xt_move(Output *o, int dx, int dy) {
    XtestOutput *x = (XtestOutput *)o;
    XTestFakeRelativeMotionEvent(x->dpy, dx, dy, CurrentTime);
    XFlush(x->dpy);
}

static int xt_button_num(Btn b) {
    /* X11: 1=sinistro, 2=centrale, 3=destro, 8=indietro, 9=avanti. */
    return b == BTN_LEFT_ ? 1 : b == BTN_RIGHT_ ? 3 : 8;
}

static void xt_button(Output *o, Btn b, int down) {
    XtestOutput *x = (XtestOutput *)o;
    XTestFakeButtonEvent(x->dpy, xt_button_num(b), down ? True : False, CurrentTime);
    XFlush(x->dpy);
}

static void xt_wheel(Output *o, int notches, int horizontal) {
    XtestOutput *x = (XtestOutput *)o;
    /* X11: pulsanti 4/5 = ruota su/giù, 6/7 = ruota sinistra/destra. */
    int button;
    if (horizontal) button = notches > 0 ? 7 : 6;
    else            button = notches > 0 ? 4 : 5;
    int n = notches < 0 ? -notches : notches;
    for (int i = 0; i < n; i++) {
        XTestFakeButtonEvent(x->dpy, button, True, CurrentTime);
        XTestFakeButtonEvent(x->dpy, button, False, CurrentTime);
    }
    XFlush(x->dpy);
}

static void xt_keys_super(Output *o, int with_tab) {
    XtestOutput *x = (XtestOutput *)o;
    if (x->kc_super == 0) return;
    XTestFakeKeyEvent(x->dpy, x->kc_super, True, CurrentTime);
    if (with_tab && x->kc_tab != 0) {
        XTestFakeKeyEvent(x->dpy, x->kc_tab, True, CurrentTime);
        XTestFakeKeyEvent(x->dpy, x->kc_tab, False, CurrentTime);
    }
    XTestFakeKeyEvent(x->dpy, x->kc_super, False, CurrentTime);
    XFlush(x->dpy);
}

static void xt_type(Output *o, const char *s) {
    XtestOutput *x = (XtestOutput *)o;
    if (!x->text_cmd) return;
    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) { dup2(devnull, 0); dup2(devnull, 1); dup2(devnull, 2); close(devnull); }
        execlp("xdotool", "xdotool", "type", "--clearmodifiers", "--", s, (char*)NULL);
        _exit(127);
    }
}

static void xt_close(Output *o) {
    XtestOutput *x = (XtestOutput *)o;
    if (x->dpy) { XCloseDisplay(x->dpy); x->dpy = NULL; }
}

/* Xlib di default chiama exit(1) quando il display si chiude (es. termux-x11
 * terminato). Lo intercettiamo per uscire con un messaggio chiaro e un exit
 * code adatto a "Restart=on-failure" del systemd unit. */
static int xt_io_error(Display *dpy) {
    (void)dpy;
    fprintf(stderr, "Connessione al display X persa (termux-x11 chiuso?).\n"
                    "pebble-mouse termina; se avviato come servizio systemd,\n"
                    "verrà riavviato automaticamente.\n");
    fflush(stderr);
    _exit(2);
}

static int xtest_output_init(XtestOutput *x, float density) {
    memset(x, 0, sizeof(*x));
    XSetIOErrorHandler(xt_io_error);
    x->dpy = XOpenDisplay(NULL);
    if (!x->dpy) return 0;
    int ev, err, major, minor;
    if (!XTestQueryExtension(x->dpy, &ev, &err, &major, &minor)) {
        XCloseDisplay(x->dpy);
        x->dpy = NULL;
        return 0;
    }
    x->kc_super = XKeysymToKeycode(x->dpy, XK_Super_L);
    x->kc_tab = XKeysymToKeycode(x->dpy, XK_Tab);
    x->base.density = density;
    x->base.move = xt_move;
    x->base.button = xt_button;
    x->base.wheel = xt_wheel;
    x->base.keys_super = xt_keys_super;
    x->base.type_text = xt_type;
    x->base.close = xt_close;
    /* xdotool è l'unica scelta per il testo X11 (wtype è solo Wayland). */
    x->text_cmd = "xdotool";
    return 1;
}

/* ---------------------------------------------------------------- comandi

   Traduce i comandi dell'orologio in azioni. Stessa logica del client Windows. */

#define MAX_DELTA 200.0f
#define SCROLL_NOTCHES 2

typedef struct {
    const Settings *cfg;
    Output *out;
    float restX, restY;
    int pressed;
    int after_text;
} Actions;

static int actions_end_drag(Actions *a) {
    if (!a->pressed) return 0;
    a->pressed = 0;
    a->out->button(a->out, BTN_LEFT_, 0);
    return 1;
}

static void actions_move(Actions *a, float dx, float dy) {
    /* NaN check senza <math.h>: NaN != NaN. */
    if (dx != dx || dy != dy) return;
    dx = clampf(dx, -MAX_DELTA, MAX_DELTA);
    dy = clampf(dy, -MAX_DELTA, MAX_DELTA);
    float k = a->cfg->sensitivity * a->out->density;
    if (a->cfg->acceleration) {
        float mag = dx * dx + dy * dy;
        /* sqrtf senza libm: approssimazione Newton 1 iterazione, mag>=0. */
        float sq = mag > 0 ? mag : 0;
        float r = sq;
        if (sq > 0) { r = sq * 0.5f; r = 0.5f * (r + sq / r); r = 0.5f * (r + sq / r); }
        k *= clampf(0.5f + r / 12.0f, 0.5f, 3.0f);
    }
    a->restX += dx * k;
    a->restY += dy * k;
    int px = (int)a->restX, py = (int)a->restY;
    a->restX -= px;
    a->restY -= py;
    if (px != 0 || py != 0) a->out->move(a->out, px, py);
}

static void actions_tap(Actions *a) {
    if (actions_end_drag(a)) return;
    a->after_text = 0;
    a->out->button(a->out, BTN_LEFT_, 1);
    a->out->button(a->out, BTN_LEFT_, 0);
}

static void actions_long(Actions *a) {
    if (actions_end_drag(a)) return;
    a->after_text = 0;
    a->out->button(a->out, BTN_RIGHT_, 1);
    a->out->button(a->out, BTN_RIGHT_, 0);
}

static void actions_down(Actions *a) {
    if (a->pressed) return;
    a->pressed = 1;
    a->after_text = 0;
    a->out->button(a->out, BTN_LEFT_, 1);
}

static void actions_up(Actions *a) { actions_end_drag(a); }

static void actions_scroll(Actions *a, const char *dir) {
    if (actions_end_drag(a)) return;
    if (!strcmp(dir, "up")) a->out->wheel(a->out, SCROLL_NOTCHES, 0);
    else if (!strcmp(dir, "down")) a->out->wheel(a->out, -SCROLL_NOTCHES, 0);
    else if (!strcmp(dir, "right")) a->out->wheel(a->out, SCROLL_NOTCHES, 1);
    else if (!strcmp(dir, "left")) a->out->wheel(a->out, -SCROLL_NOTCHES, 1);
}

static void actions_back(Actions *a) {
    a->out->button(a->out, BTN_BACK_, 1);
    a->out->button(a->out, BTN_BACK_, 0);
}

static void actions_home(Actions *a) { a->after_text = 0; a->out->keys_super(a->out, 0); }
static void actions_recents(Actions *a) { a->after_text = 0; a->out->keys_super(a->out, 1); }

static void actions_text(Actions *a, const char *s) {
    char buf[1024];
    /* Taglio a 1000 caratteri come la versione Windows. Attenzione: s è già
     * UTF-8 decodificato dal parser JSON, quindi "1000 caratteri" qui vale per
     * byte (compromesso accettabile — il limite è anti-DoS, non esatto). */
    size_t n = strlen(s);
    if (n > 1000) n = 1000;
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        /* I caratteri di controllo ASCII diventano spazi. I byte di continuazione
         * UTF-8 (0x80..0xBF) e gli inizi multi-byte passano invariati. */
        if (c < 0x20 || c == 0x7f) buf[j++] = ' ';
        else buf[j++] = c;
    }
    buf[j] = 0;
    /* trim */
    size_t start = 0;
    while (start < j && buf[start] == ' ') start++;
    while (j > start && buf[j - 1] == ' ') buf[--j] = 0;
    if (j == start) return;
    const char *p = buf + start;
    if (a->after_text) {
        char with_space[1026];
        snprintf(with_space, sizeof(with_space), " %s", p);
        a->out->type_text(a->out, with_space);
    } else {
        a->out->type_text(a->out, p);
    }
    a->after_text = 1;
}

/* ---------------------------------------------------------------- server

   Stesse regole del client Windows: PIN, blocco di un minuto dopo 5 PIN
   sbagliati, conferma dei comandi numerati, scarto delle ritrasmissioni. */

#define MAX_SESSIONS 8
#define MAX_FAILURES 32
#define SEEN_RING 256
#define SESSION_TIMEOUT_MS 10000
#define LOCK_MS 60000
#define MAX_FAIL 5
#define MAX_PACKET 4096

typedef struct {
    int in_use;
    char k[33];
    struct sockaddr_in addr;
    int64_t last_seen;
    int seen[SEEN_RING];
    int seen_head, seen_count;
} Session;

typedef struct {
    int in_use;
    struct in_addr addr;
    int count;
    int64_t since;
} Failure;

typedef struct {
    Settings *cfg;
    Actions *act;
    int sock;
    uint32_t bind_addr;           /* network byte order */
    Session sessions[MAX_SESSIONS];
    Failure failures[MAX_FAILURES];
    int drop_all;
    int64_t last_cleanup;
    char client_ip[INET_ADDRSTRLEN];
    int has_client;
    int port_error;               /* 1 se bind è fallito */
} Server;

static int seen_add(Session *s, int n) {
    for (int i = 0; i < s->seen_count; i++) {
        int idx = (s->seen_head + i) % SEEN_RING;
        if (s->seen[idx] == n) return 0;
    }
    if (s->seen_count < SEEN_RING) {
        int idx = (s->seen_head + s->seen_count) % SEEN_RING;
        s->seen[idx] = n;
        s->seen_count++;
    } else {
        s->seen[s->seen_head] = n;
        s->seen_head = (s->seen_head + 1) % SEEN_RING;
    }
    return 1;
}

static Session *session_find_by_key(Server *sv, const char *k) {
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (sv->sessions[i].in_use && !strcmp(sv->sessions[i].k, k)) return &sv->sessions[i];
    }
    return NULL;
}

static Session *session_new(Server *sv) {
    for (int i = 0; i < MAX_SESSIONS; i++) if (!sv->sessions[i].in_use) return &sv->sessions[i];
    /* Tutte in uso: butto la più vecchia. */
    Session *oldest = &sv->sessions[0];
    for (int i = 1; i < MAX_SESSIONS; i++)
        if (sv->sessions[i].last_seen < oldest->last_seen) oldest = &sv->sessions[i];
    memset(oldest, 0, sizeof(*oldest));
    return oldest;
}

static Failure *failure_find(Server *sv, struct in_addr addr) {
    for (int i = 0; i < MAX_FAILURES; i++)
        if (sv->failures[i].in_use && sv->failures[i].addr.s_addr == addr.s_addr)
            return &sv->failures[i];
    return NULL;
}

static Failure *failure_new(Server *sv, struct in_addr addr, int64_t now) {
    Failure *slot = NULL;
    for (int i = 0; i < MAX_FAILURES; i++) if (!sv->failures[i].in_use) { slot = &sv->failures[i]; break; }
    if (!slot) {
        slot = &sv->failures[0];
        for (int i = 1; i < MAX_FAILURES; i++) if (sv->failures[i].since < slot->since) slot = &sv->failures[i];
    }
    memset(slot, 0, sizeof(*slot));
    slot->in_use = 1;
    slot->addr = addr;
    slot->since = now;
    return slot;
}

static void server_update_client(Server *sv) {
    sv->has_client = 0;
    sv->client_ip[0] = 0;
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (sv->sessions[i].in_use) {
            inet_ntop(AF_INET, &sv->sessions[i].addr.sin_addr, sv->client_ip, sizeof(sv->client_ip));
            sv->has_client = 1;
        }
    }
    if (!sv->has_client) {
        /* collegamento perso durante un trascinamento */
        if (sv->act->pressed) actions_up(sv->act);
    }
}

static void reply(Server *sv, const struct sockaddr_in *to, const char *msg) {
    sendto(sv->sock, msg, strlen(msg), MSG_NOSIGNAL, (const struct sockaddr *)to, sizeof(*to));
}

static void handle_hello(Server *sv, const Msg *m, const struct sockaddr_in *from, int64_t now) {
    Failure *f = failure_find(sv, from->sin_addr);
    if (f && now - f->since > LOCK_MS) { f->in_use = 0; f = NULL; }
    if (f && f->count >= MAX_FAIL) { reply(sv, from, "{\"t\":\"err\",\"msg\":\"locked\"}"); return; }
    if (strcmp(m->pin, sv->cfg->pin) != 0) {
        if (!f) f = failure_new(sv, from->sin_addr, now);
        f->count++;
        reply(sv, from, "{\"t\":\"err\",\"msg\":\"pin\"}");
        return;
    }
    if (f) f->in_use = 0;
    /* se c'era una sessione dallo stesso indirizzo, la elimino */
    for (int i = 0; i < MAX_SESSIONS; i++) {
        Session *s = &sv->sessions[i];
        if (s->in_use && s->addr.sin_addr.s_addr == from->sin_addr.s_addr
            && s->addr.sin_port == from->sin_port) s->in_use = 0;
    }
    Session *s = session_new(sv);
    memset(s, 0, sizeof(*s));
    s->in_use = 1;
    s->addr = *from;
    s->last_seen = now;
    unsigned char raw[16];
    random_bytes(raw, 16);
    for (int i = 0; i < 16; i++) sprintf(s->k + i * 2, "%02x", raw[i]);
    s->k[32] = 0;
    char buf[80];
    snprintf(buf, sizeof(buf), "{\"t\":\"ok\",\"k\":\"%s\"}", s->k);
    reply(sv, from, buf);
    server_update_client(sv);
}

static int verbose = 0;
static void vlog(const struct sockaddr_in *from, const char *data, int len);

static void handle_packet(Server *sv, const char *buf, int len, const struct sockaddr_in *from) {
    if (verbose) vlog(from, buf, len);
    Msg m;
    if (!parse_msg(buf, len, &m)) {
        if (verbose) fprintf(stderr, "  -> JSON non valido, scartato\n");
        return;
    }
    int64_t now = now_ms();
    if (sv->drop_all) {
        sv->drop_all = 0;
        for (int i = 0; i < MAX_SESSIONS; i++) sv->sessions[i].in_use = 0;
        server_update_client(sv);
    }
    if (!strcmp(m.t, "hello")) { handle_hello(sv, &m, from, now); return; }
    Session *s = session_find_by_key(sv, m.k);
    if (!s || s->addr.sin_addr.s_addr != from->sin_addr.s_addr || s->addr.sin_port != from->sin_port) {
        reply(sv, from, "{\"t\":\"err\",\"msg\":\"auth\"}");
        return;
    }
    s->last_seen = now;
    if (m.has_n && m.n > 0) {
        char buf2[48];
        snprintf(buf2, sizeof(buf2), "{\"t\":\"ack\",\"n\":%d}", m.n);
        reply(sv, from, buf2);
        if (!seen_add(s, m.n)) return;   /* ritrasmissione */
    }
    const char *t = m.t;
    if (!strcmp(t, "ping")) reply(sv, from, "{\"t\":\"pong\"}");
    else if (!strcmp(t, "move")) actions_move(sv->act, m.dx, m.dy);
    else if (!strcmp(t, "tap")) actions_tap(sv->act);
    else if (!strcmp(t, "long")) actions_long(sv->act);
    else if (!strcmp(t, "down")) actions_down(sv->act);
    else if (!strcmp(t, "up")) actions_up(sv->act);
    else if (!strcmp(t, "scroll")) actions_scroll(sv->act, m.dir);
    else if (!strcmp(t, "back")) actions_back(sv->act);
    else if (!strcmp(t, "home")) actions_home(sv->act);
    else if (!strcmp(t, "recents")) actions_recents(sv->act);
    else if (!strcmp(t, "text")) actions_text(sv->act, m.s);
}

static void server_cleanup(Server *sv) {
    int64_t now = now_ms();
    if (now - sv->last_cleanup < 1000) return;
    sv->last_cleanup = now;
    int changed = sv->drop_all;
    if (sv->drop_all) {
        sv->drop_all = 0;
        for (int i = 0; i < MAX_SESSIONS; i++) sv->sessions[i].in_use = 0;
    }
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (sv->sessions[i].in_use && now - sv->sessions[i].last_seen > SESSION_TIMEOUT_MS) {
            sv->sessions[i].in_use = 0;
            changed = 1;
        }
    }
    if (changed) server_update_client(sv);
}

static int server_bind(Server *sv) {
    sv->sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sv->sock < 0) { sv->port_error = 1; return 0; }
    int one = 1;
    setsockopt(sv->sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct timeval tv = { 1, 0 };
    setsockopt(sv->sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = sv->bind_addr;
    a.sin_port = htons((uint16_t)sv->cfg->port);
    if (bind(sv->sock, (struct sockaddr *)&a, sizeof(a)) < 0) {
        fprintf(stderr, "bind porta %d: %s\n", sv->cfg->port, strerror(errno));
        close(sv->sock);
        sv->sock = -1;
        sv->port_error = 1;
        return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- main */

static volatile sig_atomic_t stop_flag = 0;
static void on_signal(int sig) { (void)sig; stop_flag = 1; }

static void vlog(const struct sockaddr_in *from, const char *data, int len) {
    char ip[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, &from->sin_addr, ip, sizeof(ip));
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char ts[16];
    strftime(ts, sizeof(ts), "%H:%M:%S", &tm);
    /* Stampa fino a ~200 byte, escape dei non stampabili. */
    int show = len > 200 ? 200 : len;
    fprintf(stderr, "[%s] rx %s:%u (%d B): ", ts, ip, ntohs(from->sin_port), len);
    for (int i = 0; i < show; i++) {
        unsigned char c = (unsigned char)data[i];
        if (c >= 0x20 && c < 0x7f) fputc(c, stderr);
        else fprintf(stderr, "\\x%02x", c);
    }
    if (len > show) fprintf(stderr, "...(+%d B)", len - show);
    fputc('\n', stderr);
    fflush(stderr);
}

static void list_addresses(char *out, size_t outlen) {
    out[0] = 0;
    struct ifaddrs *ifa, *p;
    if (getifaddrs(&ifa) < 0) return;
    size_t pos = 0;
    for (p = ifa; p; p = p->ifa_next) {
        if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
        if (!(p->ifa_flags & IFF_UP) || (p->ifa_flags & IFF_LOOPBACK)) continue;
        struct sockaddr_in *sa = (struct sockaddr_in *)p->ifa_addr;
        char buf[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &sa->sin_addr, buf, sizeof(buf));
        if (!strncmp(buf, "169.254.", 8)) continue;
        if (pos > 0 && pos + 1 < outlen) out[pos++] = ' ';
        size_t l = strlen(buf);
        if (pos + l < outlen) { memcpy(out + pos, buf, l); pos += l; out[pos] = 0; }
    }
    freeifaddrs(ifa);
    if (pos == 0) snprintf(out, outlen, "(nessuna rete)");
}

static int run_server(Server *sv) {
    if (!server_bind(sv)) return 1;
    char buf[MAX_PACKET];
    while (!stop_flag) {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        ssize_t n = recvfrom(sv->sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &flen);
        if (n > 0 && from.sin_family == AF_INET) handle_packet(sv, buf, (int)n, &from);
        server_cleanup(sv);
    }
    if (sv->act->pressed) actions_up(sv->act);
    close(sv->sock);
    sv->sock = -1;
    return 0;
}

static int run_test(const char *cfg_path, const char *log_path) {
    Settings cfg;
    settings_load(&cfg, cfg_path);
    LogOutput out;
    if (!log_output_init(&out, log_path)) {
        fprintf(stderr, "apertura log %s: %s\n", log_path, strerror(errno));
        return 1;
    }
    Actions act = { .cfg = &cfg, .out = &out.base };
    Server sv = { .cfg = &cfg, .act = &act, .bind_addr = htonl(INADDR_LOOPBACK) };
    int rc = run_server(&sv);
    out.base.close(&out.base);
    return rc;
}

static int run_real(void) {
    char path[512];
    settings_default_path(path);
    Settings cfg;
    settings_load(&cfg, path);
    float density = 1.0f;
    const char *scale = getenv("GDK_SCALE");
    if (scale) {
        float v = strtof(scale, NULL);
        if (v >= 0.5f && v <= 10.0f) density = v;
    }

    /* Scelta backend: prima uinput (kernel), poi XTEST se c'è un display X11.
     * Ordine motivato: uinput funziona su qualsiasi ambiente grafico (incluso
     * Wayland); XTEST solo con X11, ma salva quando uinput è bloccato
     * (termux-x11 su Android, container senza /dev/uinput esposto…). */
    UinputOutput ui;
    XtestOutput xt;
    Output *out = NULL;
    const char *backend = NULL;
    if (uinput_output_init(&ui, density)) {
        out = &ui.base;
        backend = "/dev/uinput";
    } else if (getenv("DISPLAY") && getenv("DISPLAY")[0] && xtest_output_init(&xt, density)) {
        out = &xt.base;
        backend = "XTEST";
    } else {
        fprintf(stderr,
            "Nessun backend disponibile per inviare eventi:\n"
            "  - /dev/uinput non si apre: %s\n"
            "    (serve l'utente nel gruppo \"input\" o la regola udev inclusa)\n"
            "  - $DISPLAY: %s\n"
            "Installa il pacchetto .deb (porta la regola udev) e aggiungi\n"
            "l'utente al gruppo \"input\", oppure esegui pebble-mouse dentro\n"
            "una sessione X11.\n",
            strerror(errno),
            getenv("DISPLAY") && getenv("DISPLAY")[0] ? "presente ma XTEST non disponibile" : "vuoto");
        return 1;
    }

    Actions act = { .cfg = &cfg, .out = out };
    Server sv = { .cfg = &cfg, .act = &act, .bind_addr = htonl(INADDR_ANY), .sock = -1 };
    if (!server_bind(&sv)) { out->close(out); return 1; }

    char addrs[256];
    list_addresses(addrs, sizeof(addrs));
    printf("Pebble Mouse per Linux in ascolto (backend: %s).\n", backend);
    printf("Scrivi questi dati nelle impostazioni di Pebble Mouse (app sul telefono), modalità Wi-Fi:\n");
    printf("  Indirizzo IP: %s\n", addrs);
    printf("  Porta:        %d\n", cfg.port);
    printf("  PIN:          %s\n", cfg.pin);
    printf("Ctrl+C per uscire.\n");
    fflush(stdout);

    int had_client = 0;
    while (!stop_flag) {
        char buf[MAX_PACKET];
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        if (sv.sock < 0) {
            if (!server_bind(&sv)) return 1;
        }
        ssize_t n = recvfrom(sv.sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &flen);
        if (n > 0 && from.sin_family == AF_INET) handle_packet(&sv, buf, (int)n, &from);
        server_cleanup(&sv);
        if (sv.has_client != had_client) {
            if (sv.has_client) printf("Telefono collegato (%s)\n", sv.client_ip);
            else printf("In attesa del telefono...\n");
            fflush(stdout);
            had_client = sv.has_client;
        }
    }
    if (act.pressed) actions_up(&act);
    if (sv.sock >= 0) close(sv.sock);
    out->close(out);
    printf("Pebble Mouse chiuso.\n");
    return 0;
}

int main(int argc, char **argv) {
    /* Non vogliamo che una scrittura su socket chiuso ci termini (MSG_NOSIGNAL
     * copre send; per sicurezza ignoriamo SIGPIPE comunque). */
    struct sigaction sa_ign = { .sa_handler = SIG_IGN };
    sigaction(SIGPIPE, &sa_ign, NULL);
    /* Non aspettiamo i figli lanciati per il testo. */
    struct sigaction sa_chld = { .sa_handler = SIG_DFL, .sa_flags = SA_NOCLDWAIT };
    sigaction(SIGCHLD, &sa_chld, NULL);
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    /* "--test <cfg> <log>" per le prove automatiche; "-v" / "--verbose" logga
     * ogni pacchetto ricevuto. */
    int test_mode = 0;
    const char *cfg_arg = NULL, *log_arg = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v") || !strcmp(argv[i], "--verbose")) verbose = 1;
        else if (!strcmp(argv[i], "--test") && i + 2 < argc) {
            test_mode = 1;
            cfg_arg = argv[i + 1];
            log_arg = argv[i + 2];
            i += 2;
        } else {
            fprintf(stderr,
                "Uso: %s [-v]              (ascolta e muove il mouse)\n"
                "     %s --test <impostazioni> <log>  (prove automatiche)\n",
                argv[0], argv[0]);
            return 1;
        }
    }
    if (test_mode) return run_test(cfg_arg, log_arg);
    return run_real();
}

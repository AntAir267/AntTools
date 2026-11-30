/* AntTools controllers: the core (ant_pad.h says what and why). No SDL here. */
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "ant_pad.h"

typedef struct {
    int connected, keyboard, type;
    unsigned seq;                       /* connection order */
    char id[112], name[112];
    uint8_t button[ANT_PAD_BUTTONS];
    int axis[ANT_PAD_AXES];
} Pad;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Pad pads[ANT_PAD_MAX_SLOTS];
static unsigned next_seq = 1, changes;
static double dead = 0.06 * 32767;
static int nplayers = 1, kb_player, last_controller, active = -1, rumble_on = 1;
static char player_id[ANT_PAD_MAX_PLAYERS][112];   /* players 2..n: their controller ("" waiting) */
static int remap[ANT_PAD_BUTTONS];                  /* source button -> the button it acts as */
static void (*change_fn)(void);
static void (*rumble_fn)(int, uint16_t, uint16_t, uint32_t);
static void (*log_fn)(const char *);

void ant_pad_log(void (*fn)(const char *)) { log_fn = fn; }

void ant_pad__log(const char *fmt, ...)
{
    if (!log_fn)
        return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log_fn(buf);
}

static void remap_reset(void)
{
    for (int b = 0; b < ANT_PAD_BUTTONS; b++)
        remap[b] = b;
}

__attribute__((constructor)) static void init(void) { remap_reset(); }

static int clamp16(double v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : (int)lround(v); }

/* after a change: count it, tell the toolkit (outside the lock) */
static void changed(void)
{
    __atomic_add_fetch(&changes, 1, __ATOMIC_RELAXED);
    if (change_fn)
        change_fn();
}

unsigned ant_pad_changes(void) { return __atomic_load_n(&changes, __ATOMIC_RELAXED); }
void ant_pad_on_change(void (*fn)(void)) { change_fn = fn; }

/* ------------------------------------------------------------------ names */
static const struct { const char *name; int button; } button_names[] = {
    {"A", ANT_PAD_A}, {"B", ANT_PAD_B}, {"X", ANT_PAD_X}, {"Y", ANT_PAD_Y}, {"BACK", ANT_PAD_BACK},
    {"VIEW", ANT_PAD_BACK}, {"SELECT", ANT_PAD_BACK}, {"GUIDE", ANT_PAD_GUIDE}, {"START", ANT_PAD_START},
    {"MENU", ANT_PAD_START}, {"LS", ANT_PAD_LSTICK}, {"L3", ANT_PAD_LSTICK}, {"RS", ANT_PAD_RSTICK},
    {"R3", ANT_PAD_RSTICK}, {"LB", ANT_PAD_LB}, {"RB", ANT_PAD_RB}, {"UP", ANT_PAD_DUP},
    {"DOWN", ANT_PAD_DDOWN}, {"LEFT", ANT_PAD_DLEFT}, {"RIGHT", ANT_PAD_DRIGHT}, {"MISC", ANT_PAD_MISC1},
};
static const char *const axis_names[ANT_PAD_AXES] = {"LX", "LY", "RX", "RY", "LT", "RT"};

int ant_pad_button_of(const char *name)
{
    for (size_t k = 0; k < sizeof button_names / sizeof *button_names; k++)
        if (!strcasecmp(name, button_names[k].name))
            return button_names[k].button;
    return -1;
}

int ant_pad_axis_of(const char *name)
{
    for (int a = 0; a < ANT_PAD_AXES; a++)
        if (!strcasecmp(name, axis_names[a]))
            return a;
    return -1;
}

const char *ant_pad_button_name(int button)
{
    for (size_t k = 0; k < sizeof button_names / sizeof *button_names; k++)
        if (button_names[k].button == button)
            return button_names[k].name;
    return "?";
}

const char *ant_pad__axis_name(int axis) { return axis >= 0 && axis < ANT_PAD_AXES ? axis_names[axis] : "?"; }

/* ------------------------------------------------------------------ players (lock held) */
static int player_locked(int s)
{
    if (s < 0 || s >= ANT_PAD_MAX_SLOTS || !pads[s].connected)
        return -1;
    if (pads[s].keyboard)
        return nplayers > 1 && kb_player < nplayers ? kb_player : 0;
    for (int p = 1; p < nplayers; p++)
        if (player_id[p][0] && !strcmp(player_id[p], pads[s].id))
            return p;
    return 0;
}

/* a controller with no player yet takes the first player waiting, once player 1 has one */
static void claim_locked(int s)
{
    if (nplayers <= 1 || pads[s].keyboard || player_locked(s) != 0)
        return;
    int p1 = 0;
    for (int t = 0; t < ANT_PAD_MAX_SLOTS && !p1; t++)
        p1 = t != s && pads[t].connected && !pads[t].keyboard && player_locked(t) == 0;
    if (!p1)
        return;
    for (int p = 1; p < nplayers; p++)
        if (!player_id[p][0]) {
            snprintf(player_id[p], sizeof player_id[p], "%s", pads[s].id);
            ant_pad__log("PAD: controller %d (%s) is player %d", s, pads[s].id, p + 1);
            return;
        }
}

void ant_pad_players(int n)
{
    n = n < 1 ? 1 : n > ANT_PAD_MAX_PLAYERS ? ANT_PAD_MAX_PLAYERS : n;
    pthread_mutex_lock(&lock);
    nplayers = n;
    memset(player_id, 0, sizeof player_id);
    int order[ANT_PAD_MAX_SLOTS], k = 0;            /* real controllers, in connection order */
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
        if (pads[s].connected && !pads[s].keyboard)
            order[k++] = s;
    for (int a = 1; a < k; a++)
        for (int b = a; b > 0 && pads[order[b]].seq < pads[order[b - 1]].seq; b--) {
            int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t;
        }
    for (int i = 1; i < k; i++)
        claim_locked(order[i]);
    pthread_mutex_unlock(&lock);
    ant_pad__log("PAD: players %d", n);
    changed();
}

int ant_pad_player_count(void) { return nplayers; }

int ant_pad_player_of(int slot)
{
    pthread_mutex_lock(&lock);
    int p = player_locked(slot);
    pthread_mutex_unlock(&lock);
    return p;
}

void ant_pad_keyboard_player(int player)
{
    pthread_mutex_lock(&lock);
    kb_player = player < 0 ? 0 : player >= ANT_PAD_MAX_PLAYERS ? ANT_PAD_MAX_PLAYERS - 1 : player;
    pthread_mutex_unlock(&lock);
    changed();
}

/* ------------------------------------------------------------------ state */
/* merge the controllers `in` picks into st (lock held) */
static int gather_locked(AntPadState *st, int (*in)(int k, int s), int k)
{
    memset(st, 0, sizeof *st);
    double best[2] = {0, 0};
    int any = 0;
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++) {
        if (!in(k, s))
            continue;
        any = 1;
        for (int j = 0; j < 2; j++) {   /* the stick pushed furthest, past the dead zone */
            int x = pads[s].axis[j * 2], y = pads[s].axis[j * 2 + 1];
            double r = hypot(x, y), m = r > dead ? (r - dead) / (32767 - dead) * 32767 / r : 0;
            if (r * m > best[j]) {
                best[j] = r * m;
                st->axis[j * 2] = (int16_t)clamp16(x * m);
                st->axis[j * 2 + 1] = (int16_t)clamp16(y * m);
            }
        }
        for (int t = ANT_PAD_LT; t <= ANT_PAD_RT; t++)
            if (pads[s].axis[t] > st->axis[t])
                st->axis[t] = (int16_t)clamp16(pads[s].axis[t]);
        for (int b = 0; b < ANT_PAD_BUTTONS; b++)
            if (pads[s].button[b])
                st->button[remap[b]] = 1;
    }
    return any;
}

static int is_player(int p, int s) { return pads[s].connected && player_locked(s) == p; }
static int only(int k, int s) { return s == k && pads[s].connected; }

int ant_pad_player_state(int player, AntPadState *st)
{
    pthread_mutex_lock(&lock);
    int any = gather_locked(st, is_player, player);
    pthread_mutex_unlock(&lock);
    return any;
}

int ant_pad_slot_state(int slot, AntPadState *st)
{
    if (slot < 0 || slot >= ANT_PAD_MAX_SLOTS) {
        memset(st, 0, sizeof *st);
        return 0;
    }
    pthread_mutex_lock(&lock);
    int any = gather_locked(st, only, slot);
    pthread_mutex_unlock(&lock);
    return any;
}

int ant_pad_slot_count(void)
{
    int n = 0;
    pthread_mutex_lock(&lock);
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
        if (pads[s].connected)
            n = s + 1;
    pthread_mutex_unlock(&lock);
    return n;
}

int ant_pad_count(void)
{
    int n = 0;
    pthread_mutex_lock(&lock);
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
        n += pads[s].connected && !pads[s].keyboard;
    pthread_mutex_unlock(&lock);
    return n;
}

int ant_pad_held(int button)
{
    int r = 0;
    pthread_mutex_lock(&lock);
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
        for (int b = 0; b < ANT_PAD_BUTTONS; b++)
            r |= pads[s].connected && pads[s].button[b] && remap[b] == button;
    pthread_mutex_unlock(&lock);
    return r;
}

int ant_pad_controller_last(void) { return last_controller; }
int ant_pad_active_slot(void) { return active; }

static const char *field(int slot, int name)
{
    if (slot < 0 || slot >= ANT_PAD_MAX_SLOTS || !pads[slot].connected)
        return "";
    return name ? pads[slot].name : pads[slot].id;
}
const char *ant_pad_name(int slot) { return field(slot, 1); }

int ant_pad_type(int slot)
{
    if (slot < 0 || slot >= ANT_PAD_MAX_SLOTS)
        return ANT_PAD_TYPE_UNKNOWN;
    pthread_mutex_lock(&lock);
    int t = pads[slot].connected ? pads[slot].keyboard ? ANT_PAD_TYPE_KEYBOARD : pads[slot].type : ANT_PAD_TYPE_UNKNOWN;
    pthread_mutex_unlock(&lock);
    return t;
}

void ant_pad_set_type(int slot, int type)
{
    if (slot < 0 || slot >= ANT_PAD_MAX_SLOTS)
        return;
    pthread_mutex_lock(&lock);
    if (pads[slot].connected)
        pads[slot].type = type;
    pthread_mutex_unlock(&lock);
}
const char *ant_pad_id(int slot) { return field(slot, 0); }

/* ------------------------------------------------------------------ controllers come and go */
static int attach(const char *id, const char *name, int keyboard)
{
    int slot = -1;
    pthread_mutex_lock(&lock);
    for (int s = 0; s < ANT_PAD_MAX_SLOTS && slot < 0; s++)
        if (!pads[s].connected)
            slot = s;
    if (slot >= 0) {
        Pad *p = &pads[slot];
        memset(p, 0, sizeof *p);
        p->connected = 1;
        p->keyboard = keyboard;
        p->seq = next_seq++;
        const char *base = id && *id ? id : "controller";
        snprintf(p->id, sizeof p->id, "%s", base);
        snprintf(p->name, sizeof p->name, "%s", name && *name ? name : "Controller");
        for (int n = 2, clash = 1; clash; n++) {   /* identical twins with no serial: "#2", "#3" */
            clash = 0;
            for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
                if (s != slot && pads[s].connected && !strcmp(pads[s].id, p->id)) {
                    snprintf(p->id, sizeof p->id, "%s#%d", base, n);
                    clash = 1;
                    break;
                }
        }
        claim_locked(slot);             /* split screen: a waiting player takes a new controller */
    }
    pthread_mutex_unlock(&lock);
    ant_pad__log("PAD: %s \"%s\" connected (%d)", keyboard ? "keyboard" : "controller", name ? name : "?", slot);
    if (slot >= 0 && !keyboard) {
        last_controller = 1;
        active = slot;
    }
    if (slot >= 0)
        changed();
    return slot;
}

int ant_pad_attach(const char *id, const char *name) { return attach(id, name, 0); }
int ant_pad_attach_keyboard(const char *name) { return attach("keyboard", name ? name : "Keyboard", 1); }

void ant_pad_detach(int slot)
{
    if (slot < 0 || slot >= ANT_PAD_MAX_SLOTS)
        return;
    pthread_mutex_lock(&lock);
    int was = pads[slot].connected;
    memset(&pads[slot], 0, sizeof pads[slot]);      /* (its player, if it had one, waits for it) */
    int left = 0;
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
        left += pads[s].connected && !pads[s].keyboard;
    pthread_mutex_unlock(&lock);
    if (!was)
        return;
    ant_pad__log("PAD: controller %d disconnected", slot);
    if (active == slot)
        active = -1;
    if (!left)
        last_controller = 0;
    changed();
}

void ant_pad_axis(int slot, int axis, int value)
{
    if (slot < 0 || slot >= ANT_PAD_MAX_SLOTS || axis < 0 || axis >= ANT_PAD_AXES)
        return;
    pthread_mutex_lock(&lock);
    int ok = pads[slot].connected, kb = pads[slot].keyboard;
    if (ok)
        pads[slot].axis[axis] = value;
    pthread_mutex_unlock(&lock);
    if (!ok)
        return;
    if (abs(value) > 12000) {
        last_controller = !kb;
        active = slot;
    }
    changed();
}

void ant_pad_button(int slot, int button, int down)
{
    if (slot < 0 || slot >= ANT_PAD_MAX_SLOTS || button < 0 || button >= ANT_PAD_BUTTONS)
        return;
    pthread_mutex_lock(&lock);
    int ok = pads[slot].connected, kb = pads[slot].keyboard;
    if (ok)
        pads[slot].button[button] = down != 0;
    pthread_mutex_unlock(&lock);
    if (!ok)
        return;
    if (down) {
        last_controller = !kb;
        active = slot;
    }
    changed();
}

/* ------------------------------------------------------------------ settings */
void ant_pad_deadzone(double percent)
{
    percent = percent < 0 ? 0 : percent > 90 ? 90 : percent;
    pthread_mutex_lock(&lock);
    dead = percent / 100 * 32767;
    pthread_mutex_unlock(&lock);
    changed();
}

int ant_pad_remap(const char *spec)
{
    int bad = 0, map[ANT_PAD_BUTTONS];
    for (int b = 0; b < ANT_PAD_BUTTONS; b++)
        map[b] = b;
    char *copy = strdup(spec ? spec : ""), *save = NULL;
    for (char *tok = strtok_r(copy, ", \t\n", &save); tok; tok = strtok_r(NULL, ", \t\n", &save)) {
        char *eq = strchr(tok, '=');
        int from = -1, to = -1;
        if (eq) {
            *eq = 0;
            from = ant_pad_button_of(tok);
            to = ant_pad_button_of(eq + 1);
        }
        if (from < 0 || to < 0) {
            ant_pad__log("PAD: remap: \"%s\" is not BUTTON=BUTTON", tok);
            bad++;
            continue;
        }
        map[from] = to;
    }
    free(copy);
    pthread_mutex_lock(&lock);
    memcpy(remap, map, sizeof remap);
    pthread_mutex_unlock(&lock);
    changed();
    return bad;
}

/* ------------------------------------------------------------------ rumble */
void ant_pad_rumble_sink(void (*fn)(int, uint16_t, uint16_t, uint32_t)) { rumble_fn = fn; }
void ant_pad_rumble_enable(int on) { rumble_on = on != 0; }

void ant_pad_rumble(int player, uint16_t low, uint16_t high, uint32_t ms)
{
    if (!rumble_fn)
        return;
    int to[ANT_PAD_MAX_SLOTS], n = 0;
    pthread_mutex_lock(&lock);
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
        if (pads[s].connected && !pads[s].keyboard && (player < 0 || player_locked(s) == player))
            to[n++] = s;
    pthread_mutex_unlock(&lock);
    for (int i = 0; i < n; i++)
        rumble_fn(to[i], rumble_on ? low : 0, rumble_on ? high : 0, ms);
}

void ant_pad_rumble_slot(int slot, uint16_t low, uint16_t high, uint32_t ms)
{
    if (!rumble_fn || slot < 0 || slot >= ANT_PAD_MAX_SLOTS)
        return;
    pthread_mutex_lock(&lock);
    int ok = pads[slot].connected && !pads[slot].keyboard;
    pthread_mutex_unlock(&lock);
    if (ok)
        rumble_fn(slot, rumble_on ? low : 0, rumble_on ? high : 0, ms);
}

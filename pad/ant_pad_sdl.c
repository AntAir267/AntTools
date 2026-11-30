/* AntTools controllers: SDL3 gamepads and the keyboard into the core (ant_pad.h).
   From AntiStatic's runtime/win32/win.c (identity, rumble) and Ant2DS's runtime/platform.c
   (the keyboard alongside). */
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>
#include "ant_pad.h"

void ant_pad__log(const char *fmt, ...);

_Static_assert((int)SDL_GAMEPAD_BUTTON_SOUTH == ANT_PAD_A && (int)SDL_GAMEPAD_BUTTON_START == ANT_PAD_START &&
               (int)SDL_GAMEPAD_BUTTON_DPAD_UP == ANT_PAD_DUP && (int)SDL_GAMEPAD_BUTTON_MISC1 == ANT_PAD_MISC1 &&
               (int)SDL_GAMEPAD_BUTTON_COUNT <= ANT_PAD_BUTTONS, "ant_pad.h numbers buttons as SDL3");
_Static_assert((int)SDL_GAMEPAD_AXIS_LEFTX == ANT_PAD_LX && (int)SDL_GAMEPAD_AXIS_RIGHT_TRIGGER == ANT_PAD_RT &&
               (int)SDL_GAMEPAD_AXIS_COUNT == ANT_PAD_AXES, "ant_pad.h numbers axes as SDL3");

#define SLOT_PROP "anttools.pad.slot"
static SDL_Gamepad *gamepad[ANT_PAD_MAX_SLOTS];     /* by core slot */
static int flags_now, kb_slot = -1;

/* the keyboard: scancode -> button, or axis at full travel one way */
typedef struct { SDL_Scancode key; int button, axis, dir; } Bind;
static Bind binds[64];
static int nbinds;
static int8_t kb_axis_keys[ANT_PAD_AXES][2];        /* which way each axis's keys are held: [-, +] */

static int slot_of(SDL_JoystickID id)
{
    SDL_Gamepad *g = SDL_GetGamepadFromID(id);
    if (!g)
        return -1;
    return (int)(intptr_t)SDL_GetPointerProperty(SDL_GetGamepadProperties(g), SLOT_PROP, NULL) - 1;
}

static void sink(int slot, uint16_t low, uint16_t high, uint32_t ms)
{
    if (slot >= 0 && slot < ANT_PAD_MAX_SLOTS && gamepad[slot])
        SDL_RumbleGamepad(gamepad[slot], low, high, ms);
}

static void added(SDL_JoystickID id)
{
    if (slot_of(id) >= 0 || (flags_now & ANT_PAD_SDL_NO_GAMEPADS))
        return;                         /* known already, or a scripted test (its controller only) */
    SDL_Gamepad *g = SDL_OpenGamepad(id);
    if (!g)
        return;
    char guid[64], key[160];
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), guid, sizeof guid);
    const char *serial = SDL_GetGamepadSerial(g), *name = SDL_GetGamepadName(g);
    SDL_snprintf(key, sizeof key, "%s/%s", guid, serial ? serial : "");
    int slot = ant_pad_attach(key, name ? name : "Controller");
    if (slot < 0) {
        SDL_CloseGamepad(g);
        return;
    }
    gamepad[slot] = g;
    switch (SDL_GetGamepadType(g)) {
    case SDL_GAMEPAD_TYPE_XBOX360: case SDL_GAMEPAD_TYPE_XBOXONE:
        ant_pad_set_type(slot, ANT_PAD_TYPE_XBOX); break;
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5:
        ant_pad_set_type(slot, ANT_PAD_TYPE_PLAYSTATION); break;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        ant_pad_set_type(slot, ANT_PAD_TYPE_SWITCH); break;
    case SDL_GAMEPAD_TYPE_UNKNOWN: break;
    default: ant_pad_set_type(slot, ANT_PAD_TYPE_OTHER); break;
    }
    SDL_SetPointerProperty(SDL_GetGamepadProperties(g), SLOT_PROP, (void *)(intptr_t)(slot + 1));
    /* what it holds already (a button held while plugging in, a trigger resting off zero) */
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (SDL_GetGamepadButton(g, (SDL_GamepadButton)b))
            ant_pad_button(slot, b, 1);
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++)
        if (SDL_GetGamepadAxis(g, (SDL_GamepadAxis)a))
            ant_pad_axis(slot, a, SDL_GetGamepadAxis(g, (SDL_GamepadAxis)a));
}

static void removed(SDL_JoystickID id)
{
    int slot = slot_of(id);
    SDL_Gamepad *g = SDL_GetGamepadFromID(id);
    if (slot >= 0) {
        ant_pad_detach(slot);
        gamepad[slot] = NULL;
    }
    if (g)
        SDL_CloseGamepad(g);
}

/* default keys: Ant2DS's layout in Xbox terms (arrows the left stick, WASD the D-pad) */
static const char *const default_keys =
    "Left=LX-,Right=LX+,Up=LY-,Down=LY+,W=UP,S=DOWN,A=LEFT,D=RIGHT,K=A,J=B,I=X,U=Y,Q=LB,E=RB,"
    "1=LT+,3=RT+,Return=START,Backspace=BACK";

int ant_pad_sdl_keys(const char *spec)
{
    int bad = 0;
    Bind nb[64];
    int n = 0;
    char *copy = strdup(spec ? spec : default_keys), *save = NULL;
    for (char *tok = strtok_r(copy, ",\t\n", &save); tok && n < 64; tok = strtok_r(NULL, ",\t\n", &save)) {
        char *eq = strrchr(tok, '=');
        if (!eq || eq == tok) {
            bad++;
            continue;
        }
        *eq = 0;
        char *what = eq + 1;
        Bind b = {SDL_GetScancodeFromName(tok), -1, -1, 0};
        size_t len = strlen(what);
        if (len > 1 && (what[len - 1] == '+' || what[len - 1] == '-')) {
            b.dir = what[len - 1] == '+' ? 1 : -1;
            what[len - 1] = 0;
            b.axis = ant_pad_axis_of(what);
        } else
            b.button = ant_pad_button_of(what);
        if (b.key == SDL_SCANCODE_UNKNOWN || (b.button < 0 && b.axis < 0)) {
            ant_pad__log("PAD: keys: \"%s=%s\" not read", tok, eq + 1);
            bad++;
            continue;
        }
        nb[n++] = b;
    }
    free(copy);
    memcpy(binds, nb, n * sizeof *nb);
    nbinds = n;
    memset(kb_axis_keys, 0, sizeof kb_axis_keys);
    return bad;
}

static int key_event(const SDL_KeyboardEvent *k)
{
    if (kb_slot < 0 || k->repeat)
        return 0;
    int hit = 0;
    for (int i = 0; i < nbinds; i++) {
        if (binds[i].key != k->scancode)
            continue;
        hit = 1;
        if (binds[i].button >= 0)
            ant_pad_button(kb_slot, binds[i].button, k->down);
        else {
            int a = binds[i].axis;
            kb_axis_keys[a][binds[i].dir > 0] = k->down;
            int v = (kb_axis_keys[a][1] ? 32767 : 0) - (kb_axis_keys[a][0] && a < ANT_PAD_LT ? 32767 : 0);
            ant_pad_axis(kb_slot, a, v);
        }
    }
    return hit;
}

void ant_pad_sdl_init(int flags)
{
    flags_now = flags;
    ant_pad_rumble_sink(sink);
    if (!nbinds)
        ant_pad_sdl_keys(NULL);
    if ((flags & ANT_PAD_SDL_KEYBOARD) && kb_slot < 0)
        kb_slot = ant_pad_attach_keyboard("Keyboard");
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n; i++)
        added(ids[i]);
    SDL_free(ids);
}

int ant_pad_sdl_event(const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED: added(e->gdevice.which); return 1;
    case SDL_EVENT_GAMEPAD_REMOVED: removed(e->gdevice.which); return 1;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: ant_pad_axis(slot_of(e->gaxis.which), e->gaxis.axis, e->gaxis.value); return 1;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        ant_pad_button(slot_of(e->gbutton.which), e->gbutton.button, e->gbutton.down);
        return 1;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        return key_event(&e->key);
    default:
        return 0;
    }
}

void ant_pad_sdl_quit(void)
{
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
        if (gamepad[s]) {
            SDL_RumbleGamepad(gamepad[s], 0, 0, 0);
            ant_pad_detach(s);
            SDL_CloseGamepad(gamepad[s]);
            gamepad[s] = NULL;
        }
    if (kb_slot >= 0)
        ant_pad_detach(kb_slot);
    kb_slot = -1;
}

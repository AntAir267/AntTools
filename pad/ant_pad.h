/* AntTools controllers: every controller works, whenever it is plugged in (GAME-GOALS).
 *
 * Three parts, each usable alone:
 *   ant_pad.c         the core, no SDL: controllers come and go, players, merging, dead zone,
 *                     remapping, rumble requests. A toolkit reads players' merged states (or one
 *                     controller's) and gives them to its game in the game's own form (DirectInput
 *                     joysticks, an Xbox or PS2 pad, the 3DS's buttons).
 *   ant_pad_sdl.c     SDL3: finds gamepads (any order, late, unplugged, several devices for one
 *                     handheld controller), feeds the core, plays rumble; the keyboard as one more
 *                     controller with rebindable keys.
 *   ant_pad_script.c  a scripted controller for headless tests, fed through the same calls.
 *
 * The rules (GAME-GOALS "Every controller works"):
 * - Outside split screen (ant_pad_players(1)) every controller and the keyboard drive player 1:
 *   buttons held on any, each stick and trigger from the controller pushing it furthest.
 * - ant_pad_players(n) starts split screen: the controllers connected take players 2..n in the
 *   order they were connected (the first stays player 1), each tied to its identity, so unplugging
 *   one doesn't reshuffle the others; its player waits for it, and a controller plugged in late
 *   takes a waiting player. The keyboard stays with player 1 unless ant_pad_keyboard_player says.
 *   ant_pad_players(1) is back to the menus: everything is player 1's again.
 * - Games with their own way to claim a slot (press Start) read each controller on its own:
 *   ant_pad_slot_state, ant_pad_slot_count.
 *
 * Buttons and axes are numbered as SDL3's SDL_GamepadButton and SDL_GamepadAxis (ant_pad_sdl.c
 * checks), so AntiStatic's PAD_* names are the same numbers. Sticks -32768..32767 (+ right/down),
 * triggers 0..32767.
 *
 * Thread-safe: every call takes one lock. Built from AntiStatic's runtime/win32/pad.c (itself from
 * offroad-native's and etm-native's), Ant2DS's runtime/platform.c (the keyboard alongside).
 * Unlicense. */
#pragma once
#include <stdint.h>

enum { ANT_PAD_A, ANT_PAD_B, ANT_PAD_X, ANT_PAD_Y, ANT_PAD_BACK, ANT_PAD_GUIDE, ANT_PAD_START,
       ANT_PAD_LSTICK, ANT_PAD_RSTICK, ANT_PAD_LB, ANT_PAD_RB, ANT_PAD_DUP, ANT_PAD_DDOWN,
       ANT_PAD_DLEFT, ANT_PAD_DRIGHT, ANT_PAD_MISC1, ANT_PAD_BUTTONS = 26 };
enum { ANT_PAD_LX, ANT_PAD_LY, ANT_PAD_RX, ANT_PAD_RY, ANT_PAD_LT, ANT_PAD_RT, ANT_PAD_AXES };
#define ANT_PAD_MAX_PLAYERS 4
#define ANT_PAD_MAX_SLOTS 16

typedef struct { uint8_t button[ANT_PAD_BUTTONS]; int16_t axis[ANT_PAD_AXES]; } AntPadState;

/* ---- controllers come and go (ant_pad_sdl.c, ant_pad_script.c, or a toolkit's own source) */
/* id: the controller's identity (GUID + serial); an identical twin without a serial becomes
   "id#2". Returns its slot, -1 if none free. keyboard: the keyboard's own slot (not counted as a
   controller, never claims a player by itself). */
int ant_pad_attach(const char *id, const char *name);
int ant_pad_attach_keyboard(const char *name);
void ant_pad_detach(int slot);
void ant_pad_button(int slot, int button, int down);
void ant_pad_axis(int slot, int axis, int value);

/* ---- reading */
int ant_pad_player_state(int player, AntPadState *st);   /* merged, dead zone applied; 0 if nothing drives it */
int ant_pad_slot_state(int slot, AntPadState *st);       /* one controller alone; 0 if not connected */
int ant_pad_slot_count(void);                             /* highest slot + 1 (loop bound for slot_state) */
int ant_pad_count(void);                                  /* real controllers connected (not the keyboard) */
int ant_pad_held(int button);                             /* on any controller or the keyboard */
int ant_pad_controller_last(void);                        /* the device used last was a controller (button prompts) */
int ant_pad_active_slot(void);                            /* the slot used last, -1 none */
const char *ant_pad_name(int slot);                       /* as attached; "" if not connected */
/* the button layout a controller has, for prompts (ant_pad_active_slot's, say). The SDL part sets
   it from SDL_GetGamepadType; other sources may with ant_pad_set_type. */
enum { ANT_PAD_TYPE_UNKNOWN, ANT_PAD_TYPE_XBOX, ANT_PAD_TYPE_PLAYSTATION, ANT_PAD_TYPE_SWITCH,
       ANT_PAD_TYPE_OTHER, ANT_PAD_TYPE_KEYBOARD };
int ant_pad_type(int slot);                               /* UNKNOWN if not connected */
void ant_pad_set_type(int slot, int type);
const char *ant_pad_id(int slot);
unsigned ant_pad_changes(void);                           /* bumps on every change (cheap "anything new?") */
void ant_pad_on_change(void (*fn)(void));                 /* called after each change, outside the lock */

/* ---- players */
void ant_pad_players(int n);                              /* 1: menus, everything is player 1; 2..4 split screen */
int ant_pad_player_count(void);
int ant_pad_player_of(int slot);                          /* 0-based, -1 not connected */
void ant_pad_keyboard_player(int player);                 /* the keyboard's player in split screen (default 0) */

/* ---- settings */
void ant_pad_deadzone(double percent);                    /* round stick dead zone (default 6), rest stretched */
/* remap buttons for every controller: "A=B,B=A,LB=RB" (names as the script's; "" resets).
   Returns the number of entries it couldn't read. */
int ant_pad_remap(const char *spec);
int ant_pad_button_of(const char *name);                  /* "A", "START", "UP", "LS"... -1 unknown */
int ant_pad_axis_of(const char *name);                    /* "LX".."RT", -1 unknown */
const char *ant_pad_button_name(int button);

/* ---- rumble: low and high motor 0..65535 for ms (0xffffffff: until changed) on every
   controller of a player (-1: all). The SDL part plays it; a toolkit can set its own sink. */
void ant_pad_rumble(int player, uint16_t low, uint16_t high, uint32_t ms);
void ant_pad_rumble_slot(int slot, uint16_t low, uint16_t high, uint32_t ms);   /* one controller alone */
void ant_pad_rumble_sink(void (*fn)(int slot, uint16_t low, uint16_t high, uint32_t ms));
void ant_pad_rumble_enable(int on);                       /* off for deterministic test runs */

/* ---- SDL3 (ant_pad_sdl.c; needs SDL_INIT_GAMEPAD). The core's rumble sink becomes SDL's. */
union SDL_Event;
#define ANT_PAD_SDL_KEYBOARD 1                            /* the keyboard is a controller too (player 1's) */
#define ANT_PAD_SDL_NO_GAMEPADS 2                         /* a scripted test: real gamepads ignored */
void ant_pad_sdl_init(int flags);                         /* opens what is plugged in now */
int ant_pad_sdl_event(const union SDL_Event *e);          /* 1 if it was a gamepad or bound key event */
/* keyboard bindings, "W=UP,S=DOWN,Left=LX-,Right=LX+,Return=START" (SDL scancode names; an axis
   with - or + is that direction at full travel). Replaces the bindings; returns entries not read. */
int ant_pad_sdl_keys(const char *spec);
void ant_pad_sdl_quit(void);                              /* motors off, controllers closed */

/* ---- the scripted controller (ant_pad_script.c) */
/* "frame:BUTTON*hold,frame:AXIS=value*hold,...", e.g. "900:A*10,1600:LX=-32768*60". Buttons as
   ant_pad_button_of, axes LX LY RX RY LT RT (back to rest after the hold, default 3 frames).
   "frame:JOIN" connects a second controller, "frame:2.A" / "frame:P2.RT=32767*60" are its inputs
   (also connected by its first input); JOIN3, 3.A ... likewise. "frame:PLUG", "frame:UNPLUG",
   "frame:PLUG2" (another controller swapped in): if the first of these plugs one in, there is no
   controller at start-up. "+N:" counts from the mark (ant_pad_script_mark); "~N:" counts film
   ticks instead (ant_pad_script_film_tick). Returns the number of entries it couldn't read
   (logged through the log function, if set). */
int ant_pad_script(const char *spec);
void ant_pad_script_frame(unsigned long frame);           /* once per presented frame */
void ant_pad_script_film_tick(void);                      /* once per wait while a film plays */
void ant_pad_script_mark(unsigned long frame);            /* "+N:" counts from here */
void ant_pad_log(void (*fn)(const char *line));           /* where the parts log ("PAD: ...") */

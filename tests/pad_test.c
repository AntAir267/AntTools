/* Tests for pad/: make -C tests pad  (the core and script; with SDL3 also the keyboard).
   GAME-GOALS asks for a scripted second controller and a scripted late plug-in: both below. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../pad/ant_pad.h"
#ifdef WITH_SDL
#include <SDL3/SDL.h>
#endif

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static AntPadState st;
static int p(int player) { return ant_pad_player_state(player, &st); }

static int rumbled[ANT_PAD_MAX_SLOTS];
static void sink(int slot, uint16_t lo, uint16_t hi, uint32_t ms) { (void)ms; rumbled[slot] = lo + hi; }

static void reset(void)
{
    for (int s = 0; s < ANT_PAD_MAX_SLOTS; s++)
        ant_pad_detach(s);
    ant_pad_players(1);
    ant_pad_remap("");
    ant_pad_deadzone(6);
    ant_pad_script("");
}

static void merging(void)
{
    reset();
    CHECK(!p(0));
    int a = ant_pad_attach("pad-a", "A"), b = ant_pad_attach("pad-b", "B");
    CHECK(a >= 0 && b >= 0 && ant_pad_count() == 2);
    ant_pad_button(a, ANT_PAD_A, 1);
    ant_pad_button(b, ANT_PAD_START, 1);
    ant_pad_axis(a, ANT_PAD_LX, 10000);
    ant_pad_axis(b, ANT_PAD_LX, -30000);          /* pushed further: wins */
    ant_pad_axis(a, ANT_PAD_RT, 20000);
    ant_pad_axis(b, ANT_PAD_RT, 5000);
    CHECK(p(0) && st.button[ANT_PAD_A] && st.button[ANT_PAD_START]);
    CHECK(st.axis[ANT_PAD_LX] < -29000 && st.axis[ANT_PAD_RT] == 20000);
    ant_pad_axis(a, ANT_PAD_LY, 1000);             /* inside the dead zone: rests */
    ant_pad_axis(b, ANT_PAD_LX, 0);
    ant_pad_axis(a, ANT_PAD_LX, 0);
    p(0);
    CHECK(st.axis[ANT_PAD_LY] == 0);
    ant_pad_detach(b);                             /* what it held lets go */
    p(0);
    CHECK(!st.button[ANT_PAD_START] && st.button[ANT_PAD_A]);
    CHECK(ant_pad_held(ANT_PAD_A) && !ant_pad_held(ANT_PAD_START));
}

static void twins(void)
{
    reset();
    int a = ant_pad_attach("same", "X"), b = ant_pad_attach("same", "X");
    CHECK(!strcmp(ant_pad_id(a), "same") && !strcmp(ant_pad_id(b), "same#2"));
}

static void players(void)
{
    reset();
    int a = ant_pad_attach("pad-a", "A"), b = ant_pad_attach("pad-b", "B"), c = ant_pad_attach("pad-c", "C");
    ant_pad_players(2);
    CHECK(ant_pad_player_of(a) == 0 && ant_pad_player_of(b) == 1 && ant_pad_player_of(c) == 0);
    ant_pad_button(b, ANT_PAD_X, 1);
    CHECK(p(1) && st.button[ANT_PAD_X]);
    CHECK(p(0) && !st.button[ANT_PAD_X]);
    /* player 2's controller unplugged: its player waits for it; nothing reshuffles */
    ant_pad_detach(b);
    CHECK(!p(1) && ant_pad_player_of(c) == 0);
    int b2 = ant_pad_attach("pad-b", "B");         /* back: player 2 again */
    CHECK(ant_pad_player_of(b2) == 1);
    /* a new split screen deals players again in connection order (b2 came back last), and a
       player whose controller is unplugged waits for that one */
    ant_pad_players(3);
    CHECK(ant_pad_player_of(a) == 0 && ant_pad_player_of(c) == 1 && ant_pad_player_of(b2) == 2);
    ant_pad_detach(c);
    CHECK(ant_pad_player_of(b2) == 2);
    int d = ant_pad_attach("pad-d", "D");          /* player 2 waits for c, not for anyone */
    CHECK(ant_pad_player_of(d) == 0);
    int c2 = ant_pad_attach("pad-c", "C");
    CHECK(ant_pad_player_of(c2) == 1);
    /* back to the menus: everything is player 1's */
    ant_pad_players(1);
    CHECK(ant_pad_player_of(b2) == 0 && ant_pad_player_of(d) == 0);
    /* the keyboard stays player 1's unless chosen */
    int k = ant_pad_attach_keyboard(NULL);
    CHECK(ant_pad_count() == 4);              /* a, b2, d, c2; not the keyboard */
    ant_pad_players(2);
    CHECK(ant_pad_player_of(k) == 0);
    ant_pad_keyboard_player(1);
    CHECK(ant_pad_player_of(k) == 1);
    ant_pad_keyboard_player(0);
    /* split screen chosen with no controller but the keyboard: the first controller is player 1's */
    reset();
    ant_pad_attach_keyboard(NULL);
    ant_pad_players(2);
    int first = ant_pad_attach("pad-a", "A"), second = ant_pad_attach("pad-b", "B");
    CHECK(ant_pad_player_of(first) == 0 && ant_pad_player_of(second) == 1);
}

static void remap_and_rumble(void)
{
    reset();
    CHECK(ant_pad_remap("A=B,B=A") == 0 && ant_pad_remap("A=nothing") == 1);
    ant_pad_remap("A=B,B=A");
    int a = ant_pad_attach("pad-a", "A");
    ant_pad_button(a, ANT_PAD_A, 1);
    p(0);
    CHECK(st.button[ANT_PAD_B] && !st.button[ANT_PAD_A] && ant_pad_held(ANT_PAD_B));
    ant_pad_remap("");
    int b = ant_pad_attach("pad-b", "B");
    ant_pad_rumble_sink(sink);
    memset(rumbled, 0, sizeof rumbled);
    ant_pad_rumble(0, 100, 200, 50);
    CHECK(rumbled[a] == 300 && rumbled[b] == 300);  /* rumble on all */
    ant_pad_players(2);
    memset(rumbled, 0, sizeof rumbled);
    ant_pad_rumble(1, 1, 1, 50);
    CHECK(rumbled[a] == 0 && rumbled[b] == 2);
    ant_pad_rumble_enable(0);
    ant_pad_rumble(-1, 9, 9, 50);
    CHECK(rumbled[a] == 0 && rumbled[b] == 0);
    ant_pad_rumble_enable(1);
    ant_pad_players(1);
    memset(rumbled, 0, sizeof rumbled);
    ant_pad_rumble_slot(a, 5, 5, 50);              /* one controller alone */
    CHECK(rumbled[a] == 10 && rumbled[b] == 0);
    int k = ant_pad_attach_keyboard(NULL);
    ant_pad_rumble_slot(k, 5, 5, 50);              /* the keyboard has no motors */
    CHECK(rumbled[k] == 0);
    ant_pad_rumble_sink(NULL);
    /* layout types */
    CHECK(ant_pad_type(a) == ANT_PAD_TYPE_UNKNOWN && ant_pad_type(k) == ANT_PAD_TYPE_KEYBOARD);
    ant_pad_set_type(a, ANT_PAD_TYPE_PLAYSTATION);
    CHECK(ant_pad_type(a) == ANT_PAD_TYPE_PLAYSTATION);
    ant_pad_detach(a);
    CHECK(ant_pad_type(a) == ANT_PAD_TYPE_UNKNOWN);
}

static void script(void)
{
    reset();
    /* a second controller, then the first unplugged and another plugged in late */
    CHECK(ant_pad_script("10:A*5,20:JOIN,30:2.START,40:UNPLUG,50:PLUG2,60:LX=-32768*4,+5:B,bogus") == 1);
    CHECK(ant_pad_count() == 1);
    for (unsigned long f = 0; f < 80; f++) {
        if (f == 70)
            ant_pad_script_mark(70);
        ant_pad_script_frame(f);
        p(0);
        if (f == 12) CHECK(st.button[ANT_PAD_A]);
        if (f == 16) CHECK(!st.button[ANT_PAD_A]);
        if (f == 25) CHECK(ant_pad_count() == 2);
        if (f == 31) CHECK(st.button[ANT_PAD_START]);
        if (f == 45) CHECK(ant_pad_count() == 1);
        if (f == 55) CHECK(ant_pad_count() == 2);
        if (f == 61) CHECK(st.axis[ANT_PAD_LX] == -32768);
        if (f == 66) CHECK(st.axis[ANT_PAD_LX] == 0);
        if (f == 75) CHECK(st.button[ANT_PAD_B]);
    }
    /* none at start-up when the first plugging plugs one in */
    reset();
    ant_pad_script("100:PLUG,110:A");
    CHECK(ant_pad_count() == 0);
}

#ifdef WITH_SDL
static void keyboard(void)
{
    reset();
    CHECK(SDL_Init(SDL_INIT_GAMEPAD));
    ant_pad_sdl_init(ANT_PAD_SDL_KEYBOARD | ANT_PAD_SDL_NO_GAMEPADS);
    CHECK(ant_pad_count() == 0);
    SDL_Event e = {0};
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.down = true;
    e.key.scancode = SDL_SCANCODE_RETURN;
    CHECK(ant_pad_sdl_event(&e));
    e.key.scancode = SDL_SCANCODE_LEFT;
    ant_pad_sdl_event(&e);
    CHECK(p(0) && st.button[ANT_PAD_START] && st.axis[ANT_PAD_LX] == -32767);
    CHECK(!ant_pad_controller_last());
    e.key.scancode = SDL_SCANCODE_F9;              /* not bound: not ours */
    CHECK(!ant_pad_sdl_event(&e));
    CHECK(ant_pad_sdl_keys("Space=A,Z=LT+") == 0 && ant_pad_sdl_keys("Nope=A") == 1);
    ant_pad_sdl_keys("Space=A,Z=LT+");
    e.key.scancode = SDL_SCANCODE_Z;
    ant_pad_sdl_event(&e);
    p(0);
    CHECK(st.axis[ANT_PAD_LT] == 32767);
    ant_pad_sdl_quit();
    SDL_Quit();
}
#endif

int main(void)
{
    merging();
    twins();
    players();
    remap_and_rumble();
    script();
#ifdef WITH_SDL
    keyboard();
#endif
    printf("%s (%d failed)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}

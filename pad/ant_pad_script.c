/* AntTools controllers: the scripted controller for headless tests (ant_pad.h says the format).
   From AntiStatic's runtime/win32/pad.c <PORT_ENV>_PAD, made toolkit-neutral. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "ant_pad.h"

void ant_pad__log(const char *fmt, ...);
const char *ant_pad__axis_name(int axis);

/* kind: 0 a button, 1 an axis, 2 plugging (index 0 unplug, 1 the controller, 2 another one),
   3 another controller joining (index: which, 1..3) */
typedef struct { unsigned long at, release; int kind, index, value, hold, state, who, relative, film; } Press;
static Press *script;
static int nscript, slot_of[ANT_PAD_MAX_PLAYERS] = {-1, -1, -1, -1};
static long mark = -1;
static unsigned long film_ticks;
static const char *const plug_names[3] = {"UNPLUG", "PLUG", "PLUG2"};

static int attach(int who)
{
    static const char *const ids[ANT_PAD_MAX_PLAYERS] = {"script-pad", "script-pad-2", "script-pad-3", "script-pad-4"};
    static const char *const names[ANT_PAD_MAX_PLAYERS] = {"Scripted controller", "Second scripted controller",
                                                           "Third scripted controller", "Fourth scripted controller"};
    if (slot_of[who] < 0)
        slot_of[who] = ant_pad_attach(ids[who], names[who]);
    return slot_of[who];
}

int ant_pad_script(const char *spec)
{
    int bad = 0;
    free(script);
    script = NULL;
    nscript = 0;
    if (!spec || !*spec)
        return 0;
    char *copy = strdup(spec), *save = NULL;
    for (char *tok = strtok_r(copy, ", \t\n", &save); tok; tok = strtok_r(NULL, ", \t\n", &save)) {
        int relative = tok[0] == '+', film = tok[0] == '~';
        char *colon = strchr(tok, ':'), *end = NULL;
        unsigned long at = colon ? strtoul(tok + (relative || film), &end, 10) : 0;
        if (!colon || end != colon) {
            ant_pad__log("PAD: \"%s\" is not frame:BUTTON or frame:AXIS=value", tok);
            bad++;
            continue;
        }
        char *name = colon + 1, *star = strchr(name, '*'), *eq = strchr(name, '=');
        int hold = 3;
        if (star) {
            *star = 0;
            hold = atoi(star + 1) > 0 ? atoi(star + 1) : 1;
        }
        Press p = {at, 0, 0, -1, 1, hold, 0, 0, relative, film};
        if (!strncasecmp(name, "JOIN", 4)) {             /* JOIN, JOIN3, JOIN4 */
            p.kind = 3;
            p.index = name[4] >= '2' && name[4] <= '4' ? name[4] - '1' : 1;
        } else {
            if ((name[0] == 'P' || name[0] == 'p') && name[1] >= '1' && name[1] <= '4' && name[2] == '.')
                name++;
            if (name[0] >= '1' && name[0] <= '4' && name[1] == '.') {
                p.who = name[0] - '1';
                name += 2;
            }
            for (int k = 0; k < 3 && !eq; k++)
                if (!strcasecmp(name, plug_names[k])) {
                    p.kind = 2;
                    p.index = k;
                }
            if (p.kind == 2) {
            } else if (eq) {
                *eq = 0;
                p.kind = 1;
                p.value = atoi(eq + 1);
                p.index = ant_pad_axis_of(name);
            } else
                p.index = ant_pad_button_of(name);
        }
        if (p.index < 0) {
            ant_pad__log("PAD: unknown %s \"%s\"", eq ? "axis" : "button", name);
            bad++;
            continue;
        }
        script = realloc(script, (nscript + 1) * sizeof *script);
        script[nscript++] = p;
    }
    free(copy);
    int first = -1;                     /* the first plugging event: if it plugs in, none at start-up */
    for (int k = 0; k < nscript; k++)
        if (script[k].kind == 2 && (first < 0 || script[k].at < script[first].at))
            first = k;
    if (first >= 0 && script[first].index)
        ant_pad__log("PAD: %d scripted inputs, the controller not connected yet", nscript);
    else
        ant_pad__log("PAD: controller connected (%d), %d scripted inputs", attach(0), nscript);
    return bad;
}

void ant_pad_script_mark(unsigned long frame) { mark = (long)frame; }

static void plug(unsigned long frame, int which)
{
    if (slot_of[0] >= 0) {
        ant_pad__log("PAD: frame %lu: controller %d unplugged", frame, slot_of[0]);
        ant_pad_detach(slot_of[0]);
        slot_of[0] = -1;
    }
    if (which) {
        slot_of[0] = which == 1 ? ant_pad_attach("script-pad", "Scripted controller")
                                : ant_pad_attach("script-pad-other", "Another scripted controller");
        ant_pad__log("PAD: frame %lu: %s connected as controller %d", frame,
                     which == 1 ? "the controller" : "another controller", slot_of[0]);
    }
}

static void run(unsigned long frame, int film)
{
    for (int k = 0; k < nscript; k++) {
        Press *s = &script[k];
        int down = -1;
        if (s->film != film) {
            /* a frame presented while a film's press is held: the film ended before the release
               tick came, so it is let go now */
            if (!film && s->film && s->state == 1) {
                s->state = 2;
                down = 0;
            } else
                continue;
        }
        int due = s->relative ? mark >= 0 && frame >= (unsigned long)mark + s->at : frame >= s->at;
        if (down >= 0)
            ;
        else if (s->state == 0 && due) {
            s->state = 1;
            s->release = frame + (unsigned long)s->hold;
            down = 1;
        } else if (s->state == 1 && frame >= s->release) {
            s->state = 2;
            down = 0;
        }
        if (down < 0)
            continue;
        if (s->kind == 3) {
            if (down && slot_of[s->index] < 0)
                ant_pad__log("PAD: frame %lu: controller %d joined (%d)", frame, s->index + 1, attach(s->index));
            continue;
        }
        if (s->kind == 2) {
            if (down)
                plug(frame, s->index);
            continue;
        }
        int slot = s->who ? attach(s->who) : slot_of[0];
        if (s->kind == 1) {
            ant_pad__log("PAD: frame %lu: %d.%s = %d", frame, s->who + 1, ant_pad__axis_name(s->index), down ? s->value : 0);
            ant_pad_axis(slot, s->index, down ? s->value : 0);
        } else {
            ant_pad__log("PAD: frame %lu: %d.%s %s", frame, s->who + 1, ant_pad_button_name(s->index), down ? "down" : "up");
            ant_pad_button(slot, s->index, down);
        }
    }
}

void ant_pad_script_frame(unsigned long frame) { run(frame, 0); }
void ant_pad_script_film_tick(void) { run(++film_ticks, 1); }

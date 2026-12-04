/* =============================================================================
 * game/lab_pack.c: the PACK lab: a pack of slots and its screen's grid
 * (ui/pack.h, ui/pack_draw.h)
 *
 * What it shows: a pack of eight slots in two rows of four. Every second or
 * so something is FOUND and put in: a medkit (green, stacks to three in one
 * slot), a charge (a diamond whose colour is its param: three sorts, each
 * its own stack) or a key (amber, never stacks, one to a slot). A thing that
 * does not fit is counted as left behind. The cursor (four bright corner
 * marks) moves one slot for each new push of a direction; FIRE uses one
 * item of the chosen slot and ALT drops one: the lab only counts them, since
 * what an item does is a game's business, not the engine's. Under the grid:
 * what the chosen slot holds and the counts.
 *
 * Controls: MOVE (W A S D, the left stick) or LOOK (the arrow keys, the right
 * stick) move the cursor; FIRE uses; ALT drops. The bot walks the cursor
 * about, uses and drops now and then.
 *
 * The state is fixed-size plain data with no pointer it owns, as every lab's.
 *
 * The rules: a timer finds things and pack_add puts them in (a medkit or a
 * charge stacks, a key goes into a slot alone: pack_add_alone); the input is
 * turned into a PackPress and pack_screen_step moves the cursor and says
 * what the player asked: PACK_USE and PACK_DROP both take one item out with
 * pack_remove (this lab's "use" and "drop" mean nothing more, and a drop
 * lands nowhere). The drawing is pack_draw, with this lab's callback drawing
 * each item's picture in its box.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/pack.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"
#include "ui/pack_draw.h"

typedef struct LabPack {
    Pack       pack;        /* what is carried, and the cursor */
    PackNav    nav;         /* the direction held last tick */
    float      next_find;   /* seconds until the next thing is found */
    int        found;       /* things put in the pack */
    int        left_behind; /* things found that did not fit */
    int        used;        /* items FIRE used */
    int        dropped;     /* items ALT dropped */
    int        moves;       /* times the cursor moved */
    float      flash;       /* 1 just after a use or a drop, fading to 0 */
} LabPack;

/* Starts the lab: an empty pack, the first find a second away. */
static void lab_pack_start(LabPack *s, Uint64 seed);

/* One tick: the timer's finds, the cursor, FIRE and ALT. */
static void lab_pack_update(LabPack *s, const LabTick *t);

/* The grid with its cursor, the chosen slot's words, the counts and the help. */
static void lab_pack_draw(const LabPack *s, Renderer *r, float alpha, float time);

/* Walks the cursor about, uses and drops now and then. */
static void lab_pack_bot(const LabPack *s, Input *in, Uint64 tick);

/* The lab's numbers: seconds and screen units. */
static const float FIRST_FIND  = 1.0f;     /* the first find after the start */
static const float FIND_MIN    = 0.8f;     /* the time between two finds: random in this range */
static const float FIND_MAX    = 1.6f;
static const float FLASH_TIME  = 0.4f;
static const Vec2  GRID_ORIGIN = { 600.0f, 300.0f };
static const float GRID_WIDTH  = 720.0f;
static const float SLOT_SIDE   = 150.0f;
static const float TEXT_Y      = 720.0f;
static const float TEXT_SIZE   = 26.0f;
static const float HELP_Y      = 1000.0f;
static const float HELP_SIZE   = 22.0f;
static const float LINE_WIDTH  = 3.0f;

/* The pack's size and what the lab finds. Kinds are the lab's own numbers. */
enum { KIND_MEDKIT = 1, KIND_CHARGE = 2, KIND_KEY = 3, CHARGE_SORTS = 3 };
static const int SLOTS = 8, COLUMNS = 4, STACK = 3;

static const Color DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color GOOD  = { 0.45f, 1.0f, 0.55f, 1.0f };
static const Color AMBER = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color CHARGE_COLORS[CHARGE_SORTS] = {
    { 0.3f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.3f, 0.85f, 1.0f }, { 0.7f, 0.5f, 1.0f, 1.0f },
};

static PackRules rules(void)
{
    return pack_rules(SLOTS, COLUMNS, STACK);
}

/* The name of what a slot holds, into 'out' ('size' bytes). */
static void slot_name(const PackSlot *slot, char *out, size_t size)
{
    if (slot->kind == KIND_MEDKIT) snprintf(out, size, "MEDKIT");
    else if (slot->kind == KIND_CHARGE) snprintf(out, size, "CHARGE %d", slot->param + 1);
    else snprintf(out, size, "KEY");
}

static void lab_pack_start(LabPack *s, Uint64 seed)
{
    (void)seed;   /* the lab's finds come from the tick's generator */
    pack_clear(&s->pack);
    s->next_find = FIRST_FIND;
}

/* Something found: a medkit, a charge of some sort or a key; into the pack, or left behind. */
static void find_something(LabPack *s, Rng *rng)
{
    const PackRules r = rules();
    const int pick = rng_range(rng, 0, 6);   /* medkits twice as often as the rest */
    bool in;
    if (pick < 3) in = pack_add(&s->pack, &r, KIND_MEDKIT, 0);
    else if (pick < 5) in = pack_add(&s->pack, &r, KIND_CHARGE, rng_range(rng, 0, CHARGE_SORTS));
    else in = pack_add_alone(&s->pack, &r, KIND_KEY, 0);
    if (in) s->found++; else s->left_behind++;
}

static void lab_pack_update(LabPack *s, const LabTick *t)
{
    const Input *in = t->in;
    const PackRules r = rules();
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);
    s->next_find -= t->dt;
    if (s->next_find <= 0.0f) {
        find_something(s, t->rng);
        s->next_find = rng_float_range(t->rng, FIND_MIN, FIND_MAX);
    }
    /* The walking keys and the left stick, the look keys and the right stick: whichever is pushed further. */
    const float x = SDL_fabsf(in->move_x) > SDL_fabsf(in->axis[AXIS_LOOK_X]) ? in->move_x : in->axis[AXIS_LOOK_X];
    const float y = SDL_fabsf(in->move_y) > SDL_fabsf(in->axis[AXIS_LOOK_Y]) ? in->move_y : in->axis[AXIS_LOOK_Y];
    const PackPress press = { pack_way(x, false, false), pack_way(y, false, false), input_pressed(in, ACTION_FIRE), input_pressed(in, ACTION_ALT), false };
    const int before = s->pack.cursor;
    const PackResult result = pack_screen_step(&s->pack, &r, &s->nav, &press);
    if (s->pack.cursor != before) s->moves++;
    if ((result == PACK_USE || result == PACK_DROP) && pack_get(&s->pack, &r, s->pack.cursor) != NULL) {
        pack_remove(&s->pack, s->pack.cursor);   /* what an item DOES is the game's: here it only goes */
        if (result == PACK_USE) s->used++; else s->dropped++;
        s->flash = 1.0f;
        lab_emit(t, EVT_LAB_PING, s->pack.cursor, 960.0f);
    }
}

/* The picture of one item in its box (PackStyle.draw_item). */
static void draw_item(Renderer *r, const PackSlot *slot, Vec2 centre, float side, void *user)
{
    (void)user;   /* the lab keeps nothing for it */
    const float size = side * 0.28f;
    if (slot->kind == KIND_MEDKIT) {
        renderer_rect(r, centre, size * 1.8f, size * 0.6f, GOOD);
        renderer_rect(r, centre, size * 0.6f, size * 1.8f, GOOD);
    } else if (slot->kind == KIND_CHARGE) {
        neon_ngon(r, centre, size, 4, SDL_PI_F * 0.25f, LINE_WIDTH, CHARGE_COLORS[SDL_clamp(slot->param, 0, CHARGE_SORTS - 1)]);
    } else {
        neon_ngon(r, centre, size, 4, 0.0f, LINE_WIDTH, AMBER);
    }
}

static void lab_pack_draw(const LabPack *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between ticks */
    (void)time;
    const PackRules rl = rules();
    PackStyle style = pack_style_default();
    style.slot = SLOT_SIDE;
    style.count_size = SLOT_SIDE * 0.17f;
    style.draw_item = draw_item;
    pack_draw(r, &s->pack, &rl, &style, GRID_ORIGIN, GRID_WIDTH);
    char text[96];   /* snprintf never writes past 'sizeof text' bytes */
    const PackSlot *chosen = pack_get(&s->pack, &rl, s->pack.cursor);
    char name[32];
    if (chosen != NULL) slot_name(chosen, name, sizeof name); else snprintf(name, sizeof name, "NOTHING IN THIS SLOT");
    snprintf(text, sizeof text, "SLOT %d: %s", s->pack.cursor + 1, name);
    font_draw_text(r, text, vec2(960.0f, TEXT_Y), TEXT_SIZE, FONT_ALIGN_CENTER, color_scale(AMBER, 1.0f + 0.5f * s->flash));
    snprintf(text, sizeof text, "CARRIED %d / %d   FOUND %d   LEFT BEHIND %d   USED %d   DROPPED %d",
             pack_used(&s->pack, &rl), rl.slots, s->found, s->left_behind, s->used, s->dropped);
    font_draw_text(r, text, vec2(960.0f, TEXT_Y + 60.0f), TEXT_SIZE * 0.85f, FONT_ALIGN_CENTER, DIM);
    font_draw_text(r, "MOVE OR LOOK: THE CURSOR   FIRE: USE ONE   ALT: DROP ONE", vec2(960.0f, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, DIM);
}

static void lab_pack_bot(const LabPack *s, Input *in, Uint64 tick)
{
    (void)s;   /* the bot walks by the clock: it needs nothing from the state */
    const Uint64 cycle = tick / 240, at = tick % 240;
    const float way = (cycle % 2 == 0) ? 0.8f : -0.8f;
    if (at < 4 || (at >= 60 && at < 64)) in->axis[AXIS_MOVE_X] = way;        /* two steps along the row */
    if (at >= 120 && at < 124) in->axis[AXIS_LOOK_Y] = way;                  /* a row down or up */
    in->down[ACTION_FIRE] = (at >= 150 && at < 153) || (at >= 170 && at < 173);
    in->down[ACTION_ALT] = at >= 200 && at < 203;
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(pack, LabPack, "PACK", "A PACK OF SLOTS: STACKS - A KEY TO A SLOT - A CURSOR MOVED BY ONE PUSH. FIRE: USE  ALT: DROP", "world", NULL);

/* =============================================================================
 * game/lab_snapshot.c: the SNAPSHOT lab (systems/snapshot.h)
 *
 * What it shows: the state of a running world kept as bytes. On the left a
 * tiny world: a few dots bouncing in a box (kept in a pool of 48 places,
 * most of them empty) and a counter. On the right two cards: the CHECKPOINT,
 * bytes kept in memory, and the SAVE, bytes standing in for a file. Each says
 * how many bytes it took and how many bytes the world itself is: the empty
 * places of the pool cost almost nothing (zero-run encoding), and the places
 * after the last dot in use are not written at all (the pool's LIVE size,
 * snap_set_add_live).
 *
 * Controls: FIRE takes a checkpoint; ALT restores it (the dots and the
 * counter jump back); UP saves to the file's bytes; DOWN loads them; D (the
 * move right key) damages the saved bytes (one byte flipped), so the next
 * load is refused and the world is left exactly as it was. S (move down)
 * adds a dot. The world keeps moving between all of these.
 *
 * NO FILES: a lab's rules are pure, so the "file" is a buffer in the lab's
 * state; a game does the same through snap_save_file / snap_load_file from
 * its hooks between frames. Both uses are one mechanism: snap_encode into a
 * buffer, snap_decode out of it.
 *
 * The rules (start / update) move a tiny world and keep two buffers of bytes.
 * make_set builds a SnapSet on the stack that points into the world (the
 * pool of dots and the counter); checkpoint and save are snap_encode into a
 * buffer, restore and load are snap_decode out of it. A refused decode
 * leaves the world exactly as it was: the lab shows it by letting it run on.
 * Nothing touches a file (a lab is pure).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH */
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"
#include "systems/snapshot.h"

enum {
    LAB_SNAP_DOTS = 48,    /* places in the pool of dots */
    LAB_SNAP_BYTES = 2048, /* each buffer: more than snap_set_bound of the lab's set */
};

/* One dot in the pool. Six 4-byte fields: no padding. */
typedef struct LabSnapDot {
    float x, y;      /* the place, 0 .. 1 across the box */
    float vx, vy;    /* its speed, boxes per second */
    int   active;    /* 1 if the place is in use */
    int   hue;       /* 0 .. 2: which colour */
} LabSnapDot;

/* The world: what a snapshot keeps. Plain data, no pointer. */
typedef struct LabSnapWorld {
    LabSnapDot dots[LAB_SNAP_DOTS];
    int        counter;   /* counts up every few ticks */
    int        spare;     /* keeps the size a multiple of 8 */
} LabSnapWorld;

/* Laid out with the 8-byte fields first and an even count of 4-byte ones,
 * so the struct has no padding (the labs test compares states byte for byte). */
typedef struct LabSnapshot {
    Uint64       ticks;
    LabSnapWorld world;
    int          checkpoints, restores;    /* counts (the tests read them) */
    int          saves, loads;
    int          refused;                  /* loads that found damaged bytes */
    int          cp_len, file_len;         /* bytes in each buffer (0: empty) */
    int          raw_size;                 /* bytes the world itself is, as the set counts them */
    int          flash_card, flash_kind;   /* the card that flashes (0 checkpoint, 1 file), and how (0 good, 1 refused) */
    float        flash;                    /* 1 just after, fading to 0 */
    float        prev_look_y;              /* last tick's arrows and keys, for presses */
    float        prev_move_x, prev_move_y;
    int          spare[2];                 /* keeps the layout free of padding */
    Uint8        cp[LAB_SNAP_BYTES];       /* the checkpoint: bytes in memory */
    Uint8        file[LAB_SNAP_BYTES];     /* the saved bytes: what a file would hold */
} LabSnapshot;

/* Starts the lab: six dots, the counter at 0, both buffers empty. */
static void lab_snapshot_start(LabSnapshot *s, Uint64 seed);

/* One tick: the world moves; the keys checkpoint, restore, save, load and damage. */
static void lab_snapshot_update(LabSnapshot *s, const LabTick *t);

/* The world on the left, the two byte cards on the right, help underneath. */
static void lab_snapshot_draw(const LabSnapshot *s, Renderer *r, float alpha, float time);

/* Checkpoints, lets the world run on, restores it; saves, damages, is refused, saves again, loads. */
static void lab_snapshot_bot(const LabSnapshot *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units and seconds. */
static const int   LAB_GAME_VERSION = 1;   /* this "game's" version of what its blocks mean */
static const int   START_DOTS = 6;
static const int   COUNT_EVERY = 6;        /* ticks per count */
static const float FLASH_TIME = 0.6f;
static const float PRESS_AT = 0.5f;
static const float WORLD_X = 330.0f, WORLD_Y = 540.0f, WORLD_W = 480.0f, WORLD_H = 640.0f;
static const float BOX = 400.0f;           /* the dots' box, a square */
static const float DOT_RADIUS = 14.0f;
static const float CARD_X0 = 845.0f, CARD_STEP = 400.0f, CARD_Y = 540.0f, CARD_W = 370.0f, CARD_H = 640.0f;
static const float LINE_WIDTH = 3.0f;
static const float TEXT_SIZE = 18.0f;
static const float HELP_Y = 915.0f;

/* Colours: art direction, so they stay in code. */
static const Color FRAME = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color GOOD = { 0.45f, 1.0f, 0.45f, 1.0f };
static const Color BAD = { 1.0f, 0.3f, 0.35f, 1.0f };
static const Color TEXT = { 0.8f, 0.9f, 1.0f, 1.0f };
static const Color HELP = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color HUES[3] = { { 1.0f, 0.8f, 0.35f, 1.0f }, { 0.4f, 1.0f, 0.7f, 1.0f }, { 0.9f, 0.5f, 1.0f, 1.0f } };

enum { CARD_CHECKPOINT, CARD_FILE, CARD_COUNT };
enum { FLASH_GOOD, FLASH_REFUSED };

static float card_x(int card) { return CARD_X0 + CARD_STEP * (float)card; }

/* ---- The rules ----------------------------------------------------------- */

static void add_dot(LabSnapshot *s, Rng *rng)
{
    for (int i = 0; i < LAB_SNAP_DOTS; i++) {
        LabSnapDot *d = &s->world.dots[i];
        if (d->active) continue;
        d->active = 1;
        d->x = rng_float_range(rng, 0.1f, 0.9f);
        d->y = rng_float_range(rng, 0.1f, 0.9f);
        d->vx = rng_float_range(rng, -0.4f, 0.4f);
        d->vy = rng_float_range(rng, -0.4f, 0.4f);
        d->hue = rng_range(rng, 0, 3);
        return;
    }
}

static void lab_snapshot_start(LabSnapshot *s, Uint64 seed)
{
    Rng rng;
    rng_seed(&rng, seed, 7);
    for (int i = 0; i < START_DOTS; i++) add_dot(s, &rng);
    s->flash_card = -1;
}

/* The pool's LIVE size: the bytes up to the last dot in use. A dot is added
 * in the first free place, so the dots in use sit at the front; the places
 * after them are written as zeros by a decode. */
static size_t dots_live(const LabSnapshot *s)
{
    int last = -1;
    for (int i = 0; i < LAB_SNAP_DOTS; i++) {
        if (s->world.dots[i].active) last = i;
    }
    return (size_t)(last + 1) * sizeof s->world.dots[0];
}

/* The set of blocks a snapshot keeps, on the stack, pointing into the world.
 * (The key says what the bytes are valid for: this lab has one world.) */
static void make_set(SnapSet *set, LabSnapshot *s)
{
    snap_set_begin(set, LAB_GAME_VERSION, snap_key("lab_snapshot", 12));
    (void)snap_set_add_live(set, "dots", s->world.dots, sizeof s->world.dots, dots_live(s));
    (void)snap_set_add(set, "counter", &s->world.counter, sizeof s->world.counter);
}

static void flash(LabSnapshot *s, int card, int kind)
{
    s->flash_card = card;
    s->flash_kind = kind;
    s->flash = 1.0f;
}

/* Encodes the world into 'buf'; returns the bytes used (0 if it did not fit). */
static int take(LabSnapshot *s, Uint8 *buf)
{
    SnapSet set;
    make_set(&set, s);
    s->raw_size = (int)(sizeof s->world.dots + sizeof s->world.counter);
    return (int)snap_encode(&set, buf, LAB_SNAP_BYTES);
}

/* Decodes 'buf' into the world: true if it was put back. */
static bool put_back(LabSnapshot *s, const Uint8 *buf, int len)
{
    if (len <= 0) return false;
    SnapSet set;
    make_set(&set, s);
    return snap_decode(&set, buf, (size_t)len) == SNAP_OK;
}

static void move_world(LabSnapshot *s, float dt)
{
    for (int i = 0; i < LAB_SNAP_DOTS; i++) {
        LabSnapDot *d = &s->world.dots[i];
        if (!d->active) continue;
        d->x += d->vx * dt;
        d->y += d->vy * dt;
        if (d->x < 0.0f || d->x > 1.0f) { d->vx = -d->vx; d->x = SDL_clamp(d->x, 0.0f, 1.0f); }
        if (d->y < 0.0f || d->y > 1.0f) { d->vy = -d->vy; d->y = SDL_clamp(d->y, 0.0f, 1.0f); }
    }
    if (s->ticks % (Uint64)COUNT_EVERY == 0) s->world.counter++;
}

static bool went(float now, float prev, float sign)
{
    return now * sign > PRESS_AT && prev * sign <= PRESS_AT;
}

static void lab_snapshot_update(LabSnapshot *s, const LabTick *t)
{
    const Input *in = t->in;
    s->ticks++;
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);
    move_world(s, t->dt);

    if (input_pressed(in, ACTION_FIRE)) {   /* a checkpoint: bytes kept in memory */
        s->cp_len = take(s, s->cp);
        s->checkpoints++;
        flash(s, CARD_CHECKPOINT, FLASH_GOOD);
        lab_emit(t, EVT_LAB_PING, 0, card_x(CARD_CHECKPOINT));
    }
    if (input_pressed(in, ACTION_ALT)) {    /* a death: back to the checkpoint */
        if (put_back(s, s->cp, s->cp_len)) {
            s->restores++;
            flash(s, CARD_CHECKPOINT, FLASH_GOOD);
            lab_emit(t, EVT_LAB_PING, 1, card_x(CARD_CHECKPOINT));
        } else {
            s->refused++;
            flash(s, CARD_CHECKPOINT, FLASH_REFUSED);
            lab_emit(t, EVT_LAB_BOOM, 0, card_x(CARD_CHECKPOINT));
        }
    }
    const float ly = in->axis[AXIS_LOOK_Y];
    if (went(ly, s->prev_look_y, -1.0f)) {  /* UP: save */
        s->file_len = take(s, s->file);
        s->saves++;
        flash(s, CARD_FILE, FLASH_GOOD);
        lab_emit(t, EVT_LAB_PING, 2, card_x(CARD_FILE));
    }
    if (went(ly, s->prev_look_y, 1.0f)) {   /* DOWN: load */
        if (put_back(s, s->file, s->file_len)) {
            s->loads++;
            flash(s, CARD_FILE, FLASH_GOOD);
            lab_emit(t, EVT_LAB_PING, 3, card_x(CARD_FILE));
        } else {
            s->refused++;   /* empty or damaged: the world stays as it is */
            flash(s, CARD_FILE, FLASH_REFUSED);
            lab_emit(t, EVT_LAB_BOOM, 1, card_x(CARD_FILE));
        }
    }
    if (went(in->move_x, s->prev_move_x, 1.0f) && s->file_len > 0) {   /* D: one byte flipped */
        s->file[s->file_len / 2] ^= 0x10u;
        flash(s, CARD_FILE, FLASH_REFUSED);
        lab_emit(t, EVT_LAB_BOOM, 2, card_x(CARD_FILE));
    }
    if (went(in->move_y, s->prev_move_y, 1.0f)) add_dot(s, t->rng);
    s->prev_look_y = ly;
    s->prev_move_x = in->move_x;
    s->prev_move_y = in->move_y;
}

/* ---- Drawing ------------------------------------------------------------- */

static void draw_world(const LabSnapshot *s, Renderer *r)
{
    neon_panel(r, vec2(WORLD_X, WORLD_Y), vec2(WORLD_W, WORLD_H), FRAME, 0.5f);
    const float top = WORLD_Y - WORLD_H * 0.5f;
    font_draw_text(r, "THE WORLD", vec2(WORLD_X, top + 30.0f), 30.0f, FONT_ALIGN_CENTER, FRAME);
    const Vec2 box_mid = vec2(WORLD_X, top + 80.0f + BOX * 0.5f);
    neon_panel(r, box_mid, vec2(BOX, BOX), color_scale(TEXT, 0.5f), 0.2f);
    int active = 0;
    for (int i = 0; i < LAB_SNAP_DOTS; i++) {
        const LabSnapDot *d = &s->world.dots[i];
        if (!d->active) continue;
        active++;
        const Vec2 at = vec2(box_mid.x - BOX * 0.5f + d->x * BOX, box_mid.y - BOX * 0.5f + d->y * BOX);
        neon_ring(r, at, DOT_RADIUS, 16, LINE_WIDTH, HUES[SDL_clamp(d->hue, 0, 2)]);
    }
    char line[64];   /* snprintf never writes past 'sizeof line' bytes */
    snprintf(line, sizeof line, "COUNTER: %d", s->world.counter);
    font_draw_text(r, line, vec2(WORLD_X, top + 520.0f), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    snprintf(line, sizeof line, "DOTS: %d OF %d PLACES", active, LAB_SNAP_DOTS);
    font_draw_text(r, line, vec2(WORLD_X, top + 556.0f), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    snprintf(line, sizeof line, "THE WORLD IS %d BYTES", s->raw_size > 0 ? s->raw_size : (int)(sizeof s->world.dots + sizeof s->world.counter));
    font_draw_text(r, line, vec2(WORLD_X, top + 592.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HELP);
}

/* One card: what is kept, and what it cost. */
static void draw_card(const LabSnapshot *s, Renderer *r, int card)
{
    const float x = card_x(card), top = CARD_Y - CARD_H * 0.5f;
    const bool is_file = card == CARD_FILE;
    const int len = is_file ? s->file_len : s->cp_len;
    const float glow = s->flash_card == card ? s->flash : 0.0f;
    Color frame = color_scale(FRAME, 0.7f);
    if (glow > 0.0f) frame = color_scale(s->flash_kind == FLASH_REFUSED ? BAD : GOOD, 1.0f + glow);
    neon_panel(r, vec2(x, CARD_Y), vec2(CARD_W, CARD_H), frame, 0.55f);
    font_draw_text(r, is_file ? "SAVE" : "CHECKPOINT", vec2(x, top + 30.0f), 30.0f, FONT_ALIGN_CENTER, FRAME);
    font_draw_text(r, is_file ? "BYTES A FILE WOULD HOLD" : "BYTES KEPT IN MEMORY", vec2(x, top + 70.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HELP);
    char line[96];
    if (len <= 0) {
        font_draw_text(r, "EMPTY", vec2(x, top + 140.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HELP);
        return;
    }
    snprintf(line, sizeof line, "%d BYTES", len);
    font_draw_text(r, line, vec2(x, top + 140.0f), 30.0f, FONT_ALIGN_CENTER, GOOD);
    snprintf(line, sizeof line, "OF %d BYTES OF WORLD", s->raw_size);
    font_draw_text(r, line, vec2(x, top + 185.0f), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    /* The bytes: a bar per 16, lit by how large the byte is (the first 192 of them). */
    const Uint8 *bytes = is_file ? s->file : s->cp;
    for (int i = 0; i < len && i < 192; i++) {
        const int column = i % 16, row = i / 16;   /* whole-number division on purpose: the row */
        const float bx = x - 160.0f + 20.0f * (float)column, by = top + 250.0f + 22.0f * (float)row;
        const float v = (float)bytes[i] / 255.0f;
        neon_ring(r, vec2(bx, by), 4.0f + 4.0f * v, 8, 2.0f, color_scale(GOOD, 0.3f + 0.7f * v));
    }
    font_draw_text(r, "THE FIRST 192 BYTES", vec2(x, top + 530.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HELP);
}

static void lab_snapshot_draw(const LabSnapshot *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    draw_world(s, r);
    for (int i = 0; i < CARD_COUNT; i++) draw_card(s, r, i);
    const float mid = (float)GAME_WIDTH * 0.5f;
    font_draw_text(r, "FIRE: CHECKPOINT   ALT: BACK TO IT   UP: SAVE   DOWN: LOAD   D: DAMAGE THE SAVE   S: A DOT",
                   vec2(mid, HELP_Y), TEXT_SIZE, FONT_ALIGN_CENTER, HELP);
    font_draw_text(r, "NO FILES HERE: THE SAVE IS A BUFFER. BOTH ARE SNAP_ENCODE AND SNAP_DECODE. A DAMAGED LOAD CHANGES NOTHING.",
                   vec2(mid, HELP_Y + 34.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HELP);
}

/* ---- The bot ------------------------------------------------------------- */

enum { BOT_CHECKPOINT, BOT_RESTORE, BOT_SAVE, BOT_LOAD, BOT_DAMAGE, BOT_DOT, BOT_WAIT };
static const int BOT_STEPS[] = {
    BOT_CHECKPOINT, BOT_WAIT, BOT_WAIT,   /* a checkpoint, the world runs on */
    BOT_DOT, BOT_WAIT, BOT_RESTORE,       /* a dot added, then back: six dots again */
    BOT_SAVE, BOT_WAIT, BOT_DAMAGE,       /* saved, then one byte flipped */
    BOT_LOAD, BOT_WAIT,                   /* refused: the world runs on untouched */
    BOT_SAVE, BOT_WAIT, BOT_WAIT, BOT_LOAD, BOT_WAIT,   /* saved again, loaded back */
};
enum { BOT_STEP_COUNT = sizeof BOT_STEPS / sizeof BOT_STEPS[0], BOT_STEP = 30, BOT_HOLD = 4 };

static void lab_snapshot_bot(const LabSnapshot *s, Input *in, Uint64 tick)
{
    (void)s;   /* the round is fixed: the state follows from it */
    const int step = BOT_STEPS[(tick / BOT_STEP) % BOT_STEP_COUNT];
    if (tick % BOT_STEP >= BOT_HOLD) return;   /* a short press at the start of each step */
    switch (step) {
    case BOT_CHECKPOINT: in->down[ACTION_FIRE] = true; break;
    case BOT_RESTORE:    in->down[ACTION_ALT] = true; break;
    case BOT_SAVE:       in->axis[AXIS_LOOK_Y] = -1.0f; break;
    case BOT_LOAD:       in->axis[AXIS_LOOK_Y] = 1.0f; break;
    case BOT_DAMAGE:     in->axis[AXIS_MOVE_X] = 1.0f; break;
    case BOT_DOT:        in->axis[AXIS_MOVE_Y] = 1.0f; break;
    default: break;
    }
}

/* The SNAPSHOT lab's own checks: one round of its bot (16 steps of 30 ticks)
 * checkpoints, adds a dot and goes back (six dots again), saves, has the
 * damaged save refused with the world untouched, saves again and loads. */
static void lab_snapshot_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("snapshot"), 1, 16 * 30);
    const LabSnapshot *s = LAB_AS(LabSnapshot, &run.state);
    CHECK(s->checkpoints == 1 && s->restores == 1 && s->saves == 2 && s->loads == 1 && s->refused == 1);
    int active = 0;
    for (int i = 0; i < LAB_SNAP_DOTS; i++) active += s->world.dots[i].active;
    CHECK(active == 6);   /* the seventh was taken back */
    CHECK(s->cp_len > 0 && s->cp_len < s->raw_size / 2);   /* the empty places of the pool cost almost nothing */
    CHECK(s->file_len > 0 && s->file_len < s->raw_size / 2);
    CHECK(s->world.counter > 0);
    /* The bound follows the dots in use, not the 48 places. */
    LabState copy = run.state;
    SnapSet set;
    make_set(&set, LAB_AS(LabSnapshot, &copy));
    LabSnapshot *c = LAB_AS(LabSnapshot, &copy);
    SnapSet whole;   /* the same pool, every place counted */
    snap_set_begin(&whole, LAB_GAME_VERSION, 0);
    (void)snap_set_add(&whole, "dots", c->world.dots, sizeof c->world.dots);
    (void)snap_set_add(&whole, "counter", &c->world.counter, sizeof c->world.counter);
    CHECK(dots_live(c) < sizeof c->world.dots / 4 && 3 * snap_set_bound(&set) < snap_set_bound(&whole));
    CHECK(draw_lab(lab_find("snapshot"), &copy).dropped == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(snapshot, LabSnapshot, "SNAPSHOT", "THE WORLD KEPT AS BYTES: A CHECKPOINT IN MEMORY AND A SAVE. A DAMAGED LOAD CHANGES NOTHING", "save", lab_snapshot_check);

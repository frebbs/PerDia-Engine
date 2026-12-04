/* =============================================================================
 * game/lab_repeat.c: the REPEATING TRACK lab, solids built round each move
 *
 * What it shows: physics/repeat3d.h. A corridor of twelve repeating units
 * that closes on itself (a ring laid flat: walking off its end comes back
 * in at its start), and a last short stretch, the REST, that is a low step.
 * Every unit has a wall across it at its middle with a doorway in it, the
 * doorway at a different place in each; every third unit has only two
 * pillars. None of it is kept as brushes: each move of the walker asks the
 * track for the units it may touch and clips by their boxes, built on the
 * stack (repeat3_trace). The floor and the two side walls are the level's
 * own three long brushes, numbered first.
 *   MOVE: walk (up: ahead along the corridor, left / right: sideways).
 *   FIRE: jump.
 * The walker is Quake's movement (physics/pmove3d.h) through the trace.
 * The HUD gives the walker's place, its unit, the laps and what it stands
 * on (repeat3_hit_unit).
 *
 * Seen through the labs' shared lit pass (game/labs_gpu.h); with no GPU only
 * the HUD is drawn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update.
 *
 * Three parts:
 *   the TRACK: its shape (a Repeat3Track constant) and the callback that
 *     gives a unit's boxes in its own space (unit_boxes). Both are plain
 *     functions of the unit's number: nothing about the units is stored.
 *   the RULES (start, update): the walker moved by pmove3_tick through a
 *     trace callback that clips by the level's three long brushes, then by
 *     the track (repeat3_trace); its x wrapped into 0 .. the period.
 *   the DRAW SIDE: the same callback asked for the units near the walker
 *     (repeat3_units_near), each box drawn as five lit faces with
 *     depth3_polygon; the floor and side walls as long polygons; the
 *     walker as a box; the HUD.
 * ============================================================================= */

#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "physics/pmove3d.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "physics/brush3d.h"
#include "physics/repeat3d.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

typedef struct LabRepeat {
    PmoveBody body;    /* the walker: its feet's x kept in 0 .. the track's period */
    int       laps;    /* times it walked off the end and came in at the start (minus the times back) */
} LabRepeat;

/* Starts the lab: the walker at the corridor's start, facing along it. */
static void lab_repeat_start(LabRepeat *s, Uint64 seed);

/* One tick: MOVE walks, FIRE jumps, through the track's solids; x wraps. */
static void lab_repeat_update(LabRepeat *s, const LabTick *t);

/* The corridor near the walker and the walker, seen from behind it, then the HUD. */
static void lab_repeat_draw(const LabRepeat *s, Renderer *r, float alpha, float time);

/* Walks ahead, steering for the next doorway; jumps now and then. */
static void lab_repeat_bot(const LabRepeat *s, Input *in, Uint64 tick);

/* The corridor: metres. Its units are UNIT_LENGTH long, UNIT_COUNT of
 * them, then a REST of REST_LENGTH (a low step), then it starts again.
 * Macros, not 'static const': TRACK below is a constant built from them,
 * and C wants constant expressions there. */
#define UNIT_LENGTH  6.0f
#define UNIT_COUNT   12
#define REST_LENGTH  4.0f
#define PERIOD       (UNIT_LENGTH * (float)UNIT_COUNT + REST_LENGTH)
#define HALF_WIDTH   2.0f   /* from the corridor's middle line to each side wall */
#define STEP_HEIGHT  0.3f   /* the rest's low step (pmove3 walks up 0.55 m) */
static const float WALL_HEIGHT  = 2.8f;    /* the side walls and the walls across */
static const float WALL_HALF    = 0.2f;    /* half a wall's thickness across the corridor (along x) */
static const float DOOR_HALF    = 0.7f;    /* half a doorway's width */
static const float DOOR_HEIGHT  = 2.2f;    /* a doorway's top: the lintel above it */
static const float PILLAR_Z     = 1.25f;   /* a pillar unit's two pillars, either side of the middle */
static const float PILLAR_HALF  = 0.25f;
static const float SIDE_THICK   = 0.5f;    /* the side walls' and floor's thickness */
static const float WALK_SPEED   = 5.0f;    /* metres a second: slower than pmove3's default, to watch */
static const int   FIRST_UNIT_ID = 3;      /* hit numbers: 0 the floor, 1 and 2 the side walls, then the track's */

/* Every third unit has pillars instead of a wall; the others' doorways'
 * middles across the corridor (z), one per unit (a pillar unit's unused). */
static const float DOOR_Z[UNIT_COUNT] = { 0.0f, -1.0f, 0.0f, 0.9f, 0.3f, 0.0f, -0.6f, 1.1f, 0.0f, -1.1f, 0.5f, 0.0f };

static const Repeat3Track TRACK = {
    .unit_length = UNIT_LENGTH, .count = UNIT_COUNT, .period = PERIOD, .reach = 0.0f,
    .has_rest_box = true, .rest_box = { { 0.0f, 0.0f, -HALF_WIDTH }, { 0.0f, STEP_HEIGHT, HALF_WIDTH } },   /* the step (its x: the rest's) */
};

/* The view and the drawing. */
static const float CAM_BACK     = 5.5f;    /* metres behind the walker */
static const float CAM_UP       = 4.4f;    /* above its feet */
static const float CAM_PITCH    = 0.42f;   /* radians looking down */
static const float FOV_DEG      = 75.0f;
static const float DRAW_BEHIND  = 8.0f;    /* metres of corridor drawn behind the walker ... */
static const float DRAW_AHEAD   = 60.0f;   /* ... and ahead (REPEAT3_MAX_NEAR units at most) */
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 860.0f;
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;
static const float BOT_GAIN     = 1.6f;    /* how hard the bot steers for a doorway, per metre off */
static const float BOT_LINED_UP = 0.3f;    /* metres off a doorway's middle the bot still walks at full speed */
static const float BOT_SLOW     = 0.25f;   /* its push ahead when not lined up and near the wall */
static const float BOT_NEAR     = 2.0f;    /* metres before a wall that count as near */
static const Uint64 BOT_JUMP_EVERY = 420;  /* ticks between its jumps (7 s) */

/* Colours: art direction, so they stay in code. */
static const Color WALL_A      = { 0.55f, 0.6f, 0.68f, 1.0f };
static const Color WALL_B      = { 0.45f, 0.52f, 0.62f, 1.0f };
static const Color PILLAR      = { 0.7f, 0.62f, 0.5f, 1.0f };
static const Color STEP        = { 0.85f, 0.5f, 0.2f, 1.0f };
static const Color FLOOR       = { 0.18f, 0.19f, 0.21f, 1.0f };
static const Color SIDE        = { 0.3f, 0.33f, 0.38f, 1.0f };
static const Color WALKER      = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The track --------------------------------------------------------------- */

static bool is_pillar_unit(int u) { return u % 3 == 2; }

/* Unit 'u''s boxes in its own space (its middle at x = 0): a wall across
 * with a doorway (two sides and a lintel), or two pillars. 'user' unused. */
static int unit_boxes(void *user, int u, Repeat3Box *out, int max)
{
    (void)user;
    if (u < 0 || u >= UNIT_COUNT || max < 3) return 0;   /* the rest is the track's own box */
    if (is_pillar_unit(u)) {
        out[0] = (Repeat3Box){ vec3(-PILLAR_HALF, 0.0f, -PILLAR_Z - PILLAR_HALF), vec3(PILLAR_HALF, WALL_HEIGHT, -PILLAR_Z + PILLAR_HALF) };
        out[1] = (Repeat3Box){ vec3(-PILLAR_HALF, 0.0f, PILLAR_Z - PILLAR_HALF), vec3(PILLAR_HALF, WALL_HEIGHT, PILLAR_Z + PILLAR_HALF) };
        return 2;
    }
    const float z0 = DOOR_Z[u] - DOOR_HALF, z1 = DOOR_Z[u] + DOOR_HALF;
    out[0] = (Repeat3Box){ vec3(-WALL_HALF, 0.0f, -HALF_WIDTH), vec3(WALL_HALF, WALL_HEIGHT, z0) };
    out[1] = (Repeat3Box){ vec3(-WALL_HALF, 0.0f, z1), vec3(WALL_HALF, WALL_HEIGHT, HALF_WIDTH) };
    out[2] = (Repeat3Box){ vec3(-WALL_HALF, DOOR_HEIGHT, z0), vec3(WALL_HALF, WALL_HEIGHT, z1) };
    return 3;
}

/* The level's own three long brushes (the floor, the side walls), reaching
 * a period past each end, so a move near either end never meets their ends. */
static void level_brush(int i, Brush3 *b)
{
    const float x0 = -PERIOD, x1 = 2.0f * PERIOD, w = HALF_WIDTH, t = SIDE_THICK;
    if (i == 0) brush3_box(b, vec3(x0, -t, -w - t), vec3(x1, 0.0f, w + t), 0);
    else if (i == 1) brush3_box(b, vec3(x0, 0.0f, -w - t), vec3(x1, WALL_HEIGHT, -w), 0);
    else brush3_box(b, vec3(x0, 0.0f, w), vec3(x1, WALL_HEIGHT, w + t), 0);
}

/* pmove3's question: the level's brushes, then the units near the move. */
static void trace_cb(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    (void)user;
    brush3_trace_begin(out);
    for (int i = 0; i < FIRST_UNIT_ID; i++) {
        Brush3 b;
        level_brush(i, &b);
        if (brush3_trace_may_touch(&b, start, end, half)) brush3_trace_clip(out, &b, i, start, end, half);
    }
    repeat3_trace(&TRACK, unit_boxes, NULL, start, end, half, out, FIRST_UNIT_ID);
    brush3_trace_finish(out, start, end);
}

/* ---- The rules ----------------------------------------------------------------- */

static PmoveTuning walker_tuning(void)
{
    PmoveTuning t = pmove3_default_tuning();
    t.move_speed = WALK_SPEED;
    return t;
}

static void lab_repeat_start(LabRepeat *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    const PmoveTuning t = walker_tuning();
    pmove3_spawn(&s->body, &t, vec3(1.0f, 0.0f, 0.0f), SDL_PI_F * 0.5f);   /* facing +x: along the corridor */
    s->laps = 0;
}

static void lab_repeat_update(LabRepeat *s, const LabTick *t)
{
    const Input *in = t->in;   /* read only */
    PmoveBody *b = &s->body;
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->prev_pitch = b->pitch;
    b->prev_eye = b->eye;
    const PmoveTuning tuning = walker_tuning();
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x, .jump = input_down(in, ACTION_FIRE) };
    const PmoveWorld pw = { trace_cb, NULL };
    pmove3_tick(b, &tuning, &pw, &cmd, t->dt);
    /* The wrap: both x's moved by a period, so the drawing's blend between them never jumps. */
    if (b->pos.x >= PERIOD || b->pos.x < 0.0f) {
        const float by = b->pos.x >= PERIOD ? -PERIOD : PERIOD;
        b->pos.x += by;
        b->prev_pos.x += by;
        s->laps += by < 0.0f ? 1 : -1;
        lab_emit(t, EVT_LAB_PING, s->laps, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The draw side ------------------------------------------------------------- */

/* A box's five faces that can be seen (not its bottom), each its outward normal. */
static void draw_box(Depth3 *d, Vec3 lo, Vec3 hi, Color c, Depth3Pattern pattern)
{
    const Vec3 top[4] = { { lo.x, hi.y, lo.z }, { lo.x, hi.y, hi.z }, { hi.x, hi.y, hi.z }, { hi.x, hi.y, lo.z } };
    const Vec3 mx[4] = { { lo.x, lo.y, lo.z }, { lo.x, lo.y, hi.z }, { lo.x, hi.y, hi.z }, { lo.x, hi.y, lo.z } };
    const Vec3 px[4] = { { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, hi.y, hi.z }, { hi.x, lo.y, hi.z } };
    const Vec3 mz[4] = { { lo.x, lo.y, lo.z }, { lo.x, hi.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, lo.y, lo.z } };
    const Vec3 pz[4] = { { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z } };
    depth3_polygon(d, top, 4, vec3(0, 1, 0), c, 0.0f, pattern);
    depth3_polygon(d, mx, 4, vec3(-1, 0, 0), c, 0.0f, pattern);
    depth3_polygon(d, px, 4, vec3(1, 0, 0), c, 0.0f, pattern);
    depth3_polygon(d, mz, 4, vec3(0, 0, -1), c, 0.0f, pattern);
    depth3_polygon(d, pz, 4, vec3(0, 0, 1), c, 0.0f, pattern);
}

/* The units from DRAW_BEHIND behind the walker's x to DRAW_AHEAD ahead: the
 * same list and boxes the trace uses, so what is drawn is what stops it. */
static void draw_units(Depth3 *d, float x)
{
    Repeat3Near near[REPEAT3_MAX_NEAR];
    const int n = repeat3_units_near(&TRACK, vec3(x - DRAW_BEHIND, 0, 0), vec3(x + DRAW_AHEAD, 0, 0), vec3(0, 0, 0),
                                     near, REPEAT3_MAX_NEAR);
    for (int k = 0; k < n; k++) {
        const Vec3 at = vec3(near[k].offset, 0.0f, 0.0f);
        if (near[k].unit == REPEAT3_REST) {
            const float rh = repeat3_rest_half_length(&TRACK);
            draw_box(d, vec3(at.x - rh, 0.0f, -HALF_WIDTH), vec3(at.x + rh, STEP_HEIGHT, HALF_WIDTH), STEP,
                     DEPTH3_PATTERN_STRIPES);
            continue;
        }
        Repeat3Box boxes[REPEAT3_MAX_UNIT_BOXES];
        const int count = unit_boxes(NULL, near[k].unit, boxes, REPEAT3_MAX_UNIT_BOXES);
        const Color c = is_pillar_unit(near[k].unit) ? PILLAR : (near[k].unit % 2 ? WALL_B : WALL_A);
        for (int i = 0; i < count; i++) draw_box(d, vec3_add(boxes[i].lo, at), vec3_add(boxes[i].hi, at), c, DEPTH3_PATTERN_PANELS);
    }
}

static void draw_world(const LabRepeat *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const Vec3 feet = vec3_lerp(s->body.prev_pos, s->body.pos, alpha);
    const float x0 = feet.x - DRAW_BEHIND, x1 = feet.x + DRAW_AHEAD, w = HALF_WIDTH, h = WALL_HEIGHT;
    const Vec3 floor[4] = { { x0, 0, -w }, { x0, 0, w }, { x1, 0, w }, { x1, 0, -w } };
    const Vec3 left[4] = { { x0, 0, -w }, { x1, 0, -w }, { x1, h, -w }, { x0, h, -w } };
    const Vec3 right[4] = { { x0, 0, w }, { x0, h, w }, { x1, h, w }, { x1, 0, w } };
    depth3_polygon(d, floor, 4, vec3(0, 1, 0), FLOOR, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_polygon(d, left, 4, vec3(0, 0, 1), SIDE, 0.0f, DEPTH3_PATTERN_PANELS);
    depth3_polygon(d, right, 4, vec3(0, 0, -1), SIDE, 0.0f, DEPTH3_PATTERN_PANELS);
    draw_units(d, feet.x);
    const PmoveTuning tuning = walker_tuning();
    const Vec3 half = pmove3_half(&tuning, s->body.crouched), mid = pmove3_centre(&tuning, feet, s->body.crouched);
    draw_box(d, vec3_sub(mid, half), vec3_add(mid, half), WALKER, DEPTH3_PATTERN_PLAIN);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.view = basis3_from_yaw_pitch_roll(SDL_PI_F * 0.5f, CAM_PITCH, 0.0f);
    scene.eye = vec3_add(feet, vec3(-CAM_BACK, CAM_UP, 0.0f));
    scene.fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene.time = time;
    depth3_end(d, r, &scene);
}

/* What the walker stands on, in words. */
static void standing_words(const LabRepeat *s, char *out, size_t size)
{
    int unit = 0, box = 0;
    if (!s->body.on_ground) snprintf(out, size, "STANDING ON: NOTHING (IN THE AIR)");
    else if (repeat3_hit_unit(&TRACK, FIRST_UNIT_ID, s->body.ground_hit, &unit, &box)) {
        if (unit == REPEAT3_REST) snprintf(out, size, "STANDING ON: THE REST'S STEP (HIT %d)", s->body.ground_hit);
        else snprintf(out, size, "STANDING ON: UNIT %d, BOX %d (HIT %d)", unit, box, s->body.ground_hit);
    } else snprintf(out, size, "STANDING ON: THE LEVEL'S OWN BRUSH %d", s->body.ground_hit);
}

static void draw_hud(const LabRepeat *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 4.6f,
                  (Color){ 0, 0, 0, 0.55f });
    char line[128];
    const int u = (int)SDL_floorf(s->body.pos.x / UNIT_LENGTH);
    if (u < UNIT_COUNT) snprintf(line, sizeof line, "X %.1f M OF %.0f   UNIT %d   LAPS %d", (double)s->body.pos.x, (double)PERIOD, u, s->laps);
    else snprintf(line, sizeof line, "X %.1f M OF %.0f   THE REST   LAPS %d", (double)s->body.pos.x, (double)PERIOD, s->laps);
    font_draw_text(r, drawn ? line : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", vec2(HUD_X, HUD_Y), HUD_SIZE,
                   FONT_ALIGN_LEFT, HUD_TEXT);
    standing_words(s, line, sizeof line);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "SOLIDS: 3 LONG BRUSHES + THE BOXES OF THE UNITS NEAR EACH MOVE, BUILT FOR IT",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "MOVE: WALK   FIRE: JUMP", vec2(HUD_X, HUD_Y + HUD_STEP * 3.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_repeat_draw(const LabRepeat *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_repeat_bot(const LabRepeat *s, Input *in, Uint64 tick)
{
    /* The next wall ahead: this unit's while short of its middle, else the next one's. */
    const float x = s->body.pos.x, z = s->body.pos.z;
    int u = (int)SDL_floorf(x / UNIT_LENGTH);
    if (x > ((float)u + 0.5f) * UNIT_LENGTH) u++;
    const float wall_x = ((float)u + 0.5f) * UNIT_LENGTH;
    const float target = u < UNIT_COUNT && !is_pillar_unit(u) ? DOOR_Z[u] : 0.0f;   /* past the last: the middle */
    const float off = target - z;
    /* Facing +x, MOVE right walks towards -z: so the sign. */
    in->axis[AXIS_MOVE_X] = SDL_clamp(-off * BOT_GAIN, -1.0f, 1.0f);
    const bool lined_up = SDL_fabsf(off) < BOT_LINED_UP || wall_x - x > BOT_NEAR;
    in->axis[AXIS_MOVE_Y] = lined_up ? -1.0f : -BOT_SLOW;   /* up the axis: ahead */
    in->down[ACTION_FIRE] = tick >= BOT_JUMP_EVERY && tick % BOT_JUMP_EVERY < 3;
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(repeat, LabRepeat, "REPEATING TRACK", "A CORRIDOR OF REPEATING UNITS THAT CLOSES ON ITSELF: SOLIDS BUILT ROUND EACH MOVE", "world", NULL);

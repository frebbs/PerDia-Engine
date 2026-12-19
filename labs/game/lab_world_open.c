/* =============================================================================
 * game/lab_world_open.c: the WORLD OPEN lab, a world's state and the "why"
 * of its decisions, read as it runs
 *
 * The lab of core/describe.h, core/dump.h and core/why.h. Seen from above,
 * on a square floor, five walkers (systems/walker3d.h) idle, wander and
 * hunt a green marker you move; each is a ring coloured by its state. The
 * lab's whole state is DESCRIBED (its table below), so on the right the
 * engine's dump of the CHOSEN walker is printed field by field as it changes
 * ("walkers.items[2].state = WALKER3_CHASE"), with the state's fingerprint;
 * at the bottom, the last few DECISIONS the walkers noted, each with its
 * reason ("walker 2 mind: WALKER3_CHASE because SAW_TARGET (distance 9.1,
 * sight_range 14)").
 *
 * MOVE: the marker. FIRE: hurts the chosen walker. ALT: chooses the next.
 *
 * THE NOTES: around the walkers' tick, update attaches a scratch log of its
 * own (the one attached before, the App's PERDIA_DUMP log say, is put back
 * after), and copies what was noted into the state's last few notes
 * ('notes'), which the drawing reads: so the rules read nothing but the
 * LabTick and the state, and the drawing nothing but the state. The notes
 * are in the state but not in its description's fingerprint (DESC_SKIP:
 * each points at its rule), and nothing decides by them.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "physics/brush3d.h"
#include "render/renderer.h"
#include "systems/walker3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/describe.h"
#include "core/dump.h"
#include "core/why.h"
#include "render/font.h"
#include "render/neon.h"
#include "systems/describe3d.h"

enum { WALKERS = 5, LAB_NOTES = 6 };

typedef struct LabWorldOpen {
    Walkers3 walkers;              /* the pool: one kind, the engine's slow walker, a little keener */
    Brush3   floor;                /* the ground the bodies stand on */
    Vec3     marker, prev_marker;  /* the target's feet (prev_: last tick's, for a smooth draw) */
    int      chosen;               /* the walker whose fields are printed */
    Uint64   ticks;                /* ticks since the start: the notes' clock */
    int      hurts;                /* FIRE presses that hurt a walker (the tests read it) */
    WhyNote  notes[LAB_NOTES];     /* the newest decisions, oldest first (for the drawing; a note's rule is static data) */
    int      note_count;           /* notes[0 .. note_count - 1] are filled */
    int      spotted;              /* SAW_TARGET decisions noted, and how many of them were within the sight range (the tests) */
    int      spotted_in_range;
} LabWorldOpen;

/* Starts the lab: the floor, five walkers about the middle, the marker at one side. */
static void lab_world_open_start(LabWorldOpen *s, Uint64 seed);

/* One tick: the marker moves, the walkers think (noting why), FIRE hurts the chosen one, ALT chooses another. */
static void lab_world_open_update(LabWorldOpen *s, const LabTick *t);

/* The floor and the walkers from above, the chosen walker's dump, the newest decisions. */
static void lab_world_open_draw(const LabWorldOpen *s, Renderer *r, float alpha, float time);

/* Walks the marker round the floor, and now and then hurts and chooses a walker. */
static void lab_world_open_bot(const LabWorldOpen *s, Input *in, Uint64 tick);

/* ---- The state, described ---------------------------------------------------------- */

static const DescField LAB_FIELDS[] = {
    DESC_STRUCT(LabWorldOpen, walkers, Walkers3, &desc_walkers3),
    DESC_STRUCT_F(LabWorldOpen, floor, Brush3, &desc_brush3, DESC_SETUP),
    DESC_FIELD(LabWorldOpen, marker),
    DESC_FIELD(LabWorldOpen, prev_marker),
    DESC_FIELD(LabWorldOpen, chosen),
    DESC_FIELD(LabWorldOpen, ticks),
    DESC_FIELD(LabWorldOpen, hurts),
    DESC_SKIP(LabWorldOpen, notes, "the decisions noted, for the drawing: each points at its rule, and none is read by the rules"),
    DESC_FIELD(LabWorldOpen, note_count),
    DESC_FIELD(LabWorldOpen, spotted),
    DESC_FIELD(LabWorldOpen, spotted_in_range),
};
static const DescType DESC_LAB = DESC_TYPE(LabWorldOpen, LAB_FIELDS);


/* The lab's numbers: metres, seconds, screen units. */
static const float FLOOR_HALF   = 14.0f;
static const float MARKER_SPEED = 4.5f;      /* metres a second */
static const float HURT_AMOUNT  = 20.0f;
static const float MAP_X        = 520.0f;    /* the map's middle on the screen */
static const float MAP_Y        = 460.0f;
static const float MAP_SCALE    = 22.0f;     /* screen units a metre */
static const float TEXT_X       = 1000.0f;   /* the dump's left edge */
static const float TEXT_Y       = 150.0f;
static const float TEXT_SIZE    = 17.0f;
static const float TEXT_STEP    = 24.0f;
static const float WHY_Y        = 860.0f;    /* the decisions' first line */
static const int   DUMP_LINES   = 26;        /* lines of the dump shown */

static const Color STATE_COLORS[] = {
    { 0.5f, 0.6f, 0.7f, 1.0f },  /* idle */
    { 0.4f, 0.8f, 1.0f, 1.0f },  /* wander */
    { 1.0f, 0.75f, 0.3f, 1.0f }, /* chase */
    { 1.0f, 0.3f, 0.25f, 1.0f }, /* attack */
    { 1.0f, 0.4f, 0.9f, 1.0f },  /* hurt */
    { 0.3f, 0.3f, 0.3f, 1.0f },  /* dead */
    { 1.0f, 1.0f, 0.4f, 1.0f },  /* leap */
};
static const Color MARKER_COLOR = { 0.4f, 1.0f, 0.5f, 1.0f };
static const Color FLOOR_COLOR  = { 0.3f, 0.45f, 0.6f, 1.0f };
static const Color TEXT         = { 0.6f, 0.85f, 1.0f, 1.0f };
static const Color DIM          = { 0.5f, 0.6f, 0.7f, 1.0f };

/* ---- The rules ----------------------------------------------------------------- */

/* The bodies' trace: the one floor brush ('user' is the lab's state). */
static void floor_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const LabWorldOpen *s = user;
    brush3_trace_begin(out);
    if (brush3_trace_may_touch(&s->floor, start, end, half)) brush3_trace_clip(out, &s->floor, 0, start, end, half);
    brush3_trace_finish(out, start, end);
}

static void lab_world_open_start(LabWorldOpen *s, Uint64 seed)
{
    brush3_box(&s->floor, vec3(-FLOOR_HALF, -1.0f, -FLOOR_HALF), vec3(FLOOR_HALF, 0.0f, FLOOR_HALF), 0);
    walkers3_init(&s->walkers, NULL);
    Walker3Config *k = &s->walkers.kinds[0];
    k->sight_range = 9.0f;   /* near enough that a walker sees the marker only now and then */
    k->lose_time = 2.0f;
    k->idle_time = 1.5f;
    k->wander_radius = 6.0f;
    const PmoveTuning t = pmove3_default_tuning();
    for (int i = 0; i < WALKERS; i++) {
        const float a = 2.0f * SDL_PI_F * (float)i / (float)WALKERS;
        (void)walkers3_spawn(&s->walkers, 0, vec3(7.0f * SDL_sinf(a), 0.0f, 7.0f * SDL_cosf(a)), a, seed + (Uint64)i, &t);
    }
    s->marker = s->prev_marker = vec3(-11.0f, 0.0f, -11.0f);
}

/* The walkers' tick with a scratch log attached, its notes kept in the
 * state's last few (see the file's comment). The scratch is emptied every
 * tick before use, so it carries nothing from one tick to the next. */
static void tick_noted(LabWorldOpen *s, const Walker3World *w, float dt)
{
    static WhyLog scratch;   /* working space only (60 KB: off the stack) */
    why_reset(&scratch);
    WhyLog *before = why_attached();
    why_attach(&scratch);
    why_clock(s->ticks);
    walkers3_tick(&s->walkers, w, s->marker, true, dt);
    why_attach(before);
    for (Uint64 age = why_count(&scratch); age-- > 0;) {
        const WhyNote *n = why_at(&scratch, age);
        if (n->rule == &walker3_mind_rule && n->reason == WALKER3_WHY_SAW_TARGET) {
            s->spotted++;
            s->spotted_in_range += n->n[0] <= n->n[1] ? 1 : 0;
        }
        if (s->note_count == LAB_NOTES) {   /* full: the oldest goes */
            SDL_memmove(s->notes, s->notes + 1, (LAB_NOTES - 1) * sizeof s->notes[0]);
            s->note_count--;
        }
        s->notes[s->note_count++] = *n;
    }
}

static void lab_world_open_update(LabWorldOpen *s, const LabTick *t)
{
    const Input *in = t->in;
    s->ticks++;
    s->prev_marker = s->marker;
    s->marker.x = SDL_clamp(s->marker.x + in->move_x * MARKER_SPEED * t->dt, -FLOOR_HALF + 1.0f, FLOOR_HALF - 1.0f);
    s->marker.z = SDL_clamp(s->marker.z - in->move_y * MARKER_SPEED * t->dt, -FLOOR_HALF + 1.0f, FLOOR_HALF - 1.0f);
    const PmoveTuning tuning = pmove3_default_tuning();
    const Walker3World w = { .move = { floor_trace, s }, .tuning = &tuning };
    tick_noted(s, &w, t->dt);
    walkers3_separate(&s->walkers, &w, NULL);
    if (input_pressed(in, ACTION_ALT)) s->chosen = (s->chosen + 1) % WALKERS;
    if (input_pressed(in, ACTION_FIRE) && walker3_alive(&s->walkers.items[s->chosen])) {
        const Vec3 from = s->walkers.items[s->chosen].body.pos;
        const float dx = from.x - s->marker.x, dz = from.z - s->marker.z, d = SDL_max(SDL_sqrtf(dx * dx + dz * dz), 0.01f);
        (void)walkers3_hurt(&s->walkers, s->chosen, (int)HURT_AMOUNT, vec3(dx / d, 0.0f, dz / d));
        s->hurts++;
        lab_emit(t, EVT_LAB_PING, s->chosen, MAP_X);
    }
}

/* ---- The drawing -------------------------------------------------------------------- */

static Vec2 on_map(Vec3 p)
{
    return vec2(MAP_X + p.x * MAP_SCALE, MAP_Y - p.z * MAP_SCALE);   /* north (+z) is up the screen */
}

static void draw_map(const LabWorldOpen *s, Renderer *r, float alpha)
{
    neon_panel(r, vec2(MAP_X, MAP_Y), vec2(FLOOR_HALF * 2.0f * MAP_SCALE, FLOOR_HALF * 2.0f * MAP_SCALE), FLOOR_COLOR, 0.08f);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &s->walkers.items[i];
        if (!m->active) continue;
        const Vec3 p = vec3_lerp(m->body.prev_pos, m->body.pos, alpha);
        const Color c = STATE_COLORS[SDL_clamp((int)m->state, 0, (int)SDL_arraysize(STATE_COLORS) - 1)];
        const Vec2 at = on_map(p);
        neon_ring(r, at, 0.6f * MAP_SCALE, 20, 3.0f, c);
        neon_line(r, at, vec2(at.x + SDL_sinf(m->body.yaw) * MAP_SCALE, at.y - SDL_cosf(m->body.yaw) * MAP_SCALE), 2.0f, c);
        if (i == s->chosen) neon_ring(r, at, 1.0f * MAP_SCALE, 24, 1.5f, TEXT);
        char label[8];
        snprintf(label, sizeof label, "%d", i);
        font_draw_text(r, label, vec2(at.x + 0.9f * MAP_SCALE, at.y - 0.9f * MAP_SCALE), TEXT_SIZE, FONT_ALIGN_LEFT, c);
    }
    const Vec2 mk = on_map(vec3_lerp(s->prev_marker, s->marker, alpha));
    neon_ngon(r, mk, 0.5f * MAP_SCALE, 4, 0.785f, 3.0f, MARKER_COLOR);
}

/* The chosen walker's dump (core/dump.h), a line at a time, and the state's fingerprint. */
static void draw_dump(const LabWorldOpen *s, Renderer *r)
{
    static char text[16384];
    char part[32], line[160];
    snprintf(part, sizeof part, "walkers.items[%d]", s->chosen);
    DumpBuffer b = { text, sizeof text, 0, false };
    const DumpOptions o = { .part = part };
    (void)dump_write(&DESC_LAB, s, &o, DUMP_TEXT, dump_to_buffer(&b));
    snprintf(line, sizeof line, "WALKER %d   PRINT %016llx", s->chosen, (unsigned long long)dump_hash(DUMP_HASH_START, &DESC_LAB, s));
    font_draw_text(r, line, vec2(TEXT_X, TEXT_Y - TEXT_STEP * 1.5f), TEXT_SIZE * 1.2f, FONT_ALIGN_LEFT, TEXT);
    const char *at = text;
    for (int n = 0; n < DUMP_LINES && *at != '\0'; n++) {
        const char *end = SDL_strchr(at, '\n');
        const size_t len = end != NULL ? (size_t)(end - at) : SDL_strlen(at);
        const size_t skip = SDL_strlen(part) + 1;   /* the path's head, the same on every line */
        snprintf(line, sizeof line, "%.*s", (int)(len > skip ? len - skip : len), len > skip ? at + skip : at);
        font_draw_text(r, line, vec2(TEXT_X, TEXT_Y + TEXT_STEP * (float)n), TEXT_SIZE, FONT_ALIGN_LEFT, DIM);
        at += len + (end != NULL ? 1 : 0);
    }
}

/* The newest decisions the state keeps, newest at the bottom. */
static void draw_why(const LabWorldOpen *s, Renderer *r)
{
    for (int i = 0; i < s->note_count; i++) {
        char line[256];
        why_text(&s->notes[i], line, sizeof line);
        font_draw_text(r, line, vec2(120.0f, WHY_Y + TEXT_STEP * (float)i), TEXT_SIZE, FONT_ALIGN_LEFT, i == s->note_count - 1 ? TEXT : DIM);
    }
}

static void lab_world_open_draw(const LabWorldOpen *s, Renderer *r, float alpha, float time)
{
    (void)time;
    draw_map(s, r, alpha);
    draw_dump(s, r);
    draw_why(s, r);
    font_draw_text(r, "MOVE: MARKER   FIRE: HURT   ALT: NEXT WALKER", vec2(MAP_X, MAP_Y + FLOOR_HALF * MAP_SCALE + 30.0f),
                   TEXT_SIZE, FONT_ALIGN_CENTER, DIM);
}

static void lab_world_open_bot(const LabWorldOpen *s, Input *in, Uint64 tick)
{
    /* Round the floor's edge, slowly enough that the walkers see it pass. */
    const float a = (float)tick * 0.004f;
    const Vec3 want = vec3(10.0f * SDL_cosf(a), 0.0f, 10.0f * SDL_sinf(a));
    in->axis[AXIS_MOVE_X] = SDL_clamp(want.x - s->marker.x, -1.0f, 1.0f);
    in->axis[AXIS_MOVE_Y] = SDL_clamp(s->marker.z - want.z, -1.0f, 1.0f);
    in->down[ACTION_FIRE] = (tick % 90) < 2;
    in->down[ACTION_ALT] = (tick % 240) == 120;
}

/* The lab's own check: the state's description fits it; the walkers noted
 * why they chose to chase, each within its sight range; the notes kept in
 * the state are the newest; the run repeats, print and all. */
static void lab_world_open_check(void)
{
    static LabRun run, again;
    char why[200] = "";
    CHECK(desc_check(&DESC_LAB, why, sizeof why));
    if (why[0] != '\0') fprintf(stderr, "  %s\n", why);
    run_lab(&run, lab_find("world_open"), 3, LAB_TEST_TICKS);
    const LabWorldOpen *s = LAB_AS(LabWorldOpen, &run.state);
    CHECK(s->hurts > 0 && run.events_seen == s->hurts);
    CHECK(s->spotted > 0 && s->spotted_in_range == s->spotted);
    CHECK(s->note_count == LAB_NOTES && s->notes[LAB_NOTES - 1].tick <= s->ticks && s->notes[0].tick <= s->notes[LAB_NOTES - 1].tick);
    CHECK(why_attached() == NULL);   /* the scratch log is never left attached */
    run_lab(&again, lab_find("world_open"), 3, LAB_TEST_TICKS);
    CHECK(dump_hash(DUMP_HASH_START, &DESC_LAB, s) == dump_hash(DUMP_HASH_START, &DESC_LAB, LAB_AS(LabWorldOpen, &again.state)));
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(world_open, LabWorldOpen, "WORLD OPEN", "A WORLD'S STATE AND THE WHY OF ITS DECISIONS, READ AS IT RUNS", "world", lab_world_open_check);

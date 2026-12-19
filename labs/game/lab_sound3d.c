/* =============================================================================
 * game/lab_sound3d.c: the SOUND 3D lab: sound at points in the world
 *
 * What it shows: a small level from above, north up. The listener (the
 * arrow) stands among four emitters that chime in turn: one to the east,
 * one to the west, one to the south (behind the listener at the start) and
 * one to the north behind a wall. MOVE walks (W forward) and turns (A, D);
 * FIRE rings all four at once. Each sound is an event at a world point
 * (lab_emit_at): the engine fades it by distance, pans it by its bearing,
 * muffles the one behind the wall and sends it all to the room's reverb.
 * In the south-west is a stone room (the dashed box): walk in and the
 * reverb grows, cross-faded over a metre either side of its walls.
 *
 * The readout beside the map is worked out with the engine's own sums
 * (audio/sound3d.h: sound3_mix, sound3_room_at) from the same listener the
 * engine hears from (LabTick.ear), so what is printed is what is mixed:
 * each emitter's gain, its pan (the bearing, before the tuning's pan
 * width), its occlusion, and the room's wet level and decay.
 *
 * The wall is a brush (physics/brush3d.h) and the occlusion a trace through
 * it, the world toolset's own segment test, as a game's level would be.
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
#include "audio/sfx.h"
#include "audio/sound3d.h"
#include "core/config.h"
#include "core/math.h"
#include "physics/brush3d.h"
#include "render/font.h"
#include "render/neon.h"

enum { EMITTERS = 4 };

typedef struct LabSound3d {
    Vec3      pos, prev_pos;     /* the listener's ears, metres */
    float     yaw, prev_yaw;     /* the way it faces: 0 north, a quarter turn east */
    int       ticks;             /* ticks since the start */
    float     flash[EMITTERS];   /* 1 when an emitter chimes, fading to 0 */
    Sound3Mix mix[EMITTERS];     /* the readout: what each would get now */
    float     occlusion[EMITTERS];
    AudioRoom room;              /* the room at the listener */
    float     wettest;           /* the most reverb the listener has stood in (the check reads it) */
    int       chimes;            /* events emitted */
} LabSound3d;

/* Starts the lab: the listener in the middle, facing north. */
static void lab_sound3d_start(LabSound3d *s, Uint64 seed);

/* One tick: walk and turn, chime, work out the readout, fill the ear. */
static void lab_sound3d_update(LabSound3d *s, const LabTick *t);

/* The map from above and the readout. */
static void lab_sound3d_draw(const LabSound3d *s, Renderer *r, float alpha, float time);

/* Walks into the stone room, then back to the middle. */
static void lab_sound3d_bot(const LabSound3d *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians and screen units. */
static const float EAR_HEIGHT = 1.6f;
static const float WALK_SPEED = 3.0f;     /* metres a second at a full push */
static const float TURN_SPEED = 2.5f;     /* radians a second */
static const int   CHIME_TICKS = 120;     /* each emitter chimes every two seconds... */
static const int   CHIME_STAGGER = 30;    /* ...a half second after the one before */
static const float FLASH_TIME = 0.4f;
static const float ZONE_FADE = 1.0f;      /* metres either side of the room's walls */
static const float MAP_X = 620.0f, MAP_Y = 600.0f, MAP_SCALE = 42.0f;   /* the map's middle on the screen, units a metre */
static const float TEXT_X = 900.0f, TEXT_Y = 300.0f, TEXT_SIZE = 20.0f, TEXT_LINE = 38.0f;

/* The emitters: where, which sound, a letter for the map. */
static const struct {
    Vec3  at;
    SfxId sound;
    char  name;
} EMITTER[EMITTERS] = {
    { { 4.0f, 1.6f, 0.0f }, SFX_POP, 'E' },
    { { -4.0f, 1.6f, 2.0f }, SFX_MENU_SELECT, 'W' },
    { { 0.0f, 1.6f, 6.0f }, SFX_PICKUP_DROP, 'N' },
    { { 0.0f, 1.6f, -5.0f }, SFX_MEDAL, 'S' },
};

/* The wall between the listener and the north emitter, and the stone room. */
static const Vec3 WALL_LO = { -2.0f, 0.0f, 3.5f }, WALL_HI = { 2.0f, 3.0f, 4.0f };
static const AudioRoomZone ROOM = { { -8.0f, 0.0f, -7.0f }, { -3.0f, 3.0f, -2.0f }, { .wet = 0.45f, .decay = 2.2f, .damp = 0.2f } };
static const AudioRoom OUTSIDE = { .wet = 0.04f, .decay = 0.6f, .damp = 0.5f };

/* Where the bot walks: the stone room's middle, then back. */
static const Vec3 BOT_TARGET[2] = { { -5.5f, 1.6f, -4.5f }, { 0.0f, 1.6f, 0.0f } };

static const Color WALL_COLOR = { 0.85f, 0.85f, 0.95f, 1.0f };
static const Color ROOM_COLOR = { 0.4f, 0.6f, 1.0f, 1.0f };
static const Color EMITTER_COLOR = { 1.0f, 0.8f, 0.3f, 1.0f };
static const Color EAR_COLOR = { 0.3f, 1.0f, 0.6f, 1.0f };
static const Color TEXT_COLOR = { 0.6f, 0.8f, 0.95f, 1.0f };

/* The way a yaw faces, level: (sin, 0, cos), north at 0, east at a quarter turn. */
static Vec3 facing(float yaw)
{
    return vec3(SDL_sinf(yaw), 0.0f, SDL_cosf(yaw));
}

static AudioListener listener_of(const LabSound3d *s)
{
    return (AudioListener){ .pos = s->pos, .forward = facing(s->yaw), .up = vec3(0.0f, 1.0f, 0.0f), .rear = 1.0f };
}

/* The occlusion (LabEar.occlusion): the line from the ears to the sound
 * traced through the wall's brush. Blocked: 1; open: 0. The state is not
 * needed: the wall is fixed. */
static float wall_occlusion(const void *state, Vec3 ear, Vec3 at)
{
    (void)state;
    Brush3 wall;
    brush3_box(&wall, WALL_LO, WALL_HI, 0);
    Trace3 t;
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &wall, 0, ear, at, vec3(0.0f, 0.0f, 0.0f));
    brush3_trace_finish(&t, ear, at);
    return (t.start_solid || t.fraction < 0.999f) ? 1.0f : 0.0f;
}

static void lab_sound3d_start(LabSound3d *s, Uint64 seed)
{
    (void)seed;   /* nothing random */
    s->pos = s->prev_pos = vec3(0.0f, EAR_HEIGHT, 0.0f);
    s->room = sound3_room_at(&ROOM, 1, s->pos, ZONE_FADE, OUTSIDE);
}

static void lab_sound3d_update(LabSound3d *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_pos = s->pos;
    s->prev_yaw = s->yaw;
    s->yaw += in->move_x * TURN_SPEED * t->dt;
    if (s->yaw > SDL_PI_F) { s->yaw -= 2.0f * SDL_PI_F; s->prev_yaw -= 2.0f * SDL_PI_F; }
    if (s->yaw < -SDL_PI_F) { s->yaw += 2.0f * SDL_PI_F; s->prev_yaw += 2.0f * SDL_PI_F; }
    s->pos = vec3_add(s->pos, vec3_scale(facing(s->yaw), -in->move_y * WALK_SPEED * t->dt));   /* MOVE_Y is -1 for W */
    s->pos.x = SDL_clamp(s->pos.x, -9.0f, 9.0f);
    s->pos.z = SDL_clamp(s->pos.z, -9.0f, 9.0f);

    /* The ears, for the engine (LabTick.ear) and the readout. */
    const AudioListener ear = listener_of(s);
    s->room = sound3_room_at(&ROOM, 1, s->pos, ZONE_FADE, OUTSIDE);
    s->wettest = SDL_max(s->wettest, s->room.wet);
    if (t->ear != NULL) *t->ear = (LabEar){ .on = true, .listener = ear, .room = s->room, .occlusion = wall_occlusion };

    const bool all = input_pressed(in, ACTION_FIRE);
    for (int i = 0; i < EMITTERS; i++) {
        s->occlusion[i] = wall_occlusion(s, ear.pos, EMITTER[i].at);
        s->mix[i] = sound3_mix(&ear, EMITTER[i].at, 1.0f, s->occlusion[i], 1.0f);
        s->flash[i] = SDL_max(0.0f, s->flash[i] - t->dt / FLASH_TIME);
        if (all || (s->ticks + i * CHIME_STAGGER) % CHIME_TICKS == 0) {
            lab_emit_at(t, EVT_LAB_SOUND, (int)EMITTER[i].sound, EMITTER[i].at);
            s->flash[i] = 1.0f;
            s->chimes++;
        }
    }
    s->ticks++;
}

/* A world point (x, z) on the map: north up. */
static Vec2 on_map(Vec3 p)
{
    return vec2(MAP_X + p.x * MAP_SCALE, MAP_Y - p.z * MAP_SCALE);
}

/* A box's outline from above, dashed or solid. */
static void draw_box(Renderer *r, Vec3 lo, Vec3 hi, Color c, bool dashed)
{
    const Vec2 p[4] = { on_map(vec3(lo.x, 0, lo.z)), on_map(vec3(hi.x, 0, lo.z)), on_map(vec3(hi.x, 0, hi.z)), on_map(vec3(lo.x, 0, hi.z)) };
    for (int i = 0; i < 4; i++) {
        if (dashed) neon_dashed_line(r, p[i], p[(i + 1) % 4], 2.0f, c, 12.0f, 8.0f);
        else neon_line(r, p[i], p[(i + 1) % 4], 3.0f, c);
    }
}

static void draw_readout(const LabSound3d *s, Renderer *r)
{
    char text[96];   /* snprintf never writes past 'sizeof text' */
    font_draw_text(r, "EMITTER  GAIN L  GAIN R   PAN  OCCL", vec2(TEXT_X, TEXT_Y), TEXT_SIZE, FONT_ALIGN_LEFT, TEXT_COLOR);
    for (int i = 0; i < EMITTERS; i++) {
        const Sound3Mix *m = &s->mix[i];
        snprintf(text, sizeof text, "   %c      %.2f    %.2f  %+.2f  %.2f", EMITTER[i].name, (double)m->left, (double)m->right,
                 (double)m->pan, (double)s->occlusion[i]);
        font_draw_text(r, text, vec2(TEXT_X, TEXT_Y + TEXT_LINE * (float)(i + 1)), TEXT_SIZE, FONT_ALIGN_LEFT,
                       color_scale(TEXT_COLOR, 1.0f + s->flash[i]));
    }
    snprintf(text, sizeof text, "ROOM  WET %.2f  DECAY %.1f S", (double)s->room.wet, (double)s->room.decay);
    font_draw_text(r, text, vec2(TEXT_X, TEXT_Y + TEXT_LINE * 6.0f), TEXT_SIZE, FONT_ALIGN_LEFT, ROOM_COLOR);
    font_draw_text(r, "MOVE: WALK AND TURN   FIRE: RING ALL", vec2(TEXT_X, TEXT_Y + TEXT_LINE * 8.0f), TEXT_SIZE, FONT_ALIGN_LEFT, TEXT_COLOR);
}

static void lab_sound3d_draw(const LabSound3d *s, Renderer *r, float alpha, float time)
{
    (void)time;
    draw_box(r, ROOM.lo, ROOM.hi, ROOM_COLOR, true);
    draw_box(r, WALL_LO, WALL_HI, WALL_COLOR, false);
    for (int i = 0; i < EMITTERS; i++) {
        const Vec2 at = on_map(EMITTER[i].at);
        neon_ring(r, at, 14.0f, 24, 3.0f, color_scale(EMITTER_COLOR, 0.6f + s->flash[i]));
        if (s->flash[i] > 0.0f) neon_ring(r, at, 14.0f + 50.0f * (1.0f - s->flash[i]), 32, 2.0f, color_scale(EMITTER_COLOR, s->flash[i]));
        const char name[2] = { EMITTER[i].name, '\0' };
        font_draw_text(r, name, vec2(at.x, at.y + 26.0f), TEXT_SIZE, FONT_ALIGN_CENTER, EMITTER_COLOR);
    }
    /* The listener: an arrow along its facing, drawn between the ticks. */
    const Vec3 pos = vec3_lerp(s->prev_pos, s->pos, alpha);
    const float yaw = s->prev_yaw + angle_delta(s->prev_yaw, s->yaw) * alpha;
    const Vec2 c = on_map(pos), tip = on_map(vec3_add(pos, vec3_scale(facing(yaw), 0.8f)));
    const Vec2 l = on_map(vec3_add(pos, vec3_scale(facing(yaw - 2.5f), 0.45f)));
    const Vec2 rr = on_map(vec3_add(pos, vec3_scale(facing(yaw + 2.5f), 0.45f)));
    neon_line(r, tip, l, 3.0f, EAR_COLOR);
    neon_line(r, tip, rr, 3.0f, EAR_COLOR);
    neon_line(r, l, rr, 3.0f, EAR_COLOR);
    neon_ring(r, c, 4.0f, 12, 2.0f, EAR_COLOR);
    neon_dashed_line(r, tip, on_map(vec3_add(pos, vec3_scale(facing(yaw), 2.0f))), 2.0f, color_scale(EAR_COLOR, 0.6f), 6.0f, 6.0f);   /* the way it faces */
    draw_readout(s, r);
}

static void lab_sound3d_bot(const LabSound3d *s, Input *in, Uint64 tick)
{
    /* Steer for the target: turn by its bearing (the pan of a sound there),
     * walk once it is roughly ahead, stop when there. */
    const Vec3 target = BOT_TARGET[(tick / 300) % 2];
    const AudioListener ear = listener_of(s);
    const Sound3Mix m = sound3_mix(&ear, target, 1.0f, 0.0f, 1.0f);
    const bool there = vec3_length(vec3_sub(target, s->pos)) < 0.5f;
    in->axis[AXIS_MOVE_X] = m.behind > 0.0f ? 1.0f : SDL_clamp(m.pan * 3.0f, -1.0f, 1.0f);
    in->axis[AXIS_MOVE_Y] = (!there && m.behind == 0.0f && SDL_fabsf(m.pan) < 0.4f) ? -1.0f : 0.0f;
    in->down[ACTION_FIRE] = tick == 400;
}

/* The SOUND 3D lab's own checks (labs.sound): the readout is the engine's
 * sums: the east emitter in the right ear and the west in the left at the
 * start, the north one behind the wall, the south one behind the listener;
 * the bot walks into the stone room and the reverb grows; every chime is an
 * event at a world point. */
static void lab_sound3d_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("sound3d"), 1, 1);
    const LabSound3d *s = LAB_AS(LabSound3d, &run.state);
    CHECK(s->mix[0].pan > 0.9f && s->mix[0].right > s->mix[0].left);   /* east: right */
    CHECK(s->mix[1].pan < -0.5f && s->mix[1].left > s->mix[1].right);  /* west: left */
    CHECK(s->occlusion[2] == 1.0f && s->occlusion[0] == 0.0f && s->occlusion[1] == 0.0f && s->occlusion[3] == 0.0f);
    CHECK(s->mix[2].lowpass < 0.1f && s->mix[3].behind > 0.99f && s->mix[3].lowpass < 1.0f);
    CHECK(s->room.wet < 0.1f);   /* outside the stone room */
    CHECK(run.events.count == 1 && run.events.items[0].place == EVENT_PLACE_WORLD && run.events.items[0].type == EVT_LAB_SOUND);

    run_lab(&run, lab_find("sound3d"), 1, LAB_TEST_TICKS);
    s = LAB_AS(LabSound3d, &run.state);
    CHECK(s->wettest > 0.4f);    /* the bot stood in the stone room */
    CHECK(s->chimes == run.events_seen && s->chimes > EMITTERS * (LAB_TEST_TICKS / CHIME_TICKS));   /* the bot's FIRE rang them all once more */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(sound3d, LabSound3d, "SOUND 3D", "SOUND AT POINTS IN THE WORLD: DISTANCE, BEARING, WALLS AND ROOMS", "sound", lab_sound3d_check);

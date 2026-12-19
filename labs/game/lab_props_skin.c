/* =============================================================================
 * game/lab_props_skin.c: the PROPS SKIN lab, every built prop plain and skinned
 *
 * The lab of the props' SKINS and SOLIDS (render3d/props3d.h, "A SKIN"), of
 * the fittings (render3d/props3d_fittings.h) and of the pattern space under
 * them (render3d/depth3d_space.h). A stage with a tiled floor and a brick
 * wall, laid by the world as walls are. On it, in four pages, every built
 * prop TWICE: in the back row as it is drawn with no skin (flat colours),
 * in the front row wearing textured surfaces that RIDE WITH it. Every prop
 * turns on its spot, and some move: a barrel rolls to and fro, a door
 * slides in its arch, a crate rocks, a locker's door swings, a fan spins.
 * The pictures stay put on each thing as it goes, while the floor's tiles
 * stay put in the world. A lamp circles over the stage, so the relief of
 * the skins catches its light from every side.
 *
 * FIRE: the next page (crates and classics; doors and furniture; what
 * hangs on walls and spans; wreckage). ALT: the front row's skins off and
 * on (off: both rows alike). W or S: each prop's SOLID drawn as a glass
 * box over it, off and on.
 *
 * The surfaces are the SURFACE lab's baked pictures (game/lab_surface.h):
 * the labs share one pass, and a pass holds one set of surfaces.
 *
 * Three parts:
 *   the RULES (start, update): a page number and two switches. Pure.
 *   the STAGE: each page is a table of SLOTS; a slot names a function that
 *     draws one prop in a frame, plain or skinned, and says its solid. The
 *     stage draws every slot twice (the back row plain, the front row
 *     skinned), each in a frame that turns with the clock, so the same few
 *     lines show every prop turned and moving.
 *   the DRAW: the stage through the labs' lit pass with a circling lamp.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/snap.h"   /* snap_view_arg: a page picked for a picture */
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_surface.h"
#include "render3d/props3d_fittings.h"
#include "game/labs_gpu.h"
#include "game/lab_surface.h"   /* the baked surfaces every lab shares */

enum { LAB_PROPS_SKIN_PAGES = 4 };

typedef struct LabPropsSkin {
    int   page;        /* 0 .. LAB_PROPS_SKIN_PAGES - 1 (FIRE) */
    bool  plain;       /* true: the front row's skins are off (ALT) */
    bool  solids;      /* true: every prop's solid is drawn over it (W or S) */
    bool  pushed;      /* W or S was held last tick: the switch acts once a push */
    int   switches;    /* how many times FIRE, ALT or W / S changed something (the tests read it) */
} LabPropsSkin;

/* Starts the lab: the first page, skins on, solids off. */
static void lab_props_skin_start(LabPropsSkin *s, Uint64 seed);

/* One tick: FIRE turns the page, ALT switches the skins, W or S the solids. */
static void lab_props_skin_update(LabPropsSkin *s, const LabTick *t);

/* The stage through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_props_skin_draw(const LabPropsSkin *s, Renderer *r, float alpha, float time);

/* Turns the page every four seconds; the solids on for a moment on the third page, the skins off on the fourth. */
static void lab_props_skin_bot(const LabPropsSkin *s, Input *in, Uint64 tick);

/* Draws page 'page' of the stage (its floor, wall and both rows of props)
 * at 'time' into 'd', a pass in a frame: the lab's own drawing, and what a
 * test counts on a collecting pass. 'plain': the front row unskinned;
 * 'solids': the glass boxes too. */
static void lab_props_skin_stage(Depth3 *d, int page, bool plain, bool solids, float time);

/* The lab's numbers: metres, seconds and radians. */
static const float STAGE_HALF  = 9.0f;     /* the floor: this far east and west ... */
static const float STAGE_FRONT = -4.0f;    /* ... from this z ... */
static const float WALL_Z      = 6.0f;     /* ... to the back wall, here */
static const float WALL_HEIGHT = 4.2f;
static const float FRONT_Z     = 0.0f;     /* the skinned row */
static const float BACK_Z      = 3.5f;     /* the plain row */
static const float CEILING     = 3.2f;     /* where the ceiling lights hang from */
static const float SPIN_RATE   = 0.5f;     /* a prop's turn on its spot, radians a second */
static const float LAMP_RADIUS = 4.5f;     /* the circling lamp ... */
static const float LAMP_HEIGHT = 3.0f;
static const float LAMP_RATE   = 0.8f;
static const float LAMP_REACH  = 13.0f;
static const float SKY_HALF    = 800.0f;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;

/* The shared surfaces' numbers (game/lab_surface.c bakes them in this order). */
enum { BRICK = 1, TILES = 2, CONCRETE = 3, METAL = 4, PLATING = 5 };

static const Color WHITE      = { 1.0f, 1.0f, 1.0f, 1.0f };
static const Color LAMP_COLOR = { 1.9f, 1.6f, 1.2f, 1.0f };
static const Color GLASS      = { 0.3f, 0.9f, 1.0f, 1.0f };   /* a solid's box */
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_props_skin_start(LabPropsSkin *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->page = 0;
}

static void lab_props_skin_update(LabPropsSkin *s, const LabTick *t)
{
    const Input *in = t->in;
    if (input_pressed(in, ACTION_FIRE)) {
        s->page = (s->page + 1) % LAB_PROPS_SKIN_PAGES;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->page, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->plain = !s->plain;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->plain ? 5 : 4, (float)GAME_WIDTH * 0.5f);
    }
    const bool push = in->move_y != 0.0f || in->axis[AXIS_MOVE_Y] != 0.0f;   /* an axis: acts when the push begins */
    if (push && !s->pushed) {
        s->solids = !s->solids;
        s->switches++;
    }
    s->pushed = push;
}

/* ---- The props, one function each ------------------------------------------------ */

/* Draws one prop in frame 'f' at 'time', with its skin if 'skinned', and
 * writes its solid to '*solid' and the frame that solid is in to '*at'
 * (out; usually 'f' itself: a prop that moves in its slot writes its own). */
typedef void (*PropDraw)(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at);

static Props3Skin skin_if(bool skinned, int body, int trim, float size)
{
    return skinned ? props3_skin(body, trim, size) : (Props3Skin){ 0 };
}

static void draw_crate(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Crate c = props3_crate_default();
    c.skin = skin_if(skinned, METAL, PLATING, 0.5f);
    *at = frame3_turn(*f, 0.0f, 0.0f, 0.12f * SDL_sinf(time * 1.7f));   /* rocking */
    props3_crate(d, at, &c);
    *solid = props3_crate_solid(&c);
}

/* A barrel on its side, rolling to and fro along the frame's x: its own y lies along the frame's z. */
static void draw_barrel_rolling(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Barrel b = props3_barrel_default(false);
    b.skin = skin_if(skinned, PLATING, METAL, 0.5f);
    b.skin.tint = (Color){ 0.55f, 0.75f, 1.0f, 1.0f };
    const float along = 0.45f * SDL_sinf(time * 1.1f);
    const Frame3 lying = frame3_turn(frame3_move(*f, vec3(along, b.radius, -b.height * 0.5f)), SDL_PI_F * 0.5f, 0.0f, 0.0f);
    *at = frame3_turn(lying, 0.0f, along / b.radius, 0.0f);   /* turned by the distance rolled over its radius */
    props3_barrel(d, at, &b);
    *solid = props3_barrel_solid(&b);
}

static void draw_barrel_hazard(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Barrel b = props3_barrel_default(true);
    b.skin = skin_if(skinned, PLATING, METAL, 0.5f);
    b.skin.tint = (Color){ 0.9f, 0.3f, 0.2f, 1.0f };
    b.hurt = SDL_max(0.0f, SDL_sinf(time * 2.0f)) > 0.97f ? 1.0f : 0.0f;   /* a flash now and then */
    *at = *f;
    props3_barrel(d, f, &b);
    *solid = props3_barrel_solid(&b);
}

static void draw_pillar(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    Props3Pillar p = props3_pillar_default();
    p.height = 3.0f;
    p.skin = skin_if(skinned, CONCRETE, TILES, 0.6f);
    *at = *f;
    props3_pillar(d, f, &p);
    *solid = props3_pillar_solid(&p);
}

static void draw_panel(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    Props3Panel p = props3_panel_default();
    p.half = vec3(0.6f, 1.2f, 0.08f);
    p.skin = skin_if(skinned, PLATING, METAL, 0.6f);
    *at = *f;
    props3_wall_panel(d, f, &p);
    *solid = props3_panel_solid(&p);
}

static void draw_rock(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    Props3Rock r = props3_rock_default();
    r.size = 1.1f;
    r.skin = skin_if(skinned, CONCRETE, 0, 0.7f);
    const Props3View view = props3_view_default();
    *at = frame3_yaw(f->o, 0.0f);   /* a rock stands at a base point: it does not turn with the slot */
    props3_rock(d, &view, f->o, &r, 7u);
    *solid = props3_rock_solid(&r);
}

static void draw_health(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Health h = props3_health_default();
    h.skin = skin_if(skinned, PLATING, 0, 0.3f);
    *at = frame3_move(*f, vec3(0, 0.5f + 0.08f * SDL_sinf(time * 2.0f), 0));   /* bobbing, as a pickup */
    props3_health(d, at, &h);
    *solid = (Props3Solid){ vec3(0, h.half.y, 0), h.half };   /* a pickup blocks nothing: its box, to look at */
}

static void draw_ammo(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Ammo a = props3_ammo_default();
    a.skin = skin_if(skinned, PLATING, METAL, 0.3f);
    a.skin.tint = (Color){ 0.55f, 0.62f, 0.35f, 1.0f };
    *at = frame3_move(*f, vec3(0, 0.5f + 0.08f * SDL_cosf(time * 2.0f), 0));
    props3_ammo(d, at, &a);
    *solid = (Props3Solid){ vec3(0, a.half.y, 0), a.half };
}

static void draw_armour(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Armour a = props3_armour_default();
    a.skin = skin_if(skinned, PLATING, METAL, 0.3f);
    *at = frame3_move(*f, vec3(0, 0.5f + 0.08f * SDL_sinf(time * 2.0f + 1.0f), 0));
    props3_armour(d, at, &a);
    *solid = (Props3Solid){ vec3(0, a.half.y + 0.03f, 0), vec3(a.half.x + 0.1f, a.half.y + 0.03f, a.half.z) };
}

/* The rig's humanoid with PROPORTIONS: one figure drawn three times, as it
 * stands, lanky and squat. The rig has no skin, so both rows draw alike. */
static void draw_figure(Depth3 *d, const Frame3 *f, float time, const Props3Proportions *build, Props3Solid *solid, Frame3 *at)
{
    Props3Humanoid h = props3_humanoid_default();
    h.build = *build;
    const Props3Pose pose = props3_pose_walk(time * 2.0f, 0.5f);
    Props3Limbs limbs;
    props3_humanoid_limbs(d, f, &h, &pose, &limbs);
    *at = *f;
    *solid = (Props3Solid){ vec3(0, 0.9f, 0), vec3(0.3f, 0.9f, 0.2f) };   /* about a person's box */
}

static void draw_figure_standard(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)skinned;
    const Props3Proportions standard = { 0 };
    draw_figure(d, f, time, &standard, solid, at);
}

static void draw_figure_lanky(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)skinned;
    const Props3Proportions lanky = { .upper_arm = 1.25f, .forearm = 1.3f, .thigh = 1.25f, .shin = 1.3f, .torso = 1.2f,
                                      .head = 0.85f, .arm_width = 0.7f, .leg_width = 0.7f, .torso_width = 0.8f,
                                      .shoulders = 0.85f, .hips = 0.8f };
    draw_figure(d, f, time, &lanky, solid, at);
}

static void draw_figure_squat(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)skinned;
    const Props3Proportions squat = { .upper_arm = 0.8f, .forearm = 0.75f, .thigh = 0.65f, .shin = 0.6f, .torso = 0.85f,
                                      .head = 1.25f, .arm_width = 1.4f, .leg_width = 1.4f, .torso_width = 1.35f,
                                      .shoulders = 1.25f, .hips = 1.3f };
    draw_figure(d, f, time, &squat, solid, at);
}

static void draw_lamp(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Lamp l = props3_lamp_default();
    l.height = 2.6f;
    l.skin = skin_if(skinned, METAL, 0, 0.4f);
    *at = frame3_yaw(f->o, time * SPIN_RATE);
    const Depth3Light light = props3_lamp_post(d, f->o, time * SPIN_RATE, &l);
    depth3_add_light(d, &(Depth3Lamp){ .light = { light.pos, 4.0f, light.color } });
    *solid = props3_lamp_solid(&l);
}

/* An arch with a door sliding open and shut in it; the solid shown is the door's. */
static void draw_arch_door(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Arch a = props3_arch_default();
    a.skin = skin_if(skinned, BRICK, CONCRETE, 0.6f);
    props3_arch(d, f, &a);
    Props3Door door = props3_door_default((Color){ 0.3f, 0.9f, 1.0f, 1.0f }, false);
    door.skin = skin_if(skinned, METAL, 0, 0.8f);
    const float slide = 1.0f * (0.5f + 0.5f * SDL_sinf(time * 0.9f));
    Vec3 half;
    *at = props3_door_frame(vec3(f->o.x - a.width * 0.5f, 0, f->o.z - 0.07f), vec3(f->o.x + a.width * 0.5f, a.height, f->o.z + 0.07f),
                            vec3(slide, 0, 0), &half);
    props3_door(d, at, half, &door);
    *solid = props3_door_solid(half);
}

static void draw_console(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Console c = props3_console_default();
    c.skin = skin_if(skinned, PLATING, METAL, 0.5f);
    *at = *f;
    props3_console(d, f, &c, time);
    *solid = props3_console_solid(&c);
}

static void draw_vent(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Vent v = props3_vent_default();
    v.skin = skin_if(skinned, PLATING, METAL, 0.5f);
    *at = *f;
    props3_vent(d, f, &v, time * 5.0f);
    *solid = props3_vent_solid(&v);
}

static void draw_locker(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Locker l = props3_locker_default();
    l.open = 0.9f * SDL_max(0.0f, SDL_sinf(time * 0.8f));
    l.skin = skin_if(skinned, PLATING, PLATING, 0.6f);
    l.skin.tint = (Color){ 0.55f, 0.85f, 0.8f, 1.0f };
    *at = *f;
    props3_locker(d, f, &l);
    *solid = props3_locker_solid(&l);
}

static void draw_tank(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    Props3Tank t = props3_tank_default(true);
    t.length = 1.6f;
    t.radius = 0.45f;
    t.skin = skin_if(skinned, PLATING, METAL, 0.5f);
    t.skin.tint = (Color){ 1.0f, 0.62f, 0.3f, 1.0f };
    *at = *f;
    props3_tank(d, f, &t);
    *solid = props3_tank_solid(&t);
}

static void draw_pipes(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    Props3Pipes p = props3_pipes_default();
    p.length = 5.0f;
    p.height = 2.3f;
    p.skin = skin_if(skinned, METAL, PLATING, 0.35f);
    *at = *f;
    props3_pipes(d, f, &p);
    *solid = props3_pipes_solid(&p);
}

static void draw_ceiling_light(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    Props3CeilingLight l = props3_ceiling_light_default();
    l.skin = skin_if(skinned, METAL, 0, 0.4f);
    *at = *f;
    const Depth3Light light = props3_ceiling_light(d, f, &l);
    depth3_add_light(d, &(Depth3Lamp){ .light = { light.pos, 6.0f, light.color } });
    *solid = props3_ceiling_light_solid(&l);
}

static void draw_railing(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    Props3Railing r = props3_railing_default();
    r.length = 2.6f;
    r.skin = skin_if(skinned, METAL, PLATING, 0.3f);
    *at = *f;
    props3_railing(d, f, &r);
    *solid = props3_railing_solid(&r);
}

static void girder_at(Depth3 *d, const Frame3 *f, bool skinned, bool truss, Props3Solid *solid, Frame3 *at)
{
    Props3Girder g = props3_girder_default(truss);
    g.length = 3.0f;
    g.skin = skin_if(skinned, METAL, PLATING, 0.4f);
    g.skin.tint = (Color){ 1.0f, 0.7f, 0.55f, 1.0f };
    *at = *f;
    props3_girder(d, f, &g);
    *solid = props3_girder_solid(&g);
}

static void draw_girder(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    girder_at(d, f, skinned, false, solid, at);
}

static void draw_truss(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    girder_at(d, f, skinned, true, solid, at);
}

static void draw_rubble(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    Props3Rubble r = props3_rubble_default();
    r.ember.glow = 1.2f + 0.6f * SDL_sinf(time * 3.0f);
    r.skin = skin_if(skinned, CONCRETE, 0, 0.6f);
    *at = *f;
    props3_rubble(d, f, &r, 11u);
    *solid = props3_rubble_solid(&r);
}

static void draw_hull(Depth3 *d, const Frame3 *f, bool skinned, float time, Props3Solid *solid, Frame3 *at)
{
    (void)time;
    Props3Hull h = props3_hull_default();
    h.length = 3.0f;
    h.radius = 1.5f;
    h.arc = 2.7f;
    h.skin = skin_if(skinned, PLATING, METAL, 0.8f);
    *at = *f;
    props3_hull(d, f, &h, 5u);
    *solid = props3_hull_solid(&h);
}

/* ---- The stage ------------------------------------------------------------------- */

/* Where a slot's two copies stand and how they face. */
typedef enum SlotPlace {
    SLOT_FLOOR,     /* the two rows, at 'x'; turning if 'spins' */
    SLOT_WALL,      /* both on the back wall, left and right of the middle, 'x' from it */
    SLOT_CEILING,   /* both hanging from the ceiling over the two rows, at 'x' */
} SlotPlace;

typedef struct Slot {
    PropDraw  draw;
    SlotPlace place;
    float     x;
    float     yaw;     /* its turn at time 0 */
    bool      spins;
} Slot;

static const Slot PAGE_0[] = {
    { draw_crate, SLOT_FLOOR, -5.9f, 0.5f, true },          { draw_barrel_rolling, SLOT_FLOOR, -4.5f, 0.0f, false },
    { draw_barrel_hazard, SLOT_FLOOR, -3.2f, 0.0f, true },  { draw_pillar, SLOT_FLOOR, -2.1f, 0.0f, true },
    { draw_panel, SLOT_FLOOR, -0.9f, 0.0f, true },          { draw_rock, SLOT_FLOOR, 0.6f, 0.0f, false },
    { draw_health, SLOT_FLOOR, 2.0f, 0.0f, true },          { draw_ammo, SLOT_FLOOR, 3.2f, 0.0f, true },
    { draw_armour, SLOT_FLOOR, 4.4f, 0.0f, true },          { draw_lamp, SLOT_FLOOR, 5.8f, 0.0f, true },
};
static const Slot PAGE_1[] = {
    { draw_arch_door, SLOT_FLOOR, -4.6f, 0.0f, false }, { draw_console, SLOT_FLOOR, -1.8f, 3.1416f, true },
    { draw_vent, SLOT_FLOOR, 0.2f, 3.1416f, true },     { draw_locker, SLOT_FLOOR, 2.2f, 3.1416f, true },
    { draw_tank, SLOT_FLOOR, 4.9f, 3.1416f, true },
};
static const Slot PAGE_2[] = {
    { draw_pipes, SLOT_WALL, 3.4f, 0.0f, false },      { draw_ceiling_light, SLOT_CEILING, 0.0f, 0.0f, false },
    { draw_railing, SLOT_FLOOR, -5.0f, 0.3f, true },   { draw_girder, SLOT_FLOOR, 0.0f, 0.0f, true },
    { draw_truss, SLOT_FLOOR, 5.0f, 0.0f, true },
};
static const Slot PAGE_3[] = {
    { draw_rubble, SLOT_FLOOR, -4.0f, 0.0f, true }, { draw_hull, SLOT_FLOOR, 2.6f, 2.5f, false },
    { draw_figure_standard, SLOT_FLOOR, -1.7f, 0.0f, true }, { draw_figure_lanky, SLOT_FLOOR, -0.7f, 0.0f, true },
    { draw_figure_squat, SLOT_FLOOR, 0.2f, 0.0f, true },
};
#define SLOTS(table) (int)(sizeof(table) / sizeof (table)[0])   /* bytes of the table / bytes of one slot */

/* A solid as a glass box: the box square to the world round the solid in its frame. */
static void draw_solid(Depth3 *d, const Frame3 *at, const Props3Solid *solid)
{
    Vec3 lo, hi;
    props3_solid_box(at, solid, &lo, &hi);
    depth3_set_see_through(d, 0.7f);
    shape_box(d, vec3_lerp(lo, hi, 0.5f), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3_scale(vec3_sub(hi, lo), 0.5f), (Paint){ GLASS, 0.12f });
    depth3_set_see_through(d, 0.0f);
}

/* The frame of copy 'front' (false: the plain one) of slot 's' at 'time'. */
static Frame3 slot_frame(const Slot *s, bool front, float time)
{
    switch (s->place) {
    case SLOT_WALL:    return frame3_yaw(vec3(front ? s->x : -s->x, 0.0f, WALL_Z), SDL_PI_F);   /* its front faces the room */
    case SLOT_CEILING: return frame3_yaw(vec3(s->x, CEILING, front ? FRONT_Z : BACK_Z), 0.0f);
    case SLOT_FLOOR:
    default:           return frame3_yaw(vec3(s->x, 0.0f, front ? FRONT_Z : BACK_Z), s->yaw + (s->spins ? time * SPIN_RATE : 0.0f));
    }
}

/* The floor and the back wall: surfaced and laid by the WORLD, as a level's brushes are. */
static void draw_shell(Depth3 *d)
{
    const float x = STAGE_HALF;
    const Vec3 floor_at[4] = { vec3(-x, 0, STAGE_FRONT), vec3(x, 0, STAGE_FRONT), vec3(x, 0, WALL_Z), vec3(-x, 0, WALL_Z) };
    const Vec3 wall[4] = { vec3(-x, 0, WALL_Z), vec3(x, 0, WALL_Z), vec3(x, WALL_HEIGHT, WALL_Z), vec3(-x, WALL_HEIGHT, WALL_Z) };
    depth3_set_surface(d, TILES);
    depth3_polygon(d, floor_at, 4, vec3(0, 1, 0), WHITE, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_set_surface(d, BRICK);
    depth3_polygon(d, wall, 4, vec3(0, 0, -1), WHITE, 0.0f, DEPTH3_PATTERN_PANELS);
    depth3_set_surface(d, 0);
}

static void lab_props_skin_stage(Depth3 *d, int page, bool plain, bool solids, float time)
{
    static const Slot *const PAGES[LAB_PROPS_SKIN_PAGES] = { PAGE_0, PAGE_1, PAGE_2, PAGE_3 };
    const int counts[LAB_PROPS_SKIN_PAGES] = { SLOTS(PAGE_0), SLOTS(PAGE_1), SLOTS(PAGE_2), SLOTS(PAGE_3) };
    page = SDL_clamp(page, 0, LAB_PROPS_SKIN_PAGES - 1);
    draw_shell(d);
    for (int i = 0; i < counts[page]; i++) {
        const Slot *s = &PAGES[page][i];
        for (int front = 0; front <= 1; front++) {
            const Frame3 f = slot_frame(s, front == 1, time);
            Props3Solid solid;
            Frame3 at;
            s->draw(d, &f, front == 1 && !plain, time, &solid, &at);
            if (solids) draw_solid(d, &at, &solid);
        }
    }
}

/* ---- The draw side ----------------------------------------------------------- */

/* The page shown: the state's, or one picked for a picture (PERDIA_VIEW=page:2, Debug builds: core/snap.h). */
static int page_shown(const LabPropsSkin *s)
{
    const char *arg = snap_view_arg("page:");
    return SDL_clamp(arg != NULL ? SDL_atoi(arg) : s->page, 0, LAB_PROPS_SKIN_PAGES - 1);
}

/* The 3D half: the stage, the lamp, the scene. */
static void draw_stage(const LabPropsSkin *s, Depth3 *d, Renderer *r, float time)
{
    lab_surface_load(d, false);
    if (!depth3_begin(d, r)) return;
    lab_props_skin_stage(d, page_shown(s), s->plain, s->solids, time);
    const float a = time * LAMP_RATE;
    depth3_add_light(d, &(Depth3Lamp){ .light = { vec3(SDL_cosf(a) * LAMP_RADIUS, LAMP_HEIGHT, 1.2f + SDL_sinf(a) * 2.5f), LAMP_REACH, LAMP_COLOR } });

    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky_cube = 128;
    scene.fog_density = 0.004f;
    scene.fov_x = 1.2f;
    depth3_look_at(&scene, vec3(0.0f, 2.9f, -9.4f), vec3(0.0f, 1.0f, 1.2f), vec3(0, 1, 0));
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabPropsSkin *s, Renderer *r, bool drawn)
{
    static const char *const PAGE_NAMES[LAB_PROPS_SKIN_PAGES] = {
        "CRATE - ROLLING BARREL - HAZARD BARREL - PILLAR - WALL PANEL - ROCK - HEALTH - AMMO - ARMOUR - LAMP POST",
        "ARCH AND SLIDING DOOR - CONSOLE - VENT - LOCKER - TANK",
        "PIPE RUN (ON THE WALL) - CEILING LIGHT - RAILING - GIRDER - TRUSS",
        "RUBBLE - HULL FRAGMENT - HUMANOID: STANDARD, LANKY, SQUAT",
    };
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    const char *first = !drawn ? "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN"
                      : s->plain ? "SKINS OFF: BOTH ROWS IN THEIR FLAT COLOURS"
                                 : PAGE_NAMES[page_shown(s)];
    lab_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "BACK ROW: PLAIN   FRONT ROW: SKINNED, THE PICTURES RIDE WITH EACH PROP   FIRE: PAGE   ALT: SKINS   W: SOLIDS",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_props_skin_draw(const LabPropsSkin *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* everything that moves is a function of the clock */
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_stage(s, d, r, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_props_skin_bot(const LabPropsSkin *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 960;   /* every 16 s: a page every 4 s */
    in->down[ACTION_FIRE] = t % 240 >= 237;
    in->down[ACTION_ALT] = (t >= 780 && t < 783) || (t >= 870 && t < 873);        /* the skins off from 13 s to 14.5 s */
    in->axis[AXIS_MOVE_Y] = ((t >= 570 && t < 573) || (t >= 660 && t < 663)) ? -1.0f : 0.0f;   /* the solids on from 9.5 s to 11 s */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(props_skin, LabPropsSkin, "PROPS SKIN", "EVERY BUILT PROP PLAIN AND WEARING SURFACES THAT RIDE WITH IT. FIRE: PAGE  ALT: SKINS  W: SOLIDS", "lit", NULL);

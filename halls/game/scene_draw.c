/* =============================================================================
 * game/scene_draw.c: the halls in the lit 3D pass (see scene.h)
 *
 * The level's brushes are drawn face by face (brush3_face: each face of a
 * convex solid is a convex polygon), in their material's colour and shader
 * pattern; everything else is the world toolset's props (render3d/props3d.h):
 * trees, bushes, grass, mushrooms, rocks, crates, pillars, panels, an arch,
 * lamp posts, door slabs, the closet's switch, the lift's platform
 * (render3d/props3d_controls.h), the keycard, pickup boxes, barrels, and the
 * walkers as posed rigs (a humanoid shambler, a quadruped hound) from their
 * state in systems/walker3d.h. The look (the colours) is this game's.
 * ============================================================================= */
#include "game/scene.h"

#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_TICK_DT */
#include "core/tuning.h"
#include "render3d/depth3d_particles.h"
#include "render3d/props3d.h"
#include "render3d/props3d_controls.h"
#include "game/depth_demo.h"

typedef struct MaterialLook {
    Color         color;
    Depth3Pattern pattern;
} MaterialLook;

static const MaterialLook MATERIALS[MAT_COUNT] = {
    [MAT_FLOOR] = { { 0.30f, 0.31f, 0.34f, 1 }, DEPTH3_PATTERN_GRATING },
    [MAT_WALL] = { { 0.42f, 0.44f, 0.48f, 1 }, DEPTH3_PATTERN_PANELS },
    [MAT_CEILING] = { { 0.20f, 0.21f, 0.24f, 1 }, DEPTH3_PATTERN_PLAIN },
    [MAT_GROUND] = { { 0.52f, 0.46f, 0.34f, 1 }, DEPTH3_PATTERN_SAND },
    [MAT_STONE] = { { 0.50f, 0.47f, 0.43f, 1 }, DEPTH3_PATTERN_ROCK },
    [MAT_TRIM] = { { 0.36f, 0.38f, 0.42f, 1 }, DEPTH3_PATTERN_HULL },
};

static void draw_brushes(Depth3 *d, const Level *l)
{
    for (int i = 0; i < l->brush_count; i++) {
        const Brush3 *b = &l->brushes[i];
        if (b->material == MAT_CLIP || b->material < 0 || b->material >= MAT_COUNT) continue;
        const MaterialLook *m = &MATERIALS[b->material];
        for (int p = 0; p < b->plane_count; p++) {
            Vec3 pts[BRUSH3_MAX_FACE_POINTS];   /* the face's corners: on the stack */
            const int n = brush3_face(b, p, pts);
            if (n >= 3) depth3_polygon(d, pts, n, b->planes[p].normal, m->color, 0.0f, m->pattern);
        }
    }
}

/* ---- The props standing in the level ---------------------------------------------------- */

static void draw_plant(Depth3 *d, const LevelThing *t, const Props3View *v)
{
    switch (t->type) {
    case THING_TREE: {
        Props3Tree tree = props3_tree_default((Props3TreeKind)t->kind);
        if (t->size > 0.0f) tree.height = t->size;
        props3_tree(d, v, t->pos, &tree, t->seed);
        break;
    }
    case THING_BUSH: {
        const Props3Bush b = props3_bush_default();
        props3_bush(d, v, t->pos, &b, t->seed);
        break;
    }
    case THING_GRASS: {
        const Props3Grass g = props3_grass_default();
        props3_grass(d, v, t->pos, &g, t->seed);
        break;
    }
    case THING_MUSHROOM: {
        Props3Mushroom m = props3_mushroom_default();
        m.gills = (Paint){ { 0.55f, 1.0f, 0.85f, 1 }, 1.4f };   /* this game's fungus glows a little */
        props3_mushroom(d, v, t->pos, &m, t->seed);
        break;
    }
    case THING_ROCK: {
        Props3Rock r = props3_rock_default();
        if (t->size > 0.0f) r.size = t->size;
        props3_rock(d, v, t->pos, &r, t->seed);
        break;
    }
    default: break;
    }
}

/* One built thing; a lamp's light into 'lamp' (returns true then). */
static bool draw_built(Depth3 *d, const LevelThing *t, Depth3Light *lamp)
{
    const Frame3 f = frame3_yaw(t->pos, t->yaw);
    switch (t->type) {
    case THING_CRATE: {
        Props3Crate c = props3_crate_default();
        if (t->size > 0.0f) c.half = vec3(t->size * 0.5f, t->size * 0.5f, t->size * 0.5f);
        props3_crate(d, &f, &c);
        return false;
    }
    case THING_PILLAR: {
        Props3Pillar p = props3_pillar_default();
        p.height = 4.0f;
        props3_pillar(d, &f, &p);
        return false;
    }
    case THING_PANEL: {
        const Props3Panel p = props3_panel_default();
        props3_wall_panel(d, &f, &p);
        return false;
    }
    case THING_ARCH: {
        const Props3Arch a = props3_arch_default();
        props3_arch(d, &f, &a);
        return false;
    }
    case THING_LAMP: {
        const Props3Lamp l = props3_lamp_default();
        *lamp = props3_lamp_post(d, t->pos, t->yaw, &l);
        return true;
    }
    default: return false;
    }
}

static void draw_exit(Depth3 *d, const World *w, float time)
{
    const Vec3 lo = w->level.exit_lo, hi = w->level.exit_hi;
    const Vec3 c = vec3((lo.x + hi.x) * 0.5f, 0.02f, (lo.z + hi.z) * 0.5f);
    const float pulse = 0.6f + 0.4f * SDL_sinf(time * 3.0f);
    const Frame3 f = frame3_yaw(c, 0.0f);
    shape_box_in(d, &f, vec3(0, 0, 0), vec3((hi.x - lo.x) * 0.5f, 0.02f, (hi.z - lo.z) * 0.5f), (Paint){ { 0.2f, 1.0f, 0.5f, 1 }, 1.2f * pulse });
    for (int s = -1; s <= 1; s += 2) {
        shape_box_in(d, &f, vec3((float)s * (hi.x - lo.x) * 0.5f, 1.2f, 0), vec3(0.06f, 1.2f, 0.06f), (Paint){ { 0.2f, 1.0f, 0.5f, 1 }, 2.0f });
    }
}

/* ---- What moves ----------------------------------------------------------------------------- */

static void draw_doors(Depth3 *d, const World *w, float alpha, float time)
{
    for (int k = 0; k < w->doors.count; k++) {
        const Door3 *door = &w->doors.doors[k];
        const Vec3 offset = mover3_slide_offset(door->slide, doors3_open_between(&w->doors, k, alpha));
        Vec3 h;
        const Frame3 f = props3_door_frame(door->mover.shape.mins, door->mover.shape.maxs, offset, &h);
        /* A door a link holds shut (the closet's, until its switch) reads as locked: red, no key opens it. */
        const bool shut = door->held == DOOR3_HELD_SHUT, locked = door->key != 0 || shut;
        Props3Door p = props3_door_default(level_key_color(shut ? LEVEL_RED_KEY : door->key), locked);
        p.strip_glow = props3_door_strip_glow(locked, !shut && keys3_has(w->player.keys, door->key), time);
        props3_door(d, &f, h, &p);
    }
}

/* The switches on their walls and the lifts' platforms where they are between ticks. */
static void draw_controls(Depth3 *d, const World *w, float alpha)
{
    const Props3Switch look = props3_switch_default();
    for (int k = 0; k < w->switches.count; k++) {
        const Switch3 *s = &w->switches.items[k];
        const Frame3 f = frame3_yaw(s->pos, s->yaw);
        props3_switch(d, &f, &look, switches3_lever(&w->switches, k, alpha));
    }
    const Props3Platform deck = props3_platform_default();
    for (int k = 0; k < w->lifts.count; k++) {
        const Lift3 *l = &w->lifts.items[k];
        const Vec3 offset = lifts3_offset_between(&w->lifts, k, alpha);
        props3_platform(d, vec3_add(l->mover.shape.mins, offset), vec3_add(l->mover.shape.maxs, offset), &deck, l->at < 0 ? 1.0f : 0.0f);
    }
}

static void draw_pickups(Depth3 *d, const World *w, float time)
{
    const Props3Health health = props3_health_default();
    const Props3Ammo ammo = props3_ammo_default();
    const Props3Keycard card = props3_keycard_default();
    for (int i = 0; i < w->pickups.count; i++) {
        if (!pickups3_present(&w->pickups, i)) continue;
        const Pickup3 *p = &w->pickups.items[i];
        if (p->kind == PICKUP_KEY) {
            props3_keycard(d, p->pos, level_key_color(p->amount), time, &card);
            continue;
        }
        const Frame3 f = props3_pickup_frame(p->pos, pickups3_bob(&w->pickups, i, time), pickups3_spin(&w->pickups, i, time));
        if (p->kind == PICKUP_HEALTH) props3_health(d, &f, &health);
        else props3_ammo(d, &f, &ammo);
    }
}

static void draw_barrels(Depth3 *d, const World *w)
{
    for (int i = 0; i < w->hazards.count; i++) {
        const Barrel3 *b = &w->hazards.barrels[i];
        if (!b->active) continue;
        Props3Barrel look = props3_barrel_default(b->kind == 1);
        look.hurt = b->hurt_flash;
        if (b->lit) look.hurt = SDL_max(look.hurt, 0.5f + 0.5f * SDL_sinf(w->time * 40.0f));   /* a lit fuse flickers */
        const Frame3 f = frame3_yaw(b->pos, (float)i * 0.7f);
        props3_barrel(d, &f, &look);
    }
}

/* A torch held in a hand: a stick through the fist along the hand's z, a
 * flame at its far end. Drawn in the hand's own frame (from
 * props3_humanoid_limbs), so it swings with the arm, rises with the blow
 * and falls with the body; 'flicker' 0..1 pulses the flame. */
static void draw_torch(Depth3 *d, const Frame3 *hand, float flicker)
{
    const Frame3 grip = frame3_move(*hand, vec3(0, -0.06f, 0));   /* the middle of the fist */
    shape_box_in(d, &grip, vec3(0, 0, 0.05f), vec3(0.016f, 0.016f, 0.17f), (Paint){ { 0.30f, 0.20f, 0.12f, 1 }, 0.05f });
    shape_box_in(d, &grip, vec3(0, 0, 0.25f), vec3(0.04f, 0.04f, 0.05f), (Paint){ { 1.0f, 0.55f, 0.15f, 1 }, 2.0f + flicker });
    shape_box_in(d, &grip, vec3(0, 0, 0.31f), vec3(0.022f, 0.022f, 0.04f), (Paint){ { 1.0f, 0.85f, 0.4f, 1 }, 3.0f + flicker });
}

static void draw_walker(Depth3 *d, const World *w, const Walker3 *m, float alpha)
{
    const Walker3Config *c = &w->walkers.kinds[SDL_clamp(m->kind, 0, WALKERS3_KINDS - 1)];
    const Vec3 pos = vec3_lerp(m->body.prev_pos, m->body.pos, alpha);
    const float yaw = m->body.prev_yaw + angle_delta(m->body.prev_yaw, m->body.yaw) * alpha;
    const float phase = m->prev_walk + (m->walk - m->prev_walk) * alpha;
    const float stride = SDL_clamp(pmove3_ground_speed(&m->body) / SDL_max(c->speed, 0.1f), 0.0f, 1.0f);
    const float t = m->state_time + alpha * GAME_TICK_DT;
    const Frame3 root = frame3_yaw(pos, yaw);
    const float attack_len = SDL_max(c->windup + c->recover, 0.01f);
    if (m->kind == 1) {
        Props3Quadruped q = props3_quadruped_default();
        q.body = (Paint){ { 0.30f, 0.26f, 0.30f, 1 }, 0 };
        q.eyes = (Paint){ { 1.0f, 0.3f, 0.2f, 1 }, 3.0f };
        q.hurt = m->hurt_flash;
        Props3QuadPose p = { .phase = phase, .stride = stride };
        if (m->state == WALKER3_ATTACK) p.lunge = SDL_sinf(SDL_PI_F * SDL_clamp(t / attack_len, 0.0f, 1.0f));
        if (m->state == WALKER3_DEAD) p.fall = SDL_clamp(t / 0.5f, 0.0f, 1.0f);
        props3_quadruped(d, &root, &q, &p);
        return;
    }
    Props3Humanoid h = props3_humanoid_default();   /* a shambler: grey-green, stooped, its arms out ahead */
    h.skin = (Paint){ { 0.46f, 0.56f, 0.44f, 1 }, 0 };
    h.shirt = (Paint){ { 0.22f, 0.20f, 0.24f, 1 }, 0 };
    h.eyes = (Paint){ { 1.0f, 0.85f, 0.35f, 1 }, 2.5f };
    h.hunch = 0.35f;
    h.reach = m->state == WALKER3_DEAD ? 0.0f : -1.2f;
    h.glow = 0.12f;
    h.hurt = m->hurt_flash;
    Props3Pose p;
    switch (m->state) {
    case WALKER3_ATTACK: p = props3_pose_attack(phase, t / attack_len, c->windup / attack_len); break;
    case WALKER3_HURT:   p = props3_pose_hurt(phase, t / SDL_max(c->hurt_time, 0.01f)); break;
    case WALKER3_DEAD:   p = props3_pose_dead(phase, t / 1.0f); break;
    case WALKER3_IDLE:   p = props3_pose_walk(w->time * 2.0f + (float)m->kind, 0.0f); break;
    case WALKER3_WANDER:
    case WALKER3_CHASE:
    default:             p = props3_pose_walk(phase, stride); break;
    }
    Props3Limbs limbs;                               /* every part's frame, to hang the torch on */
    props3_humanoid_limbs(d, &root, &h, &p, &limbs);
    const Frame3 *hand = &limbs.f[PROPS3_LIMB_HAND_R];
    draw_torch(d, hand, 0.5f + 0.5f * SDL_sinf(w->time * 23.0f + (float)m->kind));
}

static void draw_flashes(Depth3 *d, const World *w, Vec3 eye)
{
    const Basis3 view = basis3_from_yaw_pitch_roll(w->player.body.yaw, w->player.body.pitch, 0.0f);
    const Vec3 right = view.right, up = view.up;
    for (int i = 0; i < FLASH_MAX; i++) {
        const BlastFlash *f = &w->flashes[i];
        if (!f->active) continue;
        const float k = SDL_clamp(f->age / SDL_max(tune.blast_light_time, 0.01f), 0.0f, 1.0f);
        shape_veil(d, f->pos, eye, right, up, f->radius * (0.3f + 0.4f * k), 10, (float)i, 0.2f + 0.8f * k,
                   (Paint){ { 1.0f, 0.55f, 0.15f, 1 }, 4.0f * (1.0f - k) });
    }
    if (w->shot_age < tune.tracer_time) {
        shape_streak(d, w->shot_from, w->shot_to, 0.01f, 0.03f, eye, (Paint){ { 0.6f, 0.95f, 1.0f, 1 }, 3.0f });
    }
}

enum { IMPACT_GIVEN = 12 };   /* ticks a landing is still given to the pass (it makes each once, at its tick) */

/* The shots' sparks, dust and blood, and the muzzle flash: emitters from the World's ticks and recorded places,
 * never from the interpolated view. The particles are a picture; the World never reads them. */
static void draw_particles(Depth3 *d, const World *w, float alpha)
{
    depth3_particles_clock(d, w->ticks, alpha);
    if (w->shot_tick > 0 && w->ticks - w->shot_tick < IMPACT_GIVEN) {
        const Vec3 way = vec3_sub(w->shot_to, w->shot_from);
        depth3_particles_muzzle(d, w->shot_from, vec3_length(way) > 0.001f ? way : vec3(0, 0, 1),
                                (Color){ 1.0f, 0.8f, 0.4f, 1 }, w->shot_tick);
    }
    for (int i = 0; i < IMPACT_MAX; i++) {
        const ShotImpact *h = &w->impacts[i];
        if (!h->active || w->ticks - h->tick >= IMPACT_GIVEN) continue;
        const Vec3 at = vec3_add(h->pos, vec3_scale(h->dir, 0.03f));   /* a little off the surface */
        if (h->kind == IMPACT_WALKER) {
            depth3_particles_blood(d, at, vec3_add(h->dir, vec3(0, 0.5f, 0)), 12, (Color){ 0.5f, 0.02f, 0.02f, 1 }, h->tick);
        } else {
            depth3_particles_sparks(d, at, h->dir, 14, (Color){ 1.0f, 0.7f, 0.3f, 1 }, h->tick);
            depth3_particles_dust(d, at, 6, (Color){ 0.6f, 0.58f, 0.52f, 1 }, h->tick);
        }
    }
}

int scene_draw_world(Depth3 *d, const World *w, Vec3 eye, float alpha, Depth3Light *lamps)
{
    if (depth_demo_on()) {   /* the proving ground instead of the halls (game/depth_demo.h): off unless asked for */
        depth_demo_draw(d, eye, (double)w->time + (double)(alpha * GAME_TICK_DT));
        return 0;
    }
    const float time = w->time + alpha * GAME_TICK_DT;
    draw_brushes(d, &w->level);
    Props3View near = props3_view_default(), far;
    near.time = time;
    near.wind = vec3(tune.wind_sway, 0.0f, tune.wind_sway);
    far = near;
    far.low = true;
    int lamp_count = 0;
    for (int i = 0; i < w->level.thing_count; i++) {
        const LevelThing *t = &w->level.things[i];
        const float dist = vec3_length(vec3_sub(t->pos, eye));
        draw_plant(d, t, dist > tune.prop_low_distance ? &far : &near);
        Depth3Light light;
        if (draw_built(d, t, &light) && lamp_count < SCENE_MAX_LAMPS) lamps[lamp_count++] = light;
    }
    draw_exit(d, w, time);
    draw_doors(d, w, alpha, time);
    draw_controls(d, w, alpha);
    draw_pickups(d, w, time);
    draw_barrels(d, w);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (w->walkers.items[i].active) draw_walker(d, w, &w->walkers.items[i], alpha);
    }
    draw_flashes(d, w, eye);
    draw_particles(d, w, alpha);
    return lamp_count;
}

void scene_draw_gun(Depth3 *d, const World *w, Vec3 eye, float yaw, float pitch)
{
    if (!w->player.alive) return;
    const Basis3 view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);   /* the gun stays where the camera looks */
    const Vec3 fwd = view.forward, right = view.right, up = view.up;
    const float kick = w->shot_age < 0.1f ? (0.1f - w->shot_age) * 0.6f : 0.0f;
    const Vec3 at = vec3_add(eye, vec3_add(vec3_scale(right, 0.16f), vec3_add(vec3_scale(up, -0.15f), vec3_scale(fwd, 0.42f - kick))));
    const Frame3 f = frame3_axes(at, right, up, fwd);
    shape_box_in(d, &f, vec3(0, 0, 0), vec3(0.018f, 0.024f, 0.13f), (Paint){ { 0.16f, 0.17f, 0.19f, 1 }, 0.05f });
    shape_box_in(d, &f, vec3(0, -0.04f, -0.06f), vec3(0.012f, 0.035f, 0.016f), (Paint){ { 0.12f, 0.12f, 0.13f, 1 }, 0 });
    shape_box_in(d, &f, vec3(0, 0.026f, 0.01f), vec3(0.006f, 0.004f, 0.1f), (Paint){ { 0.3f, 0.9f, 1.0f, 1 }, 0.9f });
}

/* =============================================================================
 * game/respond.c: what in the halls responds: the lifts, the switch, the
 * areas, the lights and the links between them (see combat.h)
 *
 * All of it is the engine's world toolset (systems/lifts3d.h, switches3d.h,
 * areas3d.h, lamps3d.h, links3d.h), filled from the level's text
 * (game/level_text.c); this file hands the systems the bodies each tick,
 * turns their events into the game's for the sounds, and keeps the walking
 * map right when a link or a lift changes a way through.
 * ============================================================================= */
#include "game/combat.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"

void combat_lifts(World *w, float dt)
{
    Lift3Body bodies[1 + WALKERS3_MAX];   /* the player and every walker: on the stack, rebuilt each tick */
    int n = 0;
    const Player *p = &w->player;
    if (p->alive) {
        const Vec3 c = pmove3_centre(&w->move, p->body.pos, p->body.crouched), h = pmove3_half(&w->move, p->body.crouched);
        bodies[n++] = (Lift3Body){ .lo = vec3_sub(c, h), .hi = vec3_add(c, h), .grounded = p->body.on_ground, .id = -1 };
    }
    const Walker3World ww = world_walker_world(w);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &w->walkers.items[i];
        if (!walker3_alive(m)) continue;
        Lift3Body *b = &bodies[n++];
        walkers3_box(&w->walkers, &ww, i, &b->lo, &b->hi);
        b->grounded = m->body.on_ground;
        b->id = i;
    }
    lifts3_tick(&w->lifts, bodies, n, &ww.move, dt);
    w->carry = vec3(0, 0, 0);
    for (int k = 0; k < n; k++) {
        if (bodies[k].id < 0) w->carry = bodies[k].carry;   /* the player's: added in its move (world.c) */
        else w->walkers.items[bodies[k].id].body.pos = vec3_add(w->walkers.items[bodies[k].id].body.pos, bodies[k].carry);
    }
    for (int e = 0; e < w->lifts.event_count; e++) {
        const Lift3Event *ev = &w->lifts.events[e];
        if (ev->kind == LIFT3_EV_LEFT || ev->kind == LIFT3_EV_ARRIVED) {
            world_emit(w, EVT_LIFT_MOVED, ev->kind == LIFT3_EV_ARRIVED ? 1 : 0, ev->pos);
        }
    }
}

void combat_use(World *w, const Input *in, float dt)
{
    switches3_tick(&w->switches, dt);
    const Player *p = &w->player;
    if (p->alive && input_pressed(in, ACTION_USE)) {
        /* Along the view, as the gun aims; a wall nearer than the switch keeps it from being used. */
        const float cp = SDL_cosf(p->body.pitch);
        const Vec3 dir = vec3(SDL_sinf(p->body.yaw) * cp, -SDL_sinf(p->body.pitch), SDL_cosf(p->body.yaw) * cp);
        const Vec3 eye = vec3_add(p->body.pos, vec3(0, p->body.eye, 0));
        const float reach = w->switches.cfg.reach;
        Trace3 t;
        world_trace(w, eye, vec3_add(eye, vec3_scale(dir, reach)), vec3(0, 0, 0), &t);
        (void)switches3_use(&w->switches, eye, dir, reach * t.fraction + 0.1f, 0);
    }
    for (int e = 0; e < w->switches.event_count; e++) {
        const Switch3Event *ev = &w->switches.events[e];
        const int value = ev->kind == SWITCH3_EV_ON ? 1 : ev->kind == SWITCH3_EV_OFF ? 0 : 2;
        world_emit(w, EVT_SWITCH_USED, value, ev->pos);
    }
}

void combat_links(World *w, float dt)
{
    const Player *p = &w->player;
    const Area3Body player = { p->body.pos, BODY_PLAYER, 0 };
    areas3_tick(&w->areas, &player, p->alive ? 1 : 0);
    lamps3_tick(&w->lamps, dt);
    const Links3World lw = { .doors = &w->doors, .lifts = &w->lifts, .lamps = &w->lamps, .switches = &w->switches,
                             .walkers = &w->walkers, .areas = &w->areas, .pickups = &w->pickups };
    links3_tick(&w->links, &lw, dt);
    /* A door a link locked or opened, a lift that came or went: the walkers' map follows. */
    const Nav3dWorld nw = world_nav_world(w);
    (void)doors3_relink(&w->doors, &w->nav, &nw);
    (void)lifts3_relink(&w->lifts, &w->nav, &nw);
}

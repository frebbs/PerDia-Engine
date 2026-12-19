/* =============================================================================
 * systems/seeker3d.h: a first-person player that goes where it is sent: a
 * playtest's agent on the walking map
 *
 * A SEEKER plays a first-person game through the same Input a person gives
 * (the move axes, the mouse's turn, FIRE and JUMP): it finds its way on a
 * walking map (systems/nav3d.h) to the place the game names, turns and
 * walks there, and shoots what the game says to shoot. It is not clever: it
 * is a player that keeps going towards a goal, so a level where it gets
 * lost, stuck or killed is worth a look (core/playtest.h's reports).
 *
 * WHAT THE GAME DECIDES (a Seeker3Sees, filled every tick from its World):
 *   where to go now ('goal': the key first, then the exit; the nearest foe;
 *   a health pack when hurt), what to shoot ('aim': a foe in sight, or
 *   nothing), how far a unit of the mouse turns the view, and which actions
 *   fire and jump. The seeker decides the rest: the way, the turn, the walk
 *   (it walks along its way while it looks at what it shoots, as a person
 *   strafes), a hop and a sidestep when it is held up.
 *
 * ITS OWN MAP (a Seeker3Map): the map a game builds for its walkers says
 * where THEY may go, and a door locked to them may be open to the player
 * (who holds its key). So the seeker walks on a map of its own, built with
 * the game's answers for the player (its Nav3dWorld: the barriers are the
 * doors the player cannot open). seeker3_map_follow relinks the map round
 * each barrier that came or went since (a key picked up), so it stays the
 * map a whole build would give. Searching a map writes into it (its flow
 * fields), which is why the seeker never searches the walkers' own: that
 * would change their next searches, and the walkers with them.
 *
 * THE INPUT it gives: move_x and move_y (and the first two axes) as a stick
 * would (move_y -1 is forward, input/input.h), mouse_dx and mouse_dy as a
 * mouse would (the game's units: Seeker3Sees.turn_per_mouse radians each),
 * the game's fire and jump actions held. Nothing else.
 *
 * Determinism: the seeker reads its sees, its map and the tick number,
 * nothing else; the map's searches are run to the end every time (no
 * budget). The same World gives the same input.
 *
 * Ownership: a Seeker3 is a small value (no pointers). A Seeker3Map is big
 * (a Nav3d: about 4.3 MB): the caller keeps it static. Both are the
 * caller's; nothing here allocates.
 *
 * Example (from halls/game/playtest.c, the seeker's agent; 'v' is filled from the World):
 *     const Nav3dWorld nw = player_nav_world(w);
 *     if (!a->map.built) seeker3_map_build(&a->map, &w->nav.cfg, &nw);
 *     seeker3_map_follow(&a->map, &nw);
 *     v.has_goal = goal_target(w, a->goal, &a->map, &v.goal, &v.arrive);
 *     seeker3_act(&a->seeker, &a->map, &v, view->tick, out);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render3d/math3d.h"
#include "systems/nav3d.h"

/* The barriers a map follows at most, and the steps its way looks ahead
 * for a straight line. */
enum { SEEKER3_BARRIERS = 32, SEEKER3_LOOKAHEAD = 12 };

/* A walking map of the seeker's own, and the barriers it was linked with. */
typedef struct Seeker3Map {
    Nav3d nav;
    bool  built;
    int   barrier_count;            /* barriers followed: the world's, at most SEEKER3_BARRIERS */
    bool  on[SEEKER3_BARRIERS];     /* barrier i stood when last followed ... */
    Vec3  lo[SEEKER3_BARRIERS];     /* ... in this box */
    Vec3  hi[SEEKER3_BARRIERS];
} Seeker3Map;

/* Builds the map from 'cfg' (copied) and the world's answers 'w' (only
 * read during the call) and notes its barriers as they are now. */
void seeker3_map_build(Seeker3Map *m, const Nav3dConfig *cfg, const Nav3dWorld *w);

/* Relinks the map round every barrier that came, went or moved since the
 * build or the last call (nav3d_relink_box). Nothing for an unbuilt map. */
void seeker3_map_follow(Seeker3Map *m, const Nav3dWorld *w);

/* The node a body with its feet at 'feet' stands on, or is over (a floor
 * up to 2.5 m below: in the air after a hop), or the nearest within a
 * metre; -1 none. */
int seeker3_map_node(const Seeker3Map *m, Vec3 feet);

/* Metres of walk on the map from 'from' to 'to' (both feet); NAV3D_FAR
 * when no way leads there, or either is off the map. Searches (writes the
 * map's flow fields). */
float seeker3_map_walk(Seeker3Map *m, Vec3 from, Vec3 to);

/* Why the map leads no way from 'from' to 'to', as a line for a person
 * (nav3d_why's words) into 'text' ('size' bytes). When a way does lead
 * there it says so, with its length. */
void seeker3_map_why(Seeker3Map *m, const Nav3dWorld *w, Vec3 from, Vec3 to, char *text, size_t size);

/* What the game shows the seeker each tick. */
typedef struct Seeker3Sees {
    bool  active;          /* it may act (alive, the game going); false: nothing held */
    Vec3  feet;            /* the body's feet */
    float yaw, pitch;      /* the view: yaw 0 looks along +z, a quarter turn along +x; pitch down is positive */
    float eye;             /* the eye's height above the feet */
    float ground_speed;    /* metres a second along the ground (pmove3_ground_speed) */
    bool  has_goal;        /* somewhere to go now */
    Vec3  goal;
    float arrive;          /* metres from the goal that count as there */
    bool  has_aim;         /* something to shoot now (the game's choice: in sight, in range) */
    Vec3  aim;             /* the point to shoot at */
    float turn_per_mouse;  /* radians a unit of mouse motion turns the view (the game's tuning) */
    int   fire, jump;      /* the game's actions (input/input.h's Action); -1: none */
} Seeker3Sees;

/* The seeker's own memory: plain data, no pointers. */
typedef struct Seeker3 {
    int  slow_ticks;   /* ticks it has wanted to walk and hardly moved */
    int  side;         /* +1 or -1: the way it sidesteps when held up */
    bool has_way;      /* the last tick's: a way led to the goal */
    Vec3 steer;        /* the last tick's point it walked towards (a lab draws it) */
} Seeker3;

/* A seeker at its start. */
void seeker3_init(Seeker3 *s);

/* One tick: the seeker's Input into 'out' (its last tick's is read for
 * was_down and pressed), from what it sees, its map (searched: written)
 * and the run's tick number. */
void seeker3_act(Seeker3 *s, Seeker3Map *m, const Seeker3Sees *sees, Uint64 tick, Input *out);

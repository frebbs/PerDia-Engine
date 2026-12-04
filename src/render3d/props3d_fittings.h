/* =============================================================================
 * render3d/props3d_fittings.h: the FITTINGS of a built place, drawn into the
 * lit pass: what stands in a corridor, a hangar or a wreck
 *
 * WHAT. Ten more built things in the manner of render3d/props3d.h, each a
 * vector shape made of posed solids (render3d/shape3d.h), each with a
 * params struct and a *_default, each able to wear a SKIN of textured
 * surfaces that rides with it (Props3Skin), and each with its SOLID (the
 * box that blocks, from the same numbers):
 *   a CONSOLE with a glowing screen and a slanted deck of keys,
 *   a PIPE RUN along a wall on brackets, with couplings and a cable,
 *   a VENT housing with slats and a fan behind them,
 *   a LOCKER with two doors (one may stand ajar),
 *   a TANK lying on two cradles, with bands, a valve and a gauge,
 *   a CEILING LIGHT that returns the light it gives (as props3_lamp_post),
 *   a RAILING of posts and rails with a kick plate,
 *   a GIRDER: an I-beam, or a truss of two chords and diagonals,
 *   RUBBLE: a heap of broken slabs, blocks and bent bars from a seed,
 *   a HULL FRAGMENT: a torn piece of a curved shell with its ribs.
 *
 * PLACED BY A FRAME, as the built things of props3d.h: standing on the
 * frame's origin, y up, the front facing its z. A pipe run, a railing and a
 * girder run along the frame's x, centred on its origin. A ceiling light
 * hangs DOWN from its origin (the ceiling). What a seed shapes (rubble, a
 * hull fragment) is the same for the same seed.
 *
 * THE PATTERN: a params struct from its *_default (a value: change its
 * fields freely), a draw call that READS it and adds faces to the Depth3
 * (BORROWED: between depth3_begin and depth3_end), a *_solid that reads it
 * and returns a box. Nothing allocates, owns memory or keeps state. No
 * events: drawing only.
 *
 * COST: 60 to 500 triangles a thing; a skinned one is one more draw call
 * (render3d/depth3d_space.h).
 *
 * PROPS SKIN (labs/game/lab_props_skin.c) is the lab.
 *
 * Example (as labs/game/lab_props_skin.c draws them):
 *     Props3Console console = props3_console_default();
 *     console.skin = props3_skin(4, 0, 0.5f);          // optional: surface 4 rides with it
 *     const Frame3 f = frame3_yaw(pos, yaw);
 *     props3_console(d, &f, &console, time);
 *     const Props3Solid solid = props3_console_solid(&console);
 *     props3_solid_box(&f, &solid, &mins, &maxs);      // for the game's clip brush
 *     const Props3CeilingLight light = props3_ceiling_light_default();
 *     scene.lights[scene.light_count++] = props3_ceiling_light(d, &ceiling, &light);
 * ============================================================================= */
#pragma once

#include "render3d/props3d.h"

/* A CONSOLE's look (props3_console_default): a pedestal, a slanted deck of
 * keys and a screen leaning back over it. */
typedef struct Props3Console {
    float width, height, depth;   /* metres: across (x), to the screen's top, front to back (z) */
    int   keys;                   /* rows of keys on the deck (0: a bare deck) */
    float flicker;                /* 0..1: how much the screen's glow wavers with the clock */
    Paint body, trim;             /* the pedestal and housing; the deck, the screen's frame, the feet */
    Paint screen, key, light;     /* the glowing screen, the keys, the status lights */
    Props3Skin skin;              /* body: pedestal and housing; trim: deck and frame */
} Props3Console;

/* The engine's console: 0.9 m wide, 1.35 m to the screen's top, a cyan screen. */
Props3Console props3_console_default(void);
/* Draws a console standing on frame 'f', its screen facing the frame's z;
 * 'time' (seconds) wavers the screen's glow and runs a scan line down it.
 * 'f' and 'c' are read only. */
void props3_console(Depth3 *d, const Frame3 *f, const Props3Console *c, float time);
/* The console's solid: the box round its pedestal and screen. Pure. */
Props3Solid props3_console_solid(const Props3Console *c);

/* A PIPE RUN's look (props3_pipes_default): pipes side by side up a wall,
 * held off it by brackets. The wall is the plane z = 0 of the frame; the
 * run goes along x, centred on the origin, its lowest pipe 'height' up. */
typedef struct Props3Pipes {
    float length;                 /* metres along x */
    float height;                 /* the lowest pipe's axis above the origin */
    float stand_off;              /* the pipes' axes this far out from the wall (z) */
    int   count;                  /* pipes (1..4), stacked upwards */
    float radius, gap;            /* a pipe's radius; the space between two */
    float bracket_gap;            /* metres between brackets (at least one at each end) */
    float coupling_gap;           /* metres between couplings: the thicker rings on a pipe (0: none) */
    bool  cable;                  /* a thin glowing cable sagging under the run from bracket to bracket */
    Paint pipe, pipe_alt;         /* the pipes, every other one in 'pipe_alt' */
    Paint bracket, cable_paint;
    Props3Skin skin;              /* body: the pipes; trim: the brackets and couplings */
} Props3Pipes;

/* The engine's run: 4 m, three pipes 6 cm in radius, 2.1 m up, a bracket every 1.3 m, a cable. */
Props3Pipes props3_pipes_default(void);
/* Draws the run on frame 'f' into 'd'. 'f' and 'p' are read only. */
void props3_pipes(Depth3 *d, const Frame3 *f, const Props3Pipes *p);
/* The run's solid: the box round its pipes and brackets (from the wall out). Pure. */
Props3Solid props3_pipes_solid(const Props3Pipes *p);

/* A VENT's look (props3_vent_default): a housing with a slatted front and
 * a fan turning behind the slats. */
typedef struct Props3Vent {
    Vec3  half;                   /* half its size: across, up (half the height), front to back */
    int   slats;                  /* slats across the opening */
    int   blades;                 /* the fan's blades (0: no fan) */
    Paint body, trim;             /* the housing; its rim and slats */
    Paint inside;                 /* the dark behind the slats (a glow here: a lit duct) */
    Paint fan;
    Props3Skin skin;              /* body: the housing; trim: rim and slats */
} Props3Vent;

/* The engine's vent: 1 m wide, 0.8 m tall, 0.4 m deep, 6 slats, a 5-bladed fan. */
Props3Vent props3_vent_default(void);
/* Draws a vent standing on frame 'f', its slats facing the frame's z, the
 * fan turned by 'spin' radians (the game's clock times a rate). 'f' and
 * 'v' are read only. */
void props3_vent(Depth3 *d, const Frame3 *f, const Props3Vent *v, float spin);
/* The vent's solid: its housing. Pure. */
Props3Solid props3_vent_solid(const Props3Vent *v);

/* A LOCKER's look (props3_locker_default): a tall cabinet on short feet,
 * two doors with louvres, handles and a name plate. */
typedef struct Props3Locker {
    Vec3  half;                   /* half its size: across, up (half the height), front to back */
    float open;                   /* radians the right door stands open (0: shut) */
    Paint body, door, trim;       /* the cabinet; its doors; feet, handles, louvres */
    Paint plate;                  /* the small plate on each door (a glow: a status light) */
    Props3Skin skin;              /* body: the cabinet; trim: the doors */
} Props3Locker;

/* The engine's locker: 0.9 m wide, 1.9 m tall, 0.5 m deep, shut. */
Props3Locker props3_locker_default(void);
/* Draws a locker standing on frame 'f', its doors facing the frame's z. 'f' and 'l' are read only. */
void props3_locker(Depth3 *d, const Frame3 *f, const Props3Locker *l);
/* The locker's solid: its cabinet (an open door blocks nothing). Pure. */
Props3Solid props3_locker_solid(const Props3Locker *l);

/* A TANK's look (props3_tank_default): a cylinder lying along the frame's
 * x on two cradles, domed at both ends. */
typedef struct Props3Tank {
    float length, radius;         /* the cylinder between its domes; its radius */
    int   sides;                  /* faces round it (6..12) */
    float cradle;                 /* metres the cradles lift its underside off the floor */
    bool  hazard;                 /* a band of hazard stripes round its middle */
    Paint body, band, cradle_paint;   /* the shell and domes; its bands; the cradles and pipework */
    Paint gauge;                  /* the gauge's glowing face */
    Props3Skin skin;              /* body: the shell; trim: the cradles */
} Props3Tank;

/* The engine's tank: 2.2 m long, 0.55 m in radius, 0.25 m off the floor, 10 sides. */
Props3Tank props3_tank_default(bool hazard);
/* Draws a tank on frame 'f' into 'd'. 'f' and 't' are read only. */
void props3_tank(Depth3 *d, const Frame3 *f, const Props3Tank *t);
/* The tank's solid: the box round its shell, domes and cradles. Pure. */
Props3Solid props3_tank_solid(const Props3Tank *t);

/* A CEILING LIGHT's look (props3_ceiling_light_default): a stem down from
 * the ceiling, a housing, a glowing tube under it, an optional cage. The
 * light it gives is its Props3Lamp's (colour, glow, reach, strength); the
 * lamp's pole paint is the housing's. */
typedef struct Props3CeilingLight {
    float length, width;          /* the housing, metres along x and z */
    float drop;                   /* metres the housing hangs below the ceiling */
    bool  cage;                   /* a wire cage round the tube */
    Props3Lamp lamp;              /* its light: .light, .glow, .light_radius, .light_strength; .pole the housing */
    Props3Skin skin;              /* body: the housing and stems */
} Props3CeilingLight;

/* The engine's fixture: 1.2 m by 0.3 m, hanging 0.25 m, a cool white light reaching 8 m, caged. */
Props3CeilingLight props3_ceiling_light_default(void);
/* Draws the fixture hanging from frame 'f' (its origin ON the ceiling, y
 * up: the fixture is below it) and RETURNS its light (a value: a point
 * just under the tube), for the caller to add to its scene or with
 * depth3_add_light. 'f' and 'l' are read only. */
Depth3Light props3_ceiling_light(Depth3 *d, const Frame3 *f, const Props3CeilingLight *l);
/* The fixture's solid: the box from the ceiling down round it (overhead: a
 * game seldom needs it, a low ceiling does). Pure. */
Props3Solid props3_ceiling_light_solid(const Props3CeilingLight *l);

/* A RAILING's look (props3_railing_default): posts, a top rail, mid rails
 * and a kick plate, along the frame's x. */
typedef struct Props3Railing {
    float length, height;         /* metres along x; to the top rail */
    float post_gap;               /* metres between posts (one at each end) */
    int   rails;                  /* rails under the top one (0..3) */
    float kick;                   /* the kick plate's height (0: none) */
    float radius;                 /* the rails' radius; a post is a little thicker */
    Paint post, rail, kick_paint;
    Props3Skin skin;              /* body: posts and rails; trim: the kick plate */
} Props3Railing;

/* The engine's railing: 3 m long, 1.05 m high, a post every 1.5 m, one mid rail, a 12 cm kick plate. */
Props3Railing props3_railing_default(void);
/* Draws a railing on frame 'f' into 'd'. 'f' and 'r' are read only. */
void props3_railing(Depth3 *d, const Frame3 *f, const Props3Railing *r);
/* The railing's solid: a thin wall its length and height. Pure. */
Props3Solid props3_railing_solid(const Props3Railing *r);

/* A GIRDER's look (props3_girder_default): along the frame's x, standing
 * on its origin. Plain: an I-beam (two flanges and a web). 'truss': two
 * chords joined by posts and diagonals, to walk under or to span a hall. */
typedef struct Props3Girder {
    float length;                 /* metres along x */
    float height, width;          /* the whole depth of the beam or truss; its flanges' width (z) */
    bool  truss;
    float bay;                    /* a truss's bay: metres from post to post */
    float thick;                  /* a flange's and the web's thickness; a truss's members */
    Paint steel, plate;           /* the members; the gusset plates and rivets at the joints */
    Props3Skin skin;              /* body: the members; trim: the plates */
} Props3Girder;

/* The engine's girder: 4 m long; an I-beam 0.4 m deep, or with 'truss' a truss 0.9 m deep with 1 m bays. */
Props3Girder props3_girder_default(bool truss);
/* Draws a girder on frame 'f' into 'd'. 'f' and 'g' are read only. */
void props3_girder(Depth3 *d, const Frame3 *f, const Props3Girder *g);
/* The girder's solid: the box round it. Pure. */
Props3Solid props3_girder_solid(const Props3Girder *g);

/* RUBBLE's look (props3_rubble_default): a heap of broken slabs and
 * blocks, bent bars standing out of it, small stones round its foot. */
typedef struct Props3Rubble {
    float radius, height;         /* the heap: metres from its middle to its foot; to its top */
    int   chunks;                 /* slabs and blocks (4..24) */
    int   bars;                   /* bent reinforcing bars (0..6) */
    Paint slab, block, bar;
    Paint ember;                  /* a few glowing cracks (glow 0: none) */
    Props3Skin skin;              /* body: slabs and blocks */
} Props3Rubble;

/* The engine's rubble: 1.2 m in radius, 0.7 m high, 12 chunks, 3 bars, no embers. */
Props3Rubble props3_rubble_default(void);
/* Draws a heap on frame 'f' into 'd'; 'seed' places and tilts every piece
 * (the same seed, the same heap). 'f' and 'r' are read only. */
void props3_rubble(Depth3 *d, const Frame3 *f, const Props3Rubble *r, Uint32 seed);
/* The heap's solid: lower and narrower than its outline (its edge is climbed over). Pure. */
Props3Solid props3_rubble_solid(const Props3Rubble *r);

/* A HULL FRAGMENT's look (props3_hull_default): a torn piece of a curved
 * shell lying on the ground, its ribs showing inside, its edge jagged. */
typedef struct Props3Hull {
    float length;                 /* metres along x */
    float radius;                 /* the shell's radius of curvature */
    float arc;                    /* radians of the circle the piece covers (up to pi) */
    int   panels;                 /* plates round the arc (3..10) */
    int   ribs;                   /* frames inside it, along its length (0..8) */
    float thick;                  /* the shell's thickness */
    Paint outer, inner, rib;      /* the skin's outside; its inside; the ribs and stringers */
    Paint scorch;                 /* the torn edge (a glow: still hot) */
    Props3Skin skin;              /* body: the outside plates; trim: the inside */
} Props3Hull;

/* The engine's fragment: 3.5 m long, of a hull 2.2 m in radius, a third of a turn, 6 plates, 4 ribs. */
Props3Hull props3_hull_default(void);
/* Draws a fragment on frame 'f' (lying on its edges, arching over the
 * frame's x like half a pipe) into 'd'; 'seed' tears its ends and tilts it.
 * 'f' and 'h' are read only. */
void props3_hull(Depth3 *d, const Frame3 *f, const Props3Hull *h, Uint32 seed);
/* The fragment's solid: the box round its arch. Pure. */
Props3Solid props3_hull_solid(const Props3Hull *h);

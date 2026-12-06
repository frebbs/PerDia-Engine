/* =============================================================================
 * render3d/traffic3d.h: a town's vehicles and people drawn in the lit pass,
 * instanced, with levels of detail
 *
 * WHAT. The things systems/traffic.h moves, drawn where render3d/town3d.h
 * draws their town: low-poly procedural VEHICLES of six bodies (a hatch, a
 * saloon, an estate, a van, a double-decker bus, a lorry) in real cars'
 * colours, and PEOPLE as simple rigid figures (a torso, swinging arms and
 * legs, a head) in their own clothes and skin. By night every vehicle's
 * head and tail lights glow, and the nearest few light the road ahead
 * (spot lights: render3d/depth3d_lights.h).
 *
 * MESHES, MADE ONCE. Each body is four meshes made in traffic3_init by
 * drawing its shapes into a collecting pass (render3d/shape3d.h): its PAINT
 * (drawn white and tinted per copy with the vehicle's colour), its TRIM
 * (glass, tyres, bumpers: never tinted), its LAMPS (glowing as the copy's
 * glow says) and one LOW mesh (a few boxes, tinted) for far away. A person
 * is five: a torso, an arm and a leg (each drawn twice, swung about the
 * shoulder and the hip as it walks), a head, and one LOW figure. Every
 * frame each thing near enough is one copy of each of its meshes
 * (render3d/depth3d_mesh.h): no vertex is made per frame.
 *
 * LEVELS OF DETAIL, by the distance from the eye: a vehicle within
 * Traffic3Desc.vehicle_detail metres gets its full meshes, out to
 * vehicle_reach its LOW one (with its lamps by night), beyond that nothing;
 * a person within person_detail its swinging parts, out to people_reach its
 * LOW figure.
 *
 * THE SEAM FOR OTHER FIGURES. A person is drawn from a Traffic3Person: a
 * place, a heading, a speed, a look seed and the distance, nothing else.
 * Traffic3Desc.draw_person, when set, is called with it instead of the
 * rigid figure, so skinned, animated people (a game's own, or the engine's
 * when it has them) replace these without touching the rest.
 *
 * PLACEMENT is the town's: traffic3_draw takes the Town3 the streets belong
 * to and places everything through it (its origin, its turn about y and its
 * drop), at the heights town3d draws its carriageways, pavements and lots.
 *
 * OWNERSHIP AND LIFETIMES. The Traffic3 is the caller's (a static, or a
 * field: a few kilobytes); it owns its meshes, made by traffic3_init (which
 * allocates, once, a scratch area for the call only) and freed by
 * traffic3_release, which comes before the Depth3 is shut down. The Traffic
 * and the Town3 are only read, during traffic3_draw. Used from one thread.
 *
 * HEADLESS. On a collecting pass (depth3_begin_collect) every mesh is a CPU
 * copy: the tests make and draw the streets with no GPU.
 *
 * Example (from labs/game/lab_streets.c):
 *     static Traffic3 g_cars;                      // the meshes: made once on the pass
 *     const Traffic3Desc desc = traffic3_desc_default();
 *     if (!traffic3_init(&g_cars, d, &desc)) return;
 *     ...                                          // each frame, between depth3_begin and depth3_end_casters:
 *     town3_draw(&g_town, d, night);
 *     traffic3_draw(&g_cars, d, &g_traffic, &g_town, scene.eye, night);
 *     ...
 *     traffic3_release(&g_cars);                   // before the pass goes
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/town3d.h"
#include "systems/traffic.h"

/* The fixed sizes. */
enum {
    TRAFFIC3_MAX_LIGHTS = 64,   /* vehicles whose headlights light the road by night, at most */
};

/* The rigid figure's joints, metres above its feet and out from its
 * middle: where traffic3_draw_rigid hangs its arms and legs. */
#define TRAFFIC3_HIP_Y      0.92f
#define TRAFFIC3_HIP_X      0.09f
#define TRAFFIC3_SHOULDER_Y 1.42f
#define TRAFFIC3_SHOULDER_X 0.24f

/* The meshes of one body (traffic3_shape_body's 'part'). */
typedef enum Traffic3BodyPart {
    TRAFFIC3_PAINT,    /* the panels, drawn white: each copy tinted with its colour */
    TRAFFIC3_TRIM,     /* glass, tyres, hubs, bumpers: as made */
    TRAFFIC3_LAMPS,    /* head and tail lights: their glow the copy's */
    TRAFFIC3_LOW,      /* the whole body in a few boxes, for far away (tinted) */
    TRAFFIC3_BODY_PART_COUNT
} Traffic3BodyPart;

/* The meshes of a person (traffic3_shape_person's 'part'). */
typedef enum Traffic3PersonPart {
    TRAFFIC3_TORSO,    /* tinted with the top's colour; round the hips' middle, feet at y = 0 */
    TRAFFIC3_ARM,      /* one arm, hanging from its shoulder at the origin (tinted with the top's colour) */
    TRAFFIC3_LEG,      /* one leg and its shoe, hanging from its hip at the origin (the trousers' colour) */
    TRAFFIC3_HEAD,     /* the neck, head and hair (the skin's colour) */
    TRAFFIC3_FIGURE,   /* the whole figure, standing, for far away (the top's colour) */
    TRAFFIC3_PERSON_PART_COUNT
} Traffic3PersonPart;

/* One person to draw: what a figure needs, and nothing of how it moves.
 * The seam a skinned figure replaces the rigid one at (Traffic3Desc.draw_person). */
typedef struct Traffic3Person {
    Vec3   feet;       /* where it stands, the world (the ground's height included) */
    float  yaw;        /* the way it faces, as depth3_instance's (0: +z, a quarter turn: +x) */
    float  speed;      /* metres a second (0: standing) */
    float  stride;     /* metres it has walked along its way: a walk cycle's phase */
    Uint32 look;       /* its seed: clothes, skin, build */
    float  distance;   /* from the eye, metres: a figure's own level of detail */
} Traffic3Person;

/* Draws one person into 'd' (between depth3_begin and depth3_end); 'ctx' the caller's, handed back. */
typedef void (*Traffic3PersonFn)(void *ctx, Depth3 *d, const Traffic3Person *person);

/* How to draw the streets (start from traffic3_desc_default). */
typedef struct Traffic3Desc {
    float            vehicle_detail;   /* metres: nearer vehicles get their full meshes */
    float            vehicle_reach;    /* metres: farther ones are not drawn */
    float            person_detail;    /* metres: nearer people swing their arms and legs */
    float            people_reach;     /* metres: farther ones are not drawn */
    int              lights;           /* vehicles lighting the road by night, the nearest (0 .. TRAFFIC3_MAX_LIGHTS) */
    float            light_reach;      /* metres a headlight reaches */
    Traffic3PersonFn draw_person;      /* NULL: the rigid figure; else this draws each person */
    void            *person_ctx;       /* BORROWED: handed to draw_person */
} Traffic3Desc;

/* What the last draw drew. */
typedef struct Traffic3Stats {
    int vehicles, vehicles_full;   /* vehicles drawn; of those, at full detail */
    int people, people_full;       /* people drawn; of those, swinging */
    int lights;                    /* headlights lighting the road */
} Traffic3Stats;

/* The meshes and the numbers. Caller-owned, zeroed = not made. */
typedef struct Traffic3 {
    bool          made;
    Traffic3Desc  desc;
    Depth3Mesh    body[TRAFFIC_VEHICLE_KIND_COUNT][TRAFFIC3_BODY_PART_COUNT];   /* OWNED */
    Depth3Mesh    person[TRAFFIC3_PERSON_PART_COUNT];                            /* OWNED */
    Traffic3Stats stats;
} Traffic3;

/* The engine's streets: full vehicles within 90 m, low ones to 700 m,
 * swinging people within 60 m and figures to 260 m, the nearest 24
 * vehicles' headlights reaching 30 m, the rigid figures. */
Traffic3Desc traffic3_desc_default(void);

/* Makes the meshes on pass 'd' (borrowed for the call: the meshes keep its
 * device). Allocates, once. False (logged; 't3' left zeroed): bad
 * arguments, no memory, or the GPU refused. */
bool traffic3_init(Traffic3 *t3, Depth3 *d, const Traffic3Desc *desc);

/* Draws 'traffic' (read only) in 'town's place (NULL: the plan's frame is
 * the world's, flat at y = 0, x east and z north), seen from 'eye' (the
 * world's), between depth3_begin and depth3_end (before depth3_end_casters:
 * they cast shadows). 'night' 0..1: the lamps glow and the nearest vehicles'
 * headlights light the road that much. Writes t3->stats. Allocates nothing. */
void traffic3_draw(Traffic3 *t3, Depth3 *d, const Traffic *traffic, const Town3 *town, Vec3 eye, float night);

/* Frees the meshes and zeroes 't3'; safe on a zeroed one, and twice. Before the Depth3 goes. */
void traffic3_release(Traffic3 *t3);

/* Draws body 'kind's 'part' into 'd' round the origin: its +z forward, its
 * wheels on y = 0, its middle at x = z = 0 (traffic_vehicle_length long). */
void traffic3_shape_body(Depth3 *d, TrafficVehicleKind kind, Traffic3BodyPart part);

/* Draws a person's 'part' into 'd', a figure 1.75 m tall (see Traffic3PersonPart for each part's origin). */
void traffic3_shape_person(Depth3 *d, Traffic3PersonPart part);

/* A body's paint from its seed: real cars' colours (silver, white, black,
 * greys, blues, reds ...), buses mostly red, lorries white and pale. Pure. */
Color traffic3_paint(Uint32 look, TrafficVehicleKind kind);

/* A person's colours from its seed: the top (out 'top'), the trousers
 * ('legs') and the skin ('skin'); and its height's scale (returned, about 0.9 .. 1.07). Pure. */
float traffic3_person_colors(Uint32 look, Color *top, Color *legs, Color *skin);

/* The rigid figure: draws 'person' with t3's meshes (what traffic3_draw
 * does when no draw_person is given; a draw_person may call it for the
 * people it does not draw itself). */
void traffic3_draw_rigid(const Traffic3 *t3, Depth3 *d, const Traffic3Person *person);

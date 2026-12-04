/* =============================================================================
 * render3d/habitat3d.h: a spinning habitat: rules on a flat deck, drawn as a turning ring
 *
 * JOB: the geometry of a ring station, an O'Neill cylinder or a spinning
 * ship's drum, where the spin is the gravity. THE RULES NEVER SEE THE CURVE:
 * they run on a flat DECK, as if the ring were cut and unrolled:
 *     x: along the ring, metres (0 .. the circumference, then round again)
 *     y: up, towards the axis (0 is the floor: 'radius' from the axis)
 *     z: across the ring, along the axis
 * So walking, falling and bumping into walls are the engine's ordinary flat
 * physics (physics/pmove3d.h, brushes), and "down" is always -y on the deck.
 *
 * DRAWING bends the deck into the ring: habitat3_point rolls a deck point
 * round the axis, habitat3_dir turns a direction (a normal, a camera's
 * axes) the same way. The axis lies along the WORLD's z (north) through
 * 'centre': the world's +z is the deck's +z. The ring TURNS
 * (habitat3_turn: one turn every 'spin_period' seconds) about +z by the
 * right-hand rule (east turns towards up), and the spin is where the
 * gravity comes from (habitat3_gravity: the rate squared times the
 * distance from the axis). At turn 0 the deck's x = 0 lies straight
 * below the centre (-y), and walking towards +x walks east. A game whose
 * axis should point elsewhere turns the whole picture (its camera and
 * sun) instead: the axis on z keeps every function a plain turn in x, y.
 *
 * A ring built of equal UNITS (bays, rib to rib) must close: the last meets
 * the first. habitat3_units turns a wanted unit length into a whole number
 * of units and their length, nudged to fit. A mesh built once with its
 * middle at deck x = 0, already bent (its vertices through habitat3_point
 * with turn 0, relative to the floor there), is placed at any deck x by habitat3_instance; and a craft
 * flying beside the ring matches its spin through habitat3_frame
 * (render3d/flight3d.h).
 *
 * OWNERSHIP: a Habitat3 is three numbers the caller fills and owns (a
 * World's tuning, a lab's constants); every function takes it by const
 * pointer, reads it and keeps nothing. Pure functions of their arguments:
 * no state, no clock (the caller gives the time), no allocation, no GPU.
 *
 * Example (from labs/game/lab_habitat.c):
 *     static const Habitat3 HAB = { .radius = RADIUS, .spin_period = SPIN_PERIOD, .centre = { 0.0f, RADIUS, 0.0f } };
 *     const float turn = habitat3_turn(&HAB, time);
 *     scene->eye = habitat3_point(&HAB, deck_eye, turn);   // the walker's eye, flat, bent into the ring
 *     scene->view.forward = habitat3_dir(&HAB, flat.forward, deck_eye.x, turn);
 *     // a strip of the floor: its corners on the flat deck, bent one by one
 *     for (int k = 0; k < 4; k++) q[k] = habitat3_point(&HAB, deck[k], turn);
 * ============================================================================= */
#pragma once

#include "render3d/math3d.h"
#include "render3d/depth3d_mesh.h"   /* Depth3Instance */
#include "render3d/flight3d.h"       /* Flight3Frame */

/* A spinning habitat, filled by the caller (a value: copy it freely).
 * 'radius' and 'spin_period' must be above 0. */
typedef struct Habitat3 {
    float radius;        /* metres from the axis to the floor (deck y = 0) */
    float spin_period;   /* seconds for one turn */
    Vec3  centre;        /* a point on the axis, where deck z = 0 is: the axis runs along the world's z through it */
} Habitat3;

/* Once round the floor, metres: the deck's length before x comes round. */
float habitat3_circumference(const Habitat3 *h);

/* 'x' brought into 0 .. the circumference (walking east past the end comes round to the start). */
float habitat3_wrap(const Habitat3 *h, float x);

/* The spin rate, radians a second (2 pi / spin_period), about the world's +z. */
float habitat3_rate(const Habitat3 *h);

/* Radians the ring has turned after 'time' seconds, kept in 0 .. 2 pi (taken
 * from the time modulo the period, so a long run loses no precision).
 * On purpose: it jumps back by a whole turn once a period, which changes
 * no point; take it from the blended time rather than blend two turns. */
float habitat3_turn(const Habitat3 *h, float time);

/* The gravity the spin gives at deck height 'height' (0: the floor),
 * metres a second each second: rate^2 times the distance from the axis.
 * It falls towards the axis, so it is weaker up a tall building and 0 at
 * the axis itself. On the deck it always points down (-y). */
float habitat3_gravity(const Habitat3 *h, float height);

/* The deck point 'deck' in the world, the ring turned 'turn' radians. */
Vec3 habitat3_point(const Habitat3 *h, Vec3 deck, float turn);

/* A direction 'dir' on the deck at deck x 'x' (a normal, the way one
 * looks), in the world, the ring turned 'turn'. Its length is kept. */
Vec3 habitat3_dir(const Habitat3 *h, Vec3 dir, float x, float turn);

/* The other way: the deck point (x wrapped into 0 .. the circumference)
 * that lands on world point 'world' with the ring turned 'turn'. On the
 * axis itself x is 0. Used to find what is near a camera, or where a craft
 * is over the deck. */
Vec3 habitat3_deck(const Habitat3 *h, Vec3 world, float turn);

/* Just the deck x of world point 'world' (habitat3_deck's x). */
float habitat3_deck_x(const Habitat3 *h, Vec3 world, float turn);

/* How many equal units of about 'length' metres close the ring (at least
 * 3: fewer is no ring; 'length' must be above 0), and in '*unit_length'
 * (out; NULL to skip) the length of each, nudged so that count times it
 * is the circumference exactly. */
int habitat3_units(const Habitat3 *h, float length, float *unit_length);

/* Where a mesh built with its middle at deck x = 0 and already bent goes
 * to stand at deck x 'x', the ring turned 'turn': a turn about the axis.
 * The mesh's vertices are its deck points v as habitat3_point(h, v, 0)
 * minus habitat3_point(h, (0, 0, 0), 0): relative to the floor at deck
 * x = 0 (when the centre is (0, radius, 0), that floor point is the
 * world's origin and the minus is nothing). Tint and glow 1 (as made). A
 * small flat mesh (a crate) placed so stands on the deck, its x along the ring. */
Depth3Instance habitat3_instance(const Habitat3 *h, float x, float turn);

/* The habitat's spin as the frame a craft's flight assist follows
 * (render3d/flight3d.h): the centre, no velocity, the spin about +z, and
 * 'weight' (clamped to 0 .. 1) of a match. A craft riding the rim at
 * weight 1 moves at rate x radius, the floor's own speed. */
Flight3Frame habitat3_frame(const Habitat3 *h, float weight);

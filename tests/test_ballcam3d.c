/* =============================================================================
 * tests/test_ballcam3d.c: the surface camera (render3d/ballcam3d.h), against its
 * geometry
 *
 * A pose built to look at a point looks at it (the sine rule's arc); a
 * camera's view turned back into a pose is that pose; a flight from any
 * pose to any other (far, near, to the far side, up, down) never takes the
 * eye under the surface, at any tick or between two (the draw's blend), and
 * ends exactly on its goal, also when the goal moves as it flies; the moves
 * keep the eye between its bounds; a drag moves the ground under the view's
 * middle by the ground's width of a pixel a pixel (the map's rule); a wheel
 * notch is BALLCAM3_STEP in height once eased; a turn with the ball turns
 * the view's point rigidly. BREAK-ITS: NaN and infinite moves, a heading
 * along the upright, a zero ground, bounds the wrong way round, a negative
 * tick, a flight to the opposite side, tilts past the horizon.
 * ============================================================================= */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "render3d/ballcam3d.h"

static int g_failed;
#define CHECK(cond, ...) do { if (!(cond)) { g_failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const double PI = 3.14159265358979323846;
static const double LOWEST = 0.001, HIGHEST = 40.0;

/* A fixed little random walk (the tests are the same every run). */
static unsigned g_seed = 12345u;
static double uniform(void)
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return (double)(g_seed >> 8) / 16777216.0;
}

static DVec3 random_unit(void)
{
    for (;;) {
        const DVec3 v = dvec3(2.0 * uniform() - 1.0, 2.0 * uniform() - 1.0, 2.0 * uniform() - 1.0);
        const double n = dvec3_length(v);
        if (n > 0.1 && n < 1.0) return dvec3_scale(v, 1.0 / n);
    }
}

static BallCam3Pose random_pose(void)
{
    const DVec3 point = random_unit();
    const double height = exp(log(LOWEST) + uniform() * (log(HIGHEST) - log(LOWEST)));
    return ballcam3_looking_at(point, random_unit(), height, uniform() * 1.2);
}

/* The eye's height over the surface as the camera's view has it (from the eye's place, not the stored number). */
static double eye_height(const BallCam3Pose *p)
{
    BallCam3View v;
    ballcam3_view(p, &v);
    return dvec3_length(v.eye) - 1.0;
}

static double angle(DVec3 a, DVec3 b)
{
    return acos(fmax(-1.0, fmin(1.0, dvec3_dot(a, b) / (dvec3_length(a) * dvec3_length(b)))));
}

/* Flies 'f' to its goal at 60 ticks a second, checking every tick and half way between; returns the ticks. */
static int fly_through(BallCam3 *f, double *lowest)
{
    int t = 0;
    for (; t < 1000 && f->flying; t++) {
        ballcam3_tick(f, NULL, 1.0 / 60.0);
        BallCam3Pose half;
        ballcam3_pose(f, 0.5, &half);
        *lowest = fmin(*lowest, fmin(eye_height(&f->now), eye_height(&half)));
    }
    return t;
}

static bool same_pose(const BallCam3Pose *a, const BallCam3Pose *b, double tol)
{
    return angle(a->ground, b->ground) < tol && angle(a->heading, b->heading) < tol && fabs(log(a->height / b->height)) < tol &&
           fabs(a->tilt - b->tilt) < tol;
}

int main(void)
{
    /* LOOKING AT A POINT: the view's middle falls on it, at the height and the tilt asked, for every height and tilt
     * up to grazing. */
    double worst_look = 0.0;
    for (int i = 0; i < 2000; i++) {
        const DVec3 point = random_unit();
        const double height = exp(log(LOWEST) + uniform() * (log(HIGHEST) - log(LOWEST)));
        const double tilt = uniform() * asin(1.0 / (1.0 + height));
        const BallCam3Pose p = ballcam3_looking_at(point, random_unit(), height, tilt);
        DVec3 at;
        double distance;
        const bool hit = ballcam3_look_point(&p, &at, &distance);
        CHECK(hit, "a pose looking at a point misses the ball (height %g, tilt %g)", height, tilt);
        worst_look = fmax(worst_look, angle(at, point));
        CHECK(fabs(p.height - height) < 1e-12 && fabs(p.tilt - tilt) < 1e-12, "the pose keeps its height and tilt");
        CHECK(fabs(dvec3_length(p.ground) - 1.0) < 1e-12 && fabs(dvec3_dot(p.ground, p.heading)) < 1e-12, "the pose is not a frame");
    }
    CHECK(worst_look < 1e-7, "looking at a point: the view's middle misses it by %g radians", worst_look);
    printf("looking at a point: worst miss %.2g radians (2000 poses)\n", worst_look);

    /* A VIEW TURNED BACK INTO ITS POSE. */
    for (int i = 0; i < 500; i++) {
        BallCam3Pose p = random_pose();
        BallCam3View v;
        ballcam3_view(&p, &v);
        const BallCam3Pose q = ballcam3_from_view(v.eye, v.forward, v.up);
        CHECK(same_pose(&p, &q, 1e-6), "a view turned back into a pose: not the pose (tilt %g -> %g)", p.tilt, q.tilt);
        /* The camera's axes: mirrored as render3d/orbitcam3d.h's (right = forward x up), all unit and square. */
        CHECK(angle(v.right, dvec3_cross(v.forward, v.up)) < 1e-9 && fabs(dvec3_dot(v.forward, v.up)) < 1e-12, "the axes are not right = forward x up");
    }
    /* Looking straight down from high up the view's middle is the ball's centre's direction: the orbit view. */
    {
        const BallCam3Pose p = { .ground = dvec3(0, 0, 1), .heading = dvec3(1, 0, 0), .height = 5.0, .tilt = 0.0 };
        BallCam3View v;
        ballcam3_view(&p, &v);
        CHECK(angle(dvec3_scale(v.eye, -1.0), v.forward) < 1e-12, "straight down does not look at the centre");
    }

    /* FLIGHTS: from every pose to every other, the eye always over the surface, ending on the goal. */
    {
        double lowest = 1e30, longest = 0.0;
        int flights = 0;
        BallCam3 f;
        BallCam3Pose start = random_pose();
        ballcam3_init(&f, &start, LOWEST, HIGHEST);
        for (int i = 0; i < 400; i++) {
            BallCam3Pose a = random_pose(), b = random_pose();
            if (i % 5 == 0) {   /* to the far side, the same height: the longest way */
                b = a;
                b.ground = dvec3_scale(a.ground, -1.0);
            }
            if (i % 7 == 0) {   /* the lowest to the highest and back */
                a.height = LOWEST;
                b.height = HIGHEST;
            }
            ballcam3_place(&f, &a);
            ballcam3_go(&f, &b);
            CHECK(f.length >= 1.5 && f.length <= 4.5, "a flight lasts %g s", f.length);
            longest = fmax(longest, f.length);
            const int ticks = fly_through(&f, &lowest);
            CHECK(!f.flying && ticks <= (int)(f.length * 60.0) + 2, "a flight did not end (%d ticks of %g s)", ticks, f.length);
            CHECK(same_pose(&f.now, &f.to, 1e-7), "a flight ended off its goal");   /* (an angle by acos: good to ~1e-8) */
            flights++;
        }
        CHECK(lowest >= LOWEST * (1.0 - 1e-9), "a flight took the eye %g over the surface (the lowest is %g)", lowest, LOWEST);
        printf("flights: %d, the eye at least %.4g radii over the surface (lowest %.4g), the longest %.2f s\n", flights, lowest, LOWEST, longest);
    }
    /* A MOVING GOAL (a spot on a turning ball): the flight ends on where it is at the end. */
    {
        BallCam3 f;
        const BallCam3Pose a = ballcam3_looking_at(dvec3(1, 0, 0), dvec3(0, 0, 1), 3.0, 0.0);
        ballcam3_init(&f, &a, LOWEST, HIGHEST);
        double lon = 1.0;
        BallCam3Pose goal = ballcam3_looking_at(dvec3(cos(lon), sin(lon), 0.0), dvec3(0, 0, 1), 0.3, 0.5);
        ballcam3_go(&f, &goal);
        double lowest = 1e30;
        for (int t = 0; t < 1000 && f.flying; t++) {
            lon += 0.002;   /* the goal turns on */
            goal = ballcam3_looking_at(dvec3(cos(lon), sin(lon), 0.0), dvec3(0, 0, 1), 0.3, 0.5);
            ballcam3_retarget(&f, &goal);
            ballcam3_tick(&f, NULL, 1.0 / 60.0);
            lowest = fmin(lowest, eye_height(&f.now));
        }
        DVec3 at;
        (void)ballcam3_look_point(&f.now, &at, NULL);
        CHECK(!f.flying && angle(at, dvec3(cos(lon), sin(lon), 0.0)) < 1e-9, "a moving goal: the flight ends %g radians off it",
              angle(at, dvec3(cos(lon), sin(lon), 0.0)));
        CHECK(lowest >= LOWEST, "a moving goal: the eye at %g", lowest);
    }

    /* THE MOVES: random drags, turns, keys and the wheel for a long while, the eye always between its bounds and
     * the tilt never past BALLCAM3_SKY beyond the horizon's line. */
    {
        BallCam3 f;
        const BallCam3Pose a = random_pose();
        ballcam3_init(&f, &a, LOWEST, HIGHEST);
        double lowest = 1e30, highest = 0.0, tilt_over = 0.0;
        for (int t = 0; t < 20000; t++) {
            BallCam3Input in = { .pixel_angle = 55.0 * PI / 180.0 / 1920.0 };
            switch ((t / 200) % 6) {
            case 0: in.wheel = 2.0 * uniform(); break;              /* down, hard */
            case 1: in.slide_x = 80.0 * (uniform() - 0.5); in.slide_y = 80.0 * (uniform() - 0.5); break;
            case 2: in.turn_x = 40.0 * (uniform() - 0.5); in.turn_y = -30.0 * uniform(); break;   /* tilts up */
            case 3: in.move_x = uniform() < 0.5 ? -1.0 : 1.0; in.move_y = 1.0; break;
            case 4: in.wheel = -2.0 * uniform(); break;             /* up, hard */
            default: in.turn_y = 30.0 * uniform(); in.wheel = uniform() - 0.5; break;
            }
            ballcam3_tick(&f, &in, 1.0 / 60.0);
            lowest = fmin(lowest, eye_height(&f.now));
            highest = fmax(highest, eye_height(&f.now));
            tilt_over = fmax(tilt_over, f.now.tilt - ballcam3_tilt_most(f.now.height));
        }
        CHECK(lowest >= LOWEST * (1.0 - 1e-9) && highest <= HIGHEST * (1.0 + 1e-9), "moves: the eye between %g and %g", lowest, highest);
        CHECK(lowest < 1.5 * LOWEST && highest > 0.5 * HIGHEST, "moves: the wheel did not reach the bounds (%g .. %g)", lowest, highest);
        CHECK(tilt_over <= 1e-12, "moves: the tilt %g past its most", tilt_over);
        printf("moves: 20000 ticks, the eye %.4g to %.4g radii over the surface\n", lowest, highest);
    }
    /* THE MAP'S RULE: close in, a drag of n pixels moves the ground under the view's middle n times the ground's width
     * of a pixel there (distance x pixel angle), along the view: the ground follows the pointer. */
    {
        BallCam3 f;
        const BallCam3Pose a = ballcam3_looking_at(dvec3(0, 0, 1), dvec3(1, 0, 0), 0.01, 0.0);
        ballcam3_init(&f, &a, LOWEST, HIGHEST);
        const double pixel = 55.0 * PI / 180.0 / 1920.0;
        DVec3 before;
        double distance;
        (void)ballcam3_look_point(&f.now, &before, &distance);
        const BallCam3Input in = { .slide_x = 100.0, .pixel_angle = pixel };
        ballcam3_tick(&f, &in, 1.0 / 60.0);
        DVec3 after;
        (void)ballcam3_look_point(&f.now, &after, NULL);
        const double moved = angle(before, after), want = 100.0 * distance * pixel;
        CHECK(fabs(moved / want - 1.0) < 1e-6, "a drag of 100 pixels moved the ground %g, the map's rule %g", moved, want);
        /* ... and the eye went the other way from the drag: to the view's left (the ground follows the pointer right). */
        BallCam3View v;
        ballcam3_view(&a, &v);
        CHECK(dvec3_dot(dvec3_sub(after, before), v.right) < 0.0, "a drag to the right took the eye right: the ground ran from the pointer");
    }
    /* THE WHEEL: n notches, once eased, are BALLCAM3_STEP^n in height. */
    {
        BallCam3 f;
        const BallCam3Pose a = ballcam3_looking_at(dvec3(0, 0, 1), dvec3(1, 0, 0), 1.0, 0.0);
        ballcam3_init(&f, &a, LOWEST, HIGHEST);
        const BallCam3Input in = { .wheel = 5.0, .pixel_angle = 0.0005 };
        ballcam3_tick(&f, &in, 1.0 / 60.0);
        for (int t = 0; t < 300; t++) ballcam3_tick(&f, NULL, 1.0 / 60.0);
        CHECK(fabs(f.now.height / pow(BALLCAM3_STEP, -5.0) - 1.0) < 1e-6, "five notches: %g, want %g", f.now.height, pow(BALLCAM3_STEP, -5.0));
    }
    /* TURNING WITH THE BALL: the view's point turns rigidly round the axis; unblended, the last tick's turns too. */
    {
        BallCam3 f;
        const BallCam3Pose a = ballcam3_looking_at(dvec3(cos(0.3), 0.0, sin(0.3)), dvec3(0, 0, 1), 0.2, 0.4);
        ballcam3_init(&f, &a, LOWEST, HIGHEST);
        DVec3 p0, p1;
        (void)ballcam3_look_point(&f.now, &p0, NULL);
        ballcam3_turn(&f, dvec3(0, 0, 1), 0.25, false);
        (void)ballcam3_look_point(&f.now, &p1, NULL);
        const double lon0 = atan2(p0.y, p0.x), lon1 = atan2(p1.y, p1.x);
        CHECK(fabs(lon1 - lon0 - 0.25) < 1e-12 && fabs(p1.z - p0.z) < 1e-12, "a turn of 0.25 round z: the point went %g, its height %g",
              lon1 - lon0, p1.z - p0.z);
        CHECK(same_pose(&f.before, &f.now, 1e-7), "an unblended turn left the last tick's pose behind");
        ballcam3_turn(&f, dvec3(0, 0, 1), 0.1, true);
        CHECK(!same_pose(&f.before, &f.now, 1e-6), "a blended turn moved the last tick's pose");
    }

    /* BREAK-ITS. */
    {
        BallCam3 f;
        /* A zero ground, a heading along the upright, a NaN height, a tilt far past the horizon: made sound. */
        const BallCam3Pose bad = { .ground = dvec3(0, 0, 0), .heading = dvec3(0, 0, 1), .height = NAN, .tilt = 9.0 };
        ballcam3_init(&f, &bad, LOWEST, HIGHEST);
        CHECK(fabs(dvec3_length(f.now.ground) - 1.0) < 1e-12 && fabs(dvec3_dot(f.now.ground, f.now.heading)) < 1e-12 &&
              f.now.height >= LOWEST && f.now.tilt <= ballcam3_tilt_most(f.now.height), "a broken pose was not made sound");
        /* NaN and infinite moves: the eye stays a number between its bounds. */
        const BallCam3Input nan_in = { .slide_x = NAN, .turn_y = INFINITY, .wheel = NAN, .pixel_angle = 0.0005 };
        ballcam3_tick(&f, &nan_in, 1.0 / 60.0);
        const BallCam3Input inf_in = { .wheel = INFINITY, .pixel_angle = 0.0005 };
        ballcam3_tick(&f, &inf_in, 1.0 / 60.0);
        ballcam3_tick(&f, NULL, -1.0);   /* a negative tick */
        const BallCam3Input up = { .wheel = -1.0, .pixel_angle = 0.0005 };
        for (int t = 0; t < 60; t++) ballcam3_tick(&f, &up, 1.0 / 60.0);
        CHECK(f.now.height > 10.0 * LOWEST, "after NaN moves the wheel no longer lifts the eye (%g)", f.now.height);
        CHECK(isfinite(f.now.height) && f.now.height >= LOWEST && f.now.height <= HIGHEST && isfinite(f.now.tilt) &&
              isfinite(f.now.ground.x) && isfinite(f.now.heading.x), "NaN and infinite moves broke the camera (height %g)", f.now.height);
        /* Bounds the wrong way round. */
        const BallCam3Pose a = random_pose();
        ballcam3_init(&f, &a, 2.0, 1.0);
        CHECK(f.lowest == 2.0 && f.highest == 2.0 && f.now.height == 2.0, "bounds the wrong way round: %g .. %g", f.lowest, f.highest);
        /* A flight to exactly the opposite pose (the two frames half a turn apart). */
        const BallCam3Pose from = { .ground = dvec3(0, 0, 1), .heading = dvec3(1, 0, 0), .height = 0.01, .tilt = 0.0 };
        const BallCam3Pose to = { .ground = dvec3(0, 0, -1), .heading = dvec3(-1, 0, 0), .height = 0.01, .tilt = 0.0 };
        ballcam3_init(&f, &from, LOWEST, HIGHEST);
        ballcam3_go(&f, &to);
        double lowest = 1e30;
        (void)fly_through(&f, &lowest);
        CHECK(!f.flying && same_pose(&f.now, &to, 1e-9) && lowest >= LOWEST, "a flight to the opposite side: ended %d, lowest %g", !f.flying, lowest);
        /* A move during a flight ends it where it had got to (no jump). */
        ballcam3_place(&f, &from);
        ballcam3_go(&f, &to);
        for (int t = 0; t < 30; t++) ballcam3_tick(&f, NULL, 1.0 / 60.0);
        const BallCam3Pose mid = f.now;
        const BallCam3Input nudge = { .slide_x = 1.0, .pixel_angle = 1e-9 };
        ballcam3_tick(&f, &nudge, 1.0 / 60.0);
        CHECK(!f.flying && same_pose(&f.now, &mid, 1e-6), "a move during a flight did not end it where it was");
        /* Looking at a point at more than grazing: held to grazing (the view's middle still on the point). */
        const BallCam3Pose g = ballcam3_looking_at(dvec3(1, 0, 0), dvec3(0, 1, 0), 0.25, 1.5);
        DVec3 at;
        CHECK(ballcam3_look_point(&g, &at, NULL) && angle(at, dvec3(1, 0, 0)) < 1e-6, "past grazing: the view's middle off the point");
    }

    printf(g_failed == 0 ? "ballcam3d: all passed\n" : "ballcam3d: %d FAILED\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}

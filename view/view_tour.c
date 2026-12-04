/* =============================================================================
 * view/view_tour.c: scripted cameras for perdia_view (--tour NAME)
 *
 * A TOUR is a row of VIEW_TOURS: a name and a function from TIME (seconds
 * since the tour began, after the planet settled) and the planet's numbers
 * to a SHOT (an eye, where it looks, the picture's up and the sun). No
 * input, no state carried from one frame to the next: the shot at 2.5 s is
 * the same on every run, so a recording (core/host.h, RECORDING) gives the
 * same frames every time, and any frame can be made alone.
 *
 * THE PLACE. Every tour starts over a point of the planet: its latitude
 * and longitude (longitude round from +z towards +x, as
 * planet3_turn_below's), a heading along the ground (0 north, 90 east) and
 * the sun's angle round the planet's axis from that point (0: the sun
 * above it, noon; 90: setting in the east). The row gives defaults; --lat,
 * --lon, --heading and --sun replace them.
 *
 * THE TOURS:
 *   orbit    the whole planet from ORBIT_DISTANCE radii, going round it at
 *            ORBIT_RATE; the sun keeps its angle to the camera, so the
 *            terminator stays in the picture (the planet seems to turn
 *            under a still sun);
 *   descent  from DESCENT_FROM radii above the point down to DESCENT_TO
 *            metres above its ground in DESCENT_SECONDS: even steps in the
 *            LOGARITHM of the height (fast high, slow low), eased at both
 *            ends, and the view tipping from the centre to the horizon;
 *   skim     a low flight along the great circle from the point, at
 *            SKIM_SPEED, SKIM_CLEAR metres over a smoothed ground and
 *            never under SKIM_LEAST over the ground near the camera.
 *
 * SMOOTHNESS. Every shot is a continuous function of time: each start eases
 * in (the speed grows from 0 over EASE seconds), and the skim's height is
 * a weighted mean and a SMOOTH maximum of ground samples at fixed distances
 * round the camera, so a hill makes no step.
 * ============================================================================= */

#include "view.h"

#include <SDL3/SDL.h>

static const double DEG = SDL_PI_D / 180.0;
static const double EASE = 1.5;               /* seconds over which a start comes up to speed */
static const double SUN_RISE = 0.3;           /* the sun's height over the equator's plane (as the free camera's) */

static const double ORBIT_DISTANCE = 3.0;     /* radii from the centre: the whole planet, a margin round it */
static const double ORBIT_RATE = 20.0;        /* degrees of longitude a second */

static const double DESCENT_FROM = 2.0;       /* radii above the ground at the start */
static const double DESCENT_TO = 60.0;        /* metres above the ground at the end */
static const double DESCENT_SECONDS = 6.0;
static const double DESCENT_LOOK = 5.0;       /* degrees below the horizon at the end */

static const double SKIM_SPEED = 75.0;        /* metres a second */
static const double SKIM_CLEAR = 50.0;        /* metres over the smoothed ground */
static const double SKIM_LEAST = 38.0;        /* metres over the highest ground near the camera, at least */
static const double SKIM_LOOK = 3.0;          /* degrees below the horizon */
static const double SKIM_FOLLOW = 0.35;       /* the share of the flight's slope the view follows */
static const double SKIM_SLOPE = 20.0;        /* degrees of slope followed at most */
static const double SKIM_STEP = 15.0;         /* metres between ground samples along the way */

/* ---- The place: directions on the sphere ----------------------------------------------- */

/* The point at (lat, lon), radians: length 1. */
static DVec3 point_at(double lat, double lon)
{
    return dvec3(SDL_cos(lat) * SDL_sin(lon), SDL_sin(lat), SDL_cos(lat) * SDL_cos(lon));
}

/* The way along the ground from 'p' (length 1) at 'heading' radians from
 * north towards east; length 1, at right angles to 'p'. At a pole, where
 * north is undefined, +z stands in for it. */
static DVec3 heading_at(DVec3 p, double heading)
{
    DVec3 east = dvec3_cross(dvec3(0.0, 1.0, 0.0), p);   /* y x p: towards +x at lon 0 */
    east = dvec3_normalise(east, dvec3(1.0, 0.0, 0.0));
    const DVec3 north = dvec3_cross(p, east);
    return dvec3_add(dvec3_scale(north, SDL_cos(heading)), dvec3_scale(east, SDL_sin(heading)));
}

/* The sun 'angle' radians round the planet's axis from longitude 'lon':
 * towards the sun, not length 1 (the lit pass makes it so). */
static DVec3 sun_from(double lon, double angle)
{
    const DVec3 round = point_at(0.0, lon + angle);
    return dvec3(round.x, SUN_RISE, round.z);
}

/* How far below the level the horizon lies seen from 'distance' metres
 * from the centre of a ball of 'radius': on a planet of 1 km, 19 degrees
 * from 60 m up. A view "at the horizon" must look this much further down,
 * or it shows the sky. */
static double horizon_dip(double radius, double distance)
{
    return distance > radius ? SDL_acos(radius / distance) : 0.0;
}

/* A camera at 'eye' looking along 'forward' (length 1), the picture's up
 * as near the planet's 'radial' up as it can be. */
static ViewShot shot_of(DVec3 eye, DVec3 forward, DVec3 radial, DVec3 sun)
{
    const DVec3 right = dvec3_normalise(dvec3_cross(radial, forward), dvec3(1.0, 0.0, 0.0));
    return (ViewShot){ .eye = eye, .forward = forward, .up = dvec3_cross(forward, right), .sun = sun };
}

/* ---- Time --------------------------------------------------------------------------------- */

/* Seconds "at full speed" after 't' seconds of a start that eases in: the
 * speed grows evenly from 0 to 1 over EASE seconds (distance t^2 / 2 EASE),
 * then stays 1. The two halves meet with the same value and speed. */
static double eased(double t)
{
    if (t <= 0.0) return 0.0;
    return t < EASE ? t * t / (2.0 * EASE) : t - EASE * 0.5;
}

/* 0 to 1 with no speed at either end: 6x^5 - 15x^4 + 10x^3. */
static double smoother(double x)
{
    x = SDL_clamp(x, 0.0, 1.0);
    return x * x * x * (x * (x * 6.0 - 15.0) + 10.0);
}

/* The larger of a and b, rounded over a width of 'k': no corner where they
 * cross, so a height made of it has no jolt. Never less than either. */
static double smooth_max(double a, double b, double k)
{
    return (a + b + SDL_sqrt((a - b) * (a - b) + k * k)) * 0.5;
}

/* ---- The tours --------------------------------------------------------------------------- */

static ViewShot tour_orbit(const Viewer *v, const ViewPlace *at, double t)
{
    const double lon = at->lon + ORBIT_RATE * DEG * eased(t);
    const DVec3 eye = dvec3_scale(point_at(at->lat, lon), ORBIT_DISTANCE * v->params.radius);
    const DVec3 forward = dvec3_normalise(dvec3_scale(eye, -1.0), dvec3(0.0, 0.0, -1.0));
    return shot_of(eye, forward, dvec3(0.0, 1.0, 0.0), sun_from(lon, at->sun));
}

static ViewShot tour_descent(const Viewer *v, const ViewPlace *at, double t)
{
    const DVec3 p = point_at(at->lat, at->lon);
    const DVec3 ahead = heading_at(p, at->heading);
    const double ground = v->subject->ground(v, p);
    /* u: 0 to 1 over the descent, eased; the height even in its log. */
    const double u = smoother(t / DESCENT_SECONDS);
    const double from = SDL_log(DESCENT_FROM * v->params.radius), to = SDL_log(DESCENT_TO);
    const double height = SDL_exp(from + (to - from) * u);
    /* Straight down at first, just under the horizon at the end; the
     * tipping comes late (squared), when the ground fills the picture anyway. */
    const double low = DESCENT_LOOK * DEG + horizon_dip(v->params.radius, ground + height);
    const double look = low + (SDL_PI_D * 0.5 - low) * (1.0 - u) * (1.0 - u);
    const DVec3 forward = dvec3_sub(dvec3_scale(ahead, SDL_cos(look)), dvec3_scale(p, SDL_sin(look)));
    const DVec3 up = dvec3_add(dvec3_scale(p, SDL_cos(look)), dvec3_scale(ahead, SDL_sin(look)));
    const ViewShot s = { .eye = dvec3_scale(p, ground + height), .forward = forward, .up = up,
                         .sun = sun_from(at->lon, at->sun) };
    return s;
}

/* The skim's distance from the centre at 's' metres along the circle from
 * 'p' towards 'ahead': SKIM_CLEAR over the ground's weighted mean from 45 m
 * behind to 150 m ahead (a hill ahead is climbed before it comes), and at
 * least SKIM_LEAST over the highest ground within 15 m behind and 45 m
 * ahead (smoothly: smooth_max). */
static double skim_height(const Viewer *v, DVec3 p, DVec3 ahead, double s)
{
    const double r = v->params.radius;
    double sum = 0.0, weights = 0.0, near = 0.0;
    for (int k = -3; k <= 10; k++) {
        const double a = (s + SKIM_STEP * (double)k) / r;   /* radians round the circle */
        const DVec3 dir = dvec3_add(dvec3_scale(p, SDL_cos(a)), dvec3_scale(ahead, SDL_sin(a)));
        const double g = v->subject->ground(v, dir);
        const double w = (double)(k < 0 ? 4 + k : 11 - k);   /* a tent: most weight round the camera */
        sum += g * w;
        weights += w;
        if (k >= -1 && k <= 3) near = k == -1 ? g : smooth_max(near, g, 4.0);
    }
    return smooth_max(sum / weights + SKIM_CLEAR, near + SKIM_LEAST, 8.0);
}

/* Where the skim is at 's' metres along: the eye. */
static DVec3 skim_eye(const Viewer *v, DVec3 p, DVec3 ahead, double s)
{
    const double a = s / v->params.radius;
    const DVec3 dir = dvec3_add(dvec3_scale(p, SDL_cos(a)), dvec3_scale(ahead, SDL_sin(a)));
    return dvec3_scale(dir, skim_height(v, p, ahead, s));
}

static ViewShot tour_skim(const Viewer *v, const ViewPlace *at, double t)
{
    const DVec3 p = point_at(at->lat, at->lon);
    const DVec3 ahead = heading_at(p, at->heading);
    const double s = SKIM_SPEED * eased(t);
    const DVec3 eye = skim_eye(v, p, ahead, s);
    /* Level ahead (the way along the ground at the eye), then pitched:
     * down to the horizon and SKIM_LOOK past it, and up or down with a
     * share of the line of flight's slope (towards where the eye will be
     * 30 m on), so a climb is felt but a dive does not point the camera
     * into the valley floor. */
    const DVec3 radial = dvec3_normalise(eye, dvec3(0.0, 1.0, 0.0));
    const DVec3 along = dvec3_normalise(dvec3_sub(skim_eye(v, p, ahead, s + 30.0), eye), ahead);
    const DVec3 level = dvec3_normalise(dvec3_sub(along, dvec3_scale(radial, dvec3_dot(along, radial))), ahead);
    const double slope = SDL_clamp(SDL_asin(SDL_clamp(dvec3_dot(along, radial), -1.0, 1.0)), -SKIM_SLOPE * DEG, SKIM_SLOPE * DEG);
    const double pitch = SKIM_FOLLOW * slope - SKIM_LOOK * DEG - horizon_dip(v->params.radius, dvec3_length(eye));
    const DVec3 forward = dvec3_add(dvec3_scale(level, SDL_cos(pitch)), dvec3_scale(radial, SDL_sin(pitch)));
    return shot_of(eye, forward, radial, sun_from(at->lon, at->sun));
}

/* ---- The table --------------------------------------------------------------------------- */

/* The tours, by name, each with its place by default (degrees). */
static const ViewTour VIEW_TOURS[] = {
    { "orbit",   tour_orbit,   { .lat = 20.0, .lon = 0.0, .heading = 0.0, .sun = 60.0 } },    /* the sun to the right */
    { "descent", tour_descent, { .lat = 45.0, .lon = 60.0, .heading = 0.0, .sun = 60.0 } },
    { "skim",    tour_skim,    { .lat = 20.0, .lon = 30.0, .heading = 90.0, .sun = -45.0 } },  /* the sun behind */
};
enum { TOUR_COUNT = (int)(sizeof VIEW_TOURS / sizeof VIEW_TOURS[0]) };

const ViewTour *view_find_tour(const char *name)
{
    for (int i = 0; i < TOUR_COUNT; i++) {
        if (SDL_strcmp(VIEW_TOURS[i].name, name) == 0) return &VIEW_TOURS[i];
    }
    return NULL;
}

const char *view_tour_names(void)
{
    return "orbit, descent, skim";
}

ViewShot view_tour_shot(const Viewer *v, double t)
{
    /* The row's place in degrees, with the options' over it, in radians. */
    ViewPlace at = v->tour->place;
    if (v->place_set & VIEW_PLACE_LAT) at.lat = v->place.lat;
    if (v->place_set & VIEW_PLACE_LON) at.lon = v->place.lon;
    if (v->place_set & VIEW_PLACE_HEADING) at.heading = v->place.heading;
    if (v->place_set & VIEW_PLACE_SUN) at.sun = v->place.sun;
    at.lat *= DEG;
    at.lon *= DEG;
    at.heading *= DEG;
    at.sun *= DEG;
    return v->tour->shot(v, &at, t);
}

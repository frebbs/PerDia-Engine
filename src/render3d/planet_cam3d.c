/* =============================================================================
 * render3d/planet_cam3d.c: a map-style camera over a planet, with ground
 * picking in doubles (planet_cam3d.h says what it is and how it is used)
 *
 * How it works, in short. The camera's place is built every time from its
 * four numbers (pose_on): at the target, the local up (the target itself),
 * north (the planet's +y laid flat on the ground there) and east; the
 * heading turns north toward east to give the way the camera faces along the
 * ground ('flat'); the tilt turns the view from straight down toward that
 * way; the eye is the target's ground point moved back along the view.
 *
 * Grab, zoom and pan move the camera by ROTATING it about the planet's
 * centre (turn_rig): the target and the flat way both turn, and the heading
 * is read back from the turned flat way at the new target. Read back, not
 * kept: north is a different direction at every place, and turning the
 * flat way along with the target is what keeps the picture from spinning.
 *
 * Everything is in doubles: a planet's radius is millions of metres, and a
 * float there is good to half a metre at best; doubles keep picks and grabs
 * to far below a millimetre.
 * ============================================================================= */

#include "render3d/planet_cam3d.h"

#include <SDL3/SDL_stdinc.h>   /* SDL_sin, SDL_atan2, SDL_PI_D ... */

/* The march's and the searches' numbers (not tuning: they set precision). */
static const double MIN_STEP     = 1.0e-3;   /* the march's shortest step, metres ... */
static const double REL_STEP     = 1.0e-5;   /* ... plus this share of the way along the ray */
static const double BISECT_GAP   = 1.0e-7;   /* bisection stops when the bracket is this short, metres */
static const double PICK_SPREAD  = 1.0;      /* the obstacles' cover a pick steps over: 45 degrees round them */
static const double OBSTACLE_STEP = 1.0;     /* a pick's step among the obstacles when the ground gives none */
static const double OBSTACLE_CLEAR = 2.0;    /* metres the eye keeps above the obstacles' cover when the ground gives none */
static const double OBSTACLE_RISE = 3.0;     /* metres it climbs a metre nearer one when the ground gives none */
static const double LIFT_MARGIN  = 1.0e-6;   /* metres more than a lift needs, so rounding leaves it clear */
enum { BISECT_STEPS = 64, SETTLE_STEPS = 24, KEEP_STEPS = 3, LIFT_STEPS = 4 };

/* ---- Small pieces ------------------------------------------------------------ */

static double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* An angle brought into -pi .. pi. */
static double wrap_angle(double a)
{
    const double turn = 2.0 * SDL_PI_D;
    return a - turn * SDL_floor((a + SDL_PI_D) / turn);
}

/* 'v' turned by angle (cos 'cs', sin 'sn') about axis 'k' (length 1): the
 * Rodrigues formula, v cos + (k x v) sin + k (k . v)(1 - cos). Positive
 * angles turn k x v's way: with k = u x d / |u x d|, u turns toward d. */
static DVec3 rotate(DVec3 v, DVec3 k, double cs, double sn)
{
    const DVec3 a = dvec3_scale(v, cs);
    const DVec3 b = dvec3_scale(dvec3_cross(k, v), sn);
    const DVec3 c = dvec3_scale(k, dvec3_dot(k, v) * (1.0 - cs));
    return dvec3_add(dvec3_add(a, b), c);
}

/* North and east on the ground at direction 'u' (length 1): north is the
 * planet's +y laid flat there (at a pole, where that is nothing, +z laid
 * flat); east = north x up, the way longitude grows (planet3d.h's frame).
 * Writes '*north' and '*east', the caller's. */
static void local_frame(DVec3 u, DVec3 *north, DVec3 *east)
{
    DVec3 n = dvec3_sub(dvec3(0.0, 1.0, 0.0), dvec3_scale(u, u.y));
    if (dvec3_dot(n, n) < 1.0e-18) n = dvec3_sub(dvec3(0.0, 0.0, 1.0), dvec3_scale(u, u.z));
    *north = dvec3_normalise(n, dvec3(0.0, 0.0, 1.0));
    *east = dvec3_cross(*north, u);
}

/* The way the camera faces along the ground at its target (length 1). */
static DVec3 flat_way(const PlanetCam3 *c)
{
    DVec3 n, e;
    local_frame(c->target, &n, &e);
    return dvec3_add(dvec3_scale(n, SDL_cos(c->heading)), dvec3_scale(e, SDL_sin(c->heading)));
}

/* The heading of way 'f' along the ground at direction 'u'. */
static double heading_of(DVec3 u, DVec3 f)
{
    DVec3 n, e;
    local_frame(u, &n, &e);
    const DVec3 flat = dvec3_sub(f, dvec3_scale(u, dvec3_dot(u, f)));
    return SDL_atan2(dvec3_dot(flat, e), dvec3_dot(flat, n));
}

/* The ground's distance from the centre under direction 'u' (length 1). */
static double ground_at(const PlanetCam3Ground *g, DVec3 u)
{
    return g->ground(g->ctx, u);
}

/* The pose for the camera with its target's ground 'radius' metres out. */
static PlanetCam3Pose pose_on(const PlanetCam3 *c, double radius)
{
    const DVec3 u = c->target;
    const DVec3 f = flat_way(c);
    const DVec3 right = dvec3_cross(f, u);   /* heading 0: east */
    const DVec3 fwd = dvec3_sub(dvec3_scale(f, SDL_sin(c->tilt)), dvec3_scale(u, SDL_cos(c->tilt)));
    PlanetCam3Pose p;
    p.target = dvec3_scale(u, radius);
    p.eye = dvec3_sub(p.target, dvec3_scale(fwd, c->distance));
    p.forward = fwd;
    p.right = right;
    p.up = dvec3_cross(right, fwd);   /* tilt 0: the flat way, so the heading is up the picture */
    return p;
}

/* Turns the whole camera about the planet's centre by the rotation that
 * takes direction 'from' to direction 'to' (the shortest one). */
static void turn_rig(PlanetCam3 *c, DVec3 from, DVec3 to)
{
    const DVec3 a = dvec3_normalise(from, c->target), b = dvec3_normalise(to, c->target);
    const DVec3 axis = dvec3_cross(a, b);
    const double sn = dvec3_length(axis), cs = dvec3_dot(a, b);
    if (sn < 1.0e-15) return;   /* the same direction (or opposite: no single shortest turn) */
    const DVec3 k = dvec3_scale(axis, 1.0 / sn);
    const DVec3 f = rotate(flat_way(c), k, cs, sn);
    c->target = dvec3_normalise(rotate(c->target, k, cs, sn), c->target);
    c->heading = heading_of(c->target, f);
}

/* ---- Limits ------------------------------------------------------------------ */

PlanetCam3Limits planet_cam3_limits_default(double radius)
{
    return (PlanetCam3Limits){
        .min_distance = 5.0,
        .max_distance = radius * 4.0,
        .max_tilt = 1.45,
        .tilt_full_below = radius * 0.05,
        .tilt_none_above = radius,
        .clearance = 2.0,
    };
}

void planet_cam3_init(PlanetCam3 *c, DVec3 target, double distance, double heading, double tilt)
{
    *c = (PlanetCam3){ 0 };   /* no grab; every byte set, so two equal cameras compare equal */
    c->target = dvec3_normalise(target, dvec3(0.0, 1.0, 0.0));
    c->distance = distance;
    c->heading = wrap_angle(heading);
    c->tilt = tilt;
}

double planet_cam3_tilt_limit(const PlanetCam3Limits *l, double distance)
{
    if (distance <= l->tilt_full_below) return l->max_tilt;
    if (distance >= l->tilt_none_above || l->tilt_none_above <= l->tilt_full_below) return 0.0;
    const double k = SDL_log(distance / l->tilt_full_below) / SDL_log(l->tilt_none_above / l->tilt_full_below);
    const double s = k * k * (3.0 - 2.0 * k);   /* smooth at both ends */
    return l->max_tilt * (1.0 - s);
}

/* The spread of the obstacles' cover the eye keeps above (1 / rise). */
static double cover_spread(const PlanetCam3Ground *g)
{
    return 1.0 / (g->obstacle_rise > 0.0 ? g->obstacle_rise : OBSTACLE_RISE);
}

/* How far the eye of pose 'p' is above the obstacles' cover under it. */
static double eye_clear(const PlanetCam3Pose *p, const PlanetCam3Ground *g, double spread)
{
    const double above = planet_cam3_eye_height(p, g);
    return above - g->obstacles(g->ctx, dvec3_normalise(p->eye, dvec3(0.0, 1.0, 0.0)), spread);
}

/* The pose of camera 'c' (its target's ground 'radius' out) with the eye
 * LIFTED straight up, its place over the ground and the target kept (a
 * longer distance, less tilt), until it is obstacle_clear above the
 * obstacles' cover there. Straight up, not by tilting less: tilting swings
 * the eye across the ground, where the cover may be higher still, and the
 * eye would jump between the tilts that clear; going up over one place,
 * its height follows the cover, which is smooth. The lift is along the
 * target's up, the eye's own only nearly on a curved ground: so it is done
 * again, LIFT_STEPS times at most. */
static PlanetCam3Pose lifted_pose(const PlanetCam3 *c, const PlanetCam3Ground *g, double radius)
{
    PlanetCam3 probe = *c;
    PlanetCam3Pose p = pose_on(&probe, radius);
    const double spread = cover_spread(g), clear = g->obstacle_clear > 0.0 ? g->obstacle_clear : OBSTACLE_CLEAR;
    for (int i = 0; i < LIFT_STEPS; i++) {
        const double need = clear - eye_clear(&p, g, spread);
        if (need <= 0.0) break;
        const double along = probe.distance * SDL_sin(probe.tilt), up = probe.distance * SDL_cos(probe.tilt) + need + LIFT_MARGIN;
        probe.distance = SDL_sqrt(along * along + up * up);
        probe.tilt = SDL_atan2(along, up);
        p = pose_on(&probe, radius);
    }
    return p;
}

void planet_cam3_settle(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l)
{
    c->target = dvec3_normalise(c->target, dvec3(0.0, 1.0, 0.0));
    /* At tilt 0 the eye is straight above the target, 'distance' up: so a
     * distance of at least the clearance always leaves a tilt that clears. */
    const double lo = SDL_max(l->min_distance, l->clearance);
    c->distance = clampd(c->distance, lo, SDL_max(l->max_distance, lo));
    c->heading = wrap_angle(c->heading);
    c->tilt = clampd(c->tilt, 0.0, planet_cam3_tilt_limit(l, c->distance));
    const double radius = ground_at(g, c->target);
    PlanetCam3 probe = *c;
    PlanetCam3Pose p = pose_on(&probe, radius);
    if (planet_cam3_eye_height(&p, g) < l->clearance) {
        /* Too low (tilted into a hill): the most tilt that still clears, by
         * bisection between 0 (clears) and the tilt asked for (does not). */
        double ok = 0.0, bad = c->tilt;
        for (int i = 0; i < SETTLE_STEPS; i++) {
            probe.tilt = (ok + bad) * 0.5;
            p = pose_on(&probe, radius);
            if (planet_cam3_eye_height(&p, g) >= l->clearance) ok = probe.tilt;
            else bad = probe.tilt;
        }
        c->tilt = ok;
    }
}

/* ---- The pose, rays and picture points ------------------------------------------ */

PlanetCam3Pose planet_cam3_pose(const PlanetCam3 *c, const PlanetCam3Ground *g)
{
    const double radius = ground_at(g, c->target);
    return g->obstacles == NULL ? pose_on(c, radius) : lifted_pose(c, g, radius);
}

double planet_cam3_eye_height(const PlanetCam3Pose *p, const PlanetCam3Ground *g)
{
    const double r = dvec3_length(p->eye);
    if (r < 1.0e-9) return -ground_at(g, dvec3(0.0, 1.0, 0.0));   /* at the centre: deep under */
    return r - ground_at(g, dvec3_scale(p->eye, 1.0 / r));
}

void planet_cam3_lat_lon(DVec3 dir, double *lat, double *lon)
{
    const DVec3 u = dvec3_normalise(dir, dvec3(0.0, 0.0, 1.0));
    *lat = SDL_asin(clampd(u.y, -1.0, 1.0));
    *lon = SDL_atan2(u.x, u.z);   /* planet3_turn_below: (cos lat sin lon, sin lat, cos lat cos lon) */
}

PlanetCam3Ray planet_cam3_ray(const PlanetCam3Pose *p, PlanetCam3Lens lens, double x, double y)
{
    const double tan_x = SDL_tan(lens.fov_x * 0.5), tan_y = tan_x / lens.aspect;
    const DVec3 d = dvec3_add(p->forward, dvec3_add(dvec3_scale(p->right, x * tan_x), dvec3_scale(p->up, y * tan_y)));
    return (PlanetCam3Ray){ .from = p->eye, .dir = dvec3_normalise(d, p->forward) };
}

bool planet_cam3_project(const PlanetCam3Pose *p, PlanetCam3Lens lens, DVec3 point, double *x, double *y)
{
    const DVec3 v = dvec3_sub(point, p->eye);
    const double ahead = dvec3_dot(v, p->forward);
    if (ahead <= 0.0) return false;
    const double tan_x = SDL_tan(lens.fov_x * 0.5), tan_y = tan_x / lens.aspect;
    *x = dvec3_dot(v, p->right) / (ahead * tan_x);
    *y = dvec3_dot(v, p->up) / (ahead * tan_y);
    return true;
}

/* ---- Picking ------------------------------------------------------------------- */

/* How far point 'p' is above the ground under it (below 0: under it), and
 * with obstacles above what stands there (below 0: inside it). */
static double gap_at(const PlanetCam3Ground *g, DVec3 p)
{
    const double r = dvec3_length(p);
    if (r < 1.0e-9) return -1.0;
    const DVec3 u = dvec3_scale(p, 1.0 / r);
    const double gap = r - ground_at(g, u);
    return g->obstacles == NULL ? gap : gap - g->obstacles(g->ctx, u, 0.0);
}

/* Where the ray meets a sphere of 'radius' round the centre: the times in
 * and out, or false when it misses. */
static bool ray_sphere(PlanetCam3Ray ray, double radius, double *t_in, double *t_out)
{
    const double b = dvec3_dot(ray.from, ray.dir);
    const double c = dvec3_dot(ray.from, ray.from) - radius * radius;
    const double disc = b * b - c;
    if (disc < 0.0) return false;
    const double root = SDL_sqrt(disc);
    *t_in = -b - root;
    *t_out = -b + root;
    return *t_out >= 0.0;
}

/* How fast, per metre along the ray, it can close on the ground at 't':
 * its own descent (sin of its angle below the local level) plus the most
 * the ground can rise under it (slopes of at most 45 degrees: cos). Along
 * a straight line that angle only shrinks, so below 45 degrees the bound
 * at a step's start holds for the whole step; above, sqrt 2 always does. */
static double closing_rate(PlanetCam3Ray ray, double t)
{
    const DVec3 p = dvec3_add(ray.from, dvec3_scale(ray.dir, t));
    const double down = -dvec3_dot(ray.dir, dvec3_normalise(p, ray.dir));
    const double level = SDL_sqrt(SDL_max(1.0 - down * down, 0.0));
    const double rate = down >= level ? SDL_sqrt(2.0) : down + level;
    return SDL_max(rate, 0.05);   /* never a step of more than twenty gaps */
}

/* Bisection between 'lo' (above the ground) and 'hi' (at or under it). */
static double bisect(const PlanetCam3Ground *g, PlanetCam3Ray ray, double lo, double hi)
{
    for (int i = 0; i < BISECT_STEPS && hi - lo > BISECT_GAP; i++) {
        const double mid = (lo + hi) * 0.5;
        if (gap_at(g, dvec3_add(ray.from, dvec3_scale(ray.dir, mid))) > 0.0) lo = mid;
        else hi = mid;
    }
    return (lo + hi) * 0.5;
}

static void fill_hit(PlanetCam3Ray ray, double t, PlanetCam3Hit *hit)
{
    hit->t = t;
    hit->point = dvec3_add(ray.from, dvec3_scale(ray.dir, t));
    hit->dir = dvec3_normalise(hit->point, dvec3(0.0, 1.0, 0.0));
}

/* Whether point 'p' is inside the ground or an obstacle; '*cover_gap' (out)
 * is how far it is above the obstacles' cover (spread PICK_SPREAD). The
 * exact obstacle is asked only under the cover: above it, nothing is. */
static bool inside_solid(const PlanetCam3Ground *g, DVec3 p, double *cover_gap)
{
    const double r = dvec3_length(p);
    if (r < 1.0e-9) {
        *cover_gap = -1.0;
        return true;
    }
    const DVec3 u = dvec3_scale(p, 1.0 / r);
    const double above = r - ground_at(g, u);
    *cover_gap = above - g->obstacles(g->ctx, u, PICK_SPREAD);
    if (*cover_gap > 0.0) return false;
    return above - g->obstacles(g->ctx, u, 0.0) <= 0.0;
}

/* planet_cam3_pick with obstacles. The march steps by the gap above their
 * cover: with ground slopes of at most 45 degrees and the cover's slope of
 * at most 1 / PICK_SPREAD, a step of gap / (closing rate + 1 / spread)
 * cannot pass into it. Under the cover, where a wall may stand anywhere, it
 * steps by obstacle_step: a thing narrower than that might be stepped over.
 * The bracket found is bisected against the exact obstacles (gap_at). */
static bool pick_among(const PlanetCam3Ground *g, PlanetCam3Ray ray, PlanetCam3Hit *hit)
{
    double t_in, t_out;
    if (!ray_sphere(ray, g->top + SDL_max(g->obstacle_top, 0.0), &t_in, &t_out)) return false;
    const double layer = g->obstacle_step > 0.0 ? g->obstacle_step : OBSTACLE_STEP;
    double t = SDL_max(t_in, 0.0), clear;
    if (inside_solid(g, dvec3_add(ray.from, dvec3_scale(ray.dir, t)), &clear)) {
        fill_hit(ray, t, hit);
        return true;
    }
    for (int i = 0; i < PLANET_CAM3_MARCH_STEPS; i++) {
        const double rate = closing_rate(ray, t) + 1.0 / PICK_SPREAD;
        const double step = SDL_max(SDL_max(clear / rate, layer), MIN_STEP + t * REL_STEP);
        const double next = SDL_min(t + step, t_out);
        if (inside_solid(g, dvec3_add(ray.from, dvec3_scale(ray.dir, next)), &clear)) {
            fill_hit(ray, bisect(g, ray, t, next), hit);
            return true;
        }
        if (next >= t_out) return false;
        t = next;
    }
    return false;
}

bool planet_cam3_pick(const PlanetCam3Ground *g, PlanetCam3Ray ray, PlanetCam3Hit *hit)
{
    if (g->obstacles != NULL) return pick_among(g, ray, hit);
    double t_in, t_out;
    if (!ray_sphere(ray, g->top, &t_in, &t_out)) return false;
    double t = SDL_max(t_in, 0.0);
    double gap = gap_at(g, dvec3_add(ray.from, dvec3_scale(ray.dir, t)));
    if (gap <= 0.0) {   /* starts under the ground (or exactly on it) */
        fill_hit(ray, t, hit);
        return true;
    }
    for (int i = 0; i < PLANET_CAM3_MARCH_STEPS; i++) {
        const double step = SDL_max(gap / closing_rate(ray, t), MIN_STEP + t * REL_STEP);
        const double next = SDL_min(t + step, t_out);
        const double next_gap = gap_at(g, dvec3_add(ray.from, dvec3_scale(ray.dir, next)));
        if (next_gap <= 0.0) {
            fill_hit(ray, bisect(g, ray, t, next), hit);
            return true;
        }
        if (next >= t_out) return false;   /* out of the bounding sphere: past all the ground */
        t = next;
        gap = next_gap;
    }
    return false;   /* still grazing after every step: taken as a miss */
}

/* ---- Grab, zoom, orbit, pan ------------------------------------------------------- */

/* Turns the camera so the ray through picture point (x, y) passes through
 * 'point'. The ray (of the camera as it is) meets the sphere through
 * 'point' at q; turning the camera by the rotation that takes q to 'point'
 * carries that ray onto it. The eye then moves with the ground under the
 * new target, so it is done again, KEEP_STEPS times in all. */
static void keep_under(PlanetCam3 *c, const PlanetCam3Ground *g, PlanetCam3Lens lens, double x, double y, DVec3 point)
{
    const double radius = dvec3_length(point);
    for (int i = 0; i < KEEP_STEPS; i++) {
        const PlanetCam3Pose p = planet_cam3_pose(c, g);
        const PlanetCam3Ray ray = planet_cam3_ray(&p, lens, x, y);
        double t_in, t_out, t;
        if (ray_sphere(ray, radius, &t_in, &t_out)) {
            t = t_in >= 0.0 ? t_in : t_out;
        } else {
            t = SDL_max(-dvec3_dot(ray.from, ray.dir), 0.0);   /* off the sphere: its edge seen from the eye */
        }
        const DVec3 q = dvec3_add(ray.from, dvec3_scale(ray.dir, t));
        turn_rig(c, q, point);
    }
}

bool planet_cam3_grab_begin(PlanetCam3 *c, const PlanetCam3Ground *g, PlanetCam3Lens lens, double x, double y)
{
    const PlanetCam3Pose p = planet_cam3_pose(c, g);
    PlanetCam3Hit hit;
    const bool on = planet_cam3_pick(g, planet_cam3_ray(&p, lens, x, y), &hit);
    c->grab = (PlanetCam3Grab){ .point = on ? hit.point : dvec3(0.0, 0.0, 0.0), .x = x, .y = y, .active = 1, .hit = on ? 1 : 0 };
    return on;
}

void planet_cam3_grab_move(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l,
                           PlanetCam3Lens lens, double x, double y)
{
    if (!c->grab.active) return;
    if (c->grab.hit) {
        keep_under(c, g, lens, x, y, c->grab.point);
        planet_cam3_settle(c, g, l);
    } else {
        /* Off the planet: the ground moves with the pointer, a picture's
         * width being about the ground seen across it at the target. */
        const double tan_x = SDL_tan(lens.fov_x * 0.5), tan_y = tan_x / lens.aspect;
        planet_cam3_pan(c, g, l, -(x - c->grab.x) * c->distance * tan_x, -(y - c->grab.y) * c->distance * tan_y);
    }
    c->grab.x = x;
    c->grab.y = y;
}

void planet_cam3_grab_end(PlanetCam3 *c)
{
    c->grab = (PlanetCam3Grab){ 0 };
}

bool planet_cam3_zoom_at(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l,
                         PlanetCam3Lens lens, double x, double y, double factor)
{
    const PlanetCam3Pose p = planet_cam3_pose(c, g);
    PlanetCam3Hit hit;
    const bool on = planet_cam3_pick(g, planet_cam3_ray(&p, lens, x, y), &hit);
    c->distance *= factor;
    planet_cam3_settle(c, g, l);
    if (on) {
        keep_under(c, g, lens, x, y, hit.point);
        planet_cam3_settle(c, g, l);
    }
    return on;
}

void planet_cam3_orbit(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l, double heading, double tilt)
{
    c->heading += heading;
    c->tilt += tilt;
    planet_cam3_settle(c, g, l);
}

void planet_cam3_pan(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l, double right, double ahead)
{
    const DVec3 u = c->target, f = flat_way(c);
    const DVec3 d = dvec3_add(dvec3_scale(dvec3_cross(f, u), right), dvec3_scale(f, ahead));
    const double len = dvec3_length(d);
    if (len > 1.0e-12) {
        const DVec3 k = dvec3_normalise(dvec3_cross(u, d), f);
        const double angle = len / ground_at(g, u);   /* metres along the ground, as radians round the centre */
        const double cs = SDL_cos(angle), sn = SDL_sin(angle);
        const DVec3 turned_f = rotate(f, k, cs, sn);
        c->target = dvec3_normalise(rotate(u, k, cs, sn), u);
        c->heading = heading_of(c->target, turned_f);
    }
    planet_cam3_settle(c, g, l);
}

void planet_cam3_fly(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l,
                     double right, double ahead, double zoom, double dt)
{
    const double metres = SDL_min(c->distance, g->top) * dt;   /* past a radius away, a radius a second at most */
    if (right != 0.0 || ahead != 0.0) planet_cam3_pan(c, g, l, right * metres, ahead * metres);
    if (zoom != 0.0) {
        c->distance *= SDL_exp(-zoom * dt);
        planet_cam3_settle(c, g, l);
    }
}

PlanetCam3 planet_cam3_blend(const PlanetCam3 *a, const PlanetCam3 *b, double t)
{
    PlanetCam3 c = *b;
    c.target = dvec3_normalise(dvec3_lerp(a->target, b->target, t), b->target);
    if (a->distance > 0.0 && b->distance > 0.0) {
        c.distance = SDL_exp(SDL_log(a->distance) + (SDL_log(b->distance) - SDL_log(a->distance)) * t);
    }
    c.heading = wrap_angle(a->heading + wrap_angle(b->heading - a->heading) * t);
    c.tilt = a->tilt + (b->tilt - a->tilt) * t;
    return c;
}

/* =============================================================================
 * render3d/flora3d_rule.c: what grows where on a seeded planet, the fields
 * round a town, and the ground's colour to match (see render3d/flora3d.h)
 *
 * flora3_surface_rule reads a PlanetSurface3 (render3d/planet_surface3d.h):
 * its height, slope and latitude say whether anything grows (no sea, sand,
 * snow or steep rock), which trees (conifers and birches high and towards
 * the poles, palms on warm coasts), and a noise field of its own says where
 * the woods are. The fields are a flat map round their centre (the
 * gnomonic projection onto the ground's tangent plane there, turned by the
 * seed): rows of plots, each row's own width, every boundary a hedge.
 * flora3_tint gives a planet's ground the same woods and fields, so they
 * show from far away, where no tree is drawn. All pure, in doubles.
 * ============================================================================= */

#include "render3d/flora3d_internal.h"

#include <SDL3/SDL.h>
#include "core/noise3d.h"

/* The surface's own colour bands (planet_surface3d.c's numbers, as a share of the relief);
 * its sand is asked of the surface itself (planet_surface3_sand). */
static const double SNOW_LINE  = 0.70;    /* snow above this at the equator ... */
static const double POLAR_SNOW = 0.45;    /* ... this much lower at a pole */
static const double TREE_GAP   = 0.12;    /* the trees stop this far under the snow line at least */
static const double SEA_EDGE   = 0.05;    /* metres: ground lower than this is the sea's */
static const int    WOOD_OCTAVES = 4;
static const double WOOD_EDGE  = 0.05;    /* the woods' noise eases from none to all across this much */

/* Colours: art direction, so they stay in code. */
static const Color WOOD_FLOOR = { 0.07f, 0.17f, 0.06f, 1.0f };   /* the ground under the woods, seen from afar */
static const Color HEDGE_LINE = { 0.08f, 0.16f, 0.06f, 1.0f };
static const Color CROPS[FLORA3_FIELD_CROPS] = {
    { 0.66f, 0.58f, 0.30f, 1.0f },   /* wheat */
    { 0.74f, 0.70f, 0.46f, 1.0f },   /* barley */
    { 0.26f, 0.46f, 0.17f, 1.0f },   /* pasture */
    { 0.48f, 0.52f, 0.25f, 1.0f },   /* hay */
    { 0.80f, 0.74f, 0.16f, 1.0f },   /* rapeseed */
    { 0.36f, 0.27f, 0.18f, 1.0f },   /* ploughed earth */
};

static double clamp01(double x)
{
    return SDL_clamp(x, 0.0, 1.0);
}

static Color mix(Color a, Color b, double t)
{
    const float k = (float)clamp01(t);
    return (Color){ a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, 1.0f };
}

/* ---- The surface's rule ----------------------------------------------------------- */

Flora3SurfaceRule flora3_surface_rule_default(const PlanetSurface3 *s, Uint64 seed)
{
    return (Flora3SurfaceRule){
        .surface = s, .seed = seed, .wood_cover = 0.4f, .wood_size = 900.0f, .wood_density = 0.45f, .open_trees = 0.012f,
        .bushes = 0.12f, .tree_line = 0.5f, .max_slope = 0.7f, .rock_slope = 0.35f, .detail = 2.0f,
    };
}

/* How much of a wood 'dir' is in, 0..1: a noise field of the rule's own
 * past a threshold set by the cover (an fBm sum is spread about a quarter
 * either side of 0, so a threshold of (0.5 - cover) * 0.55 leaves about
 * 'cover' of the land above it). */
static double wood_at(const Flora3SurfaceRule *r, DVec3 dir)
{
    const double k = r->surface->radius / SDL_max((double)r->wood_size, 1.0);
    const double n = noise3d_fbm(r->seed ^ 0x5F0E57ull, dir.x * k, dir.y * k, dir.z * k, WOOD_OCTAVES, 2.0, 0.5);
    const double t = (0.5 - (double)r->wood_cover) * 0.55;
    const double x = clamp01((n - (t - WOOD_EDGE)) / (2.0 * WOOD_EDGE));
    return x * x * (3.0 - 2.0 * x);
}

void flora3_surface_rule(const void *ctx, DVec3 dir, Flora3Here *out)
{
    const Flora3SurfaceRule *r = ctx;   /* the void pointer back to what the desc was given */
    const PlanetSurface3 *s = r->surface;
    const double h = planet_surface3_height(s, dir, r->detail);
    if (h <= SEA_EDGE || s->relief <= 0.0) return;   /* the sea: nothing */
    const double k = h / s->relief, polar = SDL_fabs(dir.y);
    const double slope = planet_surface3_slope(s, dir, SDL_max((double)r->detail * 4.0, 4.0));
    const double snow = SNOW_LINE - POLAR_SNOW * polar * polar;
    const double top = SDL_min((double)r->tree_line, snow - TREE_GAP);   /* the tree line here */
    const double warmth = clamp01(1.0 - polar * polar * 1.3 - k * 1.2);   /* the sine of the latitude, squared: a broad warm belt */
    const double sandy = planet_surface3_sand(s, dir, r->detail);   /* the beach the surface draws: nothing grows on it */
    const double green = (1.0 - sandy) * clamp01((top - k) / 0.06) * clamp01(((double)r->max_slope - slope) / 0.25);
    const double wood = wood_at(r, dir);
    const double palm = clamp01((warmth - 0.72) * 5.0) * clamp01((0.06 - k) / 0.03) * (1.0 - sandy);   /* behind the beach */
    out->species[FLORA3_BROADLEAF] = (float)(clamp01((warmth - 0.25) * 3.0) * (1.0 - palm));
    out->species[FLORA3_CONIFER] = (float)(clamp01((0.5 - warmth) * 3.0) + clamp01((k - top * 0.55) / SDL_max(top * 0.3, 1e-3)));
    out->species[FLORA3_BIRCH] = (float)(0.5 * clamp01(1.0 - SDL_fabs(warmth - 0.45) * 4.0));
    out->species[FLORA3_PALM] = (float)(palm * 3.0);
    out->trees = (float)(green * (wood * r->wood_density + (1.0 - wood) * r->open_trees) + palm * 0.08);
    const double bushy = (1.0 - sandy) * clamp01((snow - k) / 0.05) * clamp01(((double)r->max_slope * 1.3 - slope) / 0.3);
    out->bushes = (float)(bushy * ((double)r->bushes * 4.0 * wood * (1.0 - wood) + 0.015 + wood * 0.07));   /* edges, the open, under the trees */
    out->rocks = (float)(clamp01((slope - (double)r->rock_slope) / 0.4) * 0.22 + clamp01((k - top) / 0.1) * 0.08 + 0.003);
    out->grass = (float)((1.0 - sandy) * clamp01((snow - 0.02 - k) / 0.04) * clamp01((1.0 - slope) / 0.35) * (0.85 - 0.55 * wood * green));
}

double flora3_surface_ground(const void *ctx, DVec3 dir)
{
    const Flora3SurfaceRule *r = ctx;
    return planet_surface3_ground_radius(r->surface, dir, r->detail);
}

/* ---- The fields ------------------------------------------------------------------- */

Flora3Fields flora3_fields(DVec3 centre, double inner, double outer, float size, Uint64 seed)
{
    return (Flora3Fields){
        .centre = dvec3_normalise(centre, dvec3(0.0, 1.0, 0.0)), .inner = inner, .outer = outer, .size = size,
        .hedge_step = 2.2f, .gap = 0.12f, .hedge_trees = 1.0f / 14.0f, .seed = seed,
    };
}

Color flora3_crop_color(int crop)
{
    return CROPS[SDL_clamp(crop, 0, FLORA3_FIELD_CROPS - 1)];
}

void flora3i_field_frame(const Flora3Fields *fl, double radius, Flora3FieldFrame *fr)
{
    const DVec3 c = fl->centre;
    const DVec3 pole = SDL_fabs(c.y) < 0.99 ? dvec3(0.0, 1.0, 0.0) : dvec3(1.0, 0.0, 0.0);
    fr->centre = c;
    fr->east = dvec3_normalise(dvec3_cross(pole, c), dvec3(1.0, 0.0, 0.0));
    fr->north = dvec3_cross(c, fr->east);
    /* The map's turn from two hashed numbers made length 1: a cosine and a sine without calling either. */
    const Uint64 h = flora3i_hash(fl->seed, FLORA3_SALT_FIELDS, 0u, 0u);
    double a = flora3i_unit(h, 0) - 0.5, b = flora3i_unit(h, 1) - 0.5;
    const double len = SDL_sqrt(a * a + b * b);
    if (len < 1e-6) { a = 1.0; b = 0.0; } else { a /= len; b /= len; }
    fr->c = a;
    fr->s = b;
    fr->radius = radius;
}

void flora3i_field_map(const Flora3FieldFrame *fr, DVec3 dir, double *x, double *z)
{
    const double along = SDL_max(dvec3_dot(dir, fr->centre), 1e-6);   /* the gnomonic projection onto the tangent plane */
    const double dx = fr->radius * dvec3_dot(dir, fr->east) / along, dz = fr->radius * dvec3_dot(dir, fr->north) / along;
    *x = dx * fr->c + dz * fr->s;
    *z = -dx * fr->s + dz * fr->c;
}

DVec3 flora3i_field_dir(const Flora3FieldFrame *fr, double x, double z)
{
    const double dx = x * fr->c - z * fr->s, dz = x * fr->s + z * fr->c;
    const DVec3 t = dvec3_add(dvec3_scale(fr->east, dx / fr->radius), dvec3_scale(fr->north, dz / fr->radius));
    return dvec3_normalise(dvec3_add(fr->centre, t), fr->centre);
}

double flora3i_row_edge(const Flora3Fields *fl, int j)
{
    const double jitter = flora3i_unit(flora3i_hash(fl->seed, FLORA3_SALT_FIELDS, 1u, (Uint64)(Uint32)j), 0) - 0.5;
    return ((double)j + 0.3 * jitter) * (double)fl->size;
}

void flora3i_column_span(const Flora3Fields *fl, int j, double *off, double *width)
{
    const Uint64 h = flora3i_hash(fl->seed, FLORA3_SALT_FIELDS, 2u, (Uint64)(Uint32)j);
    *width = (0.75 + 0.7 * flora3i_unit(h, 0)) * (double)fl->size;   /* each row its own: long plots and short */
    *off = flora3i_unit(h, 1) * *width;
}

double flora3i_column_edge(const Flora3Fields *fl, int i, int j)
{
    double off, width;
    flora3i_column_span(fl, j, &off, &width);
    const double jitter = flora3i_unit(flora3i_hash(fl->seed, FLORA3_SALT_FIELDS, 3u, ((Uint64)(Uint32)j << 32) | (Uint32)i), 0) - 0.5;
    return off + ((double)i + 0.35 * jitter) * width;
}

bool flora3_field_at(const Flora3Fields *fl, double radius, DVec3 dir, Flora3Field *out)
{
    if (fl->outer <= 0.0 || fl->size <= 0.0f || dvec3_dot(dir, fl->centre) <= 0.0) return false;
    const double d = dvec3_distance(dir, fl->centre) * radius;   /* the chord: the ground's distance, near enough */
    if (d < fl->inner || d > fl->outer) return false;
    Flora3FieldFrame fr;
    flora3i_field_frame(fl, radius, &fr);
    double x, z;
    flora3i_field_map(&fr, dir, &x, &z);
    int j = (int)SDL_floor(z / (double)fl->size);
    if (z < flora3i_row_edge(fl, j)) j--;
    else if (z >= flora3i_row_edge(fl, j + 1)) j++;
    double off, width;
    flora3i_column_span(fl, j, &off, &width);
    int i = (int)SDL_floor((x - off) / width);
    if (x < flora3i_column_edge(fl, i, j)) i--;
    else if (x >= flora3i_column_edge(fl, i + 1, j)) i++;
    const double hedge = SDL_min(SDL_min(z - flora3i_row_edge(fl, j), flora3i_row_edge(fl, j + 1) - z),
                                 SDL_min(x - flora3i_column_edge(fl, i, j), flora3i_column_edge(fl, i + 1, j) - x));
    const Uint64 h = flora3i_hash(fl->seed, FLORA3_SALT_FIELDS, 4u, ((Uint64)(Uint32)j << 32) | (Uint32)i);
    out->crop = (int)(flora3i_mix(h) % FLORA3_FIELD_CROPS);
    out->hedge = (float)SDL_max(hedge, 0.0);
    out->ring = (float)clamp01(SDL_min(d - fl->inner, fl->outer - d) / (double)fl->size);
    return true;
}

/* ---- The ground's colour ------------------------------------------------------------ */

void flora3_tint(const Flora3SurfaceRule *rule, const Flora3Fields *fields, DVec3 dir, Planet3Sample *s)
{
    if (s->height <= (float)SEA_EDGE) return;
    const Color a = s->albedo;
    const double green = clamp01(((double)a.g - (double)SDL_max(a.r, a.b) - 0.02) / 0.1);   /* only green land changes */
    if (green <= 0.0) return;
    Color c = mix(a, WOOD_FLOOR, wood_at(rule, dir) * 0.75 * green);
    Flora3Field fd;
    if (fields != NULL && flora3_field_at(fields, rule->surface->radius, dir, &fd)) {
        c = mix(c, flora3_crop_color(fd.crop), (double)fd.ring * green * 0.85);
        c = mix(c, HEDGE_LINE, (1.0 - (double)fd.hedge / 3.0) * 0.6 * (double)fd.ring * green);
    }
    s->albedo = c;
}

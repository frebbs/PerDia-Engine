/* =============================================================================
 * render3d/skin3d_animal.c: four-legged animals from a few numbers (see skin3d_figure.h)
 *
 * One plan for every species: a body tube from the rump to the chest, a
 * neck rising from its front, a head with a snout, ears and eyes, a tail,
 * and four legs of three bones each (the hind legs bent the other way at
 * the hock). A species is a row of numbers (Kind) for that plan, in metres
 * for an animal of the usual size; a Skin3Beast scales and varies it. The
 * same plan carries a dog, a cat, a horse and a deer; a game's own species
 * is a new row.
 * ============================================================================= */
#include "render3d/skin3d_figure.h"
#include "core/hash.h"

/* A species' plan, metres, radians. */
typedef struct Kind {
    float withers;                  /* the back's height */
    float length;                   /* from the hip joints to the shoulder joints */
    float girth, width;             /* the body's half height and half width */
    float neck_len, neck_angle, neck_r;   /* the neck: length, rise above level, radius */
    float head_len, head_r, head_drop;    /* the head: length, radius, how far it points below level */
    float snout_len, snout_r;
    float ear_len, ear_w;
    float tail_len, tail_r, tail_lift;    /* the tail: length, radius, its rise above level backwards */
    float leg_r;
    bool  hooves;                   /* hooves, else paws */
    bool  mane;                     /* a mane along the neck */
} Kind;

static const Kind KINDS[SKIN3_SPECIES_COUNT] = {
    /* dog   */ { 0.55f, 0.50f, 0.14f, 0.11f, 0.20f, 0.85f, 0.065f, 0.17f, 0.075f, 0.25f, 0.10f, 0.04f, 0.075f, 0.04f, 0.30f, 0.022f, 0.5f, 0.028f, false, false },
    /* cat   */ { 0.25f, 0.30f, 0.075f, 0.065f, 0.07f, 0.6f, 0.035f, 0.08f, 0.05f, 0.1f, 0.025f, 0.025f, 0.04f, 0.025f, 0.30f, 0.012f, 1.2f, 0.014f, false, false },
    /* horse */ { 1.55f, 0.95f, 0.32f, 0.24f, 0.75f, 0.9f, 0.13f, 0.50f, 0.11f, 1.0f, 0.22f, 0.075f, 0.12f, 0.05f, 0.75f, 0.06f, -1.0f, 0.05f, true, true },
    /* deer  */ { 1.00f, 0.62f, 0.19f, 0.13f, 0.45f, 1.05f, 0.07f, 0.24f, 0.07f, 0.6f, 0.10f, 0.04f, 0.13f, 0.05f, 0.12f, 0.03f, 0.3f, 0.028f, true, false },
};

/* An animal's measures: the kind scaled and varied, and its main points. */
typedef struct Body {
    Kind  k;
    float body_y, leg_h;              /* the body's middle above the ground; the legs' top joints */
    Vec3  neck, head, tail, tail_tip; /* joints */
    Vec3  neck_dir, head_dir, head_up, tail_dir;
    Vec3  leg[4][4];                  /* each leg's top joint, its two joints and its foot on the ground (FL, FR, HL, HR) */
} Body;

typedef struct Detail {
    int body, limb, rings, round;
    bool face;
} Detail;

static const Detail DETAILS[SKIN3_FIGURE_LODS] = { { 10, 6, 5, 8, true }, { 8, 5, 3, 6, true }, { 6, 4, 2, 4, false } };
static const Color WHITE = { 1.0f, 1.0f, 1.0f, 1.0f };
static const Color EYE   = { 0.03f, 0.03f, 0.03f, 1.0f };

static Skin3Beast kept(const Skin3Beast *in)
{
    Skin3Beast b = *in;
    if ((int)b.species < 0 || (int)b.species >= SKIN3_SPECIES_COUNT) b.species = SKIN3_DOG;
    b.size = SDL_clamp(b.size, 0.5f, 1.6f);
    b.build = SDL_clamp(b.build, 0.0f, 1.0f);
    b.legs = SDL_clamp(b.legs, 0.6f, 1.4f);
    b.ears = SDL_clamp(b.ears, 0.0f, 1.0f);
    return b;
}

static Body measure(const Skin3Beast *beast)
{
    Body m;
    SDL_memset(&m, 0, sizeof m);
    Kind k = KINDS[beast->species];
    const float s = beast->size, fat = 1.0f + 0.3f * (beast->build - 0.5f);
    float *lengths[] = { &k.withers, &k.length, &k.girth, &k.width, &k.neck_len, &k.neck_r, &k.head_len, &k.head_r,
                         &k.snout_len, &k.snout_r, &k.ear_len, &k.ear_w, &k.tail_len, &k.tail_r, &k.leg_r };
    for (size_t i = 0; i < sizeof lengths / sizeof lengths[0]; i++) *lengths[i] *= s;   /* every length, scaled */
    k.girth *= fat;
    k.width *= fat;
    k.leg_r *= 1.0f + 0.25f * (beast->build - 0.5f);
    m.k = k;
    m.body_y = (KINDS[beast->species].withers * s - k.girth) * beast->legs;
    m.leg_h = m.body_y - 0.2f * k.girth;
    const float half = 0.5f * k.length;
    m.neck_dir = vec3(0.0f, SDL_sinf(k.neck_angle), SDL_cosf(k.neck_angle));
    m.neck = vec3(0.0f, m.body_y + 0.45f * k.girth, half + 0.3f * k.girth);
    m.head = vec3_add(m.neck, vec3_scale(m.neck_dir, k.neck_len));
    m.head_dir = vec3(0.0f, -SDL_sinf(k.head_drop), SDL_cosf(k.head_drop));
    m.head_up = vec3(0.0f, SDL_cosf(k.head_drop), SDL_sinf(k.head_drop));
    m.tail_dir = vec3(0.0f, SDL_sinf(k.tail_lift), -SDL_cosf(k.tail_lift));
    m.tail = vec3(0.0f, m.body_y + 0.3f * k.girth, -half - 0.7f * k.girth);
    m.tail_tip = vec3_add(m.tail, vec3_scale(m.tail_dir, 0.5f * k.tail_len));
    const float l = m.leg_h;
    for (int g = 0; g < 4; g++) {
        const float x = (g % 2 == 0 ? 1.0f : -1.0f) * 0.55f * k.width;
        if (g < 2) {   /* a front leg: shoulder, elbow, wrist, the foot */
            m.leg[g][0] = vec3(x, l, half);
            m.leg[g][1] = vec3(x, 0.62f * l, half - 0.04f * l);
            m.leg[g][2] = vec3(x, 0.22f * l, half);
            m.leg[g][3] = vec3(x, 0.0f, half + 0.02f * l);
        } else {       /* a hind leg: hip, stifle forward, hock back, the foot */
            m.leg[g][0] = vec3(x, l, -half);
            m.leg[g][1] = vec3(x, 0.6f * l, -half + 0.12f * l);
            m.leg[g][2] = vec3(x, 0.3f * l, -half - 0.1f * l);
            m.leg[g][3] = vec3(x, 0.0f, -half - 0.05f * l);
        }
    }
    return m;
}

static void make_skeleton(const Body *m, Skin3Skeleton *skel)
{
    skin3_skeleton_clear(skel);
    const float half = 0.5f * m->k.length;
    (void)skin3_skeleton_add(skel, -1, vec3(0.0f, m->body_y, -half));                /* PELVIS */
    (void)skin3_skeleton_add(skel, SKIN3_BEAST_PELVIS, vec3(0.0f, m->body_y, half)); /* CHEST */
    (void)skin3_skeleton_add(skel, SKIN3_BEAST_CHEST, m->neck);                      /* NECK */
    (void)skin3_skeleton_add(skel, SKIN3_BEAST_NECK, m->head);                       /* HEAD */
    (void)skin3_skeleton_add(skel, SKIN3_BEAST_PELVIS, m->tail);                     /* TAIL */
    (void)skin3_skeleton_add(skel, SKIN3_BEAST_TAIL, m->tail_tip);                   /* TAIL_TIP */
    for (int g = 0; g < 4; g++) {
        const int upper = skin3_skeleton_add(skel, g < 2 ? SKIN3_BEAST_CHEST : SKIN3_BEAST_PELVIS, m->leg[g][0]);
        const int lower = skin3_skeleton_add(skel, upper, m->leg[g][1]);
        (void)skin3_skeleton_add(skel, lower, m->leg[g][2]);
    }
}

static void build_body(const Body *m, const Detail *dt, bool belly, Skin3Build *b)
{
    const Kind *k = &m->k;
    const float half = 0.5f * k->length, g = k->girth;
    /* Along the body: z, its share of the width and girth, and a lift (the belly tucked up a little). */
    const float zs[7] = { -half - 0.75f * g, -half - 0.45f * g, -half, 0.0f, half, half + 0.45f * g, half + 0.72f * g };
    const float sizes[7] = { 0.35f, 0.82f, 1.0f, 0.93f, 1.05f, 0.85f, 0.35f };
    const float lift[7] = { 0.1f, 0.05f, 0.0f, 0.06f, 0.0f, 0.05f, 0.1f };
    Skin3Ring r[7];
    for (int i = 0; i < 7; i++) {
        const float t = SDL_clamp((zs[i] + half) / SDL_max(k->length, 1e-3f), 0.0f, 1.0f);
        r[i] = skin3_ring(vec3(0.0f, m->body_y + lift[i] * g, zs[i]), vec3(0.0f, 0.0f, 1.0f), vec3(0.0f, 1.0f, 0.0f), k->width * sizes[i],
                          g * sizes[i], skin3_bind2(SKIN3_BEAST_PELVIS, SKIN3_BEAST_CHEST, t), SKIN3_PAINT_COAT);
        r[i].under_paint = belly ? SKIN3_PAINT_MARK : 0;
    }
    skin3_build_loft(b, r, 7, dt->body, true, true);
    /* The neck: from inside the chest to the head's joint. */
    const Vec3 base = vec3_sub(m->neck, vec3_scale(m->neck_dir, 0.5f * g));
    Skin3Ring n[3] = {
        skin3_ring(base, m->neck_dir, vec3(0, 1, 0), k->neck_r * 1.4f, k->neck_r * 1.7f, skin3_bind2(SKIN3_BEAST_CHEST, SKIN3_BEAST_NECK, 0.3f), SKIN3_PAINT_COAT),
        skin3_ring(vec3_lerp(m->neck, m->head, 0.45f), m->neck_dir, vec3(0, 1, 0), k->neck_r, k->neck_r * 1.25f, skin3_bind1(SKIN3_BEAST_NECK), SKIN3_PAINT_COAT),
        skin3_ring(m->head, m->neck_dir, vec3(0, 1, 0), k->neck_r * 0.85f, k->neck_r, skin3_bind2(SKIN3_BEAST_NECK, SKIN3_BEAST_HEAD, 0.5f), SKIN3_PAINT_COAT),
    };
    for (int i = 0; i < 3; i++) n[i].under_paint = belly ? SKIN3_PAINT_MARK : 0;
    skin3_build_loft(b, n, 3, dt->body, false, false);
    if (k->mane && dt->face) {   /* a mane: a thin crest along the top of the neck */
        const Vec3 up = vec3_normalise(vec3_cross(m->neck_dir, vec3(1.0f, 0.0f, 0.0f)), vec3(0, 1, 0));   /* square to the neck, upwards */
        Skin3Ring c[3];
        for (int i = 0; i < 3; i++) {
            const float t = 0.05f + 0.5f * (float)i;
            const Vec3 at = vec3_add(vec3_lerp(base, m->head, SDL_min(t, 1.0f)), vec3_scale(up, k->neck_r * (i == 0 ? 1.4f : 1.0f)));
            c[i] = skin3_ring(at, m->neck_dir, up, k->neck_r * 0.2f, k->neck_r * 0.35f,
                              i == 0 ? skin3_bind2(SKIN3_BEAST_CHEST, SKIN3_BEAST_NECK, 0.5f) : skin3_bind2(SKIN3_BEAST_NECK, SKIN3_BEAST_HEAD, 0.5f * (float)(i - 1)),
                              SKIN3_PAINT_MARK);
        }
        skin3_build_loft(b, c, 3, 4, true, true);
    }
}

static void build_head(const Body *m, const Detail *dt, const Skin3Beast *beast, Skin3Build *b)
{
    const Kind *k = &m->k;
    const Skin3Bind head = skin3_bind1(SKIN3_BEAST_HEAD);
    const float pi2 = 0.5f * SDL_PI_F;
    const Vec3 x = vec3(1.0f, 0.0f, 0.0f), dir = m->head_dir, up = m->head_up;
    skin3_build_blob(b, vec3_add(m->head, vec3_scale(dir, 0.3f * k->head_len)), vec3_scale(x, 0.85f * k->head_r), vec3_scale(up, k->head_r),
                     vec3_scale(dir, 0.5f * k->head_len), dt->rings, dt->round, -pi2, pi2, head, SKIN3_PAINT_COAT, WHITE);
    const Vec3 snout = vec3_add(vec3_add(m->head, vec3_scale(dir, 0.7f * k->head_len + 0.4f * k->snout_len)), vec3_scale(up, -0.25f * k->head_r));
    skin3_build_blob(b, snout, vec3_scale(x, k->snout_r), vec3_scale(up, 0.85f * k->snout_r), vec3_scale(dir, 0.6f * k->snout_len + k->snout_r * 0.5f),
                     SDL_max(dt->rings - 1, 2), dt->round, -pi2, pi2, head, SKIN3_PAINT_COAT, WHITE);
    const Vec3 nose = vec3_add(snout, vec3_scale(dir, 0.6f * k->snout_len + 0.4f * k->snout_r));
    skin3_build_blob(b, nose, vec3_scale(x, 0.45f * k->snout_r), vec3_scale(up, 0.35f * k->snout_r), vec3_scale(dir, 0.3f * k->snout_r),
                     2, SDL_max(dt->round - 2, 4), -pi2, pi2, head, SKIN3_PAINT_DARK, WHITE);
    for (int s = -1; s <= 1; s += 2) {
        if (dt->face) {   /* eyes */
            const Vec3 eye = vec3_add(vec3_add(m->head, vec3_scale(dir, 0.45f * k->head_len)), vec3_add(vec3_scale(up, 0.4f * k->head_r), vec3_scale(x, (float)s * 0.62f * k->head_r)));
            skin3_build_blob(b, eye, vec3_scale(x, 0.12f * k->head_r), vec3_scale(up, 0.13f * k->head_r), vec3_scale(dir, 0.13f * k->head_r), 2, 4, -pi2, pi2,
                             head, SKIN3_PAINT_OWN, EYE);
        }
        /* An ear: flat, standing up or hanging by the side (beast->ears between the two). */
        const Vec3 at = vec3_add(vec3_add(m->head, vec3_scale(up, 0.75f * k->head_r)), vec3_add(vec3_scale(x, (float)s * 0.5f * k->head_r), vec3_scale(dir, 0.05f * k->head_len)));
        const Vec3 stand = vec3_normalise(vec3_add(up, vec3_scale(x, (float)s * 0.3f)), up);
        const Vec3 hang = vec3_normalise(vec3_add(vec3_scale(up, -0.7f), vec3_scale(x, (float)s * 0.7f)), up);
        const Vec3 along = vec3_normalise(vec3_lerp(hang, stand, beast->ears), up);
        const Vec3 flat = vec3_normalise(vec3_cross(along, dir), x);
        skin3_build_blob(b, vec3_add(at, vec3_scale(along, 0.5f * k->ear_len)), vec3_scale(flat, 0.22f * k->ear_w), vec3_scale(along, 0.5f * k->ear_len),
                         vec3_scale(dir, k->ear_w), 2, SDL_max(dt->round - 2, 4), -pi2, pi2, head, SKIN3_PAINT_COAT, WHITE);
        if (beast->antlers) {   /* a beam up and back with one tine forward */
            const float r = 0.012f * beast->size;
            const Vec3 a0 = vec3_add(vec3_add(m->head, vec3_scale(up, 0.85f * k->head_r)), vec3_scale(x, (float)s * 0.3f * k->head_r));
            const Vec3 a1 = vec3_add(a0, vec3_scale(vec3((float)s * 0.10f, 0.16f, -0.06f), beast->size));
            const Vec3 a2 = vec3_add(a1, vec3_scale(vec3((float)s * 0.06f, 0.18f, 0.02f), beast->size));
            const Vec3 t1 = vec3_add(a1, vec3_scale(vec3((float)s * 0.02f, 0.10f, 0.10f), beast->size));
            const Skin3Ring beam[3] = { skin3_ring(a0, vec3_sub(a1, a0), dir, r * 1.4f, r * 1.4f, head, SKIN3_PAINT_ACCENT),
                                        skin3_ring(a1, vec3_sub(a2, a0), dir, r, r, head, SKIN3_PAINT_ACCENT),
                                        skin3_ring(a2, vec3_sub(a2, a1), dir, r * 0.4f, r * 0.4f, head, SKIN3_PAINT_ACCENT) };
            const Skin3Ring tine[2] = { skin3_ring(a1, vec3_sub(t1, a1), dir, r * 0.9f, r * 0.9f, head, SKIN3_PAINT_ACCENT),
                                        skin3_ring(t1, vec3_sub(t1, a1), dir, r * 0.35f, r * 0.35f, head, SKIN3_PAINT_ACCENT) };
            skin3_build_loft(b, beam, 3, 4, false, true);
            skin3_build_loft(b, tine, 2, 4, false, true);
        }
    }
}

static void build_tail(const Body *m, const Detail *dt, Skin3Build *b)
{
    const Kind *k = &m->k;
    const Vec3 end = vec3_add(m->tail, vec3_scale(m->tail_dir, k->tail_len));
    const float tip = k->mane ? 1.6f : 0.35f;   /* a horse's tail is hair: it widens */
    const int paint = k->mane ? SKIN3_PAINT_MARK : SKIN3_PAINT_COAT;
    const Skin3Ring r[4] = {
        skin3_ring(vec3_sub(m->tail, vec3_scale(m->tail_dir, 0.3f * k->girth)), m->tail_dir, vec3(0, 1, 0), k->tail_r * 1.3f, k->tail_r * 1.3f,
                   skin3_bind2(SKIN3_BEAST_PELVIS, SKIN3_BEAST_TAIL, 0.5f), paint),
        skin3_ring(vec3_lerp(m->tail, m->tail_tip, 0.5f), m->tail_dir, vec3(0, 1, 0), k->tail_r, k->tail_r, skin3_bind1(SKIN3_BEAST_TAIL), paint),
        skin3_ring(m->tail_tip, m->tail_dir, vec3(0, 1, 0), k->tail_r * (0.5f + 0.5f * tip), k->tail_r * 0.9f, skin3_bind2(SKIN3_BEAST_TAIL, SKIN3_BEAST_TAIL_TIP, 0.5f), paint),
        skin3_ring(end, m->tail_dir, vec3(0, 1, 0), k->tail_r * tip, k->tail_r * tip * 0.5f, skin3_bind1(SKIN3_BEAST_TAIL_TIP), paint),
    };
    skin3_build_loft(b, r, 4, dt->limb, false, true);
}

static void build_leg(const Body *m, const Detail *dt, int g, Skin3Build *b)
{
    const Kind *k = &m->k;
    const int upper = SKIN3_BEAST_FL_UPPER + 3 * g, lower = upper + 1, foot = upper + 2;
    const int body = g < 2 ? SKIN3_BEAST_CHEST : SKIN3_BEAST_PELVIS;
    const Vec3 *p = m->leg[g];
    const float top = g < 2 ? 1.7f : 2.1f;   /* a haunch is thicker than a shoulder */
    const Vec3 above = vec3_add(p[0], vec3(0.0f, 0.4f * k->girth, 0.0f));
    const Skin3Ring r[6] = {
        skin3_ring(above, vec3_sub(p[1], above), vec3(0, 0, 1), k->leg_r * top, k->leg_r * top * 1.3f, skin3_bind2(upper, body, 0.45f), SKIN3_PAINT_COAT),
        skin3_ring(vec3_lerp(p[0], p[1], 0.5f), vec3_sub(p[1], p[0]), vec3(0, 0, 1), k->leg_r * 1.3f, k->leg_r * 1.5f, skin3_bind1(upper), SKIN3_PAINT_COAT),
        skin3_ring(p[1], vec3_sub(p[2], p[0]), vec3(0, 0, 1), k->leg_r, k->leg_r * 1.1f, skin3_bind2(upper, lower, 0.5f), SKIN3_PAINT_COAT),
        skin3_ring(vec3_lerp(p[1], p[2], 0.5f), vec3_sub(p[2], p[1]), vec3(0, 0, 1), k->leg_r * 0.8f, k->leg_r * 0.85f, skin3_bind1(lower), SKIN3_PAINT_COAT),
        skin3_ring(p[2], vec3_sub(p[3], p[1]), vec3(0, 0, 1), k->leg_r * 0.8f, k->leg_r * 0.8f, skin3_bind2(lower, foot, 0.5f), SKIN3_PAINT_COAT),
        skin3_ring(vec3_lerp(p[2], p[3], 0.8f), vec3_sub(p[3], p[2]), vec3(0, 0, 1), k->leg_r * 0.72f, k->leg_r * 0.72f, skin3_bind1(foot), SKIN3_PAINT_COAT),
    };
    skin3_build_loft(b, r, 6, dt->limb, false, false);
    const float pi2 = 0.5f * SDL_PI_F;
    if (k->hooves) {
        skin3_build_blob(b, vec3_add(p[3], vec3(0.0f, 0.6f * k->leg_r, 0.15f * k->leg_r)), vec3(0.9f * k->leg_r, 0, 0), vec3(0, 0.75f * k->leg_r, 0),
                         vec3(0, 0, 1.0f * k->leg_r), 2, dt->limb, -pi2, pi2, skin3_bind1(foot), SKIN3_PAINT_DARK, WHITE);
    } else {
        skin3_build_blob(b, vec3_add(p[3], vec3(0.0f, 0.55f * k->leg_r, 0.6f * k->leg_r)), vec3(1.05f * k->leg_r, 0, 0), vec3(0, 0.6f * k->leg_r, 0),
                         vec3(0, 0, 1.5f * k->leg_r), 2, dt->limb, -pi2, pi2, skin3_bind1(foot), SKIN3_PAINT_COAT, WHITE);
    }
}

bool skin3_beast_build(const Skin3Beast *in, int lod, Skin3Skeleton *skel, Skin3Build *b)
{
    const Skin3Beast beast = kept(in);
    const Detail *dt = &DETAILS[SDL_clamp(lod, 0, SKIN3_FIGURE_LODS - 1)];
    const Body m = measure(&beast);
    make_skeleton(&m, skel);
    build_body(&m, dt, beast.species != SKIN3_HORSE, b);
    build_head(&m, dt, &beast, b);
    build_tail(&m, dt, b);
    for (int g = 0; g < 4; g++) build_leg(&m, dt, g, b);
    return !b->full;
}

float skin3_beast_height(const Skin3Beast *in)
{
    const Skin3Beast beast = kept(in);
    const Body m = measure(&beast);
    return m.body_y + m.k.girth;
}

/* ---- Animals and coats from a seed ----------------------------------------------------- */

static float rnd(Uint64 seed, int salt)
{
    return hash_lattice01(seed, salt, 0xBEA57, 0);
}

Skin3Beast skin3_beast_default(Skin3Species species)
{
    Skin3Beast b = { species, 1.0f, 0.5f, 1.0f, 1.0f, false };
    if (species == SKIN3_DOG) b.ears = 0.6f;
    return kept(&b);
}

Skin3Beast skin3_beast_random(Skin3Species species, Uint64 seed)
{
    Skin3Beast b = skin3_beast_default(species);
    const bool dog = b.species == SKIN3_DOG;
    b.size = dog ? 0.55f + 0.8f * rnd(seed, 1) : 0.82f + 0.36f * rnd(seed, 1);
    b.build = rnd(seed, 2);
    b.legs = dog ? 0.7f + 0.5f * rnd(seed, 3) : 0.9f + 0.2f * rnd(seed, 3);
    b.ears = dog ? rnd(seed, 4) : 1.0f;
    b.antlers = b.species == SKIN3_DEER && rnd(seed, 5) < 0.5f;
    return kept(&b);
}

/* Coats: a colour and its markings, per species. */
typedef struct Coat {
    Color coat, mark;
} Coat;

static const Coat DOG_COATS[] = {
    { { 0.06f, 0.05f, 0.05f, 1 }, { 0.55f, 0.38f, 0.22f, 1 } }, { { 0.35f, 0.20f, 0.10f, 1 }, { 0.90f, 0.86f, 0.80f, 1 } },
    { { 0.78f, 0.55f, 0.28f, 1 }, { 0.92f, 0.82f, 0.62f, 1 } }, { { 0.90f, 0.88f, 0.83f, 1 }, { 0.90f, 0.88f, 0.83f, 1 } },
    { { 0.45f, 0.45f, 0.47f, 1 }, { 0.85f, 0.85f, 0.85f, 1 } }, { { 0.60f, 0.42f, 0.25f, 1 }, { 0.20f, 0.14f, 0.10f, 1 } },
};
static const Coat CAT_COATS[] = {
    { { 0.85f, 0.50f, 0.20f, 1 }, { 0.95f, 0.85f, 0.70f, 1 } }, { { 0.50f, 0.50f, 0.52f, 1 }, { 0.90f, 0.90f, 0.90f, 1 } },
    { { 0.06f, 0.06f, 0.06f, 1 }, { 0.92f, 0.92f, 0.92f, 1 } }, { { 0.92f, 0.90f, 0.86f, 1 }, { 0.92f, 0.90f, 0.86f, 1 } },
    { { 0.45f, 0.33f, 0.20f, 1 }, { 0.75f, 0.65f, 0.50f, 1 } },
};
static const Coat HORSE_COATS[] = {
    { { 0.45f, 0.22f, 0.10f, 1 }, { 0.05f, 0.04f, 0.04f, 1 } }, { { 0.55f, 0.27f, 0.12f, 1 }, { 0.62f, 0.35f, 0.18f, 1 } },
    { { 0.07f, 0.06f, 0.06f, 1 }, { 0.05f, 0.04f, 0.04f, 1 } }, { { 0.70f, 0.70f, 0.70f, 1 }, { 0.40f, 0.40f, 0.42f, 1 } },
    { { 0.90f, 0.88f, 0.85f, 1 }, { 0.75f, 0.74f, 0.72f, 1 } }, { { 0.85f, 0.68f, 0.40f, 1 }, { 0.95f, 0.92f, 0.85f, 1 } },
};
static const Coat DEER_COATS[] = {
    { { 0.50f, 0.35f, 0.22f, 1 }, { 0.92f, 0.90f, 0.85f, 1 } }, { { 0.56f, 0.40f, 0.25f, 1 }, { 0.90f, 0.86f, 0.78f, 1 } },
    { { 0.44f, 0.30f, 0.18f, 1 }, { 0.88f, 0.84f, 0.76f, 1 } },
};

Skin3Palette skin3_beast_palette(Skin3Species species, Uint64 seed)
{
    const Coat *table = DOG_COATS;
    int count = (int)(sizeof DOG_COATS / sizeof DOG_COATS[0]);
    if (species == SKIN3_CAT) { table = CAT_COATS; count = (int)(sizeof CAT_COATS / sizeof CAT_COATS[0]); }
    if (species == SKIN3_HORSE) { table = HORSE_COATS; count = (int)(sizeof HORSE_COATS / sizeof HORSE_COATS[0]); }
    if (species == SKIN3_DEER) { table = DEER_COATS; count = (int)(sizeof DEER_COATS / sizeof DEER_COATS[0]); }
    const Coat c = table[SDL_min((int)(rnd(seed, 10) * (float)count), count - 1)];
    const float k = 0.9f + 0.2f * rnd(seed, 11);
    Skin3Palette p;
    for (int i = 0; i < SKIN3_PAINTS; i++) p.paint[i] = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    p.paint[SKIN3_PAINT_COAT] = (Color){ SDL_min(c.coat.r * k, 1.0f), SDL_min(c.coat.g * k, 1.0f), SDL_min(c.coat.b * k, 1.0f), 1.0f };
    p.paint[SKIN3_PAINT_MARK] = c.mark;
    p.paint[SKIN3_PAINT_ACCENT] = (Color){ 0.75f, 0.68f, 0.55f, 1.0f };   /* antler */
    p.paint[SKIN3_PAINT_DARK] = (Color){ 0.06f, 0.05f, 0.05f, 1.0f };
    return p;
}

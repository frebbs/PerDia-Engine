/* =============================================================================
 * render3d/skin3d_human.c: a person from a few numbers (see skin3d_figure.h)
 *
 * measure() turns a Skin3Body into lengths (where the joints are, how wide
 * each part is), every one a share of the height, so a child, a grown-up and
 * an old person come from the same few lines; the skeleton's joints are
 * those points; the mesh is lofts (the torso, the neck, each limb) and blobs
 * (the head, hands, shoes, hair), each ring bound to the bones it lies
 * between. Seams that should be crisp (a belt, a sleeve's end, a trouser
 * hem) are two rings at the same place with different paints.
 * ============================================================================= */
#include "render3d/skin3d_figure.h"
#include "core/hash.h"

/* A person's measures, metres. Arrays of two: [0] the left (+x), [1] the right. */
typedef struct Measures {
    float h, head, head_y, chin, shoulder_y, chest_y, waist_y, belt_y, hip_y, knee_y, ankle_y;
    float shoulder_half, chest_half, waist_half, hip_half;
    float chest_depth, waist_depth, hip_depth, bust, rump;
    float neck_r, arm_r, forearm_r, wrist_r, thigh_r, knee_r, calf_r, ankle_r;
    float shoulder_x, hip_x, hand;
    Vec3  shoulder[2], elbow[2], wrist[2];
} Measures;

/* How much detail each level has. */
typedef struct Detail {
    int  torso, limb, rings, round;   /* points round the torso and a limb; a blob's bands and points round */
    bool face, belt;                  /* eyes and a nose; a belt band */
} Detail;

static const Detail DETAILS[SKIN3_FIGURE_LODS] = {
    { 12, 8, 6, 10, true, true }, { 8, 6, 4, 8, true, true }, { 6, 4, 3, 5, false, false },
};
static const Color WHITE = { 1.0f, 1.0f, 1.0f, 1.0f };
static const Color EYE   = { 0.05f, 0.04f, 0.04f, 1.0f };
static const float SKIRT_HIP_FOLLOW = 0.3f;    /* the share of a thigh's swing a skirt takes at the hips ... */
static const float SKIRT_HEM_FOLLOW = 0.92f;   /* ... and at its hem */
static const float SKIRT_THIGH      = 0.4f;   /* the top of a thigh under a skirt: this share of its width */
static const float SKIRT_SHARED     = 0.2f;    /* the middle strip both thighs share, a share of the hips' half width */


static Skin3Body kept(const Skin3Body *in)
{
    Skin3Body b = *in;
    b.height = SDL_clamp(b.height, 0.9f, 2.2f);
    b.build = SDL_clamp(b.build, 0.0f, 1.0f);
    b.sex = SDL_clamp(b.sex, 0.0f, 1.0f);
    b.age = SDL_clamp(b.age, 0.0f, 1.0f);
    if ((int)b.hair < 0 || (int)b.hair >= SKIN3_HAIR_COUNT) b.hair = SKIN3_HAIR_SHORT;
    return b;
}

static Measures measure(const Skin3Body *body)
{
    Measures m;
    SDL_memset(&m, 0, sizeof m);
    const float h = body->height, b = body->build, f = body->sex, male = 1.0f - f;
    const float child = SDL_clamp(1.0f - body->age / 0.3f, 0.0f, 1.0f);   /* 1 a small child, 0 grown */
    m.h = h;
    m.head = h * (0.13f + 0.065f * child);
    m.head_y = h - 0.5f * m.head;
    m.chin = h - m.head;
    m.shoulder_y = m.chin - 0.3f * m.head;
    m.hip_y = h * (0.505f - 0.07f * child);
    m.knee_y = m.hip_y * 0.52f;
    m.ankle_y = h * 0.045f;
    m.belt_y = lerpf(m.hip_y, m.shoulder_y, 0.2f);
    m.waist_y = lerpf(m.hip_y, m.shoulder_y, 0.42f);
    m.chest_y = lerpf(m.hip_y, m.shoulder_y, 0.74f);
    m.shoulder_half = h * (0.108f + 0.024f * male) * (1.0f + 0.12f * b) * (1.0f - 0.08f * child);
    m.chest_half = m.shoulder_half * 0.84f;
    m.waist_half = h * (0.064f + 0.012f * male) * (1.0f + 0.55f * b);
    m.hip_half = h * (0.084f + 0.018f * f) * (1.0f + 0.3f * b);
    m.chest_depth = h * 0.056f * (1.0f + 0.35f * b);
    m.bust = f * h * 0.024f * (1.0f - child) * (1.0f + 0.4f * b);
    m.waist_depth = h * 0.05f * (1.0f + 0.75f * b);
    m.hip_depth = h * 0.058f * (1.0f + 0.3f * b);
    m.rump = f * h * 0.008f;
    m.neck_r = h * 0.031f * (1.0f + 0.3f * b) * (1.0f - 0.1f * f);
    m.arm_r = h * 0.024f * (1.0f + 0.45f * b);
    m.forearm_r = h * 0.019f * (1.0f + 0.35f * b);
    m.wrist_r = h * 0.0135f;
    m.thigh_r = h * (0.049f + 0.006f * f) * (1.0f + 0.35f * b);
    m.knee_r = h * 0.03f * (1.0f + 0.2f * b);
    m.calf_r = h * 0.032f * (1.0f + 0.3f * b);
    m.ankle_r = h * 0.018f;
    m.shoulder_x = m.shoulder_half - 0.8f * m.arm_r;
    m.hip_x = m.hip_half * 0.55f;
    m.hand = h * 0.1f;
    for (int s = 0; s < 2; s++) {
        const float side = s == 0 ? 1.0f : -1.0f;
        m.shoulder[s] = vec3(side * m.shoulder_x, m.shoulder_y - 0.4f * m.arm_r, 0.0f);
        m.elbow[s] = vec3(side * (m.shoulder_x + 0.014f * h), m.shoulder[s].y - 0.172f * h, -0.006f * h);
        m.wrist[s] = vec3(side * (m.shoulder_x + 0.024f * h), m.elbow[s].y - 0.148f * h, 0.004f * h);
    }
    return m;
}

static void make_skeleton(const Measures *m, Skin3Skeleton *skel)
{
    skin3_skeleton_clear(skel);
    (void)skin3_skeleton_add(skel, -1, vec3(0.0f, m->hip_y, 0.0f));                         /* HIPS */
    (void)skin3_skeleton_add(skel, SKIN3_HUMAN_HIPS, vec3(0.0f, m->waist_y, 0.0f));         /* SPINE */
    (void)skin3_skeleton_add(skel, SKIN3_HUMAN_SPINE, vec3(0.0f, m->chest_y, 0.0f));        /* CHEST */
    (void)skin3_skeleton_add(skel, SKIN3_HUMAN_CHEST, vec3(0.0f, m->shoulder_y, 0.0f));     /* NECK */
    (void)skin3_skeleton_add(skel, SKIN3_HUMAN_NECK, vec3(0.0f, m->chin + 0.12f * m->head, 0.0f));   /* HEAD */
    for (int s = 0; s < 2; s++) {   /* the arms: left, then right (the bones' order in the enum) */
        const int arm = skin3_skeleton_add(skel, SKIN3_HUMAN_CHEST, m->shoulder[s]);
        const int fore = skin3_skeleton_add(skel, arm, m->elbow[s]);
        (void)skin3_skeleton_add(skel, fore, m->wrist[s]);
    }
    for (int s = 0; s < 2; s++) {   /* the legs */
        const float x = s == 0 ? m->hip_x : -m->hip_x;
        const int thigh = skin3_skeleton_add(skel, SKIN3_HUMAN_HIPS, vec3(x, m->hip_y, 0.0f));
        const int shin = skin3_skeleton_add(skel, thigh, vec3(x, m->knee_y, 0.005f * m->h));
        (void)skin3_skeleton_add(skel, shin, vec3(x, m->ankle_y, -0.006f * m->h));
    }
}

/* A torso ring at height 'y': half 'w' across, 'dz' deep, its middle moved 'z' forward. */
static Skin3Ring torso_ring(float y, float w, float dz, float z, Skin3Bind bind, int paint)
{
    return skin3_ring(vec3(0.0f, y, z), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 0.0f, 1.0f), w, dz, bind, paint);
}

static void build_torso(const Measures *m, const Detail *dt, Skin3Build *b)
{
    const Skin3Bind hips = skin3_bind1(SKIN3_HUMAN_HIPS), chest = skin3_bind1(SKIN3_HUMAN_CHEST);
    const Skin3Bind belt = skin3_bind2(SKIN3_HUMAN_HIPS, SKIN3_HUMAN_SPINE, 0.25f);
    const float bw = lerpf(m->hip_half, m->waist_half, 0.6f), bd = lerpf(m->hip_depth, m->waist_depth, 0.6f);
    const float band = 0.014f * m->h;
    Skin3Ring r[13];
    int n = 0;
    r[n++] = torso_ring(m->hip_y - 0.045f * m->h, m->hip_half * 0.6f, m->hip_depth * 0.7f, 0.0f, hips, SKIN3_PAINT_BOTTOM);
    r[n++] = torso_ring(m->hip_y, m->hip_half, m->hip_depth, -m->rump, hips, SKIN3_PAINT_BOTTOM);
    r[n++] = torso_ring(m->belt_y, bw, bd, 0.0f, belt, SKIN3_PAINT_BOTTOM);
    if (dt->belt) {   /* a belt: a band of its own paint between two crisp seams */
        r[n++] = torso_ring(m->belt_y, bw * 1.01f, bd * 1.01f, 0.0f, belt, SKIN3_PAINT_ACCENT);
        r[n++] = torso_ring(m->belt_y + band, bw * 1.01f, bd * 1.01f, 0.0f, belt, SKIN3_PAINT_ACCENT);
        r[n++] = torso_ring(m->belt_y + band, bw, bd, 0.0f, belt, SKIN3_PAINT_TOP);
    } else {
        r[n++] = torso_ring(m->belt_y, bw, bd, 0.0f, belt, SKIN3_PAINT_TOP);
    }
    r[n++] = torso_ring(m->waist_y, m->waist_half, m->waist_depth, 0.0f, skin3_bind2(SKIN3_HUMAN_SPINE, SKIN3_HUMAN_HIPS, 0.2f), SKIN3_PAINT_TOP);
    r[n++] = torso_ring(m->chest_y, m->chest_half, m->chest_depth + 0.5f * m->bust, 0.5f * m->bust,
                        skin3_bind2(SKIN3_HUMAN_SPINE, SKIN3_HUMAN_CHEST, 0.6f), SKIN3_PAINT_TOP);
    r[n++] = torso_ring(lerpf(m->chest_y, m->shoulder_y, 0.55f), m->shoulder_half * 0.96f, m->chest_depth * 0.9f, 0.2f * m->bust,
                        chest, SKIN3_PAINT_TOP);
    r[n++] = torso_ring(m->shoulder_y - 0.005f * m->h, m->shoulder_half * 0.8f, m->chest_depth * 0.68f, 0.0f, chest, SKIN3_PAINT_TOP);
    r[n++] = torso_ring(m->shoulder_y + 0.004f * m->h, m->shoulder_half * 0.5f, m->chest_depth * 0.5f, 0.0f, chest, SKIN3_PAINT_TOP);   /* the slope to the neck */
    r[n++] = torso_ring(m->shoulder_y + 0.012f * m->h, m->neck_r * 1.3f, m->neck_r * 1.2f, 0.0f,
                        skin3_bind2(SKIN3_HUMAN_CHEST, SKIN3_HUMAN_NECK, 0.3f), SKIN3_PAINT_TOP);
    skin3_build_loft(b, r, n, dt->torso, true, false);
    /* The neck, skin, from inside the collar up into the head. */
    const Skin3Ring neck[3] = {
        torso_ring(m->shoulder_y - 0.01f * m->h, m->neck_r, m->neck_r, 0.0f, skin3_bind2(SKIN3_HUMAN_CHEST, SKIN3_HUMAN_NECK, 0.5f), SKIN3_PAINT_SKIN),
        torso_ring(lerpf(m->shoulder_y, m->chin, 0.5f), m->neck_r * 0.95f, m->neck_r * 0.95f, 0.0f, skin3_bind1(SKIN3_HUMAN_NECK), SKIN3_PAINT_SKIN),
        torso_ring(m->chin + 0.2f * m->head, m->neck_r * 0.9f, m->neck_r * 0.9f, 0.01f * m->h, skin3_bind2(SKIN3_HUMAN_NECK, SKIN3_HUMAN_HEAD, 0.6f), SKIN3_PAINT_SKIN),
    };
    skin3_build_loft(b, neck, 3, dt->limb, false, false);
}

/* A limb ring at 'p' along 'axis' (front: +z), round, radius 'r'. */
static Skin3Ring limb_ring(Vec3 p, Vec3 axis, float r, Skin3Bind bind, int paint)
{
    return skin3_ring(p, axis, vec3(0.0f, 0.0f, 1.0f), r, r, bind, paint);
}

static void build_arm(const Measures *m, const Detail *dt, const Skin3Body *body, int s, Skin3Build *b)
{
    const int arm = s == 0 ? SKIN3_HUMAN_L_ARM : SKIN3_HUMAN_R_ARM, fore = arm + 1, hand = arm + 2;
    const Vec3 sh = m->shoulder[s], el = m->elbow[s], wr = m->wrist[s];
    const Vec3 up_axis = vec3_sub(el, sh), lo_axis = vec3_sub(wr, el);
    const int lower = body->long_sleeves ? SKIN3_PAINT_TOP : SKIN3_PAINT_SKIN;
    Skin3Ring r[9];
    int n = 0;
    r[n++] = limb_ring(vec3_add(sh, vec3(-0.3f * (sh.x > 0.0f ? 1.0f : -1.0f) * m->arm_r, 0.1f * m->arm_r, 0.0f)), up_axis, m->arm_r * 0.95f,
                       skin3_bind2(arm, SKIN3_HUMAN_CHEST, 0.35f), SKIN3_PAINT_TOP);
    r[n++] = limb_ring(vec3_lerp(sh, el, 0.35f), up_axis, m->arm_r, skin3_bind1(arm), SKIN3_PAINT_TOP);
    if (!body->long_sleeves) {   /* a short sleeve: its hem, then bare arm */
        r[n++] = limb_ring(vec3_lerp(sh, el, 0.55f), up_axis, m->arm_r * 1.05f, skin3_bind1(arm), SKIN3_PAINT_TOP);
        r[n++] = limb_ring(vec3_lerp(sh, el, 0.55f), up_axis, m->arm_r * 0.92f, skin3_bind1(arm), SKIN3_PAINT_SKIN);
    }
    r[n++] = limb_ring(el, lo_axis, m->forearm_r * 1.05f, skin3_bind2(arm, fore, 0.5f), lower);
    r[n++] = limb_ring(vec3_lerp(el, wr, 0.35f), lo_axis, m->forearm_r, skin3_bind1(fore), lower);
    if (body->long_sleeves) {   /* the cuff, then the bare wrist */
        r[n++] = limb_ring(vec3_lerp(el, wr, 0.92f), lo_axis, m->wrist_r * 1.25f, skin3_bind1(fore), SKIN3_PAINT_TOP);
        r[n++] = limb_ring(vec3_lerp(el, wr, 0.92f), lo_axis, m->wrist_r, skin3_bind1(fore), SKIN3_PAINT_SKIN);
    }
    r[n++] = limb_ring(wr, lo_axis, m->wrist_r, skin3_bind2(fore, hand, 0.4f), SKIN3_PAINT_SKIN);
    skin3_build_loft(b, r, n, dt->limb, false, true);
    /* The hand: flat, its palm towards the body. */
    const Vec3 down = vec3_normalise(lo_axis, vec3(0.0f, -1.0f, 0.0f));
    skin3_build_blob(b, vec3_add(wr, vec3_scale(down, 0.36f * m->hand)), vec3(0.012f * m->h, 0.0f, 0.0f), vec3_scale(down, -0.42f * m->hand),
                     vec3(0.0f, 0.0f, 0.024f * m->h), SDL_max(dt->rings - 2, 2), dt->round, -0.5f * SDL_PI_F, 0.5f * SDL_PI_F,
                     skin3_bind1(hand), SKIN3_PAINT_SKIN, WHITE);
}

static void build_leg(const Measures *m, const Detail *dt, const Skin3Body *body, int s, Skin3Build *b)
{
    const int thigh = s == 0 ? SKIN3_HUMAN_L_THIGH : SKIN3_HUMAN_R_THIGH, shin = thigh + 1, foot = thigh + 2;
    const float x = s == 0 ? m->hip_x : -m->hip_x;
    const Vec3 hip = vec3(x, m->hip_y + 0.01f * m->h, 0.0f), knee = vec3(x, m->knee_y, 0.005f * m->h);
    const Vec3 ankle = vec3(x, m->ankle_y, -0.006f * m->h);
    const Vec3 up_axis = vec3_sub(knee, hip), lo_axis = vec3_sub(ankle, knee);
    const int paint = body->skirt ? SKIN3_PAINT_SKIN : SKIN3_PAINT_BOTTOM;
    /* Under a skirt the top of the thigh is drawn SLIMMER than it is: the
     * cloth lies close to the hips there, and a thigh of its true width,
     * swinging, came through it as patches of skin. Nobody sees the leg up
     * there; from the hem down it is its own width. */
    const float under = body->skirt ? SKIRT_THIGH : 1.0f;
    const Skin3Ring r[6] = {
        limb_ring(hip, up_axis, m->thigh_r * 1.05f * under, skin3_bind2(thigh, SKIN3_HUMAN_HIPS, 0.4f), paint),
        limb_ring(vec3_lerp(hip, knee, 0.3f), up_axis, m->thigh_r * (0.3f + 0.7f * under), skin3_bind1(thigh), paint),
        limb_ring(knee, lo_axis, m->knee_r * 1.08f, skin3_bind2(thigh, shin, 0.5f), paint),
        limb_ring(vec3_add(vec3_lerp(knee, ankle, 0.3f), vec3(0.0f, 0.0f, -0.006f * m->h)), lo_axis, m->calf_r, skin3_bind1(shin), paint),
        limb_ring(vec3_lerp(knee, ankle, 0.85f), lo_axis, m->ankle_r * (body->skirt ? 1.0f : 1.35f), skin3_bind1(shin), paint),
        limb_ring(ankle, lo_axis, m->ankle_r, skin3_bind2(shin, foot, 0.4f), SKIN3_PAINT_SKIN),
    };
    skin3_build_loft(b, r, 6, dt->limb, false, false);
    /* The shoe, a rounded wedge from the heel to the toes. */
    const float width = 0.022f * m->h * (1.0f + 0.2f * body->build);
    skin3_build_blob(b, vec3(x, 0.028f * m->h, 0.03f * m->h), vec3(width, 0.0f, 0.0f), vec3(0.0f, 0.03f * m->h, 0.0f),
                     vec3(0.0f, 0.0f, 0.062f * m->h), SDL_max(dt->rings - 2, 2), dt->round, -0.5f * SDL_PI_F, 0.5f * SDL_PI_F,
                     skin3_bind1(foot), SKIN3_PAINT_SHOES, WHITE);
}

/* How a skirt's point 'v' follows the legs: 'share' of it the thighs', the
 * rest the hips'. Which thigh goes by where the point is across the body:
 * all the left one's out at the left hip, all the right one's at the right,
 * and shared between them across the middle ('half' is where a hip is), so
 * the cloth between two striding legs hangs between them like a tent. */
static void skirt_follow(Skin3Vertex *v, float share, float half)
{
    const float left = SDL_clamp(0.5f + 0.5f * v->x / SDL_max(half, 1e-4f), 0.0f, 1.0f);   /* +x is the figure's left */
    const int bones[3] = { SKIN3_HUMAN_HIPS, SKIN3_HUMAN_L_THIGH, SKIN3_HUMAN_R_THIGH };
    const float shares[3] = { 1.0f - share, share * left, share * (1.0f - left) };
    skin3_vertex_weights(v, bones, shares, 3);
}

/* The skirt: a loft from the belt flaring to above the knees. The cloth
 * FOLLOWS THE LEGS (skirt_follow): hardly at the hips, nearly all the way
 * at the hem, which is wider than the thighs, so a striding or sitting leg
 * carries its side of the skirt with it and stays inside. (Each hem vertex
 * followed its thigh by half once: a long stride put the knee through.) */
static void build_skirt(const Measures *m, const Detail *dt, Skin3Build *b)
{
    const Skin3Bind hips = skin3_bind1(SKIN3_HUMAN_HIPS);
    const float hem_y = m->knee_y + 0.05f * m->h;
    const Skin3Ring r[3] = {
        torso_ring(m->belt_y, lerpf(m->hip_half, m->waist_half, 0.6f) * 1.04f, lerpf(m->hip_depth, m->waist_depth, 0.6f) * 1.05f, 0.0f, hips, SKIN3_PAINT_BOTTOM),
        torso_ring(m->hip_y, m->hip_half * 1.07f, m->hip_depth * 1.1f, -m->rump, hips, SKIN3_PAINT_BOTTOM),
        torso_ring(hem_y, m->hip_half * 1.32f, m->hip_depth * 1.45f, 0.0f, hips, SKIN3_PAINT_BOTTOM),
    };
    const Uint32 first = b->vertex_count;
    skin3_build_loft(b, r, 3, dt->torso, false, false);
    if (b->full) return;
    const Uint32 round = (Uint32)dt->torso;   /* vertices a ring */
    for (Uint32 i = 0; i < round; i++) {
        skirt_follow(&b->vertices[first + round + i], SKIRT_HIP_FOLLOW, m->hip_half * SKIRT_SHARED);
        skirt_follow(&b->vertices[first + 2u * round + i], SKIRT_HEM_FOLLOW, m->hip_half * SKIRT_SHARED);
    }
}

static void build_head(const Measures *m, const Detail *dt, const Skin3Body *body, Skin3Build *b)
{
    const float hd = m->head, pi2 = 0.5f * SDL_PI_F;
    const Skin3Bind head = skin3_bind1(SKIN3_HUMAN_HEAD);
    const Vec3 c = vec3(0.0f, m->head_y, 0.004f * m->h);
    skin3_build_blob(b, c, vec3(0.38f * hd, 0.0f, 0.0f), vec3(0.0f, 0.52f * hd, 0.0f), vec3(0.0f, 0.0f, 0.46f * hd),
                     dt->rings, dt->round, -pi2, pi2, head, SKIN3_PAINT_SKIN, WHITE);
    if (dt->face) {
        for (int s = -1; s <= 1; s += 2) {
            skin3_build_blob(b, vec3_add(c, vec3((float)s * 0.16f * hd, 0.06f * hd, 0.41f * hd)), vec3(0.04f * hd, 0, 0), vec3(0, 0.035f * hd, 0),
                             vec3(0, 0, 0.035f * hd), 2, 5, -pi2, pi2, head, SKIN3_PAINT_OWN, EYE);
        }
        skin3_build_blob(b, vec3_add(c, vec3(0.0f, -0.07f * hd, 0.45f * hd)), vec3(0.05f * hd, 0, 0), vec3(0, 0.09f * hd, 0),
                         vec3(0, 0, 0.06f * hd), 2, 5, -pi2, pi2, head, SKIN3_PAINT_SKIN, WHITE);
    }
    if (body->hair == SKIN3_HAIR_NONE) return;
    /* Hair: a dome tipped back, so it starts high on the forehead and low at the nape. */
    const float tip = 0.5f;
    const Vec3 up = vec3(0.0f, SDL_cosf(tip) * 0.55f * hd, -SDL_sinf(tip) * 0.55f * hd);
    const Vec3 front = vec3(0.0f, SDL_sinf(tip) * 0.5f * hd, SDL_cosf(tip) * 0.5f * hd);
    skin3_build_blob(b, vec3_add(c, vec3(0.0f, 0.03f * hd, -0.03f * hd)), vec3(0.42f * hd, 0, 0), up, front, SDL_max(dt->rings - 2, 2), dt->round,
                     0.0f, pi2, head, SKIN3_PAINT_HAIR, WHITE);
    if (body->hair == SKIN3_HAIR_LONG) {
        skin3_build_blob(b, vec3(0.0f, m->chin + 0.05f * hd, -0.3f * hd), vec3(0.4f * hd, 0, 0), vec3(0, 0.55f * hd, 0), vec3(0, 0, 0.15f * hd),
                         SDL_max(dt->rings - 2, 2), dt->round, -pi2, pi2, skin3_bind2(SKIN3_HUMAN_HEAD, SKIN3_HUMAN_NECK, 0.3f), SKIN3_PAINT_HAIR, WHITE);
    } else if (body->hair == SKIN3_HAIR_BUN) {
        skin3_build_blob(b, vec3_add(c, vec3(0.0f, 0.3f * hd, -0.42f * hd)), vec3(0.16f * hd, 0, 0), vec3(0, 0.15f * hd, 0), vec3(0, 0, 0.15f * hd),
                         2, SDL_max(dt->round - 2, 4), -pi2, pi2, head, SKIN3_PAINT_HAIR, WHITE);
    }
}

bool skin3_human_build(const Skin3Body *in, int lod, Skin3Skeleton *skel, Skin3Build *b)
{
    const Skin3Body body = kept(in);
    const Detail *dt = &DETAILS[SDL_clamp(lod, 0, SKIN3_FIGURE_LODS - 1)];
    const Measures m = measure(&body);
    make_skeleton(&m, skel);
    build_torso(&m, dt, b);
    if (body.skirt) build_skirt(&m, dt, b);
    for (int s = 0; s < 2; s++) {
        build_arm(&m, dt, &body, s, b);
        build_leg(&m, dt, &body, s, b);
    }
    build_head(&m, dt, &body, b);
    return !b->full;
}

/* ---- Shapes and colours from a seed ------------------------------------------------- */

/* A number 0 .. 1 for 'seed' and 'salt'. */
static float rnd(Uint64 seed, int salt)
{
    return hash_lattice01(seed, salt, 0x5EED, 0);
}

Skin3Body skin3_body_random(Uint64 seed)
{
    Skin3Body b;
    SDL_memset(&b, 0, sizeof b);
    const float kind = rnd(seed, 1);
    b.age = kind < 0.14f ? 0.02f + 0.26f * rnd(seed, 2) : kind < 0.86f ? 0.3f + 0.36f * rnd(seed, 2) : 0.68f + 0.3f * rnd(seed, 2);
    const bool female = rnd(seed, 3) < 0.5f;
    b.sex = female ? 0.9f + 0.1f * rnd(seed, 4) : 0.1f * rnd(seed, 4);
    const float spread = rnd(seed, 5) + rnd(seed, 6) - 1.0f;   /* -1 .. 1, most near 0 */
    if (b.age < 0.3f) b.height = 0.95f + 0.6f * (b.age / 0.3f) + 0.05f * spread;
    else b.height = (female ? 1.64f : 1.77f) + 0.12f * spread - (b.age > 0.68f ? 0.04f : 0.0f);
    b.build = SDL_clamp(0.5f * (rnd(seed, 7) + rnd(seed, 8)) + (b.age > 0.5f ? 0.12f : 0.0f) - (b.age < 0.3f ? 0.15f : 0.0f), 0.0f, 1.0f);
    const float h = rnd(seed, 9);
    if (female) b.hair = h < 0.5f ? SKIN3_HAIR_LONG : h < 0.72f ? SKIN3_HAIR_BUN : SKIN3_HAIR_SHORT;
    else b.hair = h < (b.age > 0.6f ? 0.3f : 0.1f) ? SKIN3_HAIR_NONE : h < 0.93f ? SKIN3_HAIR_SHORT : SKIN3_HAIR_LONG;
    b.skirt = female && rnd(seed, 10) < 0.4f;
    b.long_sleeves = rnd(seed, 11) < 0.45f;
    return b;
}

static const Color SKIN_TONES[] = {
    { 0.98f, 0.80f, 0.68f, 1 }, { 0.93f, 0.72f, 0.58f, 1 }, { 0.85f, 0.62f, 0.47f, 1 }, { 0.72f, 0.50f, 0.36f, 1 },
    { 0.58f, 0.39f, 0.27f, 1 }, { 0.45f, 0.30f, 0.20f, 1 }, { 0.34f, 0.22f, 0.15f, 1 }, { 0.26f, 0.17f, 0.12f, 1 },
};
static const Color HAIRS[] = {
    { 0.05f, 0.04f, 0.04f, 1 }, { 0.16f, 0.10f, 0.06f, 1 }, { 0.30f, 0.19f, 0.10f, 1 }, { 0.46f, 0.20f, 0.09f, 1 },
    { 0.75f, 0.60f, 0.35f, 1 }, { 0.88f, 0.78f, 0.58f, 1 },
};
static const Color GREYS[] = { { 0.55f, 0.55f, 0.55f, 1 }, { 0.75f, 0.75f, 0.73f, 1 }, { 0.9f, 0.9f, 0.88f, 1 } };
static const Color TOPS[] = {
    { 0.92f, 0.92f, 0.90f, 1 }, { 0.12f, 0.16f, 0.32f, 1 }, { 0.70f, 0.12f, 0.12f, 1 }, { 0.18f, 0.45f, 0.25f, 1 },
    { 0.90f, 0.75f, 0.20f, 1 }, { 0.45f, 0.45f, 0.48f, 1 }, { 0.08f, 0.08f, 0.09f, 1 }, { 0.10f, 0.50f, 0.55f, 1 },
    { 0.88f, 0.50f, 0.62f, 1 }, { 0.80f, 0.70f, 0.55f, 1 }, { 0.35f, 0.25f, 0.55f, 1 }, { 0.85f, 0.42f, 0.15f, 1 },
    { 0.40f, 0.62f, 0.85f, 1 }, { 0.55f, 0.30f, 0.20f, 1 },
};
static const Color BOTTOMS[] = {
    { 0.20f, 0.28f, 0.45f, 1 }, { 0.11f, 0.14f, 0.24f, 1 }, { 0.07f, 0.07f, 0.08f, 1 }, { 0.25f, 0.25f, 0.27f, 1 },
    { 0.60f, 0.53f, 0.38f, 1 }, { 0.32f, 0.22f, 0.14f, 1 }, { 0.30f, 0.33f, 0.20f, 1 }, { 0.50f, 0.50f, 0.52f, 1 },
};
static const Color SKIRTS[] = {
    { 0.60f, 0.10f, 0.15f, 1 }, { 0.12f, 0.14f, 0.30f, 1 }, { 0.07f, 0.07f, 0.08f, 1 }, { 0.40f, 0.20f, 0.42f, 1 },
    { 0.85f, 0.80f, 0.65f, 1 }, { 0.20f, 0.40f, 0.30f, 1 },
};
static const Color SHOES[] = {
    { 0.05f, 0.05f, 0.05f, 1 }, { 0.30f, 0.18f, 0.10f, 1 }, { 0.90f, 0.90f, 0.88f, 1 }, { 0.40f, 0.40f, 0.42f, 1 }, { 0.62f, 0.45f, 0.28f, 1 },
};

/* An entry of 'table' ('count' long) picked by rnd(seed, salt), its brightness varied by up to 8 %. */
static Color pick(const Color *table, int count, Uint64 seed, int salt)
{
    const int i = SDL_min((int)(rnd(seed, salt) * (float)count), count - 1);
    const float k = 0.92f + 0.16f * rnd(seed, salt + 100);
    return (Color){ SDL_min(table[i].r * k, 1.0f), SDL_min(table[i].g * k, 1.0f), SDL_min(table[i].b * k, 1.0f), 1.0f };
}

#define COUNT_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))   /* the bytes of the whole array over one entry's: its length */

Skin3Palette skin3_human_palette(Uint64 seed, const Skin3Body *body)
{
    Skin3Palette p;
    for (int k = 0; k < SKIN3_PAINTS; k++) p.paint[k] = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    const float age = body != NULL ? body->age : 0.4f;
    p.paint[SKIN3_PAINT_SKIN] = pick(SKIN_TONES, COUNT_OF(SKIN_TONES), seed, 20);
    const bool grey = age > 0.62f && rnd(seed, 21) < (age - 0.5f) * 2.0f;
    p.paint[SKIN3_PAINT_HAIR] = grey ? pick(GREYS, COUNT_OF(GREYS), seed, 22) : pick(HAIRS, COUNT_OF(HAIRS), seed, 22);
    p.paint[SKIN3_PAINT_TOP] = pick(TOPS, COUNT_OF(TOPS), seed, 23);
    const bool skirt = body != NULL && body->skirt;
    p.paint[SKIN3_PAINT_BOTTOM] = skirt ? pick(SKIRTS, COUNT_OF(SKIRTS), seed, 24) : pick(BOTTOMS, COUNT_OF(BOTTOMS), seed, 24);
    p.paint[SKIN3_PAINT_SHOES] = pick(SHOES, COUNT_OF(SHOES), seed, 25);
    p.paint[SKIN3_PAINT_ACCENT] = pick(SHOES, 2, seed, 26);   /* a belt: black or brown leather */
    p.paint[SKIN3_PAINT_DARK] = (Color){ 0.05f, 0.05f, 0.05f, 1.0f };
    return p;
}

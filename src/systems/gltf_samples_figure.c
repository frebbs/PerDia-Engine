/* =============================================================================
 * systems/gltf_samples_figure.c: the walking figure (see gltf_samples.h)
 *
 * A person-shaped figure of boxes, one box a bone (the root, on the
 * ground between the feet, has none), each box following its joint alone (weight 1): enough to see layers, IK and root motion, and
 * every number known to the tests. It faces +z, stands on y = 0, and its
 * joints at rest are only moved (no turn), so each inverse bind matrix is
 * a move back by the joint's place.
 *
 * THE WALK AND THE RUN are the same steps at two sizes (so a mix of them
 * stays in step). Through a cycle u (0..1) the root moves straight ahead
 * by the clip's TRAVEL. The left leg is on the ground for u in 0..0.5, the
 * right for 0.5..1. A planted foot sits ahead of its hip by
 *     z = S (0.5 - s),   s = 0..1 through its time down, S = TRAVEL / 2,
 * so while the root moves on by TRAVEL u, the foot's place in the world,
 * root + z, does not change: the foot is PLANTED, and root motion taken
 * from the root's travel moves the figure exactly as its feet push it. A
 * planted leg is straight, at the angle asin(z / L) (L the hip to ankle,
 * 0.85 m), and the hips sink by L (1 - cos) so its ankle stays at its
 * height (a walk's bob). A swinging foot goes from behind to ahead on a
 * smooth curve, its knee bent by a sine. Each foot is turned against its
 * leg so its sole stays level. The arms swing against the legs.
 *
 * THE AIM is a held pose of the arms alone (one key each): both raised
 * forward, as if holding something; a game's IK then puts the hands on it.
 *
 * The keys are worked out here, GLTF_FIGURE_KEYS of them evenly through
 * each clip, LINEAR between (the rotations about x alone, so the slerp
 * between two keys is the straight blend of their angles).
 * ============================================================================= */

#include "systems/gltf_samples.h"

#include <SDL3/SDL.h>
#include "systems/gltf_write.h"

enum {
    GLTF_FIGURE_KEYS = 17,       /* keys through a cycle of the walk and the run */
    GLTF_FIGURE_BOXES = 15,      /* one a joint but the root (joint b + 1) */
    GLTF_FIGURE_STEP_CHANNELS = 11,   /* a walk's or a run's: root, hips, spine, three a leg, two arms */
    GLTF_FIGURE_AIM_CHANNELS = 4,
};

static const char *const GENERATOR = "PerDia Engine glTF samples";
static const float LEG = 0.85f;          /* hip to ankle */
static const float HIPS_HEIGHT = 0.95f;  /* the hips joint above the root, standing */

/* The joints: name, parent, place relative to the parent (at rest: no turn). */
typedef struct FigureJoint {
    const char *name;
    int         parent;
    float       at[3];
} FigureJoint;

static const FigureJoint JOINTS[GLTF_SAMPLE_FIGURE_JOINTS] = {
    { "root", -1, { 0.0f, 0.0f, 0.0f } },        { "hips", 0, { 0.0f, 0.95f, 0.0f } },
    { "spine", 1, { 0.0f, 0.1f, 0.0f } },        { "head", 2, { 0.0f, 0.55f, 0.0f } },
    { "arm_l", 2, { 0.22f, 0.42f, 0.0f } },      { "forearm_l", 4, { 0.0f, -0.3f, 0.0f } },
    { "hand_l", 5, { 0.0f, -0.28f, 0.0f } },     { "arm_r", 2, { -0.22f, 0.42f, 0.0f } },
    { "forearm_r", 7, { 0.0f, -0.3f, 0.0f } },   { "hand_r", 8, { 0.0f, -0.28f, 0.0f } },
    { "thigh_l", 1, { 0.1f, -0.05f, 0.0f } },    { "shin_l", 10, { 0.0f, -0.45f, 0.0f } },
    { "foot_l", 11, { 0.0f, -0.4f, 0.0f } },     { "thigh_r", 1, { -0.1f, -0.05f, 0.0f } },
    { "shin_r", 13, { 0.0f, -0.45f, 0.0f } },    { "foot_r", 14, { 0.0f, -0.4f, 0.0f } },
};

/* Each joint's box (the root has none: box b is joint b + 1's), in the
 * model's space as bound: its centre and half sizes. */
static const float BOXES[GLTF_FIGURE_BOXES][6] = {
    { 0.0f, 0.95f, 0.0f, 0.16f, 0.08f, 0.1f },       /* hips */
    { 0.0f, 1.27f, 0.0f, 0.18f, 0.22f, 0.11f },      /* spine: the chest */
    { 0.0f, 1.66f, 0.02f, 0.1f, 0.12f, 0.11f },      /* head */
    { 0.22f, 1.32f, 0.0f, 0.05f, 0.15f, 0.05f },     /* arm_l */
    { 0.22f, 1.03f, 0.0f, 0.045f, 0.14f, 0.045f },   /* forearm_l */
    { 0.22f, 0.83f, 0.0f, 0.035f, 0.06f, 0.05f },    /* hand_l */
    { -0.22f, 1.32f, 0.0f, 0.05f, 0.15f, 0.05f },    /* arm_r */
    { -0.22f, 1.03f, 0.0f, 0.045f, 0.14f, 0.045f },  /* forearm_r */
    { -0.22f, 0.83f, 0.0f, 0.035f, 0.06f, 0.05f },   /* hand_r */
    { 0.1f, 0.675f, 0.0f, 0.07f, 0.225f, 0.07f },    /* thigh_l */
    { 0.1f, 0.25f, 0.0f, 0.055f, 0.2f, 0.055f },     /* shin_l */
    { 0.1f, 0.04f, 0.06f, 0.05f, 0.04f, 0.11f },     /* foot_l */
    { -0.1f, 0.675f, 0.0f, 0.07f, 0.225f, 0.07f },   /* thigh_r */
    { -0.1f, 0.25f, 0.0f, 0.055f, 0.2f, 0.055f },    /* shin_r */
    { -0.1f, 0.04f, 0.06f, 0.05f, 0.04f, 0.11f },    /* foot_r */
};

/* A box's faces: the outward normal and two axes across it (s x t = n: the
 * corners (-s -t), (+s -t), (+s +t), (-s +t) go round counter-clockwise
 * seen from outside). */
static const float FACES[6][9] = {
    { 1, 0, 0, 0, 0, -1, 0, 1, 0 }, { -1, 0, 0, 0, 0, 1, 0, 1, 0 }, { 0, 1, 0, 1, 0, 0, 0, 0, -1 },
    { 0, -1, 0, 1, 0, 0, 0, 0, 1 }, { 0, 0, 1, 1, 0, 0, 0, 1, 0 },  { 0, 0, -1, -1, 0, 0, 0, 1, 0 },
};

static void figure_geometry(GltfVertex *v, Uint32 *ix)
{
    static const float A[4] = { -1, 1, 1, -1 }, B[4] = { -1, -1, 1, 1 };
    for (int b = 0; b < GLTF_FIGURE_BOXES; b++) {
        const float *box = BOXES[b];
        for (int f = 0; f < 6; f++) {
            const float *n = FACES[f], *s = &FACES[f][3], *t = &FACES[f][6];
            for (int c = 0; c < 4; c++) {
                GltfVertex *out = &v[(b * 6 + f) * 4 + c];
                SDL_memset(out, 0, sizeof *out);
                for (int k = 0; k < 3; k++) {
                    out->position[k] = box[k] + (n[k] + A[c] * s[k] + B[c] * t[k]) * box[3 + k];
                    out->normal[k] = n[k];
                }
                out->uv[0] = (A[c] + 1.0f) * 0.5f;
                out->uv[1] = 1.0f - (B[c] + 1.0f) * 0.5f;
                out->joints[0] = (Uint8)(b + 1);   /* the box follows its joint alone */
                out->weights[0] = 1.0f;
            }
            const Uint32 o = (Uint32)(b * 6 + f) * 4u;
            const Uint32 tri[6] = { o, o + 1, o + 2, o, o + 2, o + 3 };
            SDL_memcpy(&ix[(b * 6 + f) * 6], tri, sizeof tri);
        }
    }
}

/* Each joint's place in the model's space at rest (the sum of the places up its parents). */
static void rest_place(int j, float out[3])
{
    out[0] = out[1] = out[2] = 0.0f;
    for (; j >= 0; j = JOINTS[j].parent) {
        for (int k = 0; k < 3; k++) out[k] += JOINTS[j].at[k];
    }
}

static void figure_joints(GltfDesc *d)
{
    d->joints = GLTF_SAMPLE_FIGURE_JOINTS;
    for (int j = 0; j < GLTF_SAMPLE_FIGURE_JOINTS; j++) {
        GltfJoint *jt = &d->joint[j];
        SDL_strlcpy(jt->name, JOINTS[j].name, sizeof jt->name);
        jt->parent = JOINTS[j].parent;
        SDL_memcpy(jt->translation, JOINTS[j].at, sizeof jt->translation);
        jt->rotation[3] = 1.0f;
        for (int k = 0; k < 3; k++) jt->scale[k] = 1.0f;
        for (int k = 0; k < 16; k++) jt->inverse_bind[k] = (k % 5 == 0) ? 1.0f : 0.0f;
        float at[3];
        rest_place(j, at);
        for (int k = 0; k < 3; k++) jt->inverse_bind[12 + k] = -at[k];   /* column 3: back by its place */
    }
}

/* ---- The clips' keys ---------------------------------------------------------------- */

/* A clip of steps: its length, its travel, how far its knee bends, how far its arms swing, how far it leans. */
typedef struct FigureGait {
    float time, travel, knee, arms, lean;
} FigureGait;

/* The keys, static: the writer borrows them until gltf_end. [0]: the walk, [1]: the run. */
static float g_times[2][GLTF_FIGURE_KEYS];
static float g_root_times[2][2];
static float g_root[2][6];
static float g_hips[2][GLTF_FIGURE_KEYS * 3];
static float g_spine[2][4];
static float g_turns[2][8][GLTF_FIGURE_KEYS * 4];   /* thigh, shin, foot (left, right), arm_l, arm_r */
static float g_aim[GLTF_FIGURE_AIM_CHANNELS][4];
static const float ZERO_TIME[1] = { 0.0f };

/* A turn of 'angle' radians about x into q. */
static void about_x(float angle, float *q)
{
    q[0] = SDL_sinf(angle * 0.5f); q[1] = 0.0f; q[2] = 0.0f; q[3] = SDL_cosf(angle * 0.5f);
}

static float smooth(float s)
{
    return s * s * (3.0f - 2.0f * s);
}

/* One leg at its own phase 'phi' (0..1; down for the first half): its thigh's, shin's and foot's
 * angles about x, and (out) the angle of the leg when it is down (0 when it swings). */
static void leg_angles(const FigureGait *g, float phi, float angles[3], float *down)
{
    const float stride = g->travel * 0.5f;
    float z, knee = 0.0f;
    *down = 0.0f;
    if (phi < 0.5f) {
        z = stride * (0.5f - phi / 0.5f);
        *down = SDL_asinf(z / LEG);
    } else {
        const float s = (phi - 0.5f) / 0.5f;
        z = stride * (-0.5f + smooth(s));
        knee = g->knee * SDL_sinf(SDL_PI_F * s);
    }
    /* A positive turn about x swings a hanging bone BACK (its -y towards -z): forward is negative. */
    angles[0] = -SDL_asinf(SDL_clamp(z / LEG, -1.0f, 1.0f)) - 0.5f * knee;
    angles[1] = knee;
    angles[2] = -(angles[0] + angles[1]);   /* the sole level */
}

static void gait_keys(int c, const FigureGait *g)
{
    g_root_times[c][0] = 0.0f;
    g_root_times[c][1] = g->time;
    SDL_memset(g_root[c], 0, sizeof g_root[c]);
    g_root[c][5] = g->travel;   /* straight ahead, +z */
    about_x(g->lean, g_spine[c]);
    for (int k = 0; k < GLTF_FIGURE_KEYS; k++) {
        const float u = (float)k / (float)(GLTF_FIGURE_KEYS - 1);
        g_times[c][k] = u * g->time;
        float left[3], right[3], down_l, down_r;
        leg_angles(g, u, left, &down_l);
        leg_angles(g, u + 0.5f >= 1.0f ? u - 0.5f : u + 0.5f, right, &down_r);
        const float down = u < 0.5f ? down_l : down_r;   /* the leg carrying the hips */
        g_hips[c][k * 3 + 0] = 0.0f;
        g_hips[c][k * 3 + 1] = HIPS_HEIGHT - LEG * (1.0f - SDL_cosf(down));
        g_hips[c][k * 3 + 2] = 0.0f;
        for (int b = 0; b < 3; b++) {
            about_x(left[b], &g_turns[c][b][k * 4]);
            about_x(right[b], &g_turns[c][3 + b][k * 4]);
        }
        const float swing = g->arms * SDL_cosf(2.0f * SDL_PI_F * u);   /* the left arm back as the left foot leads */
        about_x(swing, &g_turns[c][6][k * 4]);
        about_x(-swing, &g_turns[c][7][k * 4]);
    }
}

/* The joints a step clip's turning channels move, in g_turns' order. */
static const int TURNED[8] = { 10, 11, 12, 13, 14, 15, 4, 7 };

static void step_channels(GltfDesc *d, int c, int *n)
{
    d->channel[(*n)++] = (GltfChannel){ c, 0, GLTF_TARGET_TRANSLATION, GLTF_INTERP_LINEAR, 2, g_root_times[c], g_root[c] };
    d->channel[(*n)++] = (GltfChannel){ c, 1, GLTF_TARGET_TRANSLATION, GLTF_INTERP_LINEAR, GLTF_FIGURE_KEYS, g_times[c], g_hips[c] };
    d->channel[(*n)++] = (GltfChannel){ c, 2, GLTF_TARGET_ROTATION, GLTF_INTERP_LINEAR, 1, ZERO_TIME, g_spine[c] };
    for (int b = 0; b < 8; b++) {
        d->channel[(*n)++] = (GltfChannel){ c, TURNED[b], GLTF_TARGET_ROTATION, GLTF_INTERP_LINEAR, GLTF_FIGURE_KEYS,
                                            g_times[c], g_turns[c][b] };
    }
}

static void figure_clips(GltfDesc *d)
{
    static const FigureGait WALK = { GLTF_SAMPLE_WALK_TIME, GLTF_SAMPLE_WALK_TRAVEL, 0.9f, 0.35f, 0.04f };
    static const FigureGait RUN = { GLTF_SAMPLE_RUN_TIME, GLTF_SAMPLE_RUN_TRAVEL, 1.7f, 0.7f, 0.2f };
    gait_keys(0, &WALK);
    gait_keys(1, &RUN);
    /* The aim: both upper arms raised forward (the left one across), the forearms bent up. */
    float x[4], z[4];
    about_x(-1.25f, g_aim[0]);   /* arm_r */
    about_x(-0.5f, g_aim[1]);    /* forearm_r */
    about_x(-1.1f, x);           /* arm_l: forward, then in across the chest */
    z[0] = 0.0f; z[1] = 0.0f; z[2] = SDL_sinf(-0.25f); z[3] = SDL_cosf(-0.25f);
    g_aim[2][0] = z[3] * x[0];   /* z x: x's turn, then z's (a turn about z after one about x) */
    g_aim[2][1] = z[2] * x[0];
    g_aim[2][2] = z[2] * x[3];
    g_aim[2][3] = z[3] * x[3];
    about_x(-0.7f, g_aim[3]);    /* forearm_l */
    d->clips = 3;
    SDL_strlcpy(d->clip_name[0], "walk", sizeof d->clip_name[0]);
    SDL_strlcpy(d->clip_name[1], "run", sizeof d->clip_name[1]);
    SDL_strlcpy(d->clip_name[2], "aim", sizeof d->clip_name[2]);
    int n = 0;
    step_channels(d, 0, &n);
    step_channels(d, 1, &n);
    static const int AIMED[GLTF_FIGURE_AIM_CHANNELS] = { 7, 8, 4, 5 };
    for (int i = 0; i < GLTF_FIGURE_AIM_CHANNELS; i++) {
        d->channel[n++] = (GltfChannel){ 2, AIMED[i], GLTF_TARGET_ROTATION, GLTF_INTERP_LINEAR, 1, ZERO_TIME, g_aim[i] };
    }
    d->channels = n;
}

_Static_assert(2 * (int)GLTF_FIGURE_STEP_CHANNELS + (int)GLTF_FIGURE_AIM_CHANNELS <= (int)GLTF_CHANNELS_MAX, "the figure's channels fit the writer");
_Static_assert((int)GLTF_SAMPLE_FIGURE_JOINTS <= (int)GLTF_JOINTS_MAX, "the figure's joints fit the writer");
_Static_assert((int)GLTF_FIGURE_BOXES * 24 == (int)GLTF_SAMPLE_FIGURE_VERTICES, "24 vertices a box");

bool gltf_sample_figure(const char *path)
{
    static GltfVertex v[GLTF_SAMPLE_FIGURE_VERTICES];   /* about 30 KB: statics, not the stack */
    static Uint32 ix[GLTF_SAMPLE_FIGURE_INDICES];
    static GltfDesc d;
    figure_geometry(v, ix);
    SDL_memset(&d, 0, sizeof d);
    d.generator = GENERATOR;
    d.primitives = 1;
    d.vertices[0] = GLTF_SAMPLE_FIGURE_VERTICES;
    d.indices[0] = GLTF_SAMPLE_FIGURE_INDICES;
    d.uv = true;
    d.skin = true;
    d.materials = true;
    d.material[0] = (GltfMaterial){ .base_color = { GLTF_SAMPLE_FIGURE_COLOUR_R, GLTF_SAMPLE_FIGURE_COLOUR_G,
                                                    GLTF_SAMPLE_FIGURE_COLOUR_B, 1.0f },
                                    .roughness = 1.0f };
    figure_joints(&d);
    figure_clips(&d);
    static GltfWriter w;   /* about 90 KB */
    if (!gltf_begin(&w, path, &d)) return false;
    if (!gltf_vertices(&w, v, GLTF_SAMPLE_FIGURE_VERTICES) || !gltf_indices(&w, ix, GLTF_SAMPLE_FIGURE_INDICES)) {
        gltf_abandon(&w);
        return false;
    }
    return gltf_end(&w);
}

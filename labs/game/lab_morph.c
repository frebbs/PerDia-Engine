/* =============================================================================
 * game/lab_morph.c: the MORPH lab, a face that talks, blinks and swells
 *
 * The lab of render3d/depth3d_model_morph.h (morph targets on the GPU) and
 * the weights through systems/gltf_read.h, gltf_pose.h, gltf_layers.h and
 * gltf_anim.h. The build writes a face beside the program
 * (<build>/labs/models/face.glb, systems/gltf_samples.h): a head of one box
 * on a neck, with eyes, a mouth and a wound, and three morph targets,
 * "blink", "open" and "swell". The lab reads it as a game reads its own:
 *   - a CLIP drives weights: layer 1 plays "talk" (the mouth opens and
 *     shuts) over layer 0's "nod" (the head turns: a skin), so the face is
 *     morphed AND bent, and its shadow with it;
 *   - KEYS drive weights: ALT blinks (the game's "blink" weight up and back
 *     in a fraction of a second), FIRE makes the wound swell or heal (the
 *     game's "swell" weight fading over a second); the game's weights add
 *     to the clips';
 *   - TWO HEADS: the left is drawn by the GPU (the morph pipelines: the
 *     deltas in a storage buffer, the weights in the frame's rows); the
 *     right is the CPU's answer for the same pose and weights
 *     (depth3_model_vertex_morphed, then depth3_model_vertex_skinned, each
 *     frame into still models refilled), drawn as plain models. The two
 *     should look the same: the GPU against the CPU, by eye, in every
 *     picture (no read-back of the GPU's vertices is cheap here).
 *
 * THE WORLD is the GltfAnim (layers and the game's weights: a value), the
 * clock and the lab's counts, moved by the fixed tick (a replay repeats).
 * The face's file and rig are set-up data (statics, read the first time
 * the lab starts); its copies on the lit pass are drawing state.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d_gltf.h"
#include "systems/gltf_anim.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "systems/gltf_samples.h"
#include "game/labs_gpu.h"
#include "game/labs_run.h"

typedef struct LabMorph {
    GltfAnim anim, prev_anim;   /* the face's layers and the game's weights (this tick's, last tick's) */
    bool     swollen;           /* FIRE: the wound's goal */
    float    clock;             /* seconds */
    int      blinks, swells;    /* ALT and FIRE presses (the tests read them) */
    float    most_swell;        /* the largest "swell" weight seen (the tests read it) */
    bool     ready;             /* the face's file was read */
} LabMorph;

static void lab_morph_start(LabMorph *s, Uint64 seed);
static void lab_morph_update(LabMorph *s, const LabTick *t);
static void lab_morph_draw(const LabMorph *s, Renderer *r, float alpha, float time);
static void lab_morph_bot(const LabMorph *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float BLINK_FADE  = 0.08f;   /* a blink shuts (and opens) in this */
static const float SWELL_FADE  = 1.2f;    /* the wound swells (and heals) in this */
static const float TALK_SPEED  = 0.8f;
static const float APART       = 0.45f;   /* each head this far from the middle along x */
static const float EYE_DIST    = 1.9f;
static const float EYE_YAW     = 0.35f;   /* the camera a little to the faces' right (-x): the wound in relief */
static const float EYE_PITCH   = 0.12f;
static const float FLOOR_HALF  = 6.0f;
static const float SKY_HALF    = 800.0f;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;

static const Color FLOOR     = { 0.30f, 0.31f, 0.34f, 1.0f };
static const Color STANDIN   = { 0.75f, 0.2f, 0.6f, 1.0f };
static const Color LAMP      = { 1.6f, 1.3f, 1.0f, 1.0f };
static const Color HUD_TEXT  = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The game's weights, in the order the rig makes them. */
enum { MORPH_BLINK, MORPH_SWELL };

/* ---- The face: set-up data --------------------------------------------------------- */

static GltfModel    g_file;   /* read once: its parts' targets, skeleton and clips */
static GltfAnimRig  g_rig;
static bool         g_tried, g_ok;
static int          g_talk, g_nod, g_open, g_swell;
static GltfAnimWork g_work;        /* about 23 KB a scratch: one for the World and the checks ... */
static GltfAnimWork g_draw_work;   /* ... one for drawing */

/* Reads the face beside the program and makes its rig, once. */
static bool load_face(void)
{
    if (g_tried) return g_ok;
    g_tried = true;
    char path[1024];
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(path, sizeof path, "%smodels/face.glb", base != NULL ? base : "");
    if (!gltf_model_load(&g_file, path)) return false;
    g_talk = gltf_model_clip(&g_file, "talk");
    g_nod = gltf_model_clip(&g_file, "nod");
    g_open = gltf_model_target(&g_file, "open");
    g_swell = gltf_model_target(&g_file, "swell");
    gltf_anim_rig_init(&g_rig, &g_file);
    g_ok = g_talk >= 0 && g_nod >= 0 && g_open >= 0 && g_swell >= 0 &&
           gltf_anim_rig_morph(&g_rig, &g_file, "blink") == MORPH_BLINK &&
           gltf_anim_rig_morph(&g_rig, &g_file, "swell") == MORPH_SWELL;
    return g_ok;
}

/* ---- The rules ------------------------------------------------------------------------ */

static void lab_morph_start(LabMorph *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->ready = load_face();
    gltf_anim_init(&s->anim);
    if (s->ready) {
        gltf_anim_play(&s->anim, 0, g_nod, true, 0.0f);    /* the head nods: a skin */
        gltf_anim_play(&s->anim, 1, g_talk, true, 0.0f);   /* the mouth talks: a clip's weights */
        s->anim.layer[0].weight = s->anim.layer[1].weight = 1.0f;
        s->anim.layer[1].speed = TALK_SPEED;
        s->anim.morph[MORPH_BLINK].fade = BLINK_FADE;
        s->anim.morph[MORPH_SWELL].fade = SWELL_FADE;
    }
    s->prev_anim = s->anim;
}

static void lab_morph_update(LabMorph *s, const LabTick *t)
{
    s->prev_anim = s->anim;
    s->clock += t->dt;
    if (!s->ready) return;
    GltfAnimMorph *blink = &s->anim.morph[MORPH_BLINK], *swell = &s->anim.morph[MORPH_SWELL];
    if (input_pressed(t->in, ACTION_ALT)) {   /* a blink: shut, then (below) open again */
        blink->goal = 1.0f;
        s->blinks++;
        lab_emit(t, EVT_LAB_PING, 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->swollen = !s->swollen;
        swell->goal = s->swollen ? 1.0f : 0.0f;
        s->swells++;
        lab_emit(t, EVT_LAB_PING, s->swollen ? 2 : 1, (float)GAME_WIDTH * 0.5f);
    }
    (void)gltf_anim_step(&s->anim, &g_rig, &g_file, t->dt);
    if (blink->weight >= 1.0f) blink->goal = 0.0f;   /* shut: open again */
    s->most_swell = SDL_max(s->most_swell, swell->weight);
}

/* ---- Drawing ------------------------------------------------------------------------- */

static Depth3Gltf  g_face;                              /* the face on the lit pass: drawing state */
static Depth3Model g_twin[GLTF_SAMPLE_FACE_PARTS];     /* the CPU's answer, refilled each frame */
static bool        g_made, g_drawable, g_twin_ok;

static void release_all(void)
{
    for (int i = 0; i < GLTF_SAMPLE_FACE_PARTS; i++) depth3_model_release(&g_twin[i]);
    depth3_gltf_release(&g_face);
    g_made = g_twin_ok = false;
}

static void make_all(Depth3 *d)
{
    g_made = true;
    g_drawable = g_ok && depth3_gltf_init(&g_face, d, &g_file);
    g_twin_ok = g_drawable && g_face.part_count == GLTF_SAMPLE_FACE_PARTS;
    for (int i = 0; g_twin_ok && i < GLTF_SAMPLE_FACE_PARTS; i++) {
        const Depth3Model *m = &g_face.parts[i];
        g_twin_ok = depth3_model_init(&g_twin[i], d, m->vertices, m->vertex_count, m->indices, m->index_count);
    }
    (void)lab_gpu_on_release(release_all);
}

/* The CPU's answer: each part's vertices morphed by 'pose''s weights, then skinned by its joints, into the twins. */
static void refill_twins(Depth3 *d, const GltfPose *pose)
{
    static GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
    static GltfSkinMatrix skin[GLTF_MODEL_MAX_JOINTS];
    static Depth3ModelVertex bent[64];
    const int n = gltf_pose_world(&g_file, pose, world, GLTF_MODEL_MAX_JOINTS);
    if (n < 1 || gltf_pose_skin(&g_file, world, skin, GLTF_MODEL_MAX_JOINTS) != n) return;
    const Skin3Matrix *matrices = (const Skin3Matrix *)(const void *)skin;   /* the same twelve floats (depth3_gltf.c checks) */
    for (int i = 0; i < GLTF_SAMPLE_FACE_PARTS; i++) {
        const Depth3Model *m = &g_face.parts[i];
        if (m->vertex_count > 64) return;
        for (Uint32 k = 0; k < m->vertex_count; k++) {
            const Depth3ModelVertex v = depth3_model_vertex_morphed(&m->vertices[k], &g_face.morphs[i], k, pose->weights);
            bent[k] = depth3_model_vertex_skinned(&v, &g_face.skins[i].vertices[k], matrices);
        }
        (void)depth3_model_refill(&g_twin[i], d, bent);
    }
}

/* The left head (as the camera sees it: world +x, the faces look at the camera) by the GPU, the right by
 * the CPU, both for the moment drawn. */
static void draw_faces(Depth3 *d, const GltfPose *pose)
{
    const Depth3Instance left = depth3_instance(vec3(APART, 0.0f, 0.0f), 0.0f, 1.0f);
    depth3_gltf_draw_posed(d, &g_face, &left, depth3_gltf_put_pose(d, &g_file, pose), pose->weights);
    if (!g_twin_ok) return;
    const Depth3Instance right = depth3_instance(vec3(-APART, 0.0f, 0.0f), 0.0f, 1.0f);
    for (int i = 0; i < GLTF_SAMPLE_FACE_PARTS; i++) depth3_model_draw(d, &g_twin[i], &g_face.materials[g_face.material_of[i]], &right);
}

static void draw_scene(const LabMorph *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    static GltfAnim now;
    static GltfPose pose;
    if (!g_made) make_all(d);
    if (g_drawable) {
        gltf_anim_lerp(&s->prev_anim, &s->anim, alpha, &now);
        gltf_anim_pose(&now, &g_rig, &g_file, &g_draw_work, &pose);
        if (g_twin_ok) refill_twins(d, &pose);   /* before the frame that draws them */
    }
    if (!depth3_begin(d, r)) return;
    if (g_drawable) {
        draw_faces(d, &pose);
    } else {
        const Vec3 box[4] = { { -0.25f, 0.2f, 0.0f }, { 0.25f, 0.2f, 0.0f }, { 0.25f, 0.8f, 0.0f }, { -0.25f, 0.8f, 0.0f } };
        depth3_polygon(d, box, 4, vec3(0.0f, 0.0f, 1.0f), STANDIN, 0.0f, DEPTH3_PATTERN_PLAIN);
    }
    depth3_end_casters(d);   /* the floor only receives shadows */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_add_light(d, &(Depth3Lamp){ .light = { vec3(0.0f, 1.0f, 0.9f), 3.0f, LAMP } });   /* between the two: both lit alike */
    const Basis3 view = basis3_from_yaw_pitch_roll(SDL_PI_F - EYE_YAW, EYE_PITCH, 0.0f);   /* back at the faces (they face +z), from their right */
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3_sub(vec3(0.0f, 0.5f, 0.0f), vec3_scale(view.forward, EYE_DIST));
    scene.view = view;
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.fog_density = 0.004f;
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabMorph *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char line[200];
    if (!drawn) SDL_snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    else if (!s->ready) SDL_snprintf(line, sizeof line, "MODELS/FACE.GLB COULD NOT BE READ: A VECTOR FACE STANDS IN");
    else SDL_snprintf(line, sizeof line, "LEFT: THE GPU   RIGHT: THE CPU'S ANSWER   BLINK %.2f   SWELL %.2f   %d BLINKS",
                      (double)s->anim.morph[MORPH_BLINK].weight, (double)s->anim.morph[MORPH_SWELL].weight, s->blinks);
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "ALT: BLINK   FIRE: THE WOUND SWELLS / HEALS   THE MOUTH TALKS AND THE HEAD NODS BY CLIPS",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_morph_draw(const LabMorph *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_scene(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);
}

static void lab_morph_bot(const LabMorph *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_ALT] = (tick % 150) == 40;    /* a blink every 2.5 s */
    in->down[ACTION_FIRE] = (tick % 360) == 60;   /* the wound swells, then heals, every 6 s */
}

/* ---- The lab's own checks ---------------------------------------------------------------- */

/* The face of 's' posed: the weights are the clips' plus the game's, and the CPU's morphed and skinned
 * wound centre is where the head's joint carries the swollen point (a hand answer). */
static void check_pose(const LabMorph *s)
{
    static GltfPose pose, talk;
    static GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
    gltf_anim_pose(&s->anim, &g_rig, &g_file, &g_work, &pose);
    gltf_pose_clip(&talk, &g_file, g_talk, s->anim.layer[1].phase * g_file.clips[g_talk].duration, false);
    CHECK(SDL_fabsf(pose.weights[g_open] - talk.weights[g_open]) < 1e-5f);
    CHECK(SDL_fabsf(pose.weights[g_swell] - s->anim.morph[MORPH_SWELL].weight) < 1e-5f);
    CHECK(gltf_pose_world(&g_file, &pose, world, GLTF_MODEL_MAX_JOINTS) == 2);
    GltfSkinMatrix skin[2];
    CHECK(gltf_pose_skin(&g_file, world, skin, 2) == 2);
    /* The wound's centre vertex (part 3, vertex 4), as made, morphed and skinned on the CPU. */
    const GltfModelPart *wound = &g_file.parts[3];
    Depth3ModelVertex v;
    SDL_memset(&v, 0, sizeof v);
    v.x = wound->vertices[4].position[0]; v.y = wound->vertices[4].position[1]; v.z = wound->vertices[4].position[2];
    v.nz = 1.0f;
    Depth3ModelMorph mo = { NULL, NULL, wound->targets, NULL, wound->vertex_count, g_file.target_count };   /* borrowed: a view */
    const Depth3ModelVertex morphed = depth3_model_vertex_morphed(&v, &mo, 4, pose.weights);
    CHECK(SDL_fabsf(morphed.z - (wound->vertices[4].position[2] + pose.weights[g_swell] * GLTF_SAMPLE_FACE_SWELL)) < 1e-5f);
    const int joints[4] = { 1, 0, 0, 0 };
    const float one[4] = { 1, 0, 0, 0 };
    const Depth3ModelSkinVertex w = depth3_model_skin_weights(joints, one);
    const Depth3ModelVertex bent = depth3_model_vertex_skinned(&morphed, &w, (const Skin3Matrix *)(const void *)skin);
    /* By hand: the head's world matrix times its inverse bind (a move down by its 0.2 m) on the morphed point. */
    const Vec3 want = gltf_matrix_point(&world[1], vec3(morphed.x, morphed.y - 0.2f, morphed.z));
    CHECK(vec3_length(vec3_sub(vec3(bent.x, bent.y, bent.z), want)) < 1e-5f);
}

/* The MORPH lab's own checks: the face was read, the bot blinked and swelled it, and its pose at the end
 * holds the clips' and the game's weights. */
static void lab_morph_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("morph"), 3, LAB_TEST_TICKS);
    const LabMorph *s = LAB_AS(LabMorph, &run.state);
    CHECK(s->ready);
    if (!s->ready) return;
    CHECK(s->blinks >= 3 && s->swells >= 1 && run.events_dropped == 0);
    CHECK(s->most_swell > 0.99f);   /* the wound swelled all the way (6 s after the first FIRE) */
    CHECK(s->anim.morph[MORPH_BLINK].weight >= 0.0f && s->anim.morph[MORPH_BLINK].weight <= 1.0f);
    check_pose(s);
}

/* ---- Registration: this file is the whole lab ------------------------------------------------ */
LAB_DEFINE(morph, LabMorph, "MORPH", "MORPH TARGETS: A FACE THAT TALKS, BLINKS AND SWELLS. ALT: BLINK  FIRE: SWELL", "lit", lab_morph_check);

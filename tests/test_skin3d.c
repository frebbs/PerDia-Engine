/* =============================================================================
 * tests/test_skin3d.c: skinned models, figures and gaits (render3d/skin3d.h,
 * skin3d_figure.h, skin3d_gait.h), with no window
 *
 * What is checked without a GPU: the turns (a known quarter turn, their
 * product, a blend's ends); a skeleton's rules (parents first); the bind
 * pose's matrices are the identity, a known turn of a two-bone chain moves a
 * point where it should, and the root's shift moves everything; a vertex's
 * weights always add up to 255; a skinned vertex as the shader would make
 * it; every generator's figures at every level of detail (valid skeletons,
 * bones and numbers in range, the same bytes from the same seed, fewer
 * vertices further out); the frame's rows never overrun (poses and palettes
 * refused, never written past, once full); a collecting pass writing a
 * posed, painted copy; a pose naming too few bones refused; the gaits'
 * phase, mixing and the poses they make (a foot forward, the hips down when
 * sitting); and the sizes of what the shaders read. How it LOOKS is the
 * PEOPLE lab's to show (labs/game/lab_people.c).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include <stddef.h>   /* offsetof */
#include "render3d/depth3d.h"
#include "render3d/skin3d.h"
#include "render3d/skin3d_figure.h"
#include "render3d/skin3d_gait.h"
#include "render3d/skin3d_internal.h"

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

static bool near3(Vec3 a, Vec3 b)
{
    return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z);
}

/* The arrays the figures are built into, and a collecting pass's: big, so static. */
static Skin3Vertex g_verts[2][SKIN3_FIGURE_MAX_VERTICES];
static Uint16 g_numbers[2][SKIN3_FIGURE_MAX_INDICES];
static Depth3Vertex g_out[3 * SKIN3_FIGURE_MAX_INDICES];
static Depth3 g_pass;

static void test_sizes(void)
{
    CHECK(sizeof(Skin3Vertex) == 48);
    CHECK(offsetof(Skin3Vertex, nx) == 12 && offsetof(Skin3Vertex, r) == 24);
    CHECK(offsetof(Skin3Vertex, bone) == 36 && offsetof(Skin3Vertex, weight) == 40 && offsetof(Skin3Vertex, paint) == 44);
    CHECK(sizeof(Skin3Matrix) == SKIN3_ROWS_BONE * 16);   /* three vec4 rows of the storage buffer */
    CHECK(sizeof(Skin3Instance) == 80 && offsetof(Skin3Instance, ref) == 64);
    CHECK(sizeof(Depth3VertexUniforms) == 320);           /* the block engine_depth3d_skin.vert declares */
}

static void test_turns(void)
{
    const Skin3Quat q = skin3_quat_axis(vec3(0.0f, 1.0f, 0.0f), 0.5f * SDL_PI_F);
    CHECK(near3(skin3_quat_rotate(q, vec3(1.0f, 0.0f, 0.0f)), vec3(0.0f, 0.0f, -1.0f)));   /* right-handed about +y */
    CHECK(near3(skin3_quat_rotate(skin3_quat_identity(), vec3(1.0f, 2.0f, 3.0f)), vec3(1.0f, 2.0f, 3.0f)));
    const Skin3Quat half = skin3_quat_axis(vec3(0.0f, 0.0f, 2.0f), 0.25f * SDL_PI_F);   /* any length of axis */
    const Skin3Quat whole = skin3_quat_mul(half, half);
    CHECK(near3(skin3_quat_rotate(whole, vec3(1.0f, 0.0f, 0.0f)), vec3(0.0f, 1.0f, 0.0f)));
    const Skin3Quat a = skin3_quat_identity();
    CHECK(near3(skin3_quat_rotate(skin3_quat_blend(a, whole, 0.0f), vec3(1, 0, 0)), vec3(1, 0, 0)));
    CHECK(near3(skin3_quat_rotate(skin3_quat_blend(a, whole, 1.0f), vec3(1, 0, 0)), vec3(0, 1, 0)));
    /* -q is the same turn: the blend goes the short way, not round the long one. */
    const Skin3Quat neg = { -whole.x, -whole.y, -whole.z, -whole.w };
    const Vec3 mid = skin3_quat_rotate(skin3_quat_blend(a, neg, 0.5f), vec3(1, 0, 0));
    CHECK(near3(mid, vec3(SDL_sqrtf(0.5f), SDL_sqrtf(0.5f), 0.0f)));
    CHECK(near3(skin3_quat_rotate(skin3_quat_axis(vec3(0, 0, 0), 1.0f), vec3(1, 0, 0)), vec3(1, 0, 0)));   /* no axis: no turn */
}

/* Two bones: a root at the origin and a child at (0, 1, 0). */
static void two_bones(Skin3Skeleton *s)
{
    skin3_skeleton_clear(s);
    CHECK(skin3_skeleton_add(s, -1, vec3(0.0f, 0.0f, 0.0f)) == 0);
    CHECK(skin3_skeleton_add(s, 0, vec3(0.0f, 1.0f, 0.0f)) == 1);
}

static void test_skeleton_maths(void)
{
    Skin3Skeleton s;
    two_bones(&s);
    CHECK(skin3_skeleton_valid(&s));
    CHECK(skin3_skeleton_add(&s, 5, vec3(0, 0, 0)) == -1 && skin3_skeleton_add(&s, -1, vec3(0, 0, 0)) == -1);   /* parents first, one root */
    Skin3Pose pose;
    skin3_pose_bind(&pose, &s);
    Skin3Matrix m[SKIN3_MAX_BONES];
    CHECK(skin3_pose_matrices(&s, &pose, m, SKIN3_MAX_BONES) == 2);
    static const float IDENTITY[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    for (int b = 0; b < 2; b++) {
        for (int i = 0; i < 12; i++) CHECK(near(m[b].m[i], IDENTITY[i]));   /* the bind pose moves nothing */
    }
    CHECK(skin3_pose_matrices(&s, &pose, m, 1) == 0);   /* too little room: nothing */
    /* A quarter turn of the child about +z: its point (0, 2, 0) swings to (-1, 1, 0). */
    pose.turn[1] = skin3_quat_axis(vec3(0, 0, 1), 0.5f * SDL_PI_F);
    CHECK(skin3_pose_matrices(&s, &pose, m, SKIN3_MAX_BONES) == 2);
    CHECK(near3(skin3_matrix_point(&m[1], vec3(0, 2, 0)), vec3(-1, 1, 0)));
    CHECK(near3(skin3_matrix_point(&m[1], vec3(0, 1, 0)), vec3(0, 1, 0)));   /* the joint stays */
    CHECK(near3(skin3_matrix_dir(&m[1], vec3(0, 1, 0)), vec3(-1, 0, 0)));
    CHECK(near3(skin3_pose_point(&s, &pose, 1, vec3(0, 2, 0)), vec3(-1, 1, 0)));
    /* The root turned instead carries the child with it; a shift moves both. */
    pose.turn[1] = skin3_quat_identity();
    pose.turn[0] = skin3_quat_axis(vec3(0, 0, 1), 0.5f * SDL_PI_F);
    pose.shift = vec3(5, 0, 0);
    CHECK(skin3_pose_matrices(&s, &pose, m, SKIN3_MAX_BONES) == 2);
    CHECK(near3(skin3_matrix_point(&m[1], vec3(0, 2, 0)), vec3(3, 0, 0)));
    CHECK(near3(skin3_matrix_point(&m[0], vec3(0, 0, 0)), vec3(5, 0, 0)));
    /* Blending poses: halfway between the bind pose and that one. */
    Skin3Pose bind, mid;
    skin3_pose_bind(&bind, &s);
    skin3_pose_blend(&bind, &pose, 0.5f, &mid);
    CHECK(mid.count == 2 && near3(mid.shift, vec3(2.5f, 0, 0)));
    CHECK(near3(skin3_quat_rotate(mid.turn[0], vec3(1, 0, 0)), vec3(SDL_sqrtf(0.5f), SDL_sqrtf(0.5f), 0)));
}

static void test_weights_and_vertex(void)
{
    Skin3Vertex v;
    SDL_memset(&v, 0, sizeof v);
    const int bones[4] = { 3, 1, 2, 7 };
    const float odd[4] = { 1.0f, 1.0f, 1.0f, 0.0f };   /* thirds: 85 each, nothing left over */
    skin3_vertex_weights(&v, bones, odd, 4);
    CHECK(v.weight[0] + v.weight[1] + v.weight[2] + v.weight[3] == 255);
    const float uneven[3] = { 0.3f, 0.123f, 7.0f };
    skin3_vertex_weights(&v, bones, uneven, 3);
    CHECK(v.weight[0] + v.weight[1] + v.weight[2] + v.weight[3] == 255 && v.weight[3] == 0 && v.bone[2] == 2);
    const float none[2] = { 0.0f, 0.0f };
    skin3_vertex_weights(&v, bones, none, 2);
    CHECK(v.weight[0] == 255 && v.bone[0] == 3);
    /* A vertex half on each of two bones goes halfway between where each takes it. */
    Skin3Skeleton s;
    two_bones(&s);
    Skin3Pose pose;
    skin3_pose_bind(&pose, &s);
    pose.turn[1] = skin3_quat_axis(vec3(0, 0, 1), 0.5f * SDL_PI_F);
    Skin3Matrix m[SKIN3_MAX_BONES];
    (void)skin3_pose_matrices(&s, &pose, m, SKIN3_MAX_BONES);
    SDL_memset(&v, 0, sizeof v);
    v.y = 2.0f; v.ny = 1.0f; v.r = v.g = v.b = 0.5f; v.paint = 3;
    const int pair[2] = { 0, 1 };
    const float halves[2] = { 1.0f, 1.0f };
    skin3_vertex_weights(&v, pair, halves, 2);
    const Depth3Vertex out = skin3_vertex_posed(&v, m, NULL, NULL);
    const float w1 = (float)v.weight[1] / 255.0f;
    CHECK(SDL_fabsf(out.x - (-1.0f * w1)) < 1e-3f && SDL_fabsf(out.y - (2.0f - w1)) < 1e-3f);
    CHECK(near(out.r, 0.5f));   /* no palette: its own colour */
    Skin3Palette pal;
    for (int k = 0; k < SKIN3_PAINTS; k++) pal.paint[k] = (Color){ 1, 1, 1, 1 };
    pal.paint[3] = (Color){ 1.0f, 0.5f, 0.0f, 1.0f };
    const Depth3Instance at = depth3_instance(vec3(10, 0, 0), 0.0f, 2.0f);
    const Depth3Vertex placed = skin3_vertex_posed(&v, NULL, &pal, &at);
    CHECK(near(placed.x, 10.0f) && near(placed.y, 4.0f) && near(placed.r, 0.5f) && near(placed.g, 0.25f) && near(placed.b, 0.0f));
}

/* Every vertex of a built figure: bones below 'bones', weights adding to 255, a unit normal; every number below the count. */
static bool figure_sound(const Skin3Build *b, int bones)
{
    for (Uint32 i = 0; i < b->vertex_count; i++) {
        const Skin3Vertex *v = &b->vertices[i];
        int sum = 0;
        for (int k = 0; k < SKIN3_WEIGHTS; k++) {
            sum += v->weight[k];
            if (v->weight[k] > 0 && v->bone[k] >= bones) return false;
        }
        const float len = SDL_sqrtf(v->nx * v->nx + v->ny * v->ny + v->nz * v->nz);
        if (sum != 255 || SDL_fabsf(len - 1.0f) > 1e-3f || v->paint >= SKIN3_PAINTS) return false;
    }
    for (Uint32 i = 0; i < b->index_count; i++) {
        if (b->indices[i] >= b->vertex_count) return false;
    }
    return b->index_count % 3 == 0 && b->index_count > 0;
}

static void test_people(void)
{
    Uint32 counts[SKIN3_FIGURE_LODS] = { 0 };
    for (Uint64 seed = 1; seed <= 24; seed++) {
        const Skin3Body body = skin3_body_random(seed);
        CHECK(body.height >= 0.9f && body.height <= 2.2f && body.age >= 0.0f && body.age <= 1.0f);
        for (int lod = 0; lod < SKIN3_FIGURE_LODS; lod++) {
            Skin3Skeleton s[2];
            Skin3Build b[2];
            for (int k = 0; k < 2; k++) {   /* built twice: the same bytes */
                skin3_build_begin(&b[k], g_verts[k], SKIN3_FIGURE_MAX_VERTICES, g_numbers[k], SKIN3_FIGURE_MAX_INDICES);
                CHECK(skin3_human_build(&body, lod, &s[k], &b[k]));
            }
            CHECK(skin3_skeleton_valid(&s[0]) && s[0].count == SKIN3_HUMAN_BONES);
            CHECK(figure_sound(&b[0], SKIN3_HUMAN_BONES));
            CHECK(b[0].vertex_count == b[1].vertex_count && b[0].index_count == b[1].index_count);
            CHECK(SDL_memcmp(g_verts[0], g_verts[1], b[0].vertex_count * sizeof g_verts[0][0]) == 0);
            CHECK(SDL_memcmp(&s[0], &s[1], sizeof s[0]) == 0);
            if (seed == 1) counts[lod] = b[0].vertex_count;
        }
        const Skin3Palette p1 = skin3_human_palette(seed, &body), p2 = skin3_human_palette(seed, &body);
        CHECK(SDL_memcmp(&p1, &p2, sizeof p1) == 0);
    }
    CHECK(counts[0] > counts[1] && counts[1] > counts[2]);   /* fewer vertices further out */
    const Skin3Body a = skin3_body_random(1), c = skin3_body_random(2);
    CHECK(SDL_memcmp(&a, &c, sizeof a) != 0);   /* another seed, another person */
    /* Arrays too small: refused, never written past. */
    Skin3Skeleton s;
    Skin3Build small;
    skin3_build_begin(&small, g_verts[0], 40, g_numbers[0], 60);
    CHECK(!skin3_human_build(&a, 0, &s, &small) && small.full && small.vertex_count <= 40 && small.index_count <= 60);
}

static void test_animals(void)
{
    for (int sp = 0; sp < SKIN3_SPECIES_COUNT; sp++) {
        for (Uint64 seed = 1; seed <= 4; seed++) {
            const Skin3Beast beast = skin3_beast_random((Skin3Species)sp, seed);
            CHECK(skin3_beast_height(&beast) > 0.1f);
            for (int lod = 0; lod < SKIN3_FIGURE_LODS; lod++) {
                Skin3Skeleton s[2];
                Skin3Build b[2];
                for (int k = 0; k < 2; k++) {
                    skin3_build_begin(&b[k], g_verts[k], SKIN3_FIGURE_MAX_VERTICES, g_numbers[k], SKIN3_FIGURE_MAX_INDICES);
                    CHECK(skin3_beast_build(&beast, lod, &s[k], &b[k]));
                }
                CHECK(skin3_skeleton_valid(&s[0]) && s[0].count == SKIN3_BEAST_BONES);
                CHECK(figure_sound(&b[0], SKIN3_BEAST_BONES));
                CHECK(b[0].vertex_count == b[1].vertex_count && SDL_memcmp(g_verts[0], g_verts[1], b[0].vertex_count * sizeof g_verts[0][0]) == 0);
            }
            const Skin3Palette p1 = skin3_beast_palette((Skin3Species)sp, seed), p2 = skin3_beast_palette((Skin3Species)sp, seed);
            CHECK(SDL_memcmp(&p1, &p2, sizeof p1) == 0);
        }
    }
}

/* The frame's rows: filled to the end, then refused; never past SKIN3_MAX_ROWS. */
static void test_rows_never_overrun(void)
{
    depth3_begin_collect(&g_pass, g_out, (Uint32)(sizeof g_out / sizeof g_out[0]));
    CHECK(skin3_put_pose(&g_pass, NULL, 1) == 0);   /* outside a frame (and nothing given): refused */
    CHECK(depth3_begin(&g_pass, NULL));
    Skin3Matrix m[SKIN3_MAX_BONES];
    for (int i = 0; i < SKIN3_MAX_BONES; i++) SDL_memset(&m[i], 0, sizeof m[i]);
    const int bones = 17;
    Uint32 last = 0, accepted = 0;
    for (int i = 0; i < SKIN3_MAX_ROWS; i++) {   /* far more than fit */
        const Uint32 h = skin3_put_pose(&g_pass, m, bones);
        if (h == 0) break;
        CHECK(h > last && h - 1u + (Uint32)(bones * SKIN3_ROWS_BONE) <= SKIN3_MAX_ROWS);
        last = h;
        accepted++;
    }
    const Skin3Stats full = skin3_stats(&g_pass);
    CHECK(accepted == (Uint32)(SKIN3_MAX_ROWS / (bones * SKIN3_ROWS_BONE)));
    CHECK(full.rows <= SKIN3_MAX_ROWS && full.dropped == 1);
    Skin3Palette pal;
    SDL_memset(&pal, 0, sizeof pal);
    const Uint32 room = SKIN3_MAX_ROWS - full.rows;   /* what is left: a palette fits only if 8 rows do */
    const Uint32 p = skin3_put_palette(&g_pass, &pal);
    CHECK((room >= SKIN3_PAINTS) == (p != 0));
    CHECK(skin3_stats(&g_pass).rows <= SKIN3_MAX_ROWS);
    CHECK(skin3_put_pose(&g_pass, m, 0) == 0 && skin3_put_pose(&g_pass, m, SKIN3_MAX_BONES + 1) == 0);
    depth3_end(&g_pass, NULL, NULL);
    CHECK(depth3_begin(&g_pass, NULL));   /* a new frame: the rows are free again */
    CHECK(skin3_stats(&g_pass).rows == 0 && skin3_put_pose(&g_pass, m, bones) == 1u);
    depth3_end(&g_pass, NULL, NULL);
    depth3_shutdown(&g_pass);
}

static void test_collecting_draw(void)
{
    const Skin3Body body = skin3_body_random(7);
    Skin3Skeleton skel;
    Skin3Build b;
    skin3_build_begin(&b, g_verts[0], SKIN3_FIGURE_MAX_VERTICES, g_numbers[0], SKIN3_FIGURE_MAX_INDICES);
    CHECK(skin3_human_build(&body, 2, &skel, &b));
    depth3_begin_collect(&g_pass, g_out, (Uint32)(sizeof g_out / sizeof g_out[0]));
    Skin3Mesh mesh;
    REQUIRE(skin3_mesh_init(&mesh, &g_pass, b.vertices, b.vertex_count, b.indices, b.index_count));
    CHECK(mesh.bones == SKIN3_HUMAN_BONES && mesh.id == 1 && mesh.radius > 0.5f);
    const Skin3Gait gait = skin3_human_gait(&body);
    const Skin3Motion motion = { .speed = gait.walk_speed, .phase = 0.25f };
    Skin3Pose pose;
    skin3_human_pose(&skel, &gait, &motion, &pose);
    Skin3Matrix m[SKIN3_MAX_BONES];
    const int n = skin3_pose_matrices(&skel, &pose, m, SKIN3_MAX_BONES);
    const Skin3Palette pal = skin3_human_palette(7, &body);
    CHECK(depth3_begin(&g_pass, NULL));
    const Uint32 posed = skin3_put_pose(&g_pass, m, n), paint = skin3_put_palette(&g_pass, &pal);
    const Uint32 short_pose = skin3_put_pose(&g_pass, m, 4);
    const Depth3Instance at = depth3_instance(vec3(3, 0, 4), 0.0f, 1.0f);
    skin3_draw(&g_pass, &mesh, &at, posed, paint);
    CHECK(g_pass.count == mesh.index_count && g_pass.dropped == 0);
    const Depth3Vertex want = skin3_vertex_posed(&mesh.vertices[mesh.indices[5]], m, &pal, &at);
    CHECK(near(g_out[5].x, want.x) && near(g_out[5].y, want.y) && near(g_out[5].z, want.z) && near(g_out[5].r, want.r));
    skin3_draw(&g_pass, &mesh, &at, short_pose, paint);   /* a pose of 4 bones for a mesh of 17: refused */
    skin3_draw(&g_pass, &mesh, &at, paint, 0);            /* a palette's handle is no pose */
    skin3_draw(&g_pass, &mesh, &at, 999999u, 0);          /* not a handle of this frame */
    CHECK(g_pass.count == mesh.index_count && skin3_stats(&g_pass).dropped == 3 && skin3_stats(&g_pass).draws == 1);
    depth3_end(&g_pass, NULL, NULL);
    CHECK(skin3_mesh_bake(&mesh, m, &pal, g_out, mesh.index_count) == mesh.index_count);
    CHECK(skin3_mesh_bake(&mesh, m, &pal, g_out, mesh.index_count - 1u) == 0);
    skin3_mesh_release(&mesh);
    CHECK(mesh.vertices == NULL && mesh.index_count == 0);
    skin3_mesh_release(&mesh);   /* twice: safe */
    depth3_shutdown(&g_pass);
}

static void test_gaits(void)
{
    const Skin3Body body = skin3_body_random(3);
    const Skin3Gait g = skin3_human_gait(&body);
    CHECK(g.walk_speed > 0.5f && g.run_speed > g.walk_speed && g.run_cycle > g.walk_cycle);
    float walk, run;
    skin3_gait_mix(&g, 0.0f, &walk, &run);
    CHECK(walk == 0.0f && run == 0.0f);
    skin3_gait_mix(&g, g.walk_speed, &walk, &run);
    CHECK(near(walk, 1.0f) && near(run, 0.0f));
    skin3_gait_mix(&g, g.run_speed, &walk, &run);
    CHECK(near(run, 1.0f) && near(walk, 0.0f));
    float phase = 0.9f;
    for (int i = 0; i < 1000; i++) {
        phase = skin3_gait_advance(&g, phase, g.run_speed, 1.0f / 60.0f);
        CHECK(phase >= 0.0f && phase < 1.0f);
    }
    CHECK(skin3_gait_advance(&g, 0.3f, 0.0f, 1.0f) == 0.3f);   /* standing: the phase stays */
    Skin3Skeleton skel;
    Skin3Build b;
    skin3_build_begin(&b, g_verts[0], SKIN3_FIGURE_MAX_VERTICES, g_numbers[0], SKIN3_FIGURE_MAX_INDICES);
    CHECK(skin3_human_build(&body, 1, &skel, &b));
    /* Walking: at a quarter cycle the left foot is ahead of the right, at three quarters behind. */
    Skin3Pose pose;
    const Vec3 lfoot = skel.bones[SKIN3_HUMAN_L_FOOT].joint, rfoot = skel.bones[SKIN3_HUMAN_R_FOOT].joint;
    skin3_human_pose(&skel, &g, &(Skin3Motion){ .speed = g.walk_speed, .phase = 0.25f }, &pose);
    CHECK(skin3_pose_point(&skel, &pose, SKIN3_HUMAN_L_FOOT, lfoot).z > skin3_pose_point(&skel, &pose, SKIN3_HUMAN_R_FOOT, rfoot).z + 0.1f);
    skin3_human_pose(&skel, &g, &(Skin3Motion){ .speed = g.walk_speed, .phase = 0.75f }, &pose);
    CHECK(skin3_pose_point(&skel, &pose, SKIN3_HUMAN_L_FOOT, lfoot).z < skin3_pose_point(&skel, &pose, SKIN3_HUMAN_R_FOOT, rfoot).z - 0.1f);
    /* Sitting: the hips come down to about knee height. */
    const Vec3 hips = skel.bones[SKIN3_HUMAN_HIPS].joint;
    skin3_human_pose(&skel, &g, &(Skin3Motion){ .sit = 1.0f }, &pose);
    const float seat = skin3_pose_point(&skel, &pose, SKIN3_HUMAN_HIPS, hips).y;
    CHECK(SDL_fabsf(seat - skel.bones[SKIN3_HUMAN_L_SHIN].joint.y) < 0.05f);
    /* The same numbers, the same pose. */
    Skin3Pose again;
    skin3_human_pose(&skel, &g, &(Skin3Motion){ .sit = 1.0f }, &again);
    CHECK(SDL_memcmp(&pose, &again, sizeof pose) == 0);
    /* An animal trots: its legs move; it sits down: its pelvis comes down. */
    const Skin3Beast dog = skin3_beast_default(SKIN3_DOG);
    const Skin3Gait dg = skin3_beast_gait(&dog);
    skin3_build_begin(&b, g_verts[0], SKIN3_FIGURE_MAX_VERTICES, g_numbers[0], SKIN3_FIGURE_MAX_INDICES);
    CHECK(skin3_beast_build(&dog, 1, &skel, &b));
    const Vec3 paw = skel.bones[SKIN3_BEAST_FL_FOOT].joint, pelvis = skel.bones[SKIN3_BEAST_PELVIS].joint;
    skin3_beast_pose(&skel, &dg, &(Skin3Motion){ .speed = dg.run_speed, .phase = 0.25f }, &pose);
    skin3_beast_pose(&skel, &dg, &(Skin3Motion){ .speed = dg.run_speed, .phase = 0.75f }, &again);
    CHECK(SDL_fabsf(skin3_pose_point(&skel, &pose, SKIN3_BEAST_FL_FOOT, paw).z - skin3_pose_point(&skel, &again, SKIN3_BEAST_FL_FOOT, paw).z) > 0.05f);
    skin3_beast_pose(&skel, &dg, &(Skin3Motion){ .sit = 1.0f }, &pose);
    CHECK(skin3_pose_point(&skel, &pose, SKIN3_BEAST_PELVIS, pelvis).y < pelvis.y - 0.1f);
}

/* True when (x, z) lies inside the polygon 'p' of 'n' points (seen from above). */
static bool inside_xz(const Depth3Vertex *p, int n, float x, float z)
{
    bool in = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        if ((p[i].z > z) != (p[j].z > z) && x < (p[j].x - p[i].x) * (z - p[i].z) / (p[j].z - p[i].z) + p[i].x) in = !in;
    }
    return in;
}

/* The vertices of 'b' wholly one bone's ('pure'), or shared by 'bone' and
 * 'other' (a joint's ring), in the order they were made, into 'out' (room
 * for 'max'); how many. */
static int ring_of(const Skin3Build *b, int bone, int other, const Skin3Vertex **out, int max)
{
    int n = 0;
    for (Uint32 i = 0; i < b->vertex_count && n < max; i++) {
        const Skin3Vertex *v = &b->vertices[i];
        bool has = false, shares = false;
        for (int k = 0; k < SKIN3_WEIGHTS; k++) {
            has = has || (v->bone[k] == bone && v->weight[k] >= (other < 0 ? 255 : 80));
            shares = shares || (other >= 0 && v->bone[k] == other && v->weight[k] >= 80);
        }
        if (has && (other < 0 || shares)) out[n++] = v;
    }
    return n;
}

/* The hem of a skirted figure posed by 'm': the skirt's lowest ring (the
 * lowest vertices painted as the bottom), in order, into 'hem' (room for
 * 64); how many, and the hem's height as made into '*low'. */
static int skirt_hem(const Skin3Build *b, const Skin3Matrix *m, Depth3Vertex *hem, float *low)
{
    *low = 1e9f;
    for (Uint32 i = 0; i < b->vertex_count; i++) {
        if (b->vertices[i].paint == SKIN3_PAINT_BOTTOM) *low = SDL_min(*low, b->vertices[i].y);
    }
    int n = 0;
    for (Uint32 i = 0; i < b->vertex_count && n < 64; i++) {
        const Skin3Vertex *v = &b->vertices[i];
        if (v->paint == SKIN3_PAINT_BOTTOM && v->y < *low + 0.002f) hem[n++] = skin3_vertex_posed(v, m, NULL, NULL);
    }
    return n;
}

/* How many points of a skirted figure's legs, taken where the legs pass
 * the skirt's hem, stand outside the hem (seen from above) in the pose of
 * 'motion': a leg through the cloth. Each point lies between a vertex of
 * the thigh's ring and the same one of the knee's, at the hem's height.
 * -1: the figure's rings were not found. */
static int legs_through_skirt(const Skin3Build *b, const Skin3Skeleton *skel, const Skin3Gait *gait, const Skin3Motion *motion)
{
    Skin3Pose pose;
    skin3_human_pose(skel, gait, motion, &pose);
    Skin3Matrix m[SKIN3_MAX_BONES];
    if (skin3_pose_matrices(skel, &pose, m, SKIN3_MAX_BONES) == 0) return -1;
    static Depth3Vertex hem[64];
    float low;
    const int n = skirt_hem(b, m, hem, &low);
    int out = 0;
    if (n < 6) return -1;
    static const int THIGH[2] = { SKIN3_HUMAN_L_THIGH, SKIN3_HUMAN_R_THIGH }, SHIN[2] = { SKIN3_HUMAN_L_SHIN, SKIN3_HUMAN_R_SHIN };
    for (int s = 0; s < 2; s++) {
        const Skin3Vertex *upper[64], *knee[64];
        const int nu = ring_of(b, THIGH[s], -1, upper, 64), nk = ring_of(b, THIGH[s], SHIN[s], knee, 64);
        if (nu < 3 || nu != nk) return -1;
        for (int i = 0; i < nu; i++) {
            const float f = SDL_clamp((upper[i]->y - low) / SDL_max(upper[i]->y - knee[i]->y, 1e-4f), 0.0f, 1.0f);
            const Depth3Vertex p0 = skin3_vertex_posed(upper[i], m, NULL, NULL), p1 = skin3_vertex_posed(knee[i], m, NULL, NULL);
            out += inside_xz(hem, n, p0.x + (p1.x - p0.x) * f, p0.z + (p1.z - p0.z) * f) ? 0 : 1;
        }
    }
    return out;
}

/* How many points of a skirted figure's thighs under the cloth stand
 * outside it (seen from above) in the pose of 'motion': skin showing
 * through. Each point of the leg's top two rings is held against the
 * skirt's own outline at that point's height: between the skirt's ring at
 * the hips and its hem, vertex by vertex. -1: the rings were not found. */
static int thighs_through_skirt(const Skin3Build *b, const Skin3Skeleton *skel, const Skin3Gait *gait, const Skin3Motion *motion)
{
    Skin3Pose pose;
    skin3_human_pose(skel, gait, motion, &pose);
    Skin3Matrix m[SKIN3_MAX_BONES];
    if (skin3_pose_matrices(skel, &pose, m, SKIN3_MAX_BONES) == 0) return -1;
    static Depth3Vertex ring[64], hem[64], at[64];
    float low, high = 0.0f;   /* the heights, as made, of the hem and of the skirt's ring at the hips */
    const int hem_n = skirt_hem(b, m, hem, &low);
    int n = 0, legs = 0, out = 0;
    for (int pass = 0; pass < 2; pass++) {   /* the skirt's ring first, then the legs' points against the skirt */
        for (Uint32 i = 0; i < b->vertex_count; i++) {
            const Skin3Vertex *v = &b->vertices[i];
            int hips = 0, thigh = 0;
            for (int k = 0; k < SKIN3_WEIGHTS; k++) {
                if (v->bone[k] == SKIN3_HUMAN_HIPS) hips += v->weight[k];
                if (v->bone[k] == SKIN3_HUMAN_L_THIGH || v->bone[k] == SKIN3_HUMAN_R_THIGH) thigh += v->weight[k];
            }
            if (pass == 0 && v->paint == SKIN3_PAINT_BOTTOM && thigh > 0 && hips > 128 && n < 64) {
                high = v->y;
                ring[n++] = skin3_vertex_posed(v, m, NULL, NULL);
            } else if (pass == 1 && n == hem_n && v->paint == SKIN3_PAINT_SKIN && thigh > 0 && hips + thigh == 255) {
                const float f = SDL_clamp((high - v->y) / SDL_max(high - low, 1e-4f), 0.0f, 1.0f);   /* 0 at the hips .. 1 at the hem */
                for (int k = 0; k < n; k++) {
                    at[k].x = ring[k].x + (hem[k].x - ring[k].x) * f;
                    at[k].z = ring[k].z + (hem[k].z - ring[k].z) * f;
                }
                const Depth3Vertex p = skin3_vertex_posed(v, m, NULL, NULL);
                legs++;
                out += inside_xz(at, n, p.x, p.z) ? 0 : 1;
            }
        }
    }
    return n >= 6 && n == hem_n && legs >= 6 ? out : -1;
}

/* A skirt follows the legs: walking, no leg comes through its hem at the
 * two finer levels of detail (the coarsest has square limbs: a corner may
 * show); running, at its longest stride, a few points at most, where the
 * cloth shared by both thighs lags between them; and no skin of the thighs
 * shows through the cloth at the hips. (Sitting is not measured
 * this way: the thighs lie flat, and from above a hem has no inside.) */
static void test_skirt(void)
{
    const Skin3Body body = { .height = 1.68f, .build = 0.4f, .sex = 0.9f, .age = 0.3f, .hair = SKIN3_HAIR_LONG, .skirt = true };
    const Skin3Gait g = skin3_human_gait(&body);
    int walking = 0, coarse = 0, running = 0, hips = 0;
    for (int lod = 0; lod < SKIN3_FIGURE_LODS; lod++) {
        Skin3Skeleton skel;
        Skin3Build b;
        skin3_build_begin(&b, g_verts[0], SKIN3_FIGURE_MAX_VERTICES, g_numbers[0], SKIN3_FIGURE_MAX_INDICES);
        REQUIRE(skin3_human_build(&body, lod, &skel, &b));
        CHECK(legs_through_skirt(&b, &skel, &g, &(Skin3Motion){ 0 }) == 0);   /* standing: inside, and the rings were found */
        for (int k = 0; k < 16; k++) {
            const float phase = (float)k / 16.0f;
            const int walk = legs_through_skirt(&b, &skel, &g, &(Skin3Motion){ .speed = g.walk_speed, .phase = phase });
            hips += thighs_through_skirt(&b, &skel, &g, &(Skin3Motion){ .speed = g.walk_speed, .phase = phase });
            if (lod < SKIN3_FIGURE_LODS - 1) walking += walk;
            else coarse += walk;
            running = SDL_max(running, legs_through_skirt(&b, &skel, &g, &(Skin3Motion){ .speed = g.run_speed, .phase = phase }));
        }
    }
    printf("  skirt: leg points through the hem: walking %d (coarsest level %d), running %d at most in a pose\n", walking, coarse, running);
    printf("  skirt: thigh points through the cloth at the hips, walking: %d\n", hips);
    CHECK(walking == 0 && coarse <= 8 && running <= 4);
    CHECK(hips == 0);   /* the thighs under the cloth are slimmer than it: no skin shows at the hips */
}

int main(void)
{
    printf("test_skin3d\n");
    test_sizes();
    test_turns();
    test_skeleton_maths();
    test_weights_and_vertex();
    test_people();
    test_animals();
    test_rows_never_overrun();
    test_collecting_draw();
    test_gaits();
    test_skirt();
    return test_finish();
}

/* =============================================================================
 * tests/test_facet3d.c: the faceted shape kit (render3d/facet3d.h), with no
 * window and no GPU
 *
 * The shapes write vertices into an array here; then the checks:
 *   - strips, panels and lathes write whole triangles, every normal of
 *     length 1, every triangle's corners anticlockwise seen from its normal;
 *   - the lit side is the one facet3d.h documents: a floor walked near to
 *     far faces up, a lathe's bands face out of the axis;
 *   - a strip is cut into pieces no longer than the builder's 'piece';
 *   - a bend is applied to every point and normal;
 *   - the finish table gives each colour its shine code, a colour not in
 *     it the pattern alone; a full table refuses; a lathe's chamfers take
 *     the edge colour when the finish says so;
 *   - the build stops at 'max', whole triangles only;
 *   - the same calls give the same bytes.
 * The arrays are 'static': too big for the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/facet3d.h"

enum { CAP = 8192 };
static Depth3Vertex g_buf[CAP];
static Depth3Vertex g_again[CAP];

static const Color SILVER = { 0.6f, 0.62f, 0.64f, 1.0f };
static const Color EDGE   = { 0.8f, 0.82f, 0.84f, 1.0f };
static const Color RED    = { 0.5f, 0.05f, 0.05f, 1.0f };

static Vec3 pos(const Depth3Vertex *v) { return vec3(v->x, v->y, v->z); }
static Vec3 nrm(const Depth3Vertex *v) { return vec3(v->nx, v->ny, v->nz); }

/* Every vertex's normal has length 1, and each triangle's corners turn
 * anticlockwise seen from its normal (its lit side is its front). */
static bool triangles_sound(const Depth3Vertex *buf, int count)
{
    if (count % 3 != 0) return false;
    for (int i = 0; i < count; i += 3) {
        for (int k = 0; k < 3; k++) {
            if (SDL_fabsf(vec3_length(nrm(&buf[i + k])) - 1.0f) > 1e-3f) return false;
        }
        const Vec3 cross = vec3_cross(vec3_sub(pos(&buf[i + 1]), pos(&buf[i])), vec3_sub(pos(&buf[i + 2]), pos(&buf[i])));
        if (vec3_dot(cross, nrm(&buf[i])) < 0.0f) return false;
    }
    return true;
}

/* A floor walked near to far (z from 1 to -1 at y 0) faces up, and is cut
 * into pieces no longer than 'piece': 4 m at 0.5 m, 8 pieces, 16 triangles. */
static void test_strip(void)
{
    Facet3Build b;
    facet3_build_init(&b, g_buf, CAP);
    b.piece = 0.5f;
    facet3_strip(&b, 0.0f, 4.0f, facet3_pt(1.0f, 0.0f), facet3_pt(-1.0f, 0.0f), SILVER, 0.0f);
    CHECK(b.count == 16 * 3 && triangles_sound(g_buf, b.count));
    bool up = true;
    for (int i = 0; i < b.count; i++) up = up && g_buf[i].ny > 0.999f;
    CHECK(up);
    /* The far wall (z -1, walked up) faces the near side, +z. */
    const Facet3Pt n = facet3_line_normal(facet3_pt(-1.0f, 0.0f), facet3_pt(-1.0f, 2.0f));
    CHECK(SDL_fabsf(n.z - 1.0f) < 1e-6f && SDL_fabsf(n.y) < 1e-6f);
    /* A quad is lit on its hint's side, whichever way its corners go round. */
    facet3_build_init(&b, g_buf, CAP);
    facet3_quad(&b, vec3(0, 0, 0), vec3(1, 0, 0), vec3(1, 0, 1), vec3(0, 0, 1), vec3(0, -1, 0), RED);
    CHECK(b.count == 6 && triangles_sound(g_buf, b.count) && g_buf[0].ny < -0.999f);
}

/* A panel: whole triangles, sound, all lit on the facet's side or leaning
 * back from it (none faces away), the face raised by the bevel; too short a
 * facet is a plain strip. */
static void test_panel(void)
{
    Facet3Build b;
    facet3_build_init(&b, g_buf, CAP);
    b.panel_face = SILVER;
    b.edge = EDGE;
    b.bevel = 0.05f;
    facet3_panel(&b, 0.0f, 2.0f, facet3_pt(1.0f, 0.0f), facet3_pt(-1.0f, 0.0f));   /* a floor panel */
    CHECK(b.count > 0 && triangles_sound(g_buf, b.count));
    bool lit_up = true, face_raised = true, has_edge = false;
    for (int i = 0; i < b.count; i++) {
        lit_up = lit_up && g_buf[i].ny > 0.0f;
        if (g_buf[i].r == SILVER.r) face_raised = face_raised && SDL_fabsf(g_buf[i].y - 0.05f) < 1e-5f;
        has_edge = has_edge || g_buf[i].r == EDGE.r;
    }
    CHECK(lit_up && face_raised && has_edge);

    facet3_build_init(&b, g_buf, CAP);
    b.panel_face = SILVER;
    b.bevel = 0.05f;
    facet3_panel(&b, 0.0f, 0.1f, facet3_pt(1.0f, 0.0f), facet3_pt(-1.0f, 0.0f));   /* 0.1 m: less than 3 bevels */
    CHECK(b.count == 6 && g_buf[0].r == SILVER.r);
}

/* A lathe of 6 sides up the y axis: a band of 12 quads (faces and
 * chamfers), sound, every normal pointing out of the axis; chamfered
 * corners in the edge colour for a finish that says so. Sharp (chamfer 0):
 * the faces alone. */
static void test_lathe(void)
{
    const Facet3LatheAxis ax = { vec3(0, 0, 0), vec3(0, 1, 0), vec3(1, 0, 0), vec3(0, 0, 1), 6, 0.0f };
    const Facet3LathePt prof[2] = { { 0.0f, 1.0f, SILVER, 0.0f }, { 3.0f, 1.0f, SILVER, 0.0f } };
    Facet3Build b;
    facet3_build_init(&b, g_buf, CAP);
    b.edge = EDGE;
    CHECK(facet3_finish_add(&b, SILVER, 0.5f, 0.3f, true));
    facet3_lathe(&b, &ax, prof, 2);
    CHECK(b.count == 12 * 2 * 3 && triangles_sound(g_buf, b.count));
    bool outward = true;
    int edges = 0;
    for (int i = 0; i < b.count; i++) {
        const Vec3 radial = vec3(g_buf[i].x, 0.0f, g_buf[i].z);
        outward = outward && vec3_dot(radial, nrm(&g_buf[i])) > 0.0f && SDL_fabsf(g_buf[i].ny) < 1e-5f;
        if (g_buf[i].r == EDGE.r) edges++;
    }
    CHECK(outward && edges == 6 * 2 * 3);

    facet3_build_init(&b, g_buf, CAP);
    b.chamfer = 0.0f;
    facet3_lathe(&b, &ax, prof, 2);
    CHECK(b.count == 6 * 2 * 3 && triangles_sound(g_buf, b.count));
}

/* A bend that lifts every point by 10 and turns every normal upside down:
 * both are seen in what is written. */
static void lift_and_flip(const void *user, Vec3 p, Vec3 n, Vec3 *out_p, Vec3 *out_n)
{
    const float lift = *(const float *)user;   /* the caller's number, borrowed */
    *out_p = vec3_add(p, vec3(0.0f, lift, 0.0f));
    *out_n = vec3_scale(n, -1.0f);
}

static void test_bend(void)
{
    static const float LIFT = 10.0f;
    Facet3Build b;
    facet3_build_init(&b, g_buf, CAP);
    b.bend = lift_and_flip;
    b.bend_user = &LIFT;
    facet3_strip(&b, 0.0f, 1.0f, facet3_pt(1.0f, 0.0f), facet3_pt(-1.0f, 0.0f), SILVER, 0.0f);
    bool bent = b.count == 6;
    for (int i = 0; i < b.count; i++) bent = bent && g_buf[i].y == 10.0f && g_buf[i].ny < -0.999f;
    CHECK(bent);
}

/* The finish table: a colour in it gets its shine over the pattern, one
 * not in it the pattern alone; adding a colour twice changes its line; a
 * full table refuses. */
static void test_finishes(void)
{
    Facet3Build b;
    facet3_build_init(&b, g_buf, CAP);
    b.pattern = depth3_material_code(DEPTH3_PATTERN_PANELS, 0, 0.0f);
    CHECK(facet3_finish_add(&b, SILVER, 0.55f, 0.35f, false));
    CHECK(facet3_finish_add(&b, SILVER, 0.9f, 0.9f, false) && b.finish_count == 1);
    const float shiny = depth3_material_shine(b.pattern, 0.9f, 0.9f);
    CHECK(facet3_finish_code(&b, SILVER) == shiny && facet3_finish_code(&b, RED) == b.pattern);
    facet3_strip(&b, 0.0f, 1.0f, facet3_pt(1.0f, 0.0f), facet3_pt(-1.0f, 0.0f), SILVER, 0.0f);
    facet3_strip(&b, 0.0f, 1.0f, facet3_pt(1.0f, 0.0f), facet3_pt(-1.0f, 0.0f), RED, 0.0f);
    CHECK(b.count == 12 && g_buf[0].pattern == shiny && g_buf[6].pattern == b.pattern);
    for (int i = 1; i < FACET3_MAX_FINISHES; i++) CHECK(facet3_finish_add(&b, (Color){ (float)i, 0, 0, 1 }, 0.1f, 0.1f, false));
    CHECK(!facet3_finish_add(&b, RED, 0.5f, 0.5f, false) && b.finish_count == FACET3_MAX_FINISHES);
}

/* 'max' is never passed, whole triangles only: 10 vertices of room take 3
 * triangles of a strip of 8, and nothing is written after them. */
static void test_max(void)
{
    SDL_memset(g_buf, 0, sizeof g_buf);
    Facet3Build b;
    facet3_build_init(&b, g_buf, 10);
    b.piece = 0.5f;
    facet3_strip(&b, 0.0f, 2.0f, facet3_pt(1.0f, 0.0f), facet3_pt(-1.0f, 0.0f), SILVER, 0.0f);
    CHECK(b.count == 9 && g_buf[9].ny == 0.0f && g_buf[10].ny == 0.0f);
}

/* The same calls give the same vertices, bit for bit. */
static int build_all(Depth3Vertex *out)
{
    const Facet3LatheAxis ax = { vec3(5, 0, 0), vec3(0, 1, 0), vec3(1, 0, 0), vec3(0, 0, 1), 8, 0.2f };
    const Facet3LathePt prof[3] = { { 0.0f, 0.0f, RED, 0.0f }, { 0.0f, 0.5f, RED, 0.0f }, { 2.0f, 0.4f, SILVER, 1.5f } };
    Facet3Build b;
    facet3_build_init(&b, out, CAP);
    (void)facet3_finish_add(&b, SILVER, 0.5f, 0.5f, true);
    facet3_panel(&b, 0.0f, 3.0f, facet3_pt(-1.0f, 0.0f), facet3_pt(-1.0f, 2.0f));
    facet3_lathe(&b, &ax, prof, 3);
    const Facet3Pt fan[4] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    facet3_fan(&b, 2.0f, -1.0f, fan, 4, RED);
    return b.count;
}

static void test_deterministic(void)
{
    const int a = build_all(g_buf), b = build_all(g_again);
    CHECK(a > 0 && a == b && triangles_sound(g_buf, a));
    CHECK(SDL_memcmp(g_buf, g_again, (size_t)a * sizeof(Depth3Vertex)) == 0);
}

int main(void)
{
    printf("test_facet3d\n");
    test_strip();
    test_panel();
    test_lathe();
    test_bend();
    test_finishes();
    test_max();
    test_deterministic();
    return test_finish();
}

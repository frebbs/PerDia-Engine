/* =============================================================================
 * tests/test_depth3d_particles.c: particles on the GPU (render3d/depth3d_particles.h), headless
 *
 * The shader's own sums (assets/shaders/engine_particles3d.glsl, compiled as
 * C by the engine: depth3d_particles_sums.c) held to known answers:
 *   - the HASH: the same numbers for the same seed and index, spread over 0..1;
 *   - a SPAWN: every way inside its cone (none outside, a straight one exact,
 *     the cap filled evenly), every speed, life and place in its range;
 *   - a STEP: a free fall against x_n = x_0 + n v_0 dt + g dt^2 n (n + 1) / 2,
 *     a drag alone against v_n = w + (v_0 - w) e^n, and the velocity a drag
 *     and gravity settle at, wind + g dt e / (1 - e);
 *   - a BOUNCE off a floor (bounce and friction), a velocity leaving kept;
 *     what counts as a HIT (in front, then behind by less than the thickness);
 *   - the CAMERA's sums: a point's pixel and distance as depth3_project's,
 *     taken back to the point; a solid's normal from its pixels' points, an
 *     outline's far neighbour not tilting it;
 *   - a particle's QUAD: dead ones empty, size and colour over life, the
 *     tint, the fade in, the stretch along its motion.
 * The CPU side (a collecting pass, no GPU):
 *   - a STREAM's counts add up to rate x time, the same however split;
 *   - the PLAN of a run of ticks is the same in frames of one tick and in
 *     frames of several: the same emissions, and the same particles after
 *     the CPU reference runs them (what makes a replay's picture repeat);
 *   - a BURST is made once, in the frame whose ticks hold its tick, never
 *     for a tick passed or to come; a particle born late in a frame is
 *     stepped only from its tick on;
 *   - the RING: its live stretch grows and empties with the lives, the
 *     oldest are cut when it is full (counted), a clock going back clears it,
 *     a long gap is stepped at most DEPTH3_PARTICLES_MAX_STEPS ticks and the
 *     particles in flight pause through the rest (the ring keeps them);
 *   - the KINDS: equal ones share a slot, one past the slots is refused, a
 *     slot is free again once its particles' lives are up;
 *   - nothing is made for a pass that never emits; calls outside a frame
 *     are refused; the list and the block as the shader reads them.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_TICK_DT, GAME_WIDTH, GAME_HEIGHT */
#include "render3d/depth3d_particles.h"
#include "render3d/depth3d_particles_internal.h"

static const float DT = GAME_TICK_DT;

static bool near(float a, float b, float tolerance)
{
    return SDL_fabsf(a - b) <= tolerance * SDL_max(1.0f, SDL_fabsf(b));
}

static P3Vec4 v4(float x, float y, float z, float w)
{
    return (P3Vec4){ x, y, z, w };
}

static float length3(P3Vec3 v)
{
    return SDL_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

/* ---- The shader's sums ------------------------------------------------------ */

static void test_hash(void)
{
    CHECK(p3_hash(7u, 3u) == p3_hash(7u, 3u));
    CHECK(p3_hash(7u, 3u) != p3_hash(7u, 4u) && p3_hash(7u, 3u) != p3_hash(8u, 3u));
    CHECK(depth3_particles_hash(7u, 3u) == p3_hash(7u, 3u));
    /* 0..1, never 1, and even: a tenth of them in each tenth, give or take. */
    int tenths[10] = { 0 };
    bool in_range = true;
    for (Uint32 i = 0; i < 10000; i++) {
        const float u = p3_unit(p3_hash(1u, i));
        in_range = in_range && u >= 0.0f && u < 1.0f;
        tenths[SDL_clamp((int)(u * 10.0f), 0, 9)]++;
    }
    CHECK(in_range);
    for (int t = 0; t < 10; t++) CHECK(tenths[t] > 900 && tenths[t] < 1100);
    CHECK(p3_unit(0xFFFFFFFFu) < 1.0f);
}

static void test_spawn(void)
{
    const P3Vec4 at = v4(1.0f, 2.0f, 3.0f, 0.5f), speed = v4(2.0f, 5.0f, 1.0f, 0.0f), base = v4(0, 0, 0, 0);
    const float spread = 0.4f;
    const P3Vec4 dir = v4(0.0f, 0.6f, 0.8f, spread);
    bool inside = true, speeds = true, lives = true, places = true, seeds = true;
    double cos_sum = 0.0;
    const int N = 4000;
    for (int i = 0; i < N; i++) {
        const P3State s = p3_spawn(at, dir, speed, base, 1.0f, 3.0f, 99u, (Uint32)i);
        const float sp = length3(s.vel);
        const float c = (s.vel.x * dir.x + s.vel.y * dir.y + s.vel.z * dir.z) / sp;
        inside = inside && c >= SDL_cosf(spread) - 1e-5f;
        speeds = speeds && sp >= 2.0f - 1e-4f && sp <= 5.0f + 1e-4f;
        lives = lives && s.life >= 1.0f && s.life <= 3.0f && s.age == 0.0f;
        const P3Vec3 off = { s.pos.x - at.x, s.pos.y - at.y, s.pos.z - at.z };
        places = places && length3(off) <= at.w + 1e-5f;
        seeds = seeds && s.seed >= 0.0f && s.seed < 1.0f;
        cos_sum += (double)c;
    }
    CHECK(inside && speeds && lives && places && seeds);
    /* Even over the cap: the mean cosine is half way between cos(spread) and 1. */
    CHECK(SDL_fabs(cos_sum / N - 0.5 * (1.0 + SDL_cos(spread))) < 0.002);
    /* Straight (no spread), from a point: exactly along the way, at the speed, from the place. */
    const P3State s = p3_spawn(v4(1, 2, 3, 0), v4(0.0f, 0.0f, -1.0f, 0.0f), v4(4, 4, 1, 0), v4(1, 0, 0, 0), 2.0f, 2.0f, 5u, 1u);
    CHECK(near(s.vel.x, 1.0f, 1e-5f) && near(s.vel.y, 0.0f, 1e-5f) && near(s.vel.z, -4.0f, 1e-5f));
    CHECK(s.pos.x == 1.0f && s.pos.y == 2.0f && s.pos.z == 3.0f && s.life == 2.0f);
    /* Every way (spread pi): both halves get about half. */
    int below = 0;
    for (int i = 0; i < N; i++) {
        if (p3_spawn(at, v4(0, 1, 0, SDL_PI_F), speed, base, 1, 1, 3u, (Uint32)i).vel.y < 0.0f) below++;
    }
    CHECK(below > N * 45 / 100 && below < N * 55 / 100);
}

static void test_move(void)
{
    /* A free fall, 60 ticks: x_n = x_0 + n v_0 dt + g dt^2 n (n + 1) / 2 (semi-implicit Euler). */
    P3State s = { { 0, 10, 0 }, { 2, 3, 0 }, 0, 5, 0 };
    for (int i = 0; i < 60; i++) s = p3_move(s, v4(0, -9.81f, 0, 0), v4(0, 0, 0, 0), DT);
    const float n = 60.0f;
    CHECK(near(s.pos.x, 2.0f * n * DT, 1e-5f));
    CHECK(near(s.pos.y, 10.0f + 3.0f * n * DT - 9.81f * DT * DT * n * (n + 1.0f) * 0.5f, 1e-5f));
    CHECK(near(s.vel.y, 3.0f - 9.81f * n * DT, 1e-5f) && near(s.age, 1.0f, 1e-5f));
    /* A drag alone towards a wind: v_n = w + (v_0 - w) e^n. */
    P3State d = { { 0, 0, 0 }, { 5, 0, -1 }, 0, 5, 0 };
    for (int i = 0; i < 90; i++) d = p3_move(d, v4(0, 0, 0, 2.0f), v4(1, 0, 1, 0), DT);
    const float e90 = SDL_expf(-2.0f * DT * 90.0f);
    CHECK(near(d.vel.x, 1.0f + 4.0f * e90, 1e-5f) && near(d.vel.z, 1.0f - 2.0f * e90, 1e-5f));
    /* Gravity and drag settle at wind + g dt e / (1 - e), near g / drag. */
    P3State t = { { 0, 0, 0 }, { 0, 0, 0 }, 0, 100, 0 };
    for (int i = 0; i < 2000; i++) t = p3_move(t, v4(0, -10.0f, 0, 3.0f), v4(0, 0, 0, 0), DT);
    const float e = SDL_expf(-3.0f * DT);
    CHECK(near(t.vel.y, -10.0f * DT * e / (1.0f - e), 1e-4f));
    CHECK(SDL_fabsf(t.vel.y - (-10.0f / 3.0f)) < 0.1f);
}

static void test_bounce_and_hits(void)
{
    const P3State s = { { 0, -0.1f, 0 }, { 1, -2, 0 }, 0.5f, 1, 0 };
    const P3State b = p3_bounce(s, (P3Vec3){ 0, 0.05f, 0 }, (P3Vec3){ 0, 1, 0 }, 0.5f, 0.25f);
    CHECK(b.pos.y == 0.05f && near(b.vel.x, 0.75f, 1e-6f) && near(b.vel.y, 1.0f, 1e-6f) && b.vel.z == 0.0f);
    CHECK(b.age == s.age && b.life == s.life);
    /* Leaving the solid already: only put back. */
    const P3State up = { { 0, 0, 0 }, { 1, 2, 0 }, 0, 1, 0 };
    const P3State u = p3_bounce(up, (P3Vec3){ 0, 1, 0 }, (P3Vec3){ 0, 1, 0 }, 0.5f, 0.25f);
    CHECK(u.vel.x == 1.0f && u.vel.y == 2.0f && u.pos.y == 1.0f);
    /* No bounce, all friction: it stops dead. */
    const P3State dead = p3_bounce(s, (P3Vec3){ 0, 0, 0 }, (P3Vec3){ 0, 1, 0 }, 0.0f, 1.0f);
    CHECK(dead.vel.x == 0.0f && dead.vel.y == 0.0f);
    /* A hit: from in front of the solid to behind it, by less than the thickness. */
    CHECK(p3_hits(9.9f, 10.1f, 10.0f, 0.3f));
    CHECK(!p3_hits(9.5f, 9.9f, 10.0f, 0.3f));    /* still in front */
    CHECK(!p3_hits(9.9f, 10.5f, 10.0f, 0.3f));   /* too far behind: passing behind a nearer solid */
    CHECK(!p3_hits(10.1f, 10.2f, 10.0f, 0.3f));  /* behind it already */
}

/* The scene the camera tests use: an eye, a turned view, a 16:9 picture. */
static void test_scene(Depth3Scene *scene)
{
    depth3_scene_default(scene);
    depth3_look_at(scene, vec3(1.0f, 2.0f, -3.0f), vec3(2.0f, 1.0f, 4.0f), vec3(0, 1, 0));
}

static void test_camera(void)
{
    Depth3Scene scene;
    test_scene(&scene);
    struct Depth3ParticlePass *p = SDL_calloc(1, sizeof *p);
    REQUIRE(p != NULL);
    Depth3ParticlesUniforms u;
    depth3_particles_block(p, &scene, GAME_WIDTH, GAME_HEIGHT, true, &u);
    const P3Vec4 eye = v4(u.eye_near[0], u.eye_near[1], u.eye_near[2], u.eye_near[3]);
    const P3Vec4 right = v4(u.right_sx[0], u.right_sx[1], u.right_sx[2], u.right_sx[3]);
    const P3Vec4 up = v4(u.up_sy[0], u.up_sy[1], u.up_sy[2], u.up_sy[3]);
    const P3Vec4 fwd = v4(u.fwd_dt[0], u.fwd_dt[1], u.fwd_dt[2], u.fwd_dt[3]);
    CHECK(u.frame[3] == 1.0f && near(u.fwd_dt[3], DT, 1e-6f));
    const Vec3 points[3] = { { 2.0f, 1.0f, 4.0f }, { 0.5f, 0.2f, 6.0f }, { 3.0f, 2.5f, 2.0f } };
    for (int i = 0; i < 3; i++) {
        Vec2 screen;
        float depth = 0.0f;
        REQUIRE(depth3_project(&scene, points[i], &screen, &depth));
        const P3Vec3 pr = p3_project((P3Vec3){ points[i].x, points[i].y, points[i].z }, eye, right, up, fwd, (float)GAME_WIDTH,
                                     (float)GAME_HEIGHT);
        CHECK(near(pr.x, screen.x, 1e-4f) && near(pr.y, screen.y, 1e-4f));
        CHECK(near(scene.near / pr.z, depth, 1e-4f));   /* the pass's depth is near / distance ahead */
        const P3Vec3 back = p3_unproject(pr.x, pr.y, pr.z, eye, right, up, fwd, (float)GAME_WIDTH, (float)GAME_HEIGHT);
        CHECK(near(back.x, points[i].x, 1e-4f) && near(back.y, points[i].y, 1e-4f) && near(back.z, points[i].z, 1e-4f));
    }
    /* A floor's points round a pixel: its normal is up, turned to the eye; a far neighbour does not tilt it. */
    const P3Vec3 c = { 0, 0, 0 }, l = { -0.1f, 0, 0 }, r = { 0.1f, 0, 0 }, a = { 0, 0, 0.1f }, b = { 0, 0, -0.1f };
    const P3Vec3 eye_up = { 0, 5, -5 };
    P3Vec3 n = p3_normal(c, l, r, a, b, eye_up);
    CHECK(near(n.x, 0.0f, 1e-6f) && near(n.y, 1.0f, 1e-6f) && near(n.z, 0.0f, 1e-6f));
    n = p3_normal(c, l, (P3Vec3){ 3.0f, -4.0f, 9.0f }, a, b, eye_up);   /* the right one on a wall far behind */
    CHECK(near(n.y, 1.0f, 1e-6f));
    n = p3_normal(c, c, c, c, c, eye_up);   /* no plane: up */
    CHECK(n.y == 1.0f);
    SDL_free(p);
}

static void test_instance(void)
{
    const P3Vec4 sizes = v4(0.2f, 0.6f, 0.0f, 0.0f), c0 = v4(1.0f, 0.5f, 0.2f, 0.8f), c1 = v4(0.0f, 0.5f, 1.0f, 0.0f);
    const P3Vec4 look = v4(2.0f, 4.0f, 0.7f, 0.1f), soft = v4(0.4f, 0.0f, 0, 0), tint = v4(1, 2, 1, 1);
    const P3Vec3 right = { 1, 0, 0 }, up = { 0, 1, 0 }, fwd = { 0, 0, 1 };
    /* Dead (and never born): nothing. */
    const P3State dead = { { 1, 1, 1 }, { 0, 0, 0 }, 2.0f, 2.0f, 0.5f };
    P3Instance q = p3_instance(dead, tint, 1.0f, sizes, c0, c1, look, soft, right, up, fwd, 0.0f);
    CHECK(q.u.x == 0.0f && q.v.y == 0.0f && q.color.w == 0.0f && q.kind.x == 0.0f);
    /* Half way through its life, drawn a tenth of a second on: there, at the mean size and colour. */
    const P3State s = { { 1, 2, 3 }, { 1, 0, 0 }, 0.9f, 2.0f, 0.0f };
    q = p3_instance(s, tint, 2.0f, sizes, c0, c1, look, soft, right, up, fwd, 0.1f);
    CHECK(near(q.centre.x, 1.1f, 1e-6f) && q.centre.y == 2.0f && q.centre.w == 0.4f);
    CHECK(near(length3((P3Vec3){ q.u.x, q.u.y, q.u.z }), 0.8f, 1e-5f) && q.u.w == 1.0f);   /* (0.2 + 0.6) / 2 x size 2 */
    CHECK(near(q.color.x, 0.5f, 1e-6f) && near(q.color.y, 1.0f, 1e-6f) && near(q.color.w, 0.4f, 1e-6f));
    CHECK(q.kind.x == look.x && q.kind.y == look.y && q.kind.z == look.z && q.kind.w == look.w);
    /* Drawn past its death: no further than its life. */
    q = p3_instance(s, tint, 1.0f, sizes, c0, c1, look, soft, right, up, fwd, 5.0f);
    CHECK(near(q.centre.x, 2.1f, 1e-5f) && near(q.color.w, 0.0f, 1e-6f));
    /* Fading in: a tenth of the way into a fade over a fifth of its life, half its opacity. */
    const P3State young = { { 0, 0, 0 }, { 0, 0, 0 }, 0.2f, 2.0f, 0.0f };
    q = p3_instance(young, v4(1, 1, 1, 1), 1.0f, sizes, c0, c1, look, v4(0.4f, 0.2f, 0, 0), right, up, fwd, 0.0f);
    CHECK(near(q.color.w, (0.8f + (0.0f - 0.8f) * 0.1f) * 0.5f, 1e-5f));
    /* Stretched: u along its motion across the picture (not along the line of sight), radius + speed x stretch long. */
    const P3State fast = { { 0, 0, 5 }, { 0, -4, 9 }, 0.0f, 1.0f, 0.3f };
    q = p3_instance(fast, v4(1, 1, 1, 1), 1.0f, v4(0.1f, 0.1f, 0.05f, 0), c0, c1, look, soft, right, up, fwd, 0.0f);
    CHECK(near(q.u.x, 0.0f, 1e-6f) && near(q.u.y, -(0.1f + 4.0f * 0.05f), 1e-5f) && near(q.u.z, 0.0f, 1e-6f));
    CHECK(near(length3((P3Vec3){ q.v.x, q.v.y, q.v.z }), 0.1f, 1e-5f) && near(q.v.y, 0.0f, 1e-6f));
    CHECK(near(q.v.w, 30.0f, 1e-4f));   /* the seed, for the profile's noise */
}

/* ---- The CPU side: streams, the plan, the ring --------------------------------- */

static void test_stream_count(void)
{
    CHECK(depth3_particles_stream_count(0.0f, 1u, 5) == 0 && depth3_particles_stream_count(-3.0f, 1u, 5) == 0);
    /* Ten seconds at 37 a second: 370, give or take one; at most one more than the tick's share in any tick. */
    Uint32 sum = 0, most = 0;
    for (Uint64 t = 1000; t < 1600; t++) {
        const Uint32 c = depth3_particles_stream_count(37.0f, 9u, t);
        sum += c;
        most = SDL_max(most, c);
    }
    CHECK(sum >= 369 && sum <= 371 && most == 1);
    /* Fast: 150 a second is 2.5 a tick: 2 or 3. */
    sum = 0;
    for (Uint64 t = 0; t < 60; t++) sum += depth3_particles_stream_count(150.0f, 4u, t);
    CHECK(sum >= 149 && sum <= 151);
    /* A tick far on still counts right (doubles). */
    sum = 0;
    for (Uint64 t = 4000000000u; t < 4000000060u; t++) sum += depth3_particles_stream_count(30.0f, 2u, t);
    CHECK(sum >= 29 && sum <= 31);
}

/* A frame on a collecting pass: begin, the clock at 'tick', the calls, the plan. */
static Depth3Vertex g_verts[64];

static void frame(Depth3 *d, Uint64 tick, Uint64 burst_tick, float rate)
{
    REQUIRE(depth3_begin(d, NULL));
    depth3_particles_clock(d, tick, 0.5f);
    const Depth3ParticleKind sparks = depth3_particles_preset(DEPTH3_PARTICLES_SPARKS);
    const Depth3ParticleEmit e = { .at = { 1, 2, 3 }, .direction = { 1, 1, 0 }, .spread = 0.5f, .speed_min = 2, .speed_max = 4,
                                   .seed = 11u };
    (void)depth3_particles_burst(d, &sparks, &e, 50, burst_tick);
    if (rate > 0.0f) depth3_particles_smoke(d, vec3(-1.0f, 0.0f, 2.0f), rate, (Color){ 0.1f, 0.1f, 0.1f, 0.7f }, 3u);
    depth3_end(d, NULL, NULL);   /* a collecting pass makes the plan here */
}

/* A frame with the clock and nothing else. */
static void clock_only(Depth3 *d, Uint64 tick)
{
    REQUIRE(depth3_begin(d, NULL));
    depth3_particles_clock(d, tick, 0.0f);
    depth3_end(d, NULL, NULL);
}

/* The CPU reference run on this frame's plan (as the GPU would run it). */
static void run(Depth3 *d, Depth3Particle *pool)
{
    Depth3Scene scene;
    test_scene(&scene);
    Depth3ParticlesUniforms u;
    depth3_particles_block(d->particles, &scene, GAME_WIDTH, GAME_HEIGHT, false, &u);
    depth3_particles_run_cpu(d->particles, &u, pool, NULL);
}

static Depth3Particle g_pool_a[DEPTH3_PARTICLES_MAX], g_pool_b[DEPTH3_PARTICLES_MAX];

static void test_split_frames(void)
{
    static Depth3 a, b;
    depth3_begin_collect(&a, g_verts, 64);
    depth3_begin_collect(&b, g_verts, 64);
    /* A: a frame a tick, ticks 10 to 30. B: the same ticks in frames of 1, 1, 4, 7, 0 (a frame in the same tick) and 8. */
    SDL_memset(g_pool_a, 0, sizeof g_pool_a);
    SDL_memset(g_pool_b, 0, sizeof g_pool_b);
    for (Uint64 t = 10; t <= 30; t++) {
        frame(&a, t, 17, 40.0f);
        run(&a, g_pool_a);
    }
    static const Uint64 B_TICKS[] = { 10, 11, 15, 22, 22, 30 };
    for (size_t i = 0; i < SDL_arraysize(B_TICKS); i++) {
        frame(&b, B_TICKS[i], 17, 40.0f);
        run(&b, g_pool_b);
    }
    const struct Depth3ParticlePass *pa = a.particles, *pb = b.particles;
    REQUIRE(pa != NULL && pb != NULL);
    CHECK(pa->total == pb->total && pa->emitted == pb->emitted && pa->live_first == pb->live_first);
    CHECK(pa->total > 50 && pa->total < 50 + 40 * 21 / 60 + 2);   /* the burst once, the stream's 21 ticks */
    /* The same particles, slot for slot, to the last bit: a replay drawn at any frame rate is the same picture. */
    bool same = true;
    for (Uint64 i = pa->live_first; i < pa->total; i++) {
        const Uint64 slot = i % DEPTH3_PARTICLES_MAX;
        same = same && SDL_memcmp(&g_pool_a[slot], &g_pool_b[slot], sizeof g_pool_a[slot]) == 0;
    }
    CHECK(same);
    depth3_shutdown(&a);
    depth3_shutdown(&b);
}

static void test_bursts_once(void)
{
    static Depth3 d;
    depth3_begin_collect(&d, g_verts, 64);
    frame(&d, 100, 103, 0.0f);   /* a burst to come: not yet */
    REQUIRE(d.particles != NULL);
    CHECK(d.particles->born == 0 && d.particles->steps == 1);
    frame(&d, 102, 103, 0.0f);
    CHECK(d.particles->born == 0);
    frame(&d, 105, 103, 0.0f);   /* ticks 103 to 105: made, at the frame's first tick */
    CHECK(d.particles->born == 50 && d.particles->plan_count == 1 && d.particles->plan[0].step == 0);
    frame(&d, 105, 103, 0.0f);   /* the same tick again: not again */
    CHECK(d.particles->born == 0 && d.particles->steps == 0);
    frame(&d, 106, 103, 0.0f);   /* its tick passed: never again */
    CHECK(d.particles->born == 0);
    frame(&d, 120, 101, 0.0f);   /* a tick that was never given in its frame: lost */
    CHECK(d.particles->born == 0);
    const Depth3ParticleStats st = depth3_particles_stats(&d);
    CHECK(st.emitted == 50 && st.kinds == 1 && st.in_flight == 50 && st.dropped == 0);
    depth3_shutdown(&d);
}

/* A burst late in a frame is stepped only from its own tick: a straight fall from rest, closed form. */
static void test_born_late(void)
{
    static Depth3 d;
    depth3_begin_collect(&d, g_verts, 64);
    const Depth3ParticleKind k = { .life_min = 5, .life_max = 5, .size_start = 0.1f, .size_end = 0.1f,
                                   .color_start = { 1, 1, 1, 1 }, .gravity = { 0, -10, 0 }, .mode = DEPTH3_BLEND_ADD,
                                   .profile = DEPTH3_BLEND_GLOW };
    const Depth3ParticleEmit e = { .at = { 0, 50, 0 }, .direction = { 0, 1, 0 } };
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 0, 0.0f);
    depth3_end(&d, NULL, NULL);
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 10, 0.0f);   /* ticks 1 to 10 */
    (void)depth3_particles_burst(&d, &k, &e, 1, 7);
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_particles_stats(&d).in_flight == 1);
    CHECK(d.particles->plan[0].step == 6);
    SDL_memset(g_pool_a, 0, sizeof g_pool_a);
    run(&d, g_pool_a);
    const Depth3Particle *q = &g_pool_a[d.particles->first_slot];
    const float n = 4.0f;   /* ticks 7, 8, 9, 10 */
    CHECK(near(q->pos[1], 50.0f - 10.0f * DT * DT * n * (n + 1.0f) * 0.5f, 1e-5f) && near(q->age, n * DT, 1e-6f));
    depth3_shutdown(&d);
}

static void test_ring(void)
{
    static Depth3 d;
    depth3_begin_collect(&d, g_verts, 64);
    Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_SPARKS);
    k.life_min = k.life_max = 1.0f;
    const Depth3ParticleEmit e = { .at = { 0, 1, 0 }, .speed_min = 1, .speed_max = 2 };
    /* 40,000 now and 40,000 two ticks later: more than the ring; the oldest 14,464 cut. */
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 0, 0.0f);
    (void)depth3_particles_burst(&d, &k, &e, 40000, 0);
    depth3_end(&d, NULL, NULL);
    CHECK(d.particles->in_flight == 40000 && d.particles->first_slot == 0 && d.particles->cut == 0);
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 2, 0.0f);
    (void)depth3_particles_burst(&d, &k, &e, 40000, 2);
    depth3_end(&d, NULL, NULL);
    CHECK(d.particles->in_flight == DEPTH3_PARTICLES_MAX && d.particles->cut == 80000u - DEPTH3_PARTICLES_MAX);
    CHECK(d.particles->first_slot == 80000u - DEPTH3_PARTICLES_MAX);
    /* More than the ring in one frame: only the newest kept, the first burst's oldest left out, and its kept
     * ones keep their own numbers (index_base): the same particles as if there had been room. */
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 3, 0.0f);
    (void)depth3_particles_burst(&d, &k, &e, 40000, 3);
    (void)depth3_particles_burst(&d, &k, &e, 40000, 3);
    depth3_end(&d, NULL, NULL);
    const Uint32 over = 80000u - DEPTH3_PARTICLES_MAX;
    CHECK(d.particles->born == DEPTH3_PARTICLES_MAX && d.particles->plan_count == 2);
    CHECK(d.particles->plan[0].index_base == over && d.particles->plan[0].count == 40000u - over);
    CHECK(d.particles->plan[1].first == 40000u - over && d.particles->plan[1].index_base == 0);
    /* A second and a bit later (clocked every ten ticks) every life is up: nothing in flight, nothing to do. */
    for (Uint64 t = 13; t <= 73; t += 10) clock_only(&d, t);
    CHECK(depth3_particles_stats(&d).in_flight == 0 && depth3_particles_stats(&d).kinds == 0);
    /* A gap of a hundred ticks: at most DEPTH3_PARTICLES_MAX_STEPS stepped. */
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 170, 0.0f);
    depth3_end(&d, NULL, NULL);
    CHECK(d.particles->steps == DEPTH3_PARTICLES_MAX_STEPS);
    /* The clock going back (a new run): cleared. */
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 5, 0.0f);
    (void)depth3_particles_burst(&d, &k, &e, 10, 5);
    depth3_end(&d, NULL, NULL);
    CHECK(d.particles->in_flight == 10 && d.particles->emitted == 10 && d.particles->cut == 0);
    /* No clock this frame: nothing stepped or drawn. */
    REQUIRE(depth3_begin(&d, NULL));
    (void)depth3_particles_burst(&d, &k, &e, 10, 6);
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_particles_stats(&d).in_flight == 0 && depth3_particles_stats(&d).born == 0);
    depth3_shutdown(&d);
}

/* A gap past the most ticks a frame steps: the particles in flight pause through it, so the ring keeps
 * them (their deaths moved on by the ticks not stepped) and their kind keeps its slot. */
static void test_gap_pauses(void)
{
    static Depth3 d;
    depth3_begin_collect(&d, g_verts, 64);
    Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_SPARKS);
    k.life_min = k.life_max = 1.0f;   /* 60 ticks */
    const Depth3ParticleEmit e = { .at = { 0, 1, 0 } };
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 0, 0.0f);
    (void)depth3_particles_burst(&d, &k, &e, 10, 0);
    depth3_end(&d, NULL, NULL);
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 100, 0.0f);   /* a hundred ticks later: twelve stepped, the particles 13 ticks old */
    depth3_end(&d, NULL, NULL);
    Depth3ParticleStats st = depth3_particles_stats(&d);
    CHECK(st.steps == DEPTH3_PARTICLES_MAX_STEPS && st.in_flight == 10 && st.kinds == 1);
    for (Uint64 t = 110; t <= 160; t += 10) clock_only(&d, t);   /* 60 more ticks stepped: past their lives */
    st = depth3_particles_stats(&d);
    CHECK(st.in_flight == 0 && st.kinds == 0);
    depth3_shutdown(&d);
}

static void test_kinds(void)
{
    static Depth3 d;
    depth3_begin_collect(&d, g_verts, 64);
    const Depth3ParticleEmit e = { .at = { 0, 1, 0 } };
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 1, 0.0f);
    Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_DUST);
    (void)depth3_particles_burst(&d, &k, &e, 5, 1);
    (void)depth3_particles_burst(&d, &k, &e, 5, 1);   /* equal: the same slot */
    for (int i = 0; i < DEPTH3_PARTICLES_KINDS; i++) {   /* 64 more, each its own: one too many */
        k.size_end = 1.0f + (float)i;
        (void)depth3_particles_burst(&d, &k, &e, 1, 1);
    }
    depth3_end(&d, NULL, NULL);
    Depth3ParticleStats st = depth3_particles_stats(&d);
    CHECK(st.kinds == DEPTH3_PARTICLES_KINDS && st.dropped == 1 && st.born == 10 + DEPTH3_PARTICLES_KINDS - 1);
    CHECK(d.particles->plan[0].kind == d.particles->plan[1].kind);
    /* Once their lives are up (dust: 3 s, stepped), the slots are free for new kinds. */
    for (Uint64 t = 11; t < 400; t += 10) clock_only(&d, t);
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 400, 0.0f);
    k.size_end = 99.0f;
    (void)depth3_particles_burst(&d, &k, &e, 1, 400);
    depth3_end(&d, NULL, NULL);
    st = depth3_particles_stats(&d);
    CHECK(st.kinds == 1 && st.dropped == 0 && st.born == 1);
    depth3_shutdown(&d);
}

static void test_list_and_refusals(void)
{
    static Depth3 d;
    depth3_begin_collect(&d, g_verts, 64);
    /* A pass that never emits makes nothing. */
    REQUIRE(depth3_begin(&d, NULL));
    depth3_end(&d, NULL, NULL);
    CHECK(d.particles == NULL);
    const Depth3ParticleStats none = depth3_particles_stats(&d);
    CHECK(none.in_flight == 0 && none.emitted == 0);
    /* Outside a frame: refused. A zero count, or a kind that makes nothing, is left out quietly. */
    const Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_BLOOD);
    const Depth3ParticleEmit e = { .at = { 0, 1, 0 }, .direction = { 0, 0, 0 }, .speed_min = 3, .speed_max = 1 };
    CHECK(!depth3_particles_burst(&d, &k, &e, 5, 0));
    REQUIRE(depth3_begin(&d, NULL));
    depth3_particles_clock(&d, 0, 0.0f);
    const Depth3ParticleKind nothing = { .life_max = 1.0f };   /* mode NONE */
    CHECK(depth3_particles_burst(&d, &k, &e, 0, 0) && depth3_particles_burst(&d, &nothing, &e, 5, 0));
    CHECK(d.particles->call_count == 0);
    CHECK(depth3_particles_burst(&d, &k, &e, 5, 0) && d.particles->call_count == 1);
    /* The emit's defaults: up for no way, speeds in order, white tint, size 1. */
    const Depth3ParticleEmit *f = &d.particles->calls[0].emit;
    CHECK(f->direction.y == 1.0f && f->speed_min == 3.0f && f->speed_max == 3.0f && f->tint.a == 1.0f && f->size == 1.0f);
    for (int i = 1; i < DEPTH3_PARTICLES_MAX_EMITTERS; i++) (void)depth3_particles_burst(&d, &k, &e, 1, 0);
    CHECK(!depth3_particles_burst(&d, &k, &e, 1, 0));   /* the list full */
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_particles_stats(&d).in_flight == 5u + 255u);
    CHECK(depth3_particles_stats(&d).dropped == 1);
    /* The list as the shader reads it: the kinds' rows, then each emission's seven, integers as their bits. */
    static float rows[DEPTH3_PARTICLES_PARAM_ROWS][4];
    const Uint32 n = depth3_particles_pack(d.particles, rows);
    CHECK(n == DEPTH3_PARTICLES_KINDS * DEPTH3_PARTICLES_KIND_ROWS + d.particles->plan_count * DEPTH3_PARTICLES_EMIT_ROWS);
    const Uint32 first_row = DEPTH3_PARTICLES_KINDS * DEPTH3_PARTICLES_KIND_ROWS;
    Uint32 count = 0;
    SDL_memcpy(&count, &rows[first_row + 5][1], sizeof count);
    CHECK(count == 5 && rows[first_row][1] == 1.0f);
    CHECK(rows[d.particles->plan[0].kind * DEPTH3_PARTICLES_KIND_ROWS + 2][3] == k.life_max);   /* row 2, w: the longest life */
    depth3_shutdown(&d);
    CHECK(d.particles == NULL);
}

static void test_presets(void)
{
    for (int i = DEPTH3_PARTICLES_SMOKE; i <= DEPTH3_PARTICLES_FLASH; i++) {
        const Depth3ParticleKind k = depth3_particles_preset((Depth3ParticlePreset)i);
        CHECK(k.life_max > 0.0f && k.life_max <= DEPTH3_PARTICLES_MAX_LIFE && k.life_min <= k.life_max);
        CHECK(k.mode == DEPTH3_BLEND_ALPHA || k.mode == DEPTH3_BLEND_ADD);
        CHECK(k.size_start > 0.0f);
    }
    CHECK(depth3_particles_preset(DEPTH3_PARTICLES_SPARKS).hit == DEPTH3_PARTICLE_BOUNCE);
    CHECK(depth3_particles_preset(DEPTH3_PARTICLES_BLOOD).hit == DEPTH3_PARTICLE_DIE);
    CHECK(depth3_particles_preset(DEPTH3_PARTICLES_SMOKE).hit == DEPTH3_PARTICLE_PASS);
}

int main(void)
{
    printf("test_depth3d_particles\n");
    test_hash();
    test_spawn();
    test_move();
    test_bounce_and_hits();
    test_camera();
    test_instance();
    test_stream_count();
    test_split_frames();
    test_bursts_once();
    test_born_late();
    test_ring();
    test_gap_pauses();
    test_kinds();
    test_list_and_refusals();
    test_presets();
    return test_finish();
}

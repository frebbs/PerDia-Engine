/* =============================================================================
 * tests/test_pmove3d_swim.c: the walking body in a liquid (physics/pmove3d.h's
 *                            "Liquids", with block3_liquid_depth of
 *                            physics/block3d_sweep.h), headless
 *
 * A block world with a pool six blocks deep whose rim stands a block above
 * its surface, a higher wall on one side, and a channel a block deep to
 * wade. Checked: the depth the helper measures (in, out, capped, far out
 * of the grid's middle); a command with no liquid, a negative one and a
 * NaN one move the body to the same bytes, and so does a tuning whose
 * liquid numbers are all 0; a body left alone on the
 * pool's bed rises and settles floating (the surface float_depth over its
 * feet) without bobbing out of the swim; a fall of 18 m into the pool, and
 * a dive to its bed, reach the bed slowly (no hard landing); the speed
 * swimming level, diving along the view, and that looking up at the
 * surface does not lift it out; wading is slower and is walking, and a
 * jump from the channel's bed clears its bank; JUMP and
 * forward at the rim climb out onto it with the default 0.55 m step, and
 * not onto the higher wall; the same run twice gives the same bytes.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "physics/block3d_ray.h"
#include "physics/block3d_sweep.h"
#include "physics/block3d_trace.h"
#include "physics/pmove3d.h"

enum { K_AIR, K_STONE, K_WATER, K_COUNT };

static const Block3Kind KINDS[K_COUNT] = {
    [K_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [K_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15 },
    [K_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2 },
};

static Block3Draft g_draft;   /* 512 KB: static, never on the stack */

static const float DT = 1.0f / 60.0f;
static const float REACH = 4.0f;   /* the depth measured: past the body's height, so nothing it moves by is cut */

/* The world (3 x 3 columns from cell 0): stone up to y = 0 (its top at
 * y = 1); the POOL, x and z 8 .. 23, water from y = -6 to -1 (the surface
 * at y = 0, the rim a block above it), with a WALL three blocks over the
 * surface along its north side (z = 24, y 1 .. 2); the CHANNEL, x 30 .. 45,
 * z 8 .. 12, water a block deep in y = 0 (its bed at 0, flush with the
 * ground). The caller frees it. */
static Block3Grid *pool_world(void)
{
    Block3Config cfg = block3_config(-16, 2, 9, 512);
    cfg.below = K_STONE;
    Block3Grid *g = SDL_malloc(block3_bytes(&cfg));
    if (g == NULL) return NULL;
    if (!block3_init(g, block3_bytes(&cfg), &cfg)) {
        SDL_free(g);
        return NULL;
    }
    for (int i = 0; i < 9; i++) {
        block3_draft_begin(&g_draft, &cfg, i % 3, i / 3);
        block3_column_load_draft(g, &g_draft, false);
    }
    block3_fill(g, (Block3Pos){ 0, -16, 0 }, (Block3Pos){ 47, 0, 47 }, K_STONE);
    block3_fill(g, (Block3Pos){ 8, -6, 8 }, (Block3Pos){ 23, -1, 23 }, K_WATER);
    block3_fill(g, (Block3Pos){ 8, 0, 8 }, (Block3Pos){ 23, 0, 23 }, 0);
    block3_fill(g, (Block3Pos){ 8, 1, 24 }, (Block3Pos){ 23, 2, 24 }, K_STONE);
    block3_fill(g, (Block3Pos){ 30, 0, 8 }, (Block3Pos){ 45, 0, 12 }, K_WATER);
    return g;
}

static Block3Frame frame_of(const Block3Grid *g)
{
    return (Block3Frame){ g, KINDS, K_COUNT, { 0, 0, 0 } };
}

/* One tick, the liquid measured at the feet as a game would. */
static void tick(PmoveBody *b, const PmoveTuning *t, const Block3Frame *f, PmoveCmd cmd)
{
    b->prev_pos = b->pos;
    cmd.liquid = block3_liquid_depth(f, b->pos, REACH);
    const PmoveWorld w = { block3_pmove_trace, (void *)f };
    pmove3_tick(b, t, &w, &cmd, DT);
}

static float flat_speed(const PmoveBody *b)
{
    return SDL_sqrtf(b->vel.x * b->vel.x + b->vel.z * b->vel.z);
}

static void test_liquid_depth(void)
{
    Block3Grid *g = pool_world();
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g);
    const float bed = -6.0f + BLOCK3_SWEEP_GAP;
    CHECK(SDL_fabsf(block3_liquid_depth(&f, vec3(16.5f, bed, 16.5f), 8.0f) - (6.0f - BLOCK3_SWEEP_GAP)) < 1.0e-5f);
    CHECK(block3_liquid_depth(&f, vec3(16.5f, bed, 16.5f), REACH) == REACH);          /* capped */
    CHECK(SDL_fabsf(block3_liquid_depth(&f, vec3(16.5f, -1.4f, 16.5f), REACH) - 1.4f) < 1.0e-5f);
    CHECK(block3_liquid_depth(&f, vec3(16.5f, 0.5f, 16.5f), REACH) == 0.0f);          /* over the surface */
    CHECK(block3_liquid_depth(&f, vec3(4.5f, 1.0f, 4.5f), REACH) == 0.0f);            /* on dry ground */
    CHECK(SDL_fabsf(block3_liquid_depth(&f, vec3(35.5f, BLOCK3_SWEEP_GAP, 10.5f), REACH) - 1.0f) < 0.01f);   /* the channel */
    CHECK(block3_liquid_depth(&f, vec3(16.5f, -1.4f, 16.5f), 0.0f) == 0.0f);
    CHECK(block3_liquid_depth(&f, vec3(16.5f, -1.4f, 16.5f), SDL_sqrtf(-1.0f)) == 0.0f);   /* a NaN reach */
    CHECK(block3_liquid_depth(&f, vec3(SDL_sqrtf(-1.0f), -1.4f, 16.5f), REACH) == 0.0f);   /* a NaN place */
    /* The same question from a frame moved by whole cells gives the same number. */
    const Block3Frame moved = { g, KINDS, K_COUNT, { 5, -3, 7 } };
    CHECK(block3_liquid_depth(&moved, vec3(11.5f, 1.6f, 9.5f), REACH) == block3_liquid_depth(&f, vec3(16.5f, -1.4f, 16.5f), REACH));
    SDL_free(g);
}

/* No liquid, a negative one and a NaN one: the same bytes (the dry path). */
static void test_dry_unchanged(void)
{
    Block3Grid *g = pool_world();
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g);
    const PmoveTuning t = pmove3_default_tuning();
    const PmoveWorld w = { block3_pmove_trace, (void *)&f };
    const float liquids[3] = { 0.0f, -2.0f, SDL_sqrtf(-1.0f) };
    PmoveBody b[3];
    for (int k = 0; k < 3; k++) {
        SDL_memset(&b[k], 0, sizeof b[k]);
        pmove3_spawn(&b[k], &t, vec3(4.5f, 1.5f, 30.5f), 0.4f);
        for (int i = 0; i < 300; i++) {
            const PmoveCmd cmd = { .forward = 1.0f, .side = (i / 40) % 2 ? 0.5f : -0.5f, .jump = i % 70 == 0, .liquid = liquids[k] };
            b[k].yaw += 0.01f;
            pmove3_tick(&b[k], &t, &w, &cmd, DT);
        }
    }
    CHECK(SDL_memcmp(&b[0], &b[1], sizeof b[0]) == 0 && SDL_memcmp(&b[0], &b[2], sizeof b[0]) == 0);
    CHECK(!b[0].swimming && b[0].liquid == 0.0f && b[0].water_jump == 0.0f);
    /* The liquid's numbers do not touch the dry path, even all zero. */
    PmoveTuning bare = t;
    bare.wade_speed_scale = bare.swim_depth = bare.float_depth = bare.swim_speed = bare.swim_response = 0.0f;
    bare.swim_drag = bare.swim_float_speed = bare.swim_sink_speed = bare.swim_climb_height = 0.0f;
    SDL_memset(&b[1], 0, sizeof b[1]);
    pmove3_spawn(&b[1], &bare, vec3(4.5f, 1.5f, 30.5f), 0.4f);
    for (int i = 0; i < 300; i++) {
        const PmoveCmd cmd = { .forward = 1.0f, .side = (i / 40) % 2 ? 0.5f : -0.5f, .jump = i % 70 == 0 };
        b[1].yaw += 0.01f;
        pmove3_tick(&b[1], &bare, &w, &cmd, DT);
    }
    CHECK(SDL_memcmp(&b[0], &b[1], sizeof b[0]) == 0);
    SDL_free(g);
}

/* Left alone on the bed: it rises, then floats, still, without bobbing out. */
static void test_floats_up(void)
{
    Block3Grid *g = pool_world();
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g);
    const PmoveTuning t = pmove3_default_tuning();
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &t, vec3(16.5f, -6.0f + BLOCK3_SWEEP_GAP, 16.5f), 0.0f);
    float least = 100.0f;
    int rising = 0;
    for (int i = 0; i < 600; i++) {
        tick(&b, &t, &f, (PmoveCmd){ 0 });
        CHECK(b.swimming);                                           /* never out of the swim */
        if (b.pos.y > b.prev_pos.y) rising++;
        if (i >= 300) least = SDL_min(least, -b.pos.y);             /* the depth of the feet, later on */
    }
    CHECK(rising > 100);
    CHECK(SDL_fabsf(-b.pos.y - t.float_depth) < 0.03f);              /* floating: the surface float_depth over the feet */
    CHECK(least > t.float_depth - 0.03f);                            /* it never came higher than that */
    CHECK(vec3_length(b.vel) < 0.02f);
    CHECK(b.pos.y + b.eye > 0.0f);                                   /* the eye out */
    SDL_free(g);
}

/* An 18 m fall into the pool, and a dive to the bed: slow at the bottom. */
static void test_fall_braked(void)
{
    Block3Grid *g = pool_world();
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g);
    const PmoveTuning t = pmove3_default_tuning();
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &t, vec3(16.5f, 12.0f, 16.5f), 0.0f);
    float fastest = 0.0f, two_down = -1.0f;
    for (int i = 0; i < 240; i++) {
        tick(&b, &t, &f, (PmoveCmd){ 0 });
        fastest = SDL_max(fastest, -b.vel.y);
        if (two_down < 0.0f && b.pos.y < -2.0f) two_down = -b.vel.y;
    }
    CHECK(fastest > 18.0f);                    /* it hit the water fast ... */
    CHECK(two_down < 4.0f);                /* ... and was slow two metres down */
    CHECK(b.swimming && b.pos.y > -2.0f);      /* then floated back up */
    /* Diving (CROUCH) to the bed from the fall: it lands slowly. */
    pmove3_spawn(&b, &t, vec3(16.5f, 12.0f, 16.5f), 0.0f);
    float landing = -1.0f;
    for (int i = 0; i < 400 && landing < 0.0f; i++) {
        const float vy = b.vel.y;
        tick(&b, &t, &f, (PmoveCmd){ .crouch = true });
        if (b.on_ground) landing = -vy;
    }
    CHECK(landing >= 0.0f && landing < t.swim_speed + 1.0f);
    CHECK(b.pos.y < -5.9f && !b.crouched);     /* on the bed, the box standing */
    SDL_free(g);
}

/* Swimming level, diving along the view; looking up at the surface does not lift it out. */
static void test_swim_speed(void)
{
    Block3Grid *g = pool_world();
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g);
    const PmoveTuning t = pmove3_default_tuning();
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &t, vec3(9.5f, -4.0f, 9.5f), SDL_PI_F * 0.25f);   /* north-east, across the pool */
    for (int i = 0; i < 120; i++) tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
    CHECK(b.swimming && SDL_fabsf(flat_speed(&b) - t.swim_speed) < 0.1f);
    CHECK(SDL_fabsf(b.vel.y + t.swim_sink_speed) < 0.05f);              /* sinking slowly */
    /* Along the view: half a radian down. */
    pmove3_spawn(&b, &t, vec3(9.5f, -2.0f, 9.5f), SDL_PI_F * 0.25f);
    b.pitch = 0.5f;
    for (int i = 0; i < 60; i++) tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
    CHECK(SDL_fabsf(flat_speed(&b) - t.swim_speed * SDL_cosf(0.5f)) < 0.15f);
    CHECK(SDL_fabsf(b.vel.y + t.swim_speed * SDL_sinf(0.5f) + t.swim_sink_speed) < 0.15f);
    /* Floating, looking up and swimming on: it stays in. */
    pmove3_spawn(&b, &t, vec3(9.5f, -t.float_depth, 9.5f), SDL_PI_F * 0.25f);
    b.pitch = -1.0f;
    float highest = -10.0f;
    for (int i = 0; i < 90; i++) {
        tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
        highest = SDL_max(highest, b.pos.y);
        CHECK(b.swimming);
    }
    CHECK(highest <= -t.float_depth + 0.01f);
    /* Swimming up (JUMP) from deep: it stops floating, not jumping out. */
    pmove3_spawn(&b, &t, vec3(16.5f, -5.0f, 16.5f), 0.0f);
    highest = -10.0f;
    for (int i = 0; i < 480; i++) {
        tick(&b, &t, &f, (PmoveCmd){ .jump = true });
        highest = SDL_max(highest, b.pos.y);
    }
    CHECK(b.swimming && highest < -t.swim_depth && SDL_fabsf(b.pos.y + t.float_depth) < 0.05f);
    SDL_free(g);
}

/* Wading a block deep: walking, slower. */
static void test_wade(void)
{
    Block3Grid *g = pool_world();
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g);
    const PmoveTuning t = pmove3_default_tuning();
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &t, vec3(31.5f, BLOCK3_SWEEP_GAP, 10.5f), SDL_PI_F * 0.5f);   /* east, along the channel */
    for (int i = 0; i < 60; i++) tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
    const float want = t.move_speed * (1.0f - (1.0f - t.wade_speed_scale) * (1.0f - BLOCK3_SWEEP_GAP) / t.swim_depth);
    CHECK(b.on_ground && !b.swimming && b.liquid > 0.99f);
    CHECK(SDL_fabsf(flat_speed(&b) - want) < 0.1f);
    /* A jump out over the bank (a block over the bed, flush with the surface). */
    pmove3_spawn(&b, &t, vec3(35.5f, BLOCK3_SWEEP_GAP, 8.5f), 0.0f);   /* north, the bank at z = 13 */
    for (int i = 0; i < 90; i++) tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f, .jump = i >= 15 && i < 40 });   /* a run up, then JUMP */
    CHECK(b.on_ground && SDL_fabsf(b.pos.y - 1.0f) < 0.01f && b.pos.z > 13.5f && b.liquid == 0.0f);
    SDL_free(g);
}

/* At the rim (a block over the surface): JUMP and forward climbs out, with
 * the default step; the wall three blocks up is too high. */
static void test_climb_out(void)
{
    Block3Grid *g = pool_world();
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g);
    const PmoveTuning t = pmove3_default_tuning();
    CHECK(t.step_height < 0.6f);
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &t, vec3(20.5f, -t.float_depth, 16.5f), SDL_PI_F * 0.5f);   /* floating, facing the east rim */
    bool climbed = false;
    int ticks = 0;
    for (; ticks < 180 && !climbed; ticks++) {
        tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f, .jump = true });
        climbed = b.on_ground && b.pos.y > 0.99f && b.pos.x > 24.0f;
    }
    CHECK(climbed && ticks < 120);   /* swum to the rim (about 50 ticks), then out */
    CHECK(b.water_jump == 0.0f && !b.swimming);
    for (int i = 0; i < 30; i++) tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
    CHECK(b.on_ground && b.pos.x > 26.0f && SDL_fabsf(b.pos.y - 1.0f) < 0.01f);   /* walking on, on the ground */
    /* The north wall: three blocks over the surface. */
    pmove3_spawn(&b, &t, vec3(16.5f, -t.float_depth, 20.5f), 0.0f);
    float highest = -10.0f;
    for (int i = 0; i < 180; i++) {
        tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f, .jump = true });
        highest = SDL_max(highest, b.pos.y);
    }
    CHECK(b.swimming && b.water_jump == 0.0f && highest < 0.0f && b.pos.z < 24.0f);
    SDL_free(g);
}

/* A run through everything twice: the same bytes. */
static void run_course(const Block3Frame *f, PmoveBody *b)
{
    const PmoveTuning t = pmove3_default_tuning();
    SDL_memset(b, 0, sizeof *b);
    pmove3_spawn(b, &t, vec3(4.5f, 8.0f, 16.5f), SDL_PI_F * 0.5f);
    for (int i = 0; i < 900; i++) {
        b->pitch = SDL_sinf((float)i * 0.01f) * 0.8f;
        tick(b, &t, f, (PmoveCmd){ .forward = (i / 150) % 3 ? 1.0f : 0.0f, .jump = (i / 90) % 2 == 1, .crouch = i % 200 < 30 });
    }
}

static void test_deterministic(void)
{
    Block3Grid *g = pool_world();
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g);
    PmoveBody a, b;
    run_course(&f, &a);
    run_course(&f, &b);
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0);
    SDL_free(g);
}

int main(void)
{
    printf("test_pmove3d_swim\n");
    test_liquid_depth();
    test_dry_unchanged();
    test_floats_up();
    test_fall_braked();
    test_swim_speed();
    test_wade();
    test_climb_out();
    test_deterministic();
    return test_finish();
}

/* =============================================================================
 * tests/test_describe.c: a struct described once (core/describe.h), its
 * dump, fingerprint and difference (core/dump.h), and the "why" ring
 * (core/why.h) with the walkers' and the walking map's decisions in it
 *
 * What must hold:
 *   - a known struct dumps to a known text, line for line (the golden text
 *     below), and to JSON with the same values;
 *   - a description that leaves a field out fails desc_check, naming where;
 *   - two structs equal field by field, their padding scribbled differently,
 *     differ as bytes but dump and hash the same; one changed field changes
 *     the hash;
 *   - the difference of two dumps names exactly the fields that changed;
 *   - a part asked for by name shows that part, a free slot too;
 *     setup parts are hashed but not dumped by default, caches neither;
 *   - every description the engine ships passes desc_check;
 *   - the ring keeps the newest notes, folds a repeated decision into one,
 *     and answers "why did walker 0 do that at tick T?" with the decision a
 *     walker made (CHASE because SAW_TARGET) and a way not found (NO_WAY),
 *     and nav3d_why_unreached's answer is noted beside them.
 * Built once, with the first game (the engine's machinery knows no game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/describe.h"
#include "core/dump.h"
#include "core/why.h"
#include "physics/brush3d.h"
#include "systems/describe3d.h"
#include "systems/nav3d.h"
#include "systems/walker3d.h"

/* ---- A toy struct, described ------------------------------------------------------ */

typedef enum ToyMood { TOY_CALM, TOY_CROSS } ToyMood;

typedef struct ToySlot {
    bool active;
    int  hp;
    Vec3 at;
} ToySlot;

typedef struct Toy {
    bool    on;
    int     count;
    float   speed;
    double  big;
    Uint64  seed;
    ToyMood mood;
    Uint8   bits;
    char    name[8];
    Sint16  small[3];
    int     used;          /* small[0 .. used - 1] are live */
    ToySlot slots[4];      /* live where active */
    Vec3    where;
} Toy;

static const char *const MOOD_NAMES[] = { "TOY_CALM", "TOY_CROSS" };
static const DescNames MOODS = DESC_NAMES(MOOD_NAMES);
static const char *const BIT_NAMES[] = { "RED", "GREEN", "BLUE" };
static const DescNames BITS = DESC_NAMES(BIT_NAMES);

static const DescField SLOT_FIELDS[] = {
    DESC_FIELD(ToySlot, active),
    DESC_FIELD(ToySlot, hp),
    DESC_FIELD(ToySlot, at),
};
static const DescType DESC_SLOT = DESC_TYPE(ToySlot, SLOT_FIELDS);

static const DescField TOY_FIELDS[] = {
    DESC_FIELD(Toy, on),
    DESC_FIELD(Toy, count),
    DESC_FIELD(Toy, speed),
    DESC_FIELD(Toy, big),
    DESC_FIELD(Toy, seed),
    DESC_ENUM(Toy, mood, &MOODS),
    DESC_FLAGS(Toy, bits, &BITS),
    DESC_TEXT(Toy, name),
    DESC_ARRAY_COUNTED(Toy, small, used),
    DESC_FIELD(Toy, used),
    DESC_SLOTS(Toy, slots, ToySlot, &DESC_SLOT, active),
    DESC_FIELD(Toy, where),
};
static const DescType DESC_TOY = DESC_TYPE(Toy, TOY_FIELDS);

/* The same, with 'count' left out (so 'speed' has bytes before it no field covers) ... */
static const DescField TOY_FIELDS_NO_COUNT[] = {
    DESC_FIELD(Toy, on), DESC_FIELD(Toy, speed), DESC_FIELD(Toy, big), DESC_FIELD(Toy, seed), DESC_ENUM(Toy, mood, &MOODS),
    DESC_FLAGS(Toy, bits, &BITS), DESC_TEXT(Toy, name), DESC_ARRAY_COUNTED(Toy, small, used), DESC_FIELD(Toy, used),
    DESC_SLOTS(Toy, slots, ToySlot, &DESC_SLOT, active), DESC_FIELD(Toy, where),
};
static const DescType DESC_TOY_NO_COUNT = DESC_TYPE(Toy, TOY_FIELDS_NO_COUNT);

/* ... with the one-byte 'bits' left out, and with 'where', the last, left out. */
static const DescField TOY_FIELDS_NO_BITS[] = {
    DESC_FIELD(Toy, on), DESC_FIELD(Toy, count), DESC_FIELD(Toy, speed), DESC_FIELD(Toy, big), DESC_FIELD(Toy, seed),
    DESC_ENUM(Toy, mood, &MOODS), DESC_TEXT(Toy, name), DESC_ARRAY_COUNTED(Toy, small, used), DESC_FIELD(Toy, used),
    DESC_SLOTS(Toy, slots, ToySlot, &DESC_SLOT, active), DESC_FIELD(Toy, where),
};
static const DescType DESC_TOY_NO_BITS = DESC_TYPE(Toy, TOY_FIELDS_NO_BITS);
static const DescField TOY_FIELDS_NO_WHERE[] = {
    DESC_FIELD(Toy, on), DESC_FIELD(Toy, count), DESC_FIELD(Toy, speed), DESC_FIELD(Toy, big), DESC_FIELD(Toy, seed),
    DESC_ENUM(Toy, mood, &MOODS), DESC_FLAGS(Toy, bits, &BITS), DESC_TEXT(Toy, name), DESC_ARRAY_COUNTED(Toy, small, used),
    DESC_FIELD(Toy, used), DESC_SLOTS(Toy, slots, ToySlot, &DESC_SLOT, active),
};
static const DescType DESC_TOY_NO_WHERE = DESC_TYPE(Toy, TOY_FIELDS_NO_WHERE);

/* A known toy: every field set field by field ('padding' fills the bytes between them first). */
static void toy_fill(Toy *t, unsigned char padding)
{
    SDL_memset(t, padding, sizeof *t);
    t->on = true;
    t->count = -3;
    t->speed = 0.1f;
    t->big = 2.5;
    t->seed = 18446744073709551615ull;
    t->mood = TOY_CROSS;
    t->bits = 5;
    SDL_memset(t->name, 0, sizeof t->name);
    SDL_strlcpy(t->name, "ab\"c", sizeof t->name);
    t->small[0] = 1;
    t->small[1] = -2;
    t->small[2] = 99;   /* past 'used': not live */
    t->used = 2;
    for (int i = 0; i < 4; i++) t->slots[i] = (ToySlot){ .active = false, .hp = 100 + i, .at = vec3(0, 0, 0) };
    t->slots[1] = (ToySlot){ .active = true, .hp = 7, .at = vec3(1.0f, -0.0f, 0.5f) };
    t->slots[3] = (ToySlot){ .active = true, .hp = 9, .at = vec3(0, 0, 0) };
    t->where = vec3(1.5f, 2.0f, -3.0f);
}

static const char GOLDEN[] =
    "on = true\n"
    "count = -3\n"
    "speed = 0.100000001\n"
    "big = 2.5\n"
    "seed = 18446744073709551615\n"
    "mood = TOY_CROSS\n"
    "bits = RED|BLUE\n"
    "name = \"ab\\\"c\"\n"
    "# small: 2 live of 3\n"
    "small[0] = 1\n"
    "small[1] = -2\n"
    "used = 2\n"
    "# slots: 2 live of 4\n"
    "slots[1].active = true\n"
    "slots[1].hp = 7\n"
    "slots[1].at = (1, -0, 0.5)\n"
    "slots[3].active = true\n"
    "slots[3].hp = 9\n"
    "slots[3].at = (0, 0, 0)\n"
    "where = (1.5, 2, -3)\n";

/* Dumps 'toy' as 'o' says into 'text' (cap bytes); the number of values. */
static int toy_dump(const Toy *toy, const DumpOptions *o, DumpFormat f, char *text, size_t cap)
{
    DumpBuffer b = { text, cap, 0, false };
    const int n = dump_write(&DESC_TOY, toy, o, f, dump_to_buffer(&b));
    CHECK(!b.full);
    return n;
}

static void test_golden_dump(void)
{
    static Toy toy;
    static char text[4096], json[4096];
    toy_fill(&toy, 0);
    char why[160] = "";
    CHECK(desc_check(&DESC_TOY, why, sizeof why));
    if (why[0] != '\0') fprintf(stderr, "  %s\n", why);
    CHECK(toy_dump(&toy, NULL, DUMP_TEXT, text, sizeof text) == 18);
    CHECK(SDL_strcmp(text, GOLDEN) == 0);
    if (SDL_strcmp(text, GOLDEN) != 0) fprintf(stderr, "  the dump was:\n%s", text);
    (void)toy_dump(&toy, NULL, DUMP_JSON, json, sizeof json);
    CHECK(json[0] == '{' && SDL_strstr(json, "\"mood\": \"TOY_CROSS\"") != NULL && SDL_strstr(json, "\"where\": [1.5, 2, -3]") != NULL);
    CHECK(SDL_strstr(json, "\"name\": \"ab\\\"c\"") != NULL && SDL_strstr(json, "\"slots[3].hp\": 9") != NULL && SDL_strstr(json, "slots[0]") == NULL);
}

/* A field left out is found, and the check says which field it stands before. */
static void test_undescribed_field(void)
{
    char why[160] = "";
    CHECK(!desc_check(&DESC_TOY_NO_COUNT, why, sizeof why) && SDL_strstr(why, "Toy.speed") != NULL);
    CHECK(!desc_check(&DESC_TOY_NO_BITS, why, sizeof why) && SDL_strstr(why, "Toy.name") != NULL);
    CHECK(!desc_check(&DESC_TOY_NO_WHERE, why, sizeof why) && SDL_strstr(why, "Toy.(end)") != NULL);
}

/* Equal field by field, other bytes between the fields: other bytes, the same dump and print. */
static void test_padding_never_counts(void)
{
    static Toy a, b;
    static char ta[4096], tb[4096];
    toy_fill(&a, 0x00);
    toy_fill(&b, 0x00);
    desc_fill_padding(&DESC_TOY, &b, 0xFF);   /* the bytes no field covers: 'on's three after it, the tail ... */
    CHECK(!same_bytes(&a, &b, sizeof a));
    CHECK(SDL_memcmp(&a.count, &b.count, sizeof a.count) == 0 && a.on == b.on && a.slots[3].hp == b.slots[3].hp);
    (void)toy_dump(&a, NULL, DUMP_TEXT, ta, sizeof ta);
    (void)toy_dump(&b, NULL, DUMP_TEXT, tb, sizeof tb);
    CHECK(SDL_strcmp(ta, tb) == 0);
    CHECK(dump_hash(DUMP_HASH_START, &DESC_TOY, &a) == dump_hash(DUMP_HASH_START, &DESC_TOY, &b));
    /* A free slot and a dead element past the count are not part of the print either. */
    b.slots[0].hp = 5555;
    b.small[2] = -7;
    CHECK(dump_hash(DUMP_HASH_START, &DESC_TOY, &a) == dump_hash(DUMP_HASH_START, &DESC_TOY, &b));
    /* One live field changed (by its last bit), and the print changes. */
    Uint32 bits;
    SDL_memcpy(&bits, &b.speed, sizeof bits);
    bits ^= 1u;
    SDL_memcpy(&b.speed, &bits, sizeof bits);
    CHECK(dump_hash(DUMP_HASH_START, &DESC_TOY, &a) != dump_hash(DUMP_HASH_START, &DESC_TOY, &b));
    /* The same live values in other slots are another state. */
    toy_fill(&b, 0);
    b.slots[2] = b.slots[3];
    b.slots[3].active = false;
    CHECK(dump_hash(DUMP_HASH_START, &DESC_TOY, &a) != dump_hash(DUMP_HASH_START, &DESC_TOY, &b));
}

/* The difference names exactly what changed: a value, a slot gone, a slot new. */
static void test_difference(void)
{
    static Toy a, b;
    static char ta[4096], tb[4096], diff[2048];
    toy_fill(&a, 0);
    toy_fill(&b, 0);
    b.speed = 0.25f;
    b.slots[3].hp = 8;
    b.slots[1].active = false;
    b.slots[2] = (ToySlot){ .active = true, .hp = 1, .at = vec3(0, 0, 2) };
    (void)toy_dump(&a, NULL, DUMP_TEXT, ta, sizeof ta);
    (void)toy_dump(&b, NULL, DUMP_TEXT, tb, sizeof tb);
    DumpBuffer out = { diff, sizeof diff, 0, false };
    const int n = dump_diff(ta, tb, dump_to_buffer(&out));
    static const char EXPECTED[] =
        "speed: 0.100000001 -> 0.25\n"
        "- slots[1].active = true\n"
        "- slots[1].hp = 7\n"
        "- slots[1].at = (1, -0, 0.5)\n"
        "slots[3].hp: 9 -> 8\n"
        "+ slots[2].active = true\n"
        "+ slots[2].hp = 1\n"
        "+ slots[2].at = (0, 0, 2)\n";
    CHECK(n == 8 && SDL_strcmp(diff, EXPECTED) == 0);
    if (SDL_strcmp(diff, EXPECTED) != 0) fprintf(stderr, "  the difference was:\n%s", diff);
    out.len = 0;
    CHECK(dump_diff(ta, ta, dump_to_buffer(&out)) == 0 && diff[0] == '\0');
}

/* A part by name: that part whole, a free slot too; a name that is nothing, nothing. */
static void test_parts(void)
{
    static Toy toy;
    static char text[2048];
    toy_fill(&toy, 0);
    DumpOptions o = { .part = "slots[0]" };
    CHECK(toy_dump(&toy, &o, DUMP_TEXT, text, sizeof text) == 3 && SDL_strcmp(text, "slots[0].active = false\nslots[0].hp = 100\nslots[0].at = (0, 0, 0)\n") == 0);
    o.part = "slots";
    CHECK(toy_dump(&toy, &o, DUMP_TEXT, text, sizeof text) == 6 && SDL_strstr(text, "# slots: 2 live of 4\n") == text);
    o.part = "slots[3].hp";
    CHECK(toy_dump(&toy, &o, DUMP_TEXT, text, sizeof text) == 1 && SDL_strcmp(text, "slots[3].hp = 9\n") == 0);
    o.part = "slot";   /* a prefix of a name is not the name */
    CHECK(toy_dump(&toy, &o, DUMP_TEXT, text, sizeof text) == 0);
    o = (DumpOptions){ .all = true };
    CHECK(toy_dump(&toy, &o, DUMP_TEXT, text, sizeof text) == 25 && SDL_strstr(text, "small[2] = 99\n") != NULL);
}

/* Setup and cache parts: what a dump shows and a print folds. */
typedef struct Toy2 {
    int   live;
    float made_once;
    float scratch[2];
} Toy2;
static const DescField TOY2_FIELDS[] = {
    DESC_FIELD(Toy2, live),
    DESC_FIELD_F(Toy2, made_once, DESC_SETUP),
    DESC_ARRAY_F(Toy2, scratch, DESC_CACHE),
};
static const DescType DESC_TOY2 = DESC_TYPE(Toy2, TOY2_FIELDS);

static void test_quiet_parts(void)
{
    static char text[1024];
    Toy2 a = { 1, 2.0f, { 3.0f, 4.0f } }, b = a;
    DumpBuffer buf = { text, sizeof text, 0, false };
    CHECK(desc_check(&DESC_TOY2, NULL, 0));
    CHECK(dump_write(&DESC_TOY2, &a, NULL, DUMP_TEXT, dump_to_buffer(&buf)) == 1);
    CHECK(SDL_strstr(text, "live = 1\n") == text && SDL_strstr(text, "# made_once: set up at the start") != NULL && SDL_strstr(text, "# scratch: a cache") != NULL);
    buf.len = 0;
    const DumpOptions part = { .part = "scratch" };
    CHECK(dump_write(&DESC_TOY2, &a, &part, DUMP_TEXT, dump_to_buffer(&buf)) == 2);
    b.scratch[1] = 9.0f;   /* a cache: not in the print */
    CHECK(dump_hash(DUMP_HASH_START, &DESC_TOY2, &a) == dump_hash(DUMP_HASH_START, &DESC_TOY2, &b));
    b.made_once = 2.5f;    /* a setup part: in the print */
    CHECK(dump_hash(DUMP_HASH_START, &DESC_TOY2, &a) != dump_hash(DUMP_HASH_START, &DESC_TOY2, &b));
}

/* Every description the engine ships fits its struct. */
static void test_engine_descriptions(void)
{
    const DescType *all[] = {
        &desc_rng, &desc_shake, &desc_color, &desc_plane3, &desc_brush3, &desc_mover3, &desc_pmove_tuning, &desc_pmove_body,
        &desc_blocklight3_config, &desc_blocklight3,
        &desc_doors3, &desc_pickups3, &desc_hazards3, &desc_lamps3, &desc_switches3, &desc_lifts3, &desc_areas3, &desc_links3,
        &desc_walkers3, &desc_nav3d, &desc_block3_config, &desc_block3_grid, &desc_block3_look, &desc_block3_kind,
        &desc_day_clock, &desc_spawn3,
        &desc_block3_stream_point, &desc_block3_stream_state,
    };
    for (size_t i = 0; i < SDL_arraysize(all); i++) {
        char why[200] = "";
        CHECK(desc_check(all[i], why, sizeof why));
        if (why[0] != '\0') fprintf(stderr, "  %s\n", why);
    }
}

/* ---- The why ring ----------------------------------------------------------------- */

static const char *const TOY_CHOICES[] = { "STAY", "GO" };
static const WhyReason TOY_REASONS[] = { { "BORED", { "seconds", NULL, NULL } }, { "CALLED", { "distance", "range", NULL } } };
static const WhyRule TOY_RULE = { "toy", "toy", TOY_CHOICES, 2, TOY_REASONS, 2 };

static void test_ring(void)
{
    static WhyLog log;
    why_reset(&log);
    why_note(&TOY_RULE, 0, 1, 1, 1, 2, 3);   /* no log attached: dropped */
    CHECK(log.total == 0);
    why_attach(&log);
    why_clock(10);
    why_note(&TOY_RULE, 3, 1, 1, 4.5f, 6.0f, 0.0f);
    why_clock(11);
    why_note(&TOY_RULE, 3, 1, 1, 4.0f, 6.0f, 0.0f);   /* the same decision again: folded into the note */
    why_clock(12);
    why_note(&TOY_RULE, 3, 0, 0, 2.0f, 0.0f, 0.0f);
    CHECK(log.total == 2 && why_count(&log) == 2);
    const WhyNote *n = why_find(&log, &TOY_RULE, 3, 11);
    CHECK(n != NULL && n->tick == 10 && n->last == 11 && n->repeats == 1 && n->choice == 1 && n->n[0] == 4.5f);
    char text[200];
    why_text(n, text, sizeof text);
    CHECK(SDL_strcmp(text, "tick 10..11 (x2) toy 3 toy: GO because CALLED (distance 4.5, range 6)") == 0);
    if (SDL_strcmp(text, "tick 10..11 (x2) toy 3 toy: GO because CALLED (distance 4.5, range 6)") != 0) fprintf(stderr, "  %s\n", text);
    CHECK(why_find(&log, &TOY_RULE, 3, 12)->choice == 0 && why_find(&log, NULL, 4, 12) == NULL && why_find(&log, &TOY_RULE, 3, 9) == NULL);
    CHECK(why_find_named(&log, "toy", 3, 12) == why_find(&log, &TOY_RULE, 3, 12) && why_find_named(&log, "mind", -1, 12) == NULL);
    /* Full: the oldest go, the count goes on. */
    for (int i = 0; i < WHY_MAX + 5; i++) {
        why_clock(100 + (Uint64)i);
        why_note(&TOY_RULE, 1000 + i, 0, 0, 0, 0, 0);   /* each by another one: no repeats */
    }
    CHECK(log.total == WHY_MAX + 7 && why_count(&log) == WHY_MAX && why_at(&log, 0)->who == 1000 + WHY_MAX + 4 && why_at(&log, WHY_MAX) == NULL);
    CHECK(why_find(&log, &TOY_RULE, 3, 12) == NULL);   /* written over */
    why_attach(NULL);
}

/* A floor, and a wall across it with no way round: the target behind it. */
static struct { Brush3 b[2]; int count; } shut_level;
static Nav3d shut_nav;

static void shut_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    (void)user;
    brush3_trace_begin(out);
    for (int i = 0; i < shut_level.count; i++) {
        if (brush3_trace_may_touch(&shut_level.b[i], start, end, half)) brush3_trace_clip(out, &shut_level.b[i], i, start, end, half);
    }
    brush3_trace_finish(out, start, end);
}

static void shut_nav_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    Trace3 t;
    shut_trace(user, start, end, half, &t);
    *out = (Nav3dTrace){ t.fraction, t.start_solid, t.end, t.normal };
}

static int shut_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    (void)user;
    (void)min_normal_y;
    int n = 0;
    for (int i = 0; i < shut_level.count && n < max; i++) {
        const Brush3 *b = &shut_level.b[i];
        if (x >= b->mins.x && x <= b->maxs.x && z >= b->mins.z && z <= b->maxs.z) tops[n++] = b->maxs.y;
    }
    return n;
}

/* A walker that sees its target notes CHASE because SAW_TARGET; with a wall
 * between them that the map cannot get round it notes NO_WAY; and the map's
 * own question, asked after, notes where it stops short. */
static void test_walker_why(void)
{
    static Walkers3 ws;
    static WhyLog log;
    shut_level.count = 0;
    brush3_box(&shut_level.b[shut_level.count++], vec3(-10, -1, -10), vec3(10, 0, 10), 0);
    brush3_box(&shut_level.b[shut_level.count++], vec3(-10, 0, -0.3f), vec3(10, 6, 0.3f), 0);
    Nav3dConfig cfg = nav3d_config_default();
    cfg.lo_x = cfg.lo_z = -10;
    cfg.hi_x = cfg.hi_z = 10;
    cfg.half = vec3(0.4f, 0.9f, 0.4f);
    const Nav3dWorld nw = { .user = NULL, .trace = shut_nav_trace, .floors = shut_floors };
    nav3d_build(&shut_nav, &cfg, &nw);
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = { .move = { shut_trace, NULL }, .tuning = &t, .nav = &shut_nav };   /* no 'sees': it always sees */
    walkers3_init(&ws, NULL);
    const int i = walkers3_spawn(&ws, 0, vec3(0, 0, -5), 0.0f, 7, &t);
    const Vec3 target = vec3(0, 0, 5);
    why_reset(&log);
    why_attach(&log);
    for (Uint64 tick = 1; tick <= 120; tick++) {
        why_clock(tick);
        walkers3_tick(&ws, &w, target, true, 1.0f / 60.0f);
    }
    const WhyNote *mind = why_find(&log, &walker3_mind_rule, i, 120);
    CHECK(mind != NULL && mind->tick == 1 && mind->choice == WALKER3_CHASE && mind->reason == WALKER3_WHY_SAW_TARGET);
    CHECK(mind != NULL && SDL_fabsf(mind->n[0] - 10.0f) < 0.01f && mind->n[1] == ws.kinds[0].sight_range);
    const WhyNote *path = why_find(&log, &walker3_path_rule, i, 2);   /* its first chasing tick: the wall is in the way */
    CHECK(path != NULL && path->tick == 2 && path->reason == WALKER3_PATH_NO_WAY && path->choice == WALKER3_PATH_NEAREST);
    CHECK(path != NULL && path->n[0] >= 0.0f && path->n[1] >= 0.0f && path->n[2] >= 0.0f && path->n[2] != path->n[0]);
    char text[256];
    if (mind != NULL) {
        why_text(mind, text, sizeof text);
        CHECK(SDL_strstr(text, "tick 1 walker 0 mind: WALKER3_CHASE because SAW_TARGET (distance 10") == text);
    }
    /* The map's question, asked by a tool after the run, is noted beside the walker's. */
    Nav3dReason r;
    CHECK(!nav3d_why_unreached(&shut_nav, &nw, ws.items[i].node, target, &r));
    const WhyNote *reach = why_find(&log, &nav3d_why_rule, ws.items[i].node, why_now());
    CHECK(reach != NULL && reach->choice == 1 && reach->reason == (int)r.why);
    why_attach(NULL);
}

int main(void)
{
    printf("test_describe\n");
    test_golden_dump();
    test_undescribed_field();
    test_padding_never_counts();
    test_difference();
    test_parts();
    test_quiet_parts();
    test_engine_descriptions();
    test_ring();
    test_walker_why();
    return test_finish();
}

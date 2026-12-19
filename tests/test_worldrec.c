/* =============================================================================
 * tests/test_worldrec.c: a World's record written from its description and
 * read back by field name (systems/worldrec.h), headless
 *
 * A toy World of every kind of field (whole numbers of each size, floats,
 * doubles, a Vec3, an enum, a set of bits, a text, a pool of structs, rooms
 * of doors two arrays deep, a pointer and a cache that are not saved) round
 * trips to the same fingerprint (core/dump.h). Its file read by a NEWER World
 * (a field removed, fields added, a number widened, an int narrowed whose
 * values fit, a text and a pool grown, a struct grown by a field) moves
 * every value by name and leaves the new fields as they were. Refused, by
 * the column's name, and with the World left exactly as it was: a pool that
 * shrank, a number that became a Vec3, a value that does not fit its new
 * type, levels of arrays that changed; and by binfile.h's reasons: another
 * game, a newer game version, a damaged byte. A World of about 400 KB
 * round trips through a file with a backup that is read when the file is
 * damaged.
 * ============================================================================= */
#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/describe.h"
#include "core/dump.h"
#include "systems/savefs.h"
#include "systems/worldrec.h"

static const char *GAME = "test-game";

/* ---- The World as a game had it (version 1) ---------------------------------------- */

typedef enum Mood { MOOD_CALM, MOOD_ODD, MOOD_WILD } Mood;
static const char *const MOOD_NAMES[] = { "MOOD_CALM", "MOOD_ODD", "MOOD_WILD" };
static const DescNames MOODS = DESC_NAMES(MOOD_NAMES);

typedef struct Item { bool active; int kind; float weight; } Item;
typedef struct Door { int x; bool open; } Door;
typedef struct Room { Door doors[3]; Uint8 lamp; } Room;
typedef struct Toy1 {
    int    tick;
    Sint16 small;
    Uint8  bits;
    float  speed;
    double far;
    Vec3   pos;
    Mood   mood;
    Sint64 seed;
    Uint64 big;
    char   name[16];
    Item   items[8];
    int    item_count;
    Room   rooms[4];
    void  *ptr;
    int    sum;   /* a cache */
} Toy1;

static const DescField ITEM_FIELDS[] = { DESC_FIELD(Item, active), DESC_FIELD(Item, kind), DESC_FIELD(Item, weight) };
static const DescType DESC_ITEM = DESC_TYPE(Item, ITEM_FIELDS);
static const DescField DOOR_FIELDS[] = { DESC_FIELD(Door, x), DESC_FIELD(Door, open) };
static const DescType DESC_DOOR = DESC_TYPE(Door, DOOR_FIELDS);
static const DescField ROOM_FIELDS[] = { DESC_STRUCTS(Room, doors, Door, &DESC_DOOR), DESC_FIELD(Room, lamp) };
static const DescType DESC_ROOM = DESC_TYPE(Room, ROOM_FIELDS);
static const DescField TOY1_FIELDS[] = {
    DESC_FIELD(Toy1, tick), DESC_FIELD(Toy1, small), DESC_FLAGS(Toy1, bits, NULL), DESC_FIELD(Toy1, speed),
    DESC_FIELD(Toy1, far), DESC_FIELD(Toy1, pos), DESC_ENUM(Toy1, mood, &MOODS), DESC_FIELD(Toy1, seed),
    DESC_FIELD(Toy1, big), DESC_TEXT(Toy1, name), DESC_STRUCTS_COUNTED(Toy1, items, Item, &DESC_ITEM, item_count),
    DESC_FIELD(Toy1, item_count), DESC_STRUCTS(Toy1, rooms, Room, &DESC_ROOM),
    DESC_SKIP(Toy1, ptr, "a pointer"), DESC_FIELD_F(Toy1, sum, DESC_CACHE),
};
static const DescType DESC_TOY1 = DESC_TYPE(Toy1, TOY1_FIELDS);

/* ---- The same World a version later ------------------------------------------------- */

typedef struct Item2 { bool active; Sint16 kind; float weight; Uint32 colour; } Item2;
typedef struct Toy2 {
    int    tick;
    int    small;       /* was a Sint16 */
    Uint8  bits;
    double speed;       /* was a float */
    Vec3   pos;         /* 'far' is gone */
    Mood   mood;
    Sint64 seed;
    Uint64 big;
    char   name[32];    /* grew */
    Item2  items[12];   /* grew, and each item has a colour */
    int    item_count;
    Room   rooms[4];
    int    hunger;      /* new */
} Toy2;

static const DescField ITEM2_FIELDS[] = {
    DESC_FIELD(Item2, active), DESC_FIELD(Item2, kind), DESC_FIELD(Item2, weight), DESC_FIELD(Item2, colour),
};
static const DescType DESC_ITEM2 = DESC_TYPE(Item2, ITEM2_FIELDS);
static const DescField TOY2_FIELDS[] = {
    DESC_FIELD(Toy2, tick), DESC_FIELD(Toy2, small), DESC_FLAGS(Toy2, bits, NULL), DESC_FIELD(Toy2, speed),
    DESC_FIELD(Toy2, pos), DESC_ENUM(Toy2, mood, &MOODS), DESC_FIELD(Toy2, seed), DESC_FIELD(Toy2, big),
    DESC_TEXT(Toy2, name), DESC_STRUCTS_COUNTED(Toy2, items, Item2, &DESC_ITEM2, item_count),
    DESC_FIELD(Toy2, item_count), DESC_STRUCTS(Toy2, rooms, Room, &DESC_ROOM), DESC_FIELD(Toy2, hunger),
};
static const DescType DESC_TOY2 = DESC_TYPE(Toy2, TOY2_FIELDS);

/* Worlds a load must refuse: the pool shrank; speed became a Vec3; small
 * became a Sint8 (the file's 300 does not fit). */
typedef struct ToyShrunk { Item items[4]; int item_count; } ToyShrunk;
static const DescField SHRUNK_FIELDS[] = {
    DESC_STRUCTS_COUNTED(ToyShrunk, items, Item, &DESC_ITEM, item_count), DESC_FIELD(ToyShrunk, item_count),
};
static const DescType DESC_SHRUNK = DESC_TYPE(ToyShrunk, SHRUNK_FIELDS);
typedef struct ToyVec { int tick; Vec3 speed; } ToyVec;
static const DescField VEC_FIELDS[] = { DESC_FIELD(ToyVec, tick), DESC_FIELD(ToyVec, speed) };
static const DescType DESC_VEC = DESC_TYPE(ToyVec, VEC_FIELDS);
typedef struct ToyNarrow { int tick; Sint8 small; } ToyNarrow;
static const DescField NARROW_FIELDS[] = { DESC_FIELD(ToyNarrow, tick), DESC_FIELD(ToyNarrow, small) };
static const DescType DESC_NARROW = DESC_TYPE(ToyNarrow, NARROW_FIELDS);
typedef struct FlatDoors { int x[12]; } FlatDoors;   /* rooms.doors.x was two levels deep, [4][3] */
typedef struct FlatRooms { FlatDoors doors; } FlatRooms;
typedef struct ToyFlatTop { FlatRooms rooms; } ToyFlatTop;
static const DescField FLAT_DOORS_FIELDS[] = { DESC_ARRAY(FlatDoors, x) };
static const DescType DESC_FLAT_DOORS = DESC_TYPE(FlatDoors, FLAT_DOORS_FIELDS);
static const DescField FLAT_ROOMS_FIELDS[] = { DESC_STRUCT(FlatRooms, doors, FlatDoors, &DESC_FLAT_DOORS) };
static const DescType DESC_FLAT_ROOMS = DESC_TYPE(FlatRooms, FLAT_ROOMS_FIELDS);
static const DescField FLAT_TOP_FIELDS[] = { DESC_STRUCT(ToyFlatTop, rooms, FlatRooms, &DESC_FLAT_ROOMS) };
static const DescType DESC_FLAT_TOP = DESC_TYPE(ToyFlatTop, FLAT_TOP_FIELDS);

static void fill_toy1(Toy1 *t)
{
    SDL_zerop(t);
    t->tick = 123456;
    t->small = 300;
    t->bits = 0xA5;
    t->speed = -2.5f;
    t->far = 1e300;
    t->pos = (Vec3){ 1.5f, -0.0f, 7.25f };
    t->mood = MOOD_WILD;
    t->seed = SDL_MIN_SINT64;
    t->big = SDL_MAX_UINT64;
    SDL_strlcpy(t->name, "a toy world", sizeof t->name);
    t->item_count = 5;
    for (int i = 0; i < 8; i++) t->items[i] = (Item){ i < 5, -i * 1000, (float)i * 0.5f };
    for (int r = 0; r < 4; r++) {
        for (int d = 0; d < 3; d++) t->rooms[r].doors[d] = (Door){ r * 10 + d, (r + d) % 2 == 0 };
        t->rooms[r].lamp = (Uint8)(200 + r);
    }
    t->ptr = t;
    t->sum = 99;
}

static Uint8 g_file[1 << 20];

static size_t encode_toy1(const Toy1 *t, Uint32 version)
{
    SaveWhy why = { { 0 } };
    const size_t cap = worldrec_bound(&DESC_TOY1);
    if (cap == 0 || cap > sizeof g_file) return 0;
    return worldrec_encode(&DESC_TOY1, t, GAME, version, g_file, cap, &why);
}

static void test_round_trip(void)
{
    char why_desc[200];
    CHECK(desc_check(&DESC_TOY1, why_desc, sizeof why_desc) && desc_check(&DESC_TOY2, why_desc, sizeof why_desc));
    static Toy1 a, b;
    fill_toy1(&a);
    const size_t len = encode_toy1(&a, 2);
    REQUIRE(len > 0);
    SDL_zero(b);
    WorldRecReport rep;
    SaveWhy why = { { 0 } };
    REQUIRE(worldrec_decode(&DESC_TOY1, &b, g_file, len, GAME, 2, &rep, &why) == BIN_OK);
    CHECK(dump_hash(DUMP_HASH_START, &DESC_TOY1, &a) == dump_hash(DUMP_HASH_START, &DESC_TOY1, &b));
    CHECK(b.seed == SDL_MIN_SINT64 && b.big == SDL_MAX_UINT64 && b.far == 1e300 && b.rooms[3].doors[2].x == 32);
    CHECK(b.ptr == NULL && b.sum == 0);   /* a pointer and a cache are not saved */
    CHECK(rep.columns == 17 && rep.read == 17 && rep.skipped == 0 && rep.kept == 0);
    CHECK(rep.game_version == 2 && rep.key == desc_key(&DESC_TOY1));
}

static void test_newer_world(void)
{
    static Toy1 a;
    static Toy2 n;
    fill_toy1(&a);
    const size_t len = encode_toy1(&a, 1);
    SDL_zero(n);
    n.hunger = 7;
    n.items[10].colour = 0xFF00FFu;
    WorldRecReport rep;
    SaveWhy why = { { 0 } };
    REQUIRE(worldrec_decode(&DESC_TOY2, &n, g_file, len, GAME, 3, &rep, &why) == BIN_OK);
    CHECK(n.tick == 123456 && n.small == 300 && n.bits == 0xA5 && n.speed == -2.5);
    CHECK(n.pos.x == 1.5f && n.mood == MOOD_WILD && n.seed == SDL_MIN_SINT64 && SDL_strcmp(n.name, "a toy world") == 0);
    CHECK(n.item_count == 5 && n.items[4].kind == -4000 && n.items[4].active && n.items[7].weight == 3.5f);
    CHECK(n.items[10].colour == 0xFF00FFu && n.items[10].kind == 0);   /* past the file's 8: kept */
    CHECK(n.rooms[2].doors[1].x == 21 && n.rooms[2].lamp == 202);
    CHECK(n.hunger == 7);   /* new: kept */
    CHECK(rep.skipped == 1 && rep.kept == 2 && rep.game_version == 1);   /* 'far' gone; hunger, items.colour new */
}

/* Each refusal names the column and leaves the World as it was. */
static void test_refused(void)
{
    static Toy1 a;
    fill_toy1(&a);
    const size_t len = encode_toy1(&a, 1);
    SaveWhy why = { { 0 } };
    ToyShrunk s;
    SDL_zero(s);
    s.item_count = 42;
    CHECK(worldrec_decode(&DESC_SHRUNK, &s, g_file, len, GAME, 1, NULL, &why) == BIN_MISMATCH);
    CHECK(SDL_strstr(why.text, "items") != NULL && SDL_strstr(why.text, "room for 4") != NULL && s.item_count == 42);
    ToyVec v = { 5, { 0, 0, 0 } };
    CHECK(worldrec_decode(&DESC_VEC, &v, g_file, len, GAME, 1, NULL, &why) == BIN_MISMATCH);
    CHECK(SDL_strstr(why.text, "speed") != NULL && v.tick == 5);
    ToyNarrow w = { 5, 1 };
    CHECK(worldrec_decode(&DESC_NARROW, &w, g_file, len, GAME, 1, NULL, &why) == BIN_MISMATCH);
    CHECK(SDL_strstr(why.text, "small") != NULL && w.tick == 5 && w.small == 1);
    ToyFlatTop f;
    SDL_zero(f);
    CHECK(worldrec_decode(&DESC_FLAT_TOP, &f, g_file, len, GAME, 1, NULL, &why) == BIN_MISMATCH);
    CHECK(SDL_strstr(why.text, "levels") != NULL);
    /* binfile.h's reasons. */
    static Toy1 b;
    CHECK(worldrec_decode(&DESC_TOY1, &b, g_file, len, "other-game", 1, NULL, &why) == BIN_OTHER_GAME);
    const size_t newer = encode_toy1(&a, 9);
    CHECK(worldrec_decode(&DESC_TOY1, &b, g_file, newer, GAME, 8, NULL, &why) == BIN_GAME_TOO_NEW);
    g_file[newer / 2] ^= 0x10u;
    CHECK(worldrec_decode(&DESC_TOY1, &b, g_file, newer, GAME, 9, NULL, &why) == BIN_DAMAGED);
    CHECK(b.tick == 0);
}

/* A World of about 400 KB: through a file and its backup. */
typedef struct Cell { float height; Uint16 kind; Uint8 light; bool wet; } Cell;
typedef struct BigWorld { int day; Cell cells[40000]; } BigWorld;
static const DescField CELL_FIELDS[] = {
    DESC_FIELD(Cell, height), DESC_FIELD(Cell, kind), DESC_FIELD(Cell, light), DESC_FIELD(Cell, wet),
};
static const DescType DESC_CELL = DESC_TYPE(Cell, CELL_FIELDS);
static const DescField BIG_FIELDS[] = { DESC_FIELD(BigWorld, day), DESC_STRUCTS(BigWorld, cells, Cell, &DESC_CELL) };
static const DescType DESC_BIG = DESC_TYPE(BigWorld, BIG_FIELDS);

static void test_big_file(void)
{
    static BigWorld w, back;
    for (int i = 0; i < 40000; i++) w.cells[i] = (Cell){ (float)(i % 97) * 0.25f, (Uint16)(i % 7), (Uint8)(i % 16), i % 3 == 0 };
    char path[SAVE_PATH_MAX];
    const char *base = SDL_GetBasePath();
    SDL_snprintf(path, sizeof path, "%stest_worldrec_files", base != NULL ? base : "");
    SaveWhy why = { { 0 } };
    REQUIRE(savefs_make_dir(path, &why));
    SDL_strlcat(path, "/world.rec", sizeof path);
    (void)savefs_remove(path, NULL);
    w.day = 1;
    REQUIRE(worldrec_save(path, &DESC_BIG, &w, GAME, 1, &why));
    w.day = 2;
    REQUIRE(worldrec_save(path, &DESC_BIG, &w, GAME, 1, &why));
    WorldRecReport rep;
    SDL_zero(back);
    REQUIRE(worldrec_load(path, &DESC_BIG, &back, GAME, 1, &rep, &why) == BIN_OK);
    CHECK(!rep.from_backup && back.day == 2);
    CHECK(dump_hash(DUMP_HASH_START, &DESC_BIG, &w) == dump_hash(DUMP_HASH_START, &DESC_BIG, &back));
    SaveFile f;
    Uint64 size = 0;
    REQUIRE(savefs_open(&f, path, false, &why) && savefs_size(&f, &size, &why));
    CHECK(size < sizeof w / 4);   /* the columns pack well */
    CHECK(savefs_truncate(&f, size - 10, &why));   /* the newest cut short */
    savefs_close(&f);
    SDL_zero(back);
    CHECK(worldrec_load(path, &DESC_BIG, &back, GAME, 1, &rep, &why) == BIN_OK && rep.from_backup && back.day == 1);
}

int main(void)
{
    test_round_trip();
    test_newer_world();
    test_refused();
    test_big_file();
    return test_finish();
}

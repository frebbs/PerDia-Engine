/* =============================================================================
 * tests/test_level3d_format.c: the level text format's richer statements
 *                              (systems/level3d_text.h), no window
 *
 * tests/test_level3d_text.c reads the plain statements, the limits and the
 * file watch. This file reads what a game with a whole level to write
 * needs: keys that take a name, a text, a word of their own list or a
 * count that varies; kinds with keys of their own; records without a
 * place; lights with the game's keys; the game's own check between the
 * two passes; a room's sides one by one, its roof, lintels, and gaps in
 * its floor and ceiling; 'open' sides; 'wall'; 'turn' and 'ramp'; 'repeat';
 * 'define' and 'place'. Every statement, and every mistake with its line.
 *
 * The level's arrays are 'static': too large for the stack.
 * ============================================================================= */

#include <SDL3/SDL.h>
#include "core/paths.h"
#include "systems/level3d_text.h"
#include "test_common.h"

/* ---- A made-up game's words ---------------------------------------------- */

enum { TMAT_WALL = 10, TMAT_FLOOR, TMAT_CEIL, TMAT_TRIM, TMAT_STONE, TMAT_ROOF };
static const Level3Word MATERIALS[] = { { "wall", TMAT_WALL }, { "floor", TMAT_FLOOR }, { "ceiling", TMAT_CEIL },
                                        { "trim", TMAT_TRIM }, { "stone", TMAT_STONE }, { "roof", TMAT_ROOF } };

/* 'kind' is a key of the weapon's AND of the barrel's, each with its own list. */
enum { KEY_KIND = 200, KEY_NEEDS, KEY_SIZE, KEY_LABEL, KEY_SEED, KEY_HIDDEN, KEY_FLICKER, KEY_GROUP, KEY_MOOD };
static const Level3Word WEAPONS[] = { { "pistol", 1 }, { "shotgun", 2 } }, BARRELS[] = { { "fuel", 1 }, { "toxin", 2 } };
static const Level3Key WEAPON_KEYS[] = { LEVEL3_KEY_WORD("kind", KEY_KIND, WEAPONS) };
static const Level3Key BARREL_KEYS[] = { LEVEL3_KEY_WORD("kind", KEY_KIND, BARRELS) };
static const Level3Key SWITCH_KEYS[] = { LEVEL3_KEY_NAME("needs", KEY_NEEDS) };
enum { KIND_WEAPON = 100, KIND_BARREL, KIND_SWITCH, KIND_CRATE };
static const Level3Kind KINDS[] = { { "weapon", KIND_WEAPON, WEAPON_KEYS, 1 }, { "barrel", KIND_BARREL, BARREL_KEYS, 1 },
                                    { "switch", KIND_SWITCH, SWITCH_KEYS, 1 }, { "crate", KIND_CRATE, NULL, 0 } };
static const Level3Key KEYS[] = { LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 1, 3), LEVEL3_KEY_TEXT("label", KEY_LABEL), LEVEL3_KEY_NUMBERS("seed", KEY_SEED, 1, 1),
                                  LEVEL3_KEY_FLAG("hidden", KEY_HIDDEN) };
static const Level3Word MOODS[] = { { "calm", 1 }, { "angry", 2 } };
static const Level3Key LIGHT_KEYS[] = { LEVEL3_KEY_NUMBERS("flicker", KEY_FLICKER, 1, 2), LEVEL3_KEY_NAME("group", KEY_GROUP), LEVEL3_KEY_WORD("mood", KEY_MOOD, MOODS) };

enum { REC_OBJECTIVE = 400, REC_LINK, REC_NOTE };
enum { F_ID = 500, F_VERB, F_TARGET, F_AFTER, F_OPTIONAL, F_TEXT, F_WEIGHT, F_FROM, F_TO };
static const Level3Word VERBS[] = { { "reach", 1 }, { "collect", 2 }, { "use", 3 } }, LINK_VERBS[] = { { "opens", 1 } };
static const Level3Key OBJ_FIELDS[] = { LEVEL3_KEY_NAME("its-name", F_ID), LEVEL3_KEY_WORD("what-to-do", F_VERB, VERBS), LEVEL3_KEY_NAME("the-target", F_TARGET) };
static const Level3Key OBJ_KEYS[] = { LEVEL3_KEY_NAME("after", F_AFTER), LEVEL3_KEY_FLAG("optional", F_OPTIONAL), LEVEL3_KEY_TEXT("text", F_TEXT),
                                      LEVEL3_KEY_NUMBERS("weight", F_WEIGHT, 1, 2) };
static const Level3Key LINK_FIELDS[] = { LEVEL3_KEY_NAME("from", F_FROM), LEVEL3_KEY_WORD("verb", F_VERB, LINK_VERBS), LEVEL3_KEY_NAME("to", F_TO) };
static const Level3Key NOTE_KEYS[] = { LEVEL3_KEY_TEXT("text", F_TEXT) };
static const Level3RecordKind RECORDS[] = { { "objective", REC_OBJECTIVE, OBJ_FIELDS, 3, OBJ_KEYS, 4 },
                                            { "link", REC_LINK, LINK_FIELDS, 3, NULL, 0 },
                                            { "note", REC_NOTE, NULL, 0, NOTE_KEYS, 1 } };

enum { SET_TITLE = 300, SET_SKY, SET_MUSIC, SET_FOG, SET_NIGHT };
static const Level3Word SKIES[] = { { "dusk", 3 }, { "noon", 4 } };
static const Level3Key SETTINGS[] = { LEVEL3_KEY_TEXT("title", SET_TITLE), LEVEL3_KEY_WORD("sky", SET_SKY, SKIES), LEVEL3_KEY_NAME("music", SET_MUSIC),
                                      LEVEL3_KEY_NUMBERS("fog", SET_FOG, 1, 3), LEVEL3_KEY_FLAG("night", SET_NIGHT) };

static const Level3Words WORDS = {
    .materials = MATERIALS,   .material_count = (int)SDL_arraysize(MATERIALS),
    .kinds = KINDS,           .kind_count = (int)SDL_arraysize(KINDS),
    .keys = KEYS,             .key_count = (int)SDL_arraysize(KEYS),
    .light_keys = LIGHT_KEYS, .light_key_count = (int)SDL_arraysize(LIGHT_KEYS),
    .records = RECORDS,       .record_count = (int)SDL_arraysize(RECORDS),
    .settings = SETTINGS,     .setting_count = (int)SDL_arraysize(SETTINGS),
};

/* ---- The level every test reads into -------------------------------------- */

enum { MAX_BRUSHES = 256, MAX_THINGS = 32, MAX_LIGHTS = 16, MAX_POINTS = 16, MAX_AREAS = 16, MAX_SETTINGS = 8, MAX_RECORDS = 8 };
static Brush3        g_brushes[MAX_BRUSHES];
static Level3Surface g_surfaces[MAX_BRUSHES];
static Level3Thing   g_things[MAX_THINGS];
static Level3Light   g_lights[MAX_LIGHTS];
static Level3Point   g_points[MAX_POINTS];
static Level3Area    g_areas[MAX_AREAS];
static Level3Setting g_settings[MAX_SETTINGS];
static Level3Record  g_records[MAX_RECORDS];
static Level3        g_level;
static Level3Error   g_err;

/* g_level with all its arrays lent and nothing in it. */
static void fresh_level(void)
{
    SDL_zero(g_level);
    g_level.brushes = g_brushes;
    g_level.surfaces = g_surfaces;
    g_level.brush_max = MAX_BRUSHES;
    g_level.things = g_things;
    g_level.thing_max = MAX_THINGS;
    g_level.lights = g_lights;
    g_level.light_max = MAX_LIGHTS;
    g_level.points = g_points;
    g_level.point_max = MAX_POINTS;
    g_level.areas = g_areas;
    g_level.area_max = MAX_AREAS;
    g_level.settings = g_settings;
    g_level.setting_max = MAX_SETTINGS;
    g_level.records = g_records;
    g_level.record_max = MAX_RECORDS;
}

/* Reads 'text' into a fresh g_level; prints the mistake if there is one. */
static bool parse(const char *text)
{
    fresh_level();
    const bool ok = level3_parse(&g_level, text, &WORDS, &g_err);
    if (!ok) fprintf(stderr, "  (parse: %s)\n", g_err.message);
    return ok;
}

/* True if 'text' is refused on line 'line' with a message holding 'part'. */
static bool refused(const char *text, int line, const char *part)
{
    fresh_level();
    if (level3_parse(&g_level, text, &WORDS, &g_err)) {
        fprintf(stderr, "  (not refused: %s)\n", text);
        return false;
    }
    const bool ok = g_err.line == line && strstr(g_err.message, part) != NULL;
    if (!ok) fprintf(stderr, "  (wanted line %d with '%s', got line %d: %s)\n", line, part, g_err.line, g_err.message);
    return ok;
}

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-3f;
}

static bool vec_near(Vec3 a, Vec3 b)
{
    return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z);
}

/* The index of the brush that is exactly this box of this material, or -1. */
static int find_box(Vec3 lo, Vec3 hi, int material)
{
    for (int i = 0; i < g_level.brush_count; i++) {
        if (g_brushes[i].plane_count == 6 && g_brushes[i].material == material && vec_near(g_brushes[i].mins, lo) && vec_near(g_brushes[i].maxs, hi)) return i;
    }
    return -1;
}

/* How many brushes hold the point 'p'; '*material' (out) is the last one's. */
static int solids_at(Vec3 p, int *material)
{
    int count = 0;
    for (int i = 0; i < g_level.brush_count; i++) {
        if (!brush3_contains(&g_brushes[i], p, 0.0f)) continue;
        count++;
        *material = g_brushes[i].material;
    }
    return count;
}

/* ---- Keys: numbers, a word, a name, a text, a flag ------------------------ */

static void test_key_kinds(void)
{
    REQUIRE(parse("weapon 1 0 2 kind shotgun size 2.5 name gun_a\n"
                  "barrel 3 0 2 kind toxin size 1 2 0.5 hidden \"TOXIC # WASTE\"\n"
                  "switch 5.9 0 0 yaw 270 name lift_terminal needs power_cell label \"CALL THE LIFT\" seed 7\n"
                  "crate 0 0 0 size 1 2\n"));
    CHECK(g_level.thing_count == 4);
    const Level3Thing *gun = &g_things[0], *barrel = &g_things[1], *sw = &g_things[2], *crate = &g_things[3];
    /* One word, two lists: a weapon's 'kind' and a barrel's. */
    CHECK(near(level3_thing_number(gun, KEY_KIND, 0, 0.0f), 2.0f) && strcmp(level3_thing_text(gun, KEY_KIND), "shotgun") == 0);
    CHECK(near(level3_thing_number(barrel, KEY_KIND, 0, 0.0f), 2.0f) && strcmp(level3_thing_text(barrel, KEY_KIND), "toxin") == 0);
    CHECK(level3_thing_value(gun, KEY_KIND)->kind == LEVEL3_WORD && level3_thing_value(gun, KEY_KIND)->count == 1);
    /* A count that varies: one number, three, two. */
    CHECK(level3_thing_value(gun, KEY_SIZE)->count == 1 && near(level3_thing_number(gun, KEY_SIZE, 0, 0.0f), 2.5f));
    CHECK(near(level3_thing_number(gun, KEY_SIZE, 1, 9.0f), 9.0f));
    CHECK(level3_thing_value(barrel, KEY_SIZE)->count == 3 && near(level3_thing_number(barrel, KEY_SIZE, 2, 0.0f), 0.5f));
    CHECK(level3_thing_value(crate, KEY_SIZE)->count == 2 && near(level3_thing_number(crate, KEY_SIZE, 1, 0.0f), 2.0f));
    /* A flag is there or not; a text alone is the first text key's. */
    const Level3Value *hidden = level3_thing_value(barrel, KEY_HIDDEN);
    REQUIRE(hidden != NULL);
    CHECK(hidden->kind == LEVEL3_FLAG && hidden->count == 0 && hidden->text[0] == '\0' && level3_thing_value(gun, KEY_HIDDEN) == NULL);
    CHECK(strcmp(level3_thing_text(barrel, KEY_LABEL), "TOXIC # WASTE") == 0 && barrel->value_count == 4);
    /* A name is kept as text for the game to resolve. */
    CHECK(strcmp(level3_thing_text(sw, KEY_NEEDS), "power_cell") == 0 && level3_thing_value(sw, KEY_NEEDS)->kind == LEVEL3_NAME);
    CHECK(strcmp(level3_thing_text(sw, KEY_LABEL), "CALL THE LIFT") == 0 && strcmp(sw->name, "lift_terminal") == 0);
    CHECK(near(sw->yaw, 270.0f * SDL_PI_F / 180.0f) && near(level3_thing_number(sw, KEY_SEED, 0, 0.0f), 7.0f) && sw->line == 3);
    CHECK(level3_thing_text(crate, KEY_LABEL)[0] == '\0' && level3_thing_text(crate, KEY_NEEDS)[0] == '\0');
    /* The lookups on any values. */
    CHECK(level3_value(sw->values, sw->value_count, KEY_SEED) == level3_thing_value(sw, KEY_SEED));
    CHECK(near(level3_value_number(sw->values, sw->value_count, KEY_SEED, 0, 0.0f), 7.0f) && level3_value_text(sw->values, 0, KEY_NEEDS)[0] == '\0');
}

static void test_bad_keys(void)
{
    CHECK(refused("weapon 0 0 0 kind toxin\n", 1, "'kind': 'toxin' is not one of: pistol, shotgun"));
    CHECK(refused("crate 1 1 1\nbarrel 0 0 0 kind pistol\n", 2, "'kind': 'pistol' is not one of: fuel, toxin"));
    CHECK(refused("weapon 0 0 0 kind\n", 1, "'kind': a word is missing (one of: pistol, shotgun)"));
    CHECK(refused("weapon 0 0 0 kind 2\n", 1, "'kind': '2' is not one of"));
    CHECK(refused("crate 0 0 0 kind fuel\n", 1, "'crate' does not take 'kind'"));
    CHECK(refused("crate 0 0 0 needs x\n", 1, "'crate' does not take 'needs'"));
    CHECK(refused("switch 0 0 0 needs a+b\n", 1, "'needs': 'a+b' is not a name"));
    CHECK(refused("switch 0 0 0 needs\n", 1, "'needs': a name is missing"));
    CHECK(refused("crate 0 0 0 label POWER\n", 1, "'label' takes a text in \"double quotes\""));
    CHECK(refused("crate 0 0 0 label\n", 1, "'label' takes a text in"));
    CHECK(refused("crate 0 0 0 label \"A\" \"B\"\n", 1, "'label' is given twice"));
    CHECK(refused("crate 0 0 0 \"open\n", 1, "closing quote is missing"));
    CHECK(refused("crate 0 0 0 size\n", 1, "'size' takes 1 to 3 numbers: one is missing"));
    CHECK(refused("crate 0 0 0 size x\n", 1, "'size' takes 1 to 3 numbers: 'x' is not a number"));
    CHECK(refused("crate 0 0 0 size 1 2 3 4\n", 1, "'crate' does not take '4'"));
    CHECK(refused("crate 0 0 0 seed\n", 1, "'seed' takes 1 number: one is missing"));
    CHECK(refused("crate 0 0 0 hidden 1\n", 1, "'crate' does not take '1'"));
    CHECK(refused("crate 0 0 0 hidden hidden\n", 1, "'hidden' is given twice"));
    CHECK(refused("light 0 0 0 radius 1 \"a text\"\n", 1, "'light' takes no text"));
    /* A text of 95 bytes is kept whole; one of 96 is refused. */
    char text[160];
    char longest[LEVEL3_TEXT_LEN + 1];
    SDL_memset(longest, 'x', sizeof longest);
    longest[LEVEL3_TEXT_LEN - 1] = '\0';
    SDL_snprintf(text, sizeof text, "crate 0 0 0 \"%s\"\n", longest);
    REQUIRE(parse(text));
    CHECK(SDL_strlen(level3_thing_text(&g_things[0], KEY_LABEL)) == (size_t)LEVEL3_TEXT_LEN - 1);
    longest[LEVEL3_TEXT_LEN - 1] = 'x';
    longest[LEVEL3_TEXT_LEN] = '\0';
    SDL_snprintf(text, sizeof text, "crate 0 0 0 \"%s\"\n", longest);
    CHECK(refused(text, 1, "'label': the text is longer than 95 bytes"));
}

/* ---- Records without a place, and settings -------------------------------- */

static void test_records(void)
{
    REQUIRE(parse("objective cell collect power_cell \"FIND THE POWER CELL\"\n"
                  "link generator opens gate_a\n"
                  "objective lift use lift_terminal after cell optional weight 2 \"POWER THE LIFT\"\n"
                  "note \"remember the fuel\"   # no fields at all\n"
                  "objective last reach exit text \"LEAVE\" weight 1 0.5\n"));
    CHECK(g_level.record_count == 5 && g_level.record_dropped == 0 && g_level.thing_count == 0);
    const Level3Record *a = &g_records[0], *link = &g_records[1], *b = &g_records[2];
    CHECK(a->kind == REC_OBJECTIVE && a->line == 1 && a->value_count == 4);
    CHECK(strcmp(level3_value_text(a->values, a->value_count, F_ID), "cell") == 0 && near(level3_value_number(a->values, a->value_count, F_VERB, 0, 0.0f), 2.0f));
    CHECK(strcmp(level3_value_text(a->values, a->value_count, F_TARGET), "power_cell") == 0);
    CHECK(strcmp(level3_value_text(a->values, a->value_count, F_TEXT), "FIND THE POWER CELL") == 0);
    CHECK(level3_value(a->values, a->value_count, F_AFTER) == NULL && level3_value(a->values, a->value_count, F_OPTIONAL) == NULL);
    /* The fields come first, in the table's order. */
    CHECK(a->values[0].key == F_ID && a->values[1].key == F_VERB && a->values[2].key == F_TARGET);
    CHECK(link->kind == REC_LINK && link->line == 2 && link->value_count == 3 && strcmp(level3_value_text(link->values, 3, F_TO), "gate_a") == 0);
    CHECK(strcmp(level3_value_text(b->values, b->value_count, F_AFTER), "cell") == 0 && level3_value(b->values, b->value_count, F_OPTIONAL) != NULL);
    CHECK(near(level3_value_number(b->values, b->value_count, F_WEIGHT, 0, 0.0f), 2.0f) && b->value_count == 7 && b->line == 3);
    CHECK(strcmp(level3_value_text(b->values, b->value_count, F_TEXT), "POWER THE LIFT") == 0);
    CHECK(g_records[3].kind == REC_NOTE && strcmp(g_records[3].values[0].text, "remember the fuel") == 0);
    CHECK(near(level3_value_number(g_records[4].values, g_records[4].value_count, F_WEIGHT, 1, 0.0f), 0.5f));
    /* Every record of a kind, in the file's order. */
    CHECK(level3_find_record(&g_level, REC_OBJECTIVE, 0) == 0 && level3_find_record(&g_level, REC_OBJECTIVE, 1) == 2);
    CHECK(level3_find_record(&g_level, REC_OBJECTIVE, 3) == 4 && level3_find_record(&g_level, REC_OBJECTIVE, 5) == -1);
    CHECK(level3_find_record(&g_level, REC_LINK, 0) == 1 && level3_find_record(&g_level, 999, 0) == -1);
    /* An array too small: counted, not an error. */
    fresh_level();
    g_level.record_max = 1;
    REQUIRE(level3_parse(&g_level, "note \"a\"\nnote \"b\"\nnote \"c\"\n", &WORDS, &g_err));
    CHECK(g_level.record_count == 1 && g_level.record_dropped == 2 && level3_dropped(&g_level) == 2);
    level3_clear(&g_level);
    CHECK(g_level.record_count == 0 && g_level.record_dropped == 0);

    CHECK(refused("objective cell\n", 1, "'objective': what-to-do (value 2 of 3) is missing"));
    CHECK(refused("objective\n", 1, "'objective': its-name (value 1 of 3) is missing"));
    CHECK(refused("objective cell destroy x\n", 1, "'what-to-do': 'destroy' is not one of: reach, collect, use"));
    CHECK(refused("objective cell use x before y\n", 1, "'objective' does not take 'before'"));
    CHECK(refused("objective cell use x after\n", 1, "'after': a name is missing"));
    CHECK(refused("objective a use b optional optional\n", 1, "'optional' is given twice"));
    CHECK(refused("objective a use b \"x\" text \"y\"\n", 1, "'text' is given twice"));
    CHECK(refused("note \"a\"\nlink a opens\n", 2, "'link': to (value 3 of 3) is missing"));
    CHECK(refused("link a opens b \"t\"\n", 1, "'link' takes no text"));
    CHECK(refused("link a opens b yaw 90\n", 1, "'link' does not take 'yaw'"));
    CHECK(refused("repeat 2 step 1 0 0 link a opens b\n", 1, "'repeat' cannot repeat 'link'"));
}

static void test_settings(void)
{
    REQUIRE(parse("set title \"T\"\nset sky dusk\nset music theme_2\nset fog 0.1 0.2\nset night\n"));
    CHECK(g_level.setting_count == 5);
    const Level3Setting *sky = level3_setting(&g_level, SET_SKY), *music = level3_setting(&g_level, SET_MUSIC), *fog = level3_setting(&g_level, SET_FOG);
    REQUIRE(sky != NULL && music != NULL && fog != NULL);
    CHECK(sky->kind == LEVEL3_WORD && sky->count == 1 && near(sky->v[0], 3.0f) && strcmp(sky->text, "dusk") == 0);
    CHECK(music->kind == LEVEL3_NAME && music->count == 0 && strcmp(music->text, "theme_2") == 0 && music->line == 3);
    CHECK(fog->count == 2 && near(level3_setting_number(&g_level, SET_FOG, 1, 0.0f), 0.2f) && near(level3_setting_number(&g_level, SET_FOG, 2, 9.0f), 9.0f));
    CHECK(level3_setting(&g_level, SET_NIGHT) != NULL && level3_setting(&g_level, SET_NIGHT)->kind == LEVEL3_FLAG);
    CHECK(refused("set night 1\n", 1, "'1' is one value too many"));
    CHECK(refused("set sky midnight\n", 1, "'sky': 'midnight' is not one of: dusk, noon"));
    CHECK(refused("set sky 3\n", 1, "'sky': '3' is not one of"));
    CHECK(refused("set music a b\n", 1, "'b' is one value too many"));
    CHECK(refused("set fog 1 2 3 4\n", 1, "'4' is one value too many"));
    CHECK(refused("set fog\n", 1, "'fog' takes 1 to 3 numbers: one is missing"));
    CHECK(refused("set sky dusk\nset sky noon\n", 2, "'sky' is set twice"));
}

/* ---- Lights with the game's keys ------------------------------------------ */

static void test_light_keys(void)
{
    REQUIRE(parse("light 0 3 0 radius 5 flicker 0.3 group yard_lamps name gen_light mood angry\n"
                  "spot 0 5 0 radius 6 name s1 flicker 0.5 2 cone 10 20 group yard_lamps\n"
                  "light 1 1 1 radius 2\n"));
    CHECK(g_level.light_count == 3);
    const Level3Light *a = &g_lights[0], *b = &g_lights[1], *c = &g_lights[2];
    CHECK(strcmp(a->name, "gen_light") == 0 && a->value_count == 3 && near(a->radius, 5.0f));
    CHECK(near(level3_value_number(a->values, a->value_count, KEY_FLICKER, 0, 0.0f), 0.3f));
    CHECK(strcmp(level3_value_text(a->values, a->value_count, KEY_GROUP), "yard_lamps") == 0);
    CHECK(near(level3_value_number(a->values, a->value_count, KEY_MOOD, 0, 0.0f), 2.0f));
    CHECK(b->spot && strcmp(b->name, "s1") == 0 && level3_value(b->values, b->value_count, KEY_FLICKER)->count == 2);
    CHECK(near(b->cone_inner, 10.0f * SDL_PI_F / 180.0f) && strcmp(level3_value_text(b->values, b->value_count, KEY_GROUP), "yard_lamps") == 0);
    CHECK(c->value_count == 0 && c->name[0] == '\0' && level3_value(c->values, c->value_count, KEY_FLICKER) == NULL);
    CHECK(level3_find_light(&g_level, "gen_light", 0) == 0 && level3_find_light(&g_level, "s1", 0) == 1 && level3_find_light(&g_level, "s1", 2) == -1);
    CHECK(level3_find_light(&g_level, "", 0) == -1 && level3_find_light(&g_level, "nobody", 0) == -1);

    CHECK(refused("light 0 0 0 radius 1 group\n", 1, "'group': a name is missing"));
    CHECK(refused("light 0 0 0 radius 1 flicker\n", 1, "'flicker' takes 1 to 2 numbers: one is missing"));
    CHECK(refused("light 0 0 0 radius 1 mood sad\n", 1, "'mood': 'sad' is not one of: calm, angry"));
    CHECK(refused("light 0 0 0 radius 1 size 1\n", 1, "'light' does not take 'size'"));
    CHECK(refused("spot 0 0 0 radius 1 needs x\n", 1, "'spot' does not take 'needs'"));
    CHECK(refused("light 0 0 0 radius 1 flicker 1 flicker 2\n", 1, "'flicker' is given twice"));
    CHECK(refused("light 0 0 0 radius 1 name a/b\n", 1, "'a/b' is not a name"));
    CHECK(refused("light 0 0 0 radius 1 name\n", 1, "a name is missing"));
}

/* ---- The game's own check ------------------------------------------------- */

/* What the check below saw, for the test to look at. */
static struct {
    int calls, things, thing_dropped, brushes, first_line;
} g_seen;

/* A game's check: a switch's 'needs' must name a thing of the level. */
static bool check_needs(const Level3 *l, Level3Error *err, void *user)
{
    int *calls = user;   /* the test's own counter, handed through 'check_user' */
    (*calls)++;
    g_seen.calls++;
    g_seen.things = l->thing_count;
    g_seen.thing_dropped = l->thing_dropped;
    g_seen.brushes = l->brush_count;
    g_seen.first_line = l->thing_count > 0 ? l->things[0].line : 0;
    for (int i = 0; i < l->thing_count; i++) {
        const char *needs = level3_thing_text(&l->things[i], KEY_NEEDS);
        if (needs[0] != '\0' && level3_find_thing(l, needs, 0) < 0) return level3_refuse(err, l->things[i].line, "'needs %s': no thing has that name", needs);
    }
    return true;
}

static bool check_silent(const Level3 *l, Level3Error *err, void *user)
{
    (void)l;
    (void)err;
    (void)user;
    return false;
}

static bool check_no_line(const Level3 *l, Level3Error *err, void *user)
{
    (void)l;
    (void)user;
    return level3_refuse(err, 0, "the level has %d things too few", 3);
}

static void test_check(void)
{
    static const char GOOD[] = "box 0 0 0 1 1 1 mat wall\ncrate 0 0 0 name power_cell\nswitch 1 0 0 needs power_cell\nlight 0 0 0 radius 2\n"
                               "point p 0 0 0\narea a 0 0 0 1 1 1\nset night\nnote \"n\"\nspawn 1 0 1\n";
    static const char BAD[] = "crate 0 0 0 name wrong\nswitch 1 0 0 needs nothing\nbox 0 0 0 9 9 9 mat stone\nbox 0 0 0 9 9 9 mat stone\n";
    int calls = 0;
    Level3Words w = WORDS;
    w.check = check_needs;
    w.check_user = &calls;
    SDL_zero(g_seen);
    fresh_level();
    REQUIRE(level3_parse(&g_level, GOOD, &w, &g_err));
    CHECK(calls == 1 && g_seen.things == 2 && g_seen.brushes == 1 && g_seen.first_line == 2 && g_err.message[0] == '\0');
    CHECK(g_level.brush_count == 1 && g_level.thing_count == 2 && g_level.light_count == 1 && g_level.point_count == 1 && g_level.area_count == 1);
    CHECK(g_level.setting_count == 1 && g_level.record_count == 1 && g_level.has_spawn && find_box(vec3(0, 0, 0), vec3(1, 1, 1), TMAT_WALL) == 0);
    CHECK(strcmp(g_things[1].values[0].text, "power_cell") == 0 && g_surfaces[0].line == 1 && strcmp(g_records[0].values[0].text, "n") == 0);
    /* A refusal: the reader's form, the record's line, and the level that was loaded untouched. */
    static Level3Thing things_before[MAX_THINGS];
    static Brush3      brushes_before[MAX_BRUSHES];
    SDL_memcpy(things_before, g_things, sizeof g_things);     /* sizeof an array: all of it */
    SDL_memcpy(brushes_before, g_brushes, sizeof g_brushes);
    const Level3 before = g_level;
    CHECK(!level3_parse(&g_level, BAD, &w, &g_err));
    CHECK(calls == 2 && g_err.line == 2 && strcmp(g_err.message, "line 2: 'needs nothing': no thing has that name") == 0);
    CHECK(SDL_memcmp(&before, &g_level, sizeof g_level) == 0 && SDL_memcmp(things_before, g_things, sizeof g_things) == 0);
    CHECK(SDL_memcmp(brushes_before, g_brushes, sizeof g_brushes) == 0);
    /* A mistake of the text's is found before the check is asked. */
    CHECK(!level3_parse(&g_level, "switch 0 0 0 needs nothing\nfrobnicate\n", &w, &g_err) && calls == 2 && g_err.line == 2);
    /* Arrays too small: the check sees what the caller will get. */
    g_level.thing_max = 1;
    REQUIRE(level3_parse(&g_level, "crate 0 0 0\ncrate 1 0 0\ncrate 2 0 0\n", &w, &g_err));
    CHECK(calls == 3 && g_seen.things == 1 && g_seen.thing_dropped == 2 && g_level.thing_count == 1 && g_level.thing_dropped == 2 && g_level.brush_count == 0);
    /* No arrays at all. */
    Level3 none;
    SDL_zero(none);
    REQUIRE(level3_parse(&none, GOOD, &w, &g_err));
    CHECK(calls == 4 && g_seen.things == 0 && none.thing_dropped == 2 && none.has_spawn);
    /* A check that says nothing, and one that names no line. */
    w.check = check_silent;
    CHECK(!level3_parse(&g_level, GOOD, &w, &g_err) && g_err.line == 0 && strstr(g_err.message, "gave no reason") != NULL);
    w.check = check_no_line;
    CHECK(!level3_parse(&g_level, GOOD, &w, &g_err) && g_err.line == 0 && strcmp(g_err.message, "the level has 3 things too few") == 0);
    CHECK(!level3_refuse(NULL, 3, "nowhere to write"));
    /* From a file: the file's name stands before the game's reason as before the reader's. */
    char path[512];
    REQUIRE(asset_path(path, sizeof path, "test_level3d_format_check.level"));
    REQUIRE(SDL_SaveFile(path, BAD, sizeof BAD - 1));
    w.check = check_needs;
    fresh_level();
    CHECK(!level3_load(&g_level, path, &w, &g_err) && g_err.line == 2);
    CHECK(strcmp(g_err.message, "test_level3d_format_check.level: line 2: 'needs nothing': no thing has that name") == 0);
    SDL_RemovePath(path);
}

/* ---- Rooms: sides, roof, lintels, gaps in floors and ceilings ------------- */

static void test_room_sides(void)
{
    REQUIRE(parse("room 0 0 0 4 3 4 walls wall north stone floor floor ceil ceiling roof roof thick 0.5\n"));
    CHECK(g_level.brush_count == 6);
    CHECK(find_box(vec3(-0.5f, 0, 4), vec3(4.5f, 3, 4.5f), TMAT_STONE) >= 0 && find_box(vec3(-0.5f, 0, -0.5f), vec3(4.5f, 3, 0), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(4, 0, 0), vec3(4.5f, 3, 4), TMAT_WALL) >= 0 && find_box(vec3(-0.5f, 0, 0), vec3(0, 3, 4), TMAT_WALL) >= 0);
    const int ceiling = find_box(vec3(-0.5f, 3, -0.5f), vec3(4.5f, 3.5f, 4.5f), TMAT_CEIL);
    REQUIRE(ceiling >= 0);
    CHECK(g_surfaces[ceiling].top == TMAT_ROOF && g_surfaces[ceiling].bottom == TMAT_CEIL && g_surfaces[ceiling].side == TMAT_CEIL);
    CHECK(level3_surface_material(&g_level, ceiling, vec3(0, 1, 0)) == TMAT_ROOF && level3_surface_material(&g_level, ceiling, vec3(0, -1, 0)) == TMAT_CEIL);
    /* Each side by its own word; 'mat' for the rest; a 'default roof'. */
    REQUIRE(parse("default roof roof\nroom 0 0 0 4 3 4 mat wall east stone west trim south floor\n gap west 2 1 2\n gap east 2 1 2\n"));
    CHECK(find_box(vec3(4, 0, 0), vec3(4.25f, 3, 1.5f), TMAT_STONE) >= 0 && find_box(vec3(-0.25f, 0, 0), vec3(0, 3, 1.5f), TMAT_TRIM) >= 0);
    CHECK(find_box(vec3(-0.25f, 0, -0.25f), vec3(4.25f, 3, 0), TMAT_FLOOR) >= 0 && find_box(vec3(-0.25f, 0, 4), vec3(4.25f, 3, 4.25f), TMAT_WALL) >= 0);
    /* Without 'trim', a lintel is made of its own wall. */
    CHECK(find_box(vec3(4, 2, 1.5f), vec3(4.25f, 3, 2.5f), TMAT_STONE) >= 0 && find_box(vec3(-0.25f, 2, 1.5f), vec3(0, 3, 2.5f), TMAT_TRIM) >= 0);
    const int top = find_box(vec3(-0.25f, 3, -0.25f), vec3(4.25f, 3.25f, 4.25f), TMAT_WALL);
    CHECK(top >= 0 && g_surfaces[top].top == TMAT_ROOF);
    CHECK(refused("room 0 0 0 4 3 4 mat wall north\n", 1, "a material is missing after 'north'"));
    CHECK(refused("room 0 0 0 4 3 4 mat wall roof marble\n", 1, "unknown material 'marble'"));
    CHECK(refused("default north wall\n", 1, "'default' does not take 'north'"));
    CHECK(refused("room 0 0 0 4 3 4 north wall south wall east wall floor floor ceil ceiling\n", 1, "'room' needs its materials"));
}

static void test_lintels(void)
{
    REQUIRE(parse("room 0 0 0 4 4 4 mat wall trim trim\n"
                  " gap north 2 1 2 lintel 0.5\n"
                  " gap south 2 1 2\n"
                  " gap east 2 1 2 lintel 0.5 trim stone\n"
                  " gap west 2 1 1 1 lintel 5\n"));
    CHECK(find_box(vec3(1.5f, 2, 4), vec3(2.5f, 2.5f, 4.25f), TMAT_TRIM) >= 0 && find_box(vec3(1.5f, 2.5f, 4), vec3(2.5f, 4, 4.25f), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(1.5f, 2, -0.25f), vec3(2.5f, 4, 0), TMAT_TRIM) >= 0);                       /* no 'lintel': the trim to the top */
    CHECK(find_box(vec3(4, 2, 1.5f), vec3(4.25f, 2.5f, 2.5f), TMAT_STONE) >= 0 && find_box(vec3(4, 2.5f, 1.5f), vec3(4.25f, 4, 2.5f), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(-0.25f, 2, 1.5f), vec3(0, 4, 2.5f), TMAT_TRIM) >= 0);                       /* deeper than the wall is tall: to the top */
    CHECK(find_box(vec3(-0.25f, 0, 1.5f), vec3(0, 1, 2.5f), TMAT_WALL) >= 0);                       /* its sill */
    /* A room's 'lintel' for all its gaps; a gap's own, 0 for "to the top"; a 'default lintel'. */
    REQUIRE(parse("room 0 0 0 4 4 4 mat wall trim trim lintel 0.25\n gap north 2 1 2\n gap south 2 1 2 lintel 0\n"
                  "default lintel 0.5 mat wall trim stone\nroom 10 0 0 14 4 4\n gap north 12 1 2\n"));
    CHECK(find_box(vec3(1.5f, 2, 4), vec3(2.5f, 2.25f, 4.25f), TMAT_TRIM) >= 0 && find_box(vec3(1.5f, 2.25f, 4), vec3(2.5f, 4, 4.25f), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(1.5f, 2, -0.25f), vec3(2.5f, 4, 0), TMAT_TRIM) >= 0);
    CHECK(find_box(vec3(11.5f, 2, 4), vec3(12.5f, 2.5f, 4.25f), TMAT_STONE) >= 0 && find_box(vec3(11.5f, 2.5f, 4), vec3(12.5f, 4, 4.25f), TMAT_WALL) >= 0);
    CHECK(refused("room 0 0 0 4 4 4 mat wall\ngap north 2 1 2 lintel\n", 2, "the lintel's depth is missing"));
    CHECK(refused("room 0 0 0 4 4 4 mat wall\ngap north 2 1 2 lintel -1\n", 2, "'lintel' must not be negative"));
    CHECK(refused("room 0 0 0 4 4 4 mat wall lintel -1\n", 1, "'lintel' must not be negative"));
    CHECK(refused("room 0 0 0 4 4 4 mat wall\ngap north 2 1 2 trim marble\n", 2, "unknown material 'marble'"));
    CHECK(refused("room 0 0 0 4 4 4 mat wall\ngap north 2 1 2 mat wall\n", 2, "'gap' does not take 'mat'"));
}

static void test_floor_gaps(void)
{
    REQUIRE(parse("room 0 0 0 10 3 10 walls wall floor floor ceil ceiling thick 1\n"
                  " gap floor 5 5 2 2      # a shaft\n"
                  " gap ceil 2 2 2 2       # two skylights\n"
                  " gap ceil 8 8 2 2\n"));
    CHECK(g_level.brush_count == 4 + 7 + 4);
    CHECK(find_box(vec3(-1, -1, -1), vec3(4, 0, 11), TMAT_FLOOR) >= 0 && find_box(vec3(6, -1, -1), vec3(11, 0, 11), TMAT_FLOOR) >= 0);
    CHECK(find_box(vec3(4, -1, -1), vec3(6, 0, 4), TMAT_FLOOR) >= 0 && find_box(vec3(4, -1, 6), vec3(6, 0, 11), TMAT_FLOOR) >= 0);
    CHECK(find_box(vec3(1, 3, -1), vec3(3, 4, 1), TMAT_CEIL) >= 0 && find_box(vec3(1, 3, 3), vec3(3, 4, 11), TMAT_CEIL) >= 0);
    CHECK(find_box(vec3(7, 3, -1), vec3(9, 4, 7), TMAT_CEIL) >= 0 && find_box(vec3(3, 3, -1), vec3(7, 4, 11), TMAT_CEIL) >= 0);
    int material = 0;
    CHECK(solids_at(vec3(5, -0.5f, 5), &material) == 0 && solids_at(vec3(5, -0.5f, 2), &material) == 1 && material == TMAT_FLOOR);
    CHECK(solids_at(vec3(2, 3.5f, 2), &material) == 0 && solids_at(vec3(8, 3.5f, 8), &material) == 0 && solids_at(vec3(2, 3.5f, 8), &material) == 1);
    /* Two gaps one behind the other in one strip, with the origin moved. */
    REQUIRE(parse("origin 100 0 100\nroom 0 0 0 4 3 10 mat wall floor floor\n gap floor 2 8 4 2\n gap floor 2 2 4 2\n"));
    CHECK(find_box(vec3(100, -0.25f, 99.75f), vec3(104, 0, 101), TMAT_FLOOR) >= 0 && find_box(vec3(100, -0.25f, 103), vec3(104, 0, 107), TMAT_FLOOR) >= 0);
    CHECK(find_box(vec3(100, -0.25f, 109), vec3(104, 0, 110.25f), TMAT_FLOOR) >= 0 && find_box(vec3(99.75f, -0.25f, 99.75f), vec3(100, 0, 110.25f), TMAT_FLOOR) >= 0);

    CHECK(refused("room 0 0 0 10 3 10 mat wall\ngap floor 9.5 5 2 2\n", 2, "it reaches outside the room's space"));
    CHECK(refused("room 0 0 0 10 3 10 mat wall\ngap floor 5 5 2 2\ngap floor 6 6 2 2\n", 3, "overlaps another gap of the floor"));
    CHECK(refused("room 0 0 0 10 3 10 mat wall\ngap ceil 5 5 2 2\ngap ceil 5 6.5 2 2\n", 3, "overlaps another gap of the ceiling"));
    CHECK(refused("room 0 0 0 10 3 10 mat wall\nopen floor\ngap floor 5 5 2 2\n", 3, "the floor is left out by 'open'"));
    CHECK(refused("room 0 0 0 10 3 10 mat wall\ngap ceil 5 5 2 2\nopen ceil\n", 3, "the ceiling has a gap"));
    CHECK(refused("room 0 0 0 10 3 10 mat wall\ngap ceil 5 5 0 2\n", 2, "both sizes must be above 0"));
    CHECK(refused("room 0 0 0 10 3 10 mat wall\ngap floor 5 5 2 2 lintel 1\n", 2, "'gap' does not take 'lintel'"));
    CHECK(refused("room 0 0 0 10 3 10 mat wall\ngap floor 5 5 2\n", 2, "its size along z is missing"));
}

/* An open side builds nothing outside the space: two rooms side by side
 * share one wall and nothing of them lies in the same place. */
static void test_open_sides(void)
{
    REQUIRE(parse("room 0 0 0 4 2 4 mat wall thick 1\n open west north\n"));
    CHECK(g_level.brush_count == 4);
    CHECK(find_box(vec3(0, -1, -1), vec3(5, 0, 4), TMAT_WALL) >= 0 && find_box(vec3(0, 2, -1), vec3(5, 3, 4), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(0, 0, -1), vec3(5, 2, 0), TMAT_WALL) >= 0 && find_box(vec3(4, 0, 0), vec3(5, 2, 4), TMAT_WALL) >= 0);
    REQUIRE(parse("room 0 0 0 4 2 4 walls wall floor floor ceil ceiling thick 1\n"
                  " gap east 2 2\n"
                  "room 5 0 0 9 2 4 walls stone floor stone ceil ceiling thick 1   # set against the first room's east wall\n"
                  " open west\n"));
    int material = 0;
    /* Under the doorway: the first room's floor alone. Just inside the second room: its own alone. */
    CHECK(solids_at(vec3(4.5f, -0.5f, 2), &material) == 1 && material == TMAT_FLOOR);
    CHECK(solids_at(vec3(5.5f, -0.5f, 2), &material) == 1 && material == TMAT_STONE);
    CHECK(solids_at(vec3(4.5f, 1, 2), &material) == 0 && solids_at(vec3(4.5f, 1, 0.5f), &material) == 1 && material == TMAT_WALL);
    /* The second room's side walls end against the shared wall, not inside it. */
    CHECK(find_box(vec3(5, 0, 4), vec3(10, 2, 5), TMAT_STONE) >= 0 && find_box(vec3(5, 0, -1), vec3(10, 2, 0), TMAT_STONE) >= 0);
    /* No two brushes overlap anywhere along the seam (the steps keep the
     * points off the faces, where two brushes that only touch both answer). */
    for (int k = 0; k < 12; k++) {   /* z from -0.4 to 4.55 and y from -0.6 to 2.55, steps of 0.45 */
        const float z = -0.4f + 0.45f * (float)k;
        for (int j = 0; j < 8; j++) {
            const float y = -0.6f + 0.45f * (float)j;
            CHECK(solids_at(vec3(4.5f, y, z), &material) <= 1 && solids_at(vec3(5.5f, y, z), &material) <= 1);
        }
    }
}

/* ---- A wall of its own ---------------------------------------------------- */

static void test_wall(void)
{
    REQUIRE(parse("wall 0 0 5  10 3 5  thick 0.4 mat stone trim trim floor floor\n"
                  " gap 3 2 2          # a doorway\n"
                  " gap 7 2 1 1        # a window\n"));
    CHECK(g_level.brush_count == 7);
    CHECK(find_box(vec3(0, 0, 4.8f), vec3(2, 3, 5.2f), TMAT_STONE) >= 0 && find_box(vec3(4, 0, 4.8f), vec3(6, 3, 5.2f), TMAT_STONE) >= 0);
    CHECK(find_box(vec3(8, 0, 4.8f), vec3(10, 3, 5.2f), TMAT_STONE) >= 0 && find_box(vec3(2, 2, 4.8f), vec3(4, 3, 5.2f), TMAT_TRIM) >= 0);
    CHECK(find_box(vec3(6, 0, 4.8f), vec3(8, 1, 5.2f), TMAT_STONE) >= 0 && find_box(vec3(6, 2, 4.8f), vec3(8, 3, 5.2f), TMAT_TRIM) >= 0);
    const int slab = find_box(vec3(2, -0.25f, 4.8f), vec3(4, 0, 5.2f), TMAT_FLOOR);   /* a floor under the doorway, none under the window */
    CHECK(slab >= 0 && g_surfaces[slab].line == 1);
    /* Along z, corners in any order, no floor asked for. */
    REQUIRE(parse("wall 2 4 6  2 0 0 mat wall\n gap 3 2\n"));
    CHECK(g_level.brush_count == 2);
    CHECK(find_box(vec3(1.875f, 0, 0), vec3(2.125f, 4, 2), TMAT_WALL) >= 0 && find_box(vec3(1.875f, 0, 4), vec3(2.125f, 4, 6), TMAT_WALL) >= 0);
    /* The defaults of a wall: 'walls' (or 'mat'), 'thick', 'lintel', 'trim'; the floor as deep as a room's. */
    REQUIRE(parse("default walls wall thick 0.5 lintel 0.2 trim trim\nwall 0 0 0 4 3 0 floor stone\n gap 2 1 2\n"));
    CHECK(find_box(vec3(1.5f, 2, -0.25f), vec3(2.5f, 2.2f, 0.25f), TMAT_TRIM) >= 0 && find_box(vec3(1.5f, 2.2f, -0.25f), vec3(2.5f, 3, 0.25f), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(1.5f, -0.5f, -0.25f), vec3(2.5f, 0, 0.25f), TMAT_STONE) >= 0 && g_level.brush_count == 5);
    /* The origin moves the wall and its gap alike. */
    REQUIRE(parse("origin 10 0 10\nwall 0 0 0 4 2 0 mat wall\n gap 1 1\nwall 0 0 0 4 2 0 mat stone\n"));
    CHECK(find_box(vec3(10, 0, 9.875f), vec3(10.5f, 2, 10.125f), TMAT_WALL) >= 0 && find_box(vec3(11.5f, 0, 9.875f), vec3(14, 2, 10.125f), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(10, 0, 9.875f), vec3(14, 2, 10.125f), TMAT_STONE) >= 0 && g_level.brush_count == 3);

    CHECK(refused("wall 0 0 0 4 3 4 mat wall\n", 1, "it runs along x or along z"));
    CHECK(refused("wall 0 0 0 0 3 0 mat wall\n", 1, "'wall': it has no length"));
    CHECK(refused("wall 0 0 0 4 0 0 mat wall\n", 1, "'wall': it has no height"));
    CHECK(refused("wall 0 0 0 4 3 0\n", 1, "'wall' needs 'mat <material>'"));
    CHECK(refused("wall 0 0 0 4 3\n", 1, "its second corner (x y z) is missing"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall walls wall\n", 1, "'wall' does not take 'walls'"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall north stone\n", 1, "'wall' does not take 'north'"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall thick 0\n", 1, "'thick' must be above 0"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall\ngap north 2 1\n", 2, "under a 'wall' it starts with its centre"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall\ngap 5 2\n", 2, "4 to 6 is outside the wall (0 to 4)"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall\ngap 2 1 4\n", 2, "it ends above the top of the wall"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall\ngap 2 1\ngap 2.5 1\n", 3, "it overlaps another gap of the wall"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall\nopen north\n", 2, "'open' needs a 'room' before it"));
    CHECK(refused("wall 0 0 0 4 3 0 mat wall\ncrate 0 0 0\ngap 2 1\n", 3, "'gap' needs a 'room' or a 'wall' before it"));
    char text[1024] = "wall 0 0 0 100 2 0 mat wall\n";
    for (int i = 0; i < LEVEL3_ROOM_GAPS + 1; i++) {
        char line[48];
        SDL_snprintf(line, sizeof line, "gap %d 1\n", 2 + i * 3);
        SDL_strlcat(text, line, sizeof text);
    }
    CHECK(refused(text, LEVEL3_ROOM_GAPS + 2, "more than 16 gaps in one wall"));
}

/* ---- Turned and sloped solids --------------------------------------------- */

static void test_turn_and_ramp(void)
{
    const float root2 = SDL_sqrtf(2.0f);
    REQUIRE(parse("box 0 0 0 2 1 4 mat wall turn 90        # a quarter turn about its middle (1, 2)\n"
                  "block 10 0 0 2 1 2 mat wall turn 45 top floor\n"
                  "prism 20 0 0 1 2 4 mat wall turn 45\n"
                  "box 30 0 0 32 1 2 mat wall turn 90\n"
                  "cut 31 0 0 1 0 0                        # cut before it is turned\n"
                  "box 40 0 0 41 1 1 mat wall turn 0\n"));
    CHECK(g_level.brush_count == 5);
    CHECK(g_brushes[0].plane_count == 6 && vec_near(g_brushes[0].mins, vec3(-1, 0, 1)) && vec_near(g_brushes[0].maxs, vec3(3, 1, 3)));
    CHECK(brush3_contains(&g_brushes[0], vec3(2.8f, 0.5f, 2), 0.0f) && !brush3_contains(&g_brushes[0], vec3(1, 0.5f, 3.8f), 0.0f));
    /* A block turned 45 degrees: its corners on the axes through its foot. */
    CHECK(near(g_brushes[1].mins.x, 10.0f - root2) && near(g_brushes[1].maxs.z, root2) && near(g_brushes[1].maxs.y, 1.0f));
    CHECK(brush3_contains(&g_brushes[1], vec3(11.3f, 0.5f, 0), 0.0f) && !brush3_contains(&g_brushes[1], vec3(10.95f, 0.5f, 0.95f), 0.0f));
    CHECK(g_surfaces[1].top == TMAT_FLOOR && level3_surface_material(&g_level, 1, g_brushes[1].planes[2].normal) == TMAT_FLOOR);
    /* A square prism has a face towards north; turned 45 degrees, a corner. */
    CHECK(brush3_contains(&g_brushes[2], vec3(20, 1, 1.2f), 0.0f) && !brush3_contains(&g_brushes[2], vec3(20.9f, 1, 0.9f), 0.0f));
    /* The half that was left of x = 31 lies north of z = 1 after the turn. */
    CHECK(brush3_contains(&g_brushes[3], vec3(30.5f, 0.5f, 1.5f), 0.0f) && !brush3_contains(&g_brushes[3], vec3(30.5f, 0.5f, 0.5f), 0.0f));
    CHECK(find_box(vec3(40, 0, 0), vec3(41, 1, 1), TMAT_WALL) == 4);

    REQUIRE(parse("ramp 10 0 9  14 2 12 east mat stone top floor\n"
                  "ramp 0 0 0 2 1 4 north mat wall\n"
                  "ramp 0 0 0 2 1 4 south mat wall\n"
                  "ramp 4 1 2 0 0 0 west mat wall         # corners in any order\n"
                  "ramp 0 0 0 2 1 2 north mat wall turn 180\n"
                  "ramp 0 0 0 2 2 2 east mat wall\n"
                  "cut 0 1 0 0 1 0                         # a ramp may be cut as a box may\n"
                  "steps 0 0 0 2 1 2 2 north mat wall turn 90\n"));
    CHECK(g_level.brush_count == 6 + 2 && g_brushes[0].plane_count == 7 && g_surfaces[0].top == TMAT_FLOOR && g_surfaces[0].line == 1);
    CHECK(brush3_contains(&g_brushes[0], vec3(13.5f, 0.5f, 10), 0.0f) && !brush3_contains(&g_brushes[0], vec3(10.5f, 1.5f, 10), 0.0f));
    CHECK(brush3_contains(&g_brushes[1], vec3(1, 0.8f, 3.9f), 0.0f) && !brush3_contains(&g_brushes[1], vec3(1, 0.8f, 1), 0.0f));
    CHECK(brush3_contains(&g_brushes[2], vec3(1, 0.8f, 0.1f), 0.0f) && !brush3_contains(&g_brushes[2], vec3(1, 0.8f, 3), 0.0f));
    CHECK(brush3_contains(&g_brushes[3], vec3(0.1f, 0.8f, 1), 0.0f) && !brush3_contains(&g_brushes[3], vec3(3, 0.8f, 1), 0.0f));
    CHECK(brush3_contains(&g_brushes[4], vec3(1, 0.8f, 0.1f), 0.0f) && !brush3_contains(&g_brushes[4], vec3(1, 0.8f, 1.9f), 0.0f));
    CHECK(g_brushes[5].plane_count == 8 && near(g_brushes[5].maxs.y, 1.0f));
    /* The staircase climbed north; turned a quarter, it climbs east. */
    CHECK(brush3_contains(&g_brushes[7], vec3(1.5f, 0.8f, 1), 0.0f) && !brush3_contains(&g_brushes[6], vec3(1.5f, 0.8f, 1), 0.0f));
    CHECK(!brush3_contains(&g_brushes[6], vec3(0.5f, 0.8f, 1), 0.0f) && brush3_contains(&g_brushes[6], vec3(0.5f, 0.3f, 1), 0.0f));

    CHECK(refused("ramp 0 0 0 2 1 4 mat wall\n", 1, "'ramp': the way up (north, south, east or west) is missing"));
    CHECK(refused("ramp 0 0 0 2 1 4 ceil mat wall\n", 1, "'ramp': the way up"));
    CHECK(refused("ramp 0 0 0 2 0 4 north mat wall\n", 1, "'ramp': the solid has no size along y"));
    CHECK(refused("ramp 0 0 0 2 1 4 north\n", 1, "'ramp' needs 'mat <material>'"));
    CHECK(refused("ramp 0 0 0 2 1\n", 1, "the second corner (x y z) is missing"));
    CHECK(refused("box 0 0 0 1 1 1 mat wall turn\n", 1, "'box': the turn in degrees is missing"));
    CHECK(refused("box 0 0 0 1 1 1 mat wall turn left\n", 1, "the turn in degrees must be a number"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall turn 30\n", 1, "'room' does not take 'turn'"));
}

/* ---- repeat, define, place ------------------------------------------------ */

static void test_repeat(void)
{
    REQUIRE(parse("repeat 4 step 1.5 0 0 block 0 0 0 1 1 1 mat wall\n"
                  "repeat 3 step 0 0 2   crate 1 0 1 size 1 name row\n"
                  "repeat 2 step 0 1 0   light 0 3 0 radius 4\n"
                  "repeat 2 step 1 0 0   point p 0 0 0\n"
                  "repeat 2 step 5 0 0   area a 0 0 0 1 1 1\n"
                  "repeat 1 step 9 9 9   steps 0 0 0 2 1 2 2 north mat wall\n"
                  "box 0 0 0 1 1 1 mat stone             # the origin is as it was\n"));
    CHECK(g_level.brush_count == 4 + 2 + 1 && g_level.thing_count == 3 && g_level.light_count == 2 && g_level.point_count == 2 && g_level.area_count == 2);
    CHECK(find_box(vec3(-0.5f, 0, -0.5f), vec3(0.5f, 1, 0.5f), TMAT_WALL) == 0 && find_box(vec3(4, 0, -0.5f), vec3(5, 1, 0.5f), TMAT_WALL) == 3);
    CHECK(vec_near(g_things[2].pos, vec3(1, 0, 5)) && g_things[2].line == 2 && g_things[0].line == 2 && level3_find_thing(&g_level, "row", 2) == 2);
    CHECK(vec_near(g_lights[1].pos, vec3(0, 4, 0)) && vec_near(g_points[1].pos, vec3(1, 0, 0)) && vec_near(g_areas[1].lo, vec3(5, 0, 0)));
    CHECK(find_box(vec3(0, 0, 0), vec3(1, 1, 1), TMAT_STONE) == 6);
    /* On top of an origin, which is put back. */
    REQUIRE(parse("origin 10 0 0\nrepeat 2 step 1 0 0 crate 0 0 0\ncrate 0 0 0\n"));
    CHECK(vec_near(g_things[0].pos, vec3(10, 0, 0)) && vec_near(g_things[1].pos, vec3(11, 0, 0)) && vec_near(g_things[2].pos, vec3(10, 0, 0)));

    CHECK(refused("repeat 0 step 1 0 0 crate 0 0 0\n", 1, "the count is a whole number, 1 to 256"));
    CHECK(refused("repeat 257 step 1 0 0 crate 0 0 0\n", 1, "the count is a whole number"));
    CHECK(refused("repeat 2.5 step 1 0 0 crate 0 0 0\n", 1, "the count is a whole number"));
    CHECK(refused("repeat\n", 1, "'repeat': the count is missing"));
    CHECK(refused("repeat 2 crate 0 0 0\n", 1, "'repeat' needs 'step <dx dy dz>'"));
    CHECK(refused("repeat 2 step 1 0 crate 0 0 0\n", 1, "the step (dx dy dz) must be a number"));
    CHECK(refused("repeat 2 step 1 0 0\n", 1, "the statement to repeat is missing"));
    CHECK(refused("repeat 2 step 1 0 0 room 0 0 0 1 1 1 mat wall\n", 1, "'repeat' cannot repeat 'room'"));
    CHECK(refused("repeat 2 step 1 0 0 repeat 2 step 0 0 1 crate 0 0 0\n", 1, "'repeat' cannot repeat 'repeat'"));
    CHECK(refused("repeat 2 step 1 0 0 spawn 0 0 0\n", 1, "'repeat' cannot repeat 'spawn'"));
    CHECK(refused("repeat 2 step 1 0 0 frobnicate\n", 1, "'repeat' cannot repeat 'frobnicate'"));
    CHECK(refused("\nrepeat 2 step 1 0 0 crate 0 0\n", 2, "'crate': its place (x y z) is missing"));
    CHECK(refused("repeat 2 step 1 0 0 block 0 0 0 1 1 1 mat wall\ncut 0 0 0 1 0 0\n", 2, "'cut' needs"));
    /* Counted as dropped like any others. */
    fresh_level();
    g_level.thing_max = 2;
    REQUIRE(level3_parse(&g_level, "repeat 256 step 0 0 1 crate 0 0 0\n", &WORDS, &g_err));
    CHECK(g_level.thing_count == 2 && g_level.thing_dropped == 254);
}

static void test_define_and_place(void)
{
    REQUIRE(parse("define stack\n"
                  "  block 0 0 0 1 1 1 mat wall\n"
                  "  # a comment inside the group\n"
                  "  crate 0.5 1 0 size 1\n"
                  "  room 10 0 10 12 2 12 mat stone\n"
                  "    gap north 11 1\n"
                  "end\n"
                  "place stack 3 0 5\n"
                  "origin 100 0 0\n"
                  "place stack 0 0 0\n"
                  "repeat 2 step 0 0 10 place stack 0 10 0\n"
                  "crate 0 0 0\n"));
    CHECK(g_level.brush_count == 4 * 8 && g_level.thing_count == 5);
    CHECK(vec_near(g_things[0].pos, vec3(3.5f, 1, 5)) && g_things[0].line == 4 && vec_near(g_things[1].pos, vec3(100.5f, 1, 0)));
    CHECK(vec_near(g_things[2].pos, vec3(100.5f, 11, 0)) && vec_near(g_things[3].pos, vec3(100.5f, 11, 10)));
    CHECK(vec_near(g_things[4].pos, vec3(100, 0, 0)) && g_things[4].line == 12);
    CHECK(find_box(vec3(2.5f, 0, 4.5f), vec3(3.5f, 1, 5.5f), TMAT_WALL) == 0 && g_surfaces[0].line == 2);
    CHECK(find_box(vec3(12.75f, -0.25f, 14.75f), vec3(15.25f, 0, 17.25f), TMAT_STONE) >= 0);          /* the first group's room, its floor */
    CHECK(find_box(vec3(12.75f, 0, 17), vec3(13.5f, 2, 17.25f), TMAT_STONE) >= 0);                    /* its north wall, up to the gap */
    /* A group nothing places makes nothing; a 'default' inside a group ends with it. */
    REQUIRE(parse("define a\nend\ndefine b\n crate 0 0 0\nend\nbox 0 0 0 1 1 1 mat wall\n"));
    CHECK(g_level.brush_count == 1 && g_level.thing_count == 0);
    REQUIRE(parse("define only\nend\n"));
    CHECK(g_level.brush_count == 0);
    CHECK(refused("define g\ndefault mat stone\nbox 0 0 0 1 1 1\nend\nplace g 0 0 0\nbox 5 0 0 6 1 1\n", 6, "needs 'mat <material>'"));

    /* A mistake inside a group is found on its own line, placed or not. */
    CHECK(refused("define g\n  block 0 0 0 1 1 1 mat marble\nend\n", 2, "unknown material 'marble'"));
    CHECK(strstr(g_err.message, "placed") == NULL);
    CHECK(refused("define g\n\n  cut 0 0 0 1 0 0\nend\nplace g 0 0 0\n", 3, "'cut' needs"));
    /* One that only placing brings out names both lines. */
    CHECK(refused("define g\nspawn 0 0 0\nend\nplace g 0 0 0\nplace g 5 0 0\n", 2, "a second 'spawn'"));
    CHECK(strcmp(g_err.message, "line 2: a second 'spawn': a level has one (placed on line 5)") == 0);
    CHECK(refused("box 0 0 0 1 1 1 mat wall\ndefine g\ncrate 0 0 0\n", 2, "'define g' has no 'end'"));
    CHECK(refused("end\n", 1, "'end' without a 'define' before it"));
    CHECK(refused("define g\ndefine h\nend\n", 2, "a 'define' inside the group 'g'"));
    CHECK(refused("define g\nend\ndefine g\nend\n", 3, "the group 'g' is defined twice"));
    CHECK(refused("place g 0 0 0\ndefine g\nend\n", 1, "no group 'g' is defined above this line"));
    CHECK(refused("define g\nend\ndefine h\nplace g 0 0 0\nend\n", 4, "'place' inside a 'define'"));
    CHECK(refused("define g\norigin 1 1 1\nend\n", 2, "'origin' inside a 'define'"));
    CHECK(refused("define g\nend extra\n", 2, "'end' does not take 'extra'"));
    CHECK(refused("define\n", 1, "'define': a name is missing"));
    CHECK(refused("define g h\n", 1, "'define' does not take 'h'"));
    CHECK(refused("define g\nend\nplace g 0 0\n", 3, "'place': the place (x y z) is missing"));
    CHECK(refused("define g\nend\nplace g 0 0 0 turn 90\n", 3, "'place' does not take 'turn'"));
    CHECK(refused("repeat 2 step 1 0 0 define g\n", 1, "'repeat' cannot repeat 'define'"));
    /* The group's last room is written with the group: a 'gap' after 'place' has no room. */
    CHECK(refused("define g\nroom 0 0 0 2 2 2 mat wall\nend\nplace g 0 0 0\ngap north 1 1\n", 5, "'gap' needs a 'room' or a 'wall'"));
    /* More groups than a file keeps. */
    static char text[LEVEL3_MAX_DEFINES * 32 + 64];
    text[0] = '\0';
    for (int i = 0; i < LEVEL3_MAX_DEFINES + 1; i++) {
        char lines[32];
        SDL_snprintf(lines, sizeof lines, "define g%d\nend\n", i);
        SDL_strlcat(text, lines, sizeof text);
    }
    CHECK(refused(text, LEVEL3_MAX_DEFINES * 2 + 1, "more than 32 'define' groups"));
}

/* ---- The game's tables ---------------------------------------------------- */

/* True if reading with 'w' is refused as a mistake of the tables (line 0) whose message holds 'part'. */
static bool bad_words(const Level3Words *w, const char *part)
{
    fresh_level();
    const bool ok = !level3_parse(&g_level, "light 0 0 0 radius 1\n", w, &g_err) && g_err.line == 0 && strstr(g_err.message, part) != NULL;
    if (!ok) fprintf(stderr, "  (wanted '%s', got: %s)\n", part, g_err.message);
    return ok;
}

static void test_bad_tables(void)
{
    Level3Words w = WORDS;
    static const Level3Key own_yaw[] = { LEVEL3_KEY_NUMBERS("yaw", 1, 1, 1) };
    static const Level3Kind kind_yaw[] = { { "crate", 1, own_yaw, 1 } };
    w.kinds = kind_yaw;
    w.kind_count = 1;
    CHECK(bad_words(&w, "key 'yaw' is a word of the level format"));
    static const Level3Word twice[] = { { "red", 1 }, { "red", 2 } };
    static const Level3Key list_twice[] = { LEVEL3_KEY_WORD("lock", 1, twice) }, unknown_kind[] = { { "odd", 1, (Level3KeyKind)99, 0, 0, NULL, 0 } };
    static const Level3Kind kind_twice[] = { { "door", 1, list_twice, 1 } }, kind_null[] = { { "door", 1, NULL, 2 } };
    w.kinds = kind_twice;
    CHECK(bad_words(&w, "table of lock has 'red' twice"));
    w.kinds = kind_null;
    CHECK(bad_words(&w, "table of door is NULL or has a bad count"));
    w = WORDS;
    w.keys = unknown_kind;
    w.key_count = 1;
    CHECK(bad_words(&w, "'odd' has an unknown kind"));
    static const Level3Key least_above[] = { LEVEL3_KEY_NUMBERS("size", 1, 3, 2) };
    w.keys = least_above;
    CHECK(bad_words(&w, "'size' must take 1 to 4 numbers"));
    w = WORDS;
    static const Level3Key light_radius[] = { LEVEL3_KEY_NUMBERS("radius", 1, 1, 1) }, light_name[] = { LEVEL3_KEY_NAME("name", 1) };
    w.light_keys = light_radius;
    w.light_key_count = 1;
    CHECK(bad_words(&w, "light key 'radius' is a word of the level format"));
    w.light_keys = light_name;
    CHECK(bad_words(&w, "light key 'name' is a word of the level format"));
    w = WORDS;
    static const Level3Key flag_field[] = { LEVEL3_KEY_FLAG("optional", 1) };
    static const Level3RecordKind rec_statement[] = { { "wall", 1, NULL, 0, NULL, 0 } }, rec_kind[] = { { "crate", 1, NULL, 0, NULL, 0 } };
    static const Level3RecordKind rec_flag[] = { { "note", 1, flag_field, 1, NULL, 0 } }, rec_twice[] = { { "a", 1, NULL, 0, NULL, 0 }, { "a", 2, NULL, 0, NULL, 0 } };
    w.record_count = 1;
    w.records = rec_statement;
    CHECK(bad_words(&w, "record 'wall' is a statement of the level format"));
    w.records = rec_kind;
    CHECK(bad_words(&w, "record 'crate' is also a kind of thing"));
    w.records = rec_flag;
    CHECK(bad_words(&w, "'optional' is a flag, which only a key can be"));
    w.records = rec_twice;
    w.record_count = 2;
    CHECK(bad_words(&w, "table of records has 'a' twice"));
    static Level3Key many_fields[LEVEL3_MAX_VALUES + 1];
    static char      names[LEVEL3_MAX_VALUES + 1][8];
    for (int i = 0; i <= LEVEL3_MAX_VALUES; i++) {
        SDL_snprintf(names[i], sizeof names[i], "f%d", i);
        many_fields[i] = (Level3Key)LEVEL3_KEY_NAME(names[i], i);
    }
    const Level3RecordKind rec_many[] = { { "long", 1, many_fields, LEVEL3_MAX_VALUES + 1, NULL, 0 } };
    w.records = rec_many;
    w.record_count = 1;
    CHECK(bad_words(&w, "record 'long' has more than 8 fields"));
    /* The new statements' words are the reader's: no kind may take one. */
    static const Level3Kind kind_ramp[] = { { "ramp", 1, NULL, 0 } }, kind_place[] = { { "place", 1, NULL, 0 } };
    w = WORDS;
    w.kind_count = 1;
    w.kinds = kind_ramp;
    CHECK(bad_words(&w, "kind 'ramp' is a statement"));
    w.kinds = kind_place;
    CHECK(bad_words(&w, "kind 'place' is a statement"));
    /* An array of records with room and no pointer is the caller's mistake. */
    fresh_level();
    g_level.records = NULL;
    CHECK(!level3_parse(&g_level, "note \"a\"\n", &WORDS, &g_err) && g_err.line == 0 && strstr(g_err.message, "array of records") != NULL);
}

int main(void)
{
    printf("test_level3d_format\n");
    test_key_kinds();
    test_bad_keys();
    test_records();
    test_settings();
    test_light_keys();
    test_check();
    test_room_sides();
    test_lintels();
    test_floor_gaps();
    test_open_sides();
    test_wall();
    test_turn_and_ramp();
    test_repeat();
    test_define_and_place();
    test_bad_tables();
    return test_finish();
}

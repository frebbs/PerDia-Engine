/* =============================================================================
 * game/lab_level_text.c: the LEVEL TEXT lab: a level read from a text file,
 *                        and read again each time the file is saved
 *
 * What it shows: systems/level3d_text.h (a first-person level as text:
 * rooms with doorways, windows, a skylight and a shaft, a wall of its own,
 * boxes, a prism, ramps, turned solids, steps, a row by 'repeat', a group
 * by 'define' and 'place', things with names and texts, lights with the
 * lab's own keys (one flickers), objectives and links as records without
 * a place, a spawn, a point, an area, settings; and the lab's own check of
 * the names, refused with a line) and core/filewatch.h (when the file was
 * saved). The level is data/lab_level.level, copied beside the program
 * by the build: open that copy in an editor, change it, save, and the
 * picture changes within half a second. A mistake keeps the level that was
 * showing and puts the reader's message (file, line, reason) on screen
 * until a good save.
 *
 * Seen from above with the ceilings left out (a doll's house), turning
 * slowly; MOVE turns and tilts the view, the wheel zooms. FIRE stands at
 * the level's spawn instead, MOVE looking round.
 *
 * The state below is only the CAMERA. The level itself is on the DRAW side
 * of lab_level_text.c (file-scope statics), because reading a file and
 * asking the clock when to look at it are not rules: start and update stay
 * pure, and the file is looked at from the draw, as a GPU object would be
 * made there. A game does the same: its World is handed a level, it does
 * not watch files.
 *
 * Three parts:
 *   the RULES (start, update): the camera's numbers. Pure.
 *   the LEVEL (draw side): the lab's own words for the format (materials,
 *     kinds with their keys, a light's keys, records, settings), its own
 *     check of the names a level uses, the fixed arrays the reader fills,
 *     one FileWatch on the file, and the last mistake. File-scope statics:
 *     nothing here is allocated, so nothing needs releasing.
 *   the DRAWING: every brush face by face in its material's look
 *     (brush3_face, depth3_polygon), each thing as a plain marker of its
 *     kind (a lab has no monsters: a game draws its own), the lights as
 *     the lit pass's lamps, the places as glowing marks.
 *
 * "baked/lab_level_file.h" is written by the build from the same file
 * (labs/game.cmake, PERDIA_GAME_BAKE_TEXT): the level shown when the file
 * beside the program cannot be read, and what the test reads.
 * ============================================================================= */

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "baked/lab_level_file.h"   /* lab_level_file: the level file as a string */
#include "core/config.h"
#include "core/filewatch.h"
#include "core/paths.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "systems/level3d_text.h"
#include "game/labs_gpu.h"

typedef struct LabLevelText {
    float yaw, prev_yaw;       /* the view from above: its turn about the level's middle, radians */
    float pitch, prev_pitch;   /* ... and how steeply it looks down */
    float zoom;                /* its distance, in level sizes */
    bool  walk;                /* FIRE: standing at the spawn instead */
    float turn, prev_turn;     /* looking round from the spawn, radians from its yaw */
    int   presses;             /* how many times FIRE changed the view (the tests read it) */
} LabLevelText;

/* Starts the lab: the view from above. */
static void lab_level_text_start(LabLevelText *s, Uint64 seed);

/* One tick: the camera turns; FIRE changes the view. */
static void lab_level_text_update(LabLevelText *s, const LabTick *t);

/* Loads the level the first time, reads it again when its file was saved,
 * draws it in the lit pass, and the counts and the last mistake over it. */
static void lab_level_text_draw(const LabLevelText *s, Renderer *r, float alpha, float time);

/* Turns the view and changes it now and then. */
static void lab_level_text_bot(const LabLevelText *s, Input *in, Uint64 tick);

/* For the tests: reads the level baked into the program (the same file)
 * with the lab's words and the lab's check. True: '*brushes', '*things'
 * and '*records' (out) are how many it holds. False: 'error' ('size'
 * bytes, the caller's) says why. */
static bool lab_level_text_read_baked(int *brushes, int *things, int *records, char *error, size_t size);

/* The lab's numbers: metres, seconds and radians. */
#define LEVEL_FILE "data/lab_level.level"   /* beside the program */
static const Uint32 WATCH_MS    = 250;      /* the file is looked at four times a second */
static const float DRIFT_RATE   = 0.12f;    /* the view's own turn when no key is held, radians a second */
static const float TURN_RATE    = 1.3f;     /* at a full push */
static const float PITCH_START  = 0.85f;    /* looking down from above */
static const float PITCH_MIN    = 0.35f;
static const float PITCH_MAX    = 1.45f;
static const float ZOOM_START   = 1.15f;    /* the eye's distance, in level sizes */
static const float ZOOM_MIN     = 0.4f;
static const float ZOOM_MAX     = 3.0f;
static const float ZOOM_RATE    = 0.12f;    /* a wheel notch changes the distance by this share */
static const float EYE_HEIGHT   = 1.6f;     /* standing at the spawn */
static const float WALK_FOV     = 1.6f;     /* the field of view there, radians */
static const float OVER_FOV     = 1.0f;     /* and from above */
static const float MARK         = 0.15f;    /* half a light's marker */
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 770.0f;   /* the first HUD line's top */
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 32.0f;    /* between HUD lines */
enum { HUD_WRAP = 90 };                     /* characters of a long line (a path, a mistake) before it is cut */

/* Colours: art direction, so they stay in code. */
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color HUD_HOT  = { 1.0f, 0.45f, 0.3f, 1.0f };

/* ---- The lab's words for the format ---------------------------------------- */

/* What a brush is made of here, and how each is drawn. */
enum { MAT_PANEL, MAT_PLATE, MAT_PLAIN, MAT_STONE, MAT_SAND, MAT_HULL, MAT_CLIP, MAT_COUNT };
static const Level3Word MATERIALS[MAT_COUNT] = {
    { "panel", MAT_PANEL }, { "plate", MAT_PLATE }, { "plain", MAT_PLAIN }, { "stone", MAT_STONE },
    { "sand", MAT_SAND },   { "hull", MAT_HULL },   { "clip", MAT_CLIP },   /* clip: solid, never drawn */
};
static const struct {
    Color         color;
    Depth3Pattern pattern;
} LOOKS[MAT_COUNT] = {
    [MAT_PANEL] = { { 0.42f, 0.44f, 0.48f, 1 }, DEPTH3_PATTERN_PANELS }, [MAT_PLATE] = { { 0.30f, 0.31f, 0.34f, 1 }, DEPTH3_PATTERN_GRATING },
    [MAT_PLAIN] = { { 0.20f, 0.21f, 0.24f, 1 }, DEPTH3_PATTERN_PLAIN },  [MAT_STONE] = { { 0.50f, 0.47f, 0.43f, 1 }, DEPTH3_PATTERN_ROCK },
    [MAT_SAND] = { { 0.52f, 0.46f, 0.34f, 1 }, DEPTH3_PATTERN_SAND },    [MAT_HULL] = { { 0.36f, 0.38f, 0.42f, 1 }, DEPTH3_PATTERN_HULL },
};

/* The kinds of thing and their named values. A key that takes a WORD has
 * a list of its own, so 'breed red' is a mistake the reader reports; a
 * kind's own keys ('size' is a door's) are refused on any other kind. */
enum { KIND_DOOR, KIND_WALKER, KIND_PICKUP, KIND_BARREL, KIND_SWITCH, KIND_COUNT };
enum { KEY_SIZE, KEY_LOCK, KEY_BREED, KEY_HOLDS, KEY_AMOUNT, KEY_NEEDS, KEY_LABEL, KEY_FLICKER, KEY_GROUP };
enum { BREED_SHAMBLER, BREED_HOUND };
enum { HOLDS_HEALTH, HOLDS_AMMO, HOLDS_CELL };
static const Level3Word LOCKS[] = { { "red", 1 }, { "blue", 2 } };
static const Level3Word BREEDS[] = { { "shambler", BREED_SHAMBLER }, { "hound", BREED_HOUND } };
static const Level3Word HOLDS[] = { { "health", HOLDS_HEALTH }, { "ammo", HOLDS_AMMO }, { "cell", HOLDS_CELL } };
static const Level3Key DOOR_KEYS[] = { LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 1, 3), LEVEL3_KEY_WORD("lock", KEY_LOCK, LOCKS) };   /* size: one side, or wide tall deep */
static const Level3Key WALKER_KEYS[] = { LEVEL3_KEY_WORD("breed", KEY_BREED, BREEDS) };
static const Level3Key PICKUP_KEYS[] = { LEVEL3_KEY_WORD("holds", KEY_HOLDS, HOLDS), LEVEL3_KEY_NUMBERS("amount", KEY_AMOUNT, 1, 1) };
static const Level3Key SWITCH_KEYS[] = { LEVEL3_KEY_NAME("needs", KEY_NEEDS) };   /* the NAME of the thing it takes */
static const Level3Kind KINDS[KIND_COUNT] = {
    { "door", KIND_DOOR, DOOR_KEYS, (int)SDL_arraysize(DOOR_KEYS) },       { "walker", KIND_WALKER, WALKER_KEYS, (int)SDL_arraysize(WALKER_KEYS) },
    { "pickup", KIND_PICKUP, PICKUP_KEYS, (int)SDL_arraysize(PICKUP_KEYS) }, { "barrel", KIND_BARREL, NULL, 0 },
    { "switch", KIND_SWITCH, SWITCH_KEYS, (int)SDL_arraysize(SWITCH_KEYS) },
};
static const Level3Key KEYS[] = { LEVEL3_KEY_TEXT("label", KEY_LABEL) };   /* any thing: 'label "..."', or the text alone */
/* A light's keys beside the reader's own. */
static const Level3Key LIGHT_KEYS[] = { LEVEL3_KEY_NUMBERS("flicker", KEY_FLICKER, 1, 1), LEVEL3_KEY_NAME("group", KEY_GROUP) };

/* Records: lines that are not at a place.
 *     objective <its name> <reach|collect|use> <the target's name> [after <objective>] [optional] ["what the HUD says"]
 *     link <a thing's name> <opens|lights> <a thing's name or a group of lights> */
enum { REC_OBJECTIVE, REC_LINK };
enum { OBJ_ID, OBJ_VERB, OBJ_TARGET, OBJ_AFTER, OBJ_OPTIONAL, OBJ_TEXT, LINK_FROM, LINK_VERB, LINK_TO };
enum { VERB_REACH, VERB_COLLECT, VERB_USE, VERB_OPENS, VERB_LIGHTS };
static const Level3Word OBJ_VERBS[] = { { "reach", VERB_REACH }, { "collect", VERB_COLLECT }, { "use", VERB_USE } };
static const Level3Word LINK_VERBS[] = { { "opens", VERB_OPENS }, { "lights", VERB_LIGHTS } };
static const Level3Key OBJ_FIELDS[] = { LEVEL3_KEY_NAME("its-name", OBJ_ID), LEVEL3_KEY_WORD("what-to-do", OBJ_VERB, OBJ_VERBS), LEVEL3_KEY_NAME("the-target", OBJ_TARGET) };
static const Level3Key OBJ_KEYS[] = { LEVEL3_KEY_NAME("after", OBJ_AFTER), LEVEL3_KEY_FLAG("optional", OBJ_OPTIONAL), LEVEL3_KEY_TEXT("text", OBJ_TEXT) };
static const Level3Key LINK_FIELDS[] = { LEVEL3_KEY_NAME("the-switch", LINK_FROM), LEVEL3_KEY_WORD("what-it-does", LINK_VERB, LINK_VERBS), LEVEL3_KEY_NAME("the-target", LINK_TO) };
static const Level3RecordKind RECORDS[] = {
    { "objective", REC_OBJECTIVE, OBJ_FIELDS, (int)SDL_arraysize(OBJ_FIELDS), OBJ_KEYS, (int)SDL_arraysize(OBJ_KEYS) },
    { "link", REC_LINK, LINK_FIELDS, (int)SDL_arraysize(LINK_FIELDS), NULL, 0 },
};

enum { SET_TITLE, SET_SUN, SET_FOG, SET_COUNT };
static const Level3Key SETTINGS[SET_COUNT] = { LEVEL3_KEY_TEXT("title", SET_TITLE), LEVEL3_KEY_NUMBERS("sun", SET_SUN, 3, 3), LEVEL3_KEY_NUMBERS("fog", SET_FOG, 1, 1) };

static bool level_check(const Level3 *l, Level3Error *err, void *user);

static const Level3Words WORDS = {
    .materials = MATERIALS,   .material_count = MAT_COUNT,
    .kinds = KINDS,           .kind_count = KIND_COUNT,
    .keys = KEYS,             .key_count = (int)SDL_arraysize(KEYS),
    .light_keys = LIGHT_KEYS, .light_key_count = (int)SDL_arraysize(LIGHT_KEYS),
    .records = RECORDS,       .record_count = (int)SDL_arraysize(RECORDS),
    .settings = SETTINGS,     .setting_count = SET_COUNT,
    .check = level_check,
};

/* The lab's own check of a level that read well (Level3Words.check): the
 * names its lines use must be names the level has. The reader calls it
 * before the level on the screen is replaced, and a refusal reads as its
 * own mistakes do: "lab_level.level: line 52: ...". */
static bool level_check(const Level3 *l, Level3Error *err, void *user)
{
    (void)user;
    for (int i = 0; i < l->thing_count; i++) {
        const char *needs = level3_thing_text(&l->things[i], KEY_NEEDS);
        if (needs[0] != '\0' && level3_find_thing(l, needs, 0) < 0) return level3_refuse(err, l->things[i].line, "'needs %s': no thing has that name", needs);
    }
    for (int i = 0; i < l->record_count; i++) {
        const Level3Record *r = &l->records[i];
        if (r->kind == REC_LINK) {
            const char *from = level3_value_text(r->values, r->value_count, LINK_FROM), *to = level3_value_text(r->values, r->value_count, LINK_TO);
            bool lit = false;   /* 'to' is a thing's name, a light's, or a group of lights */
            for (int k = 0; k < l->light_count; k++) lit = lit || SDL_strcmp(level3_value_text(l->lights[k].values, l->lights[k].value_count, KEY_GROUP), to) == 0;
            if (level3_find_thing(l, from, 0) < 0) return level3_refuse(err, r->line, "'link': no thing is named '%s'", from);
            if (!lit && level3_find_thing(l, to, 0) < 0 && level3_find_light(l, to, 0) < 0) return level3_refuse(err, r->line, "'link': no thing, light or group of lights is named '%s'", to);
            continue;
        }
        const char *target = level3_value_text(r->values, r->value_count, OBJ_TARGET), *after = level3_value_text(r->values, r->value_count, OBJ_AFTER);
        if (level3_find_thing(l, target, 0) < 0 && level3_find_area(l, target, 0) < 0 && level3_find_point(l, target, 0) < 0) {
            return level3_refuse(err, r->line, "'objective': no thing, area or point is named '%s'", target);
        }
        bool earlier = after[0] == '\0';   /* 'after' names an objective on a line above */
        for (int k = 0; k < i && !earlier; k++) {
            earlier = l->records[k].kind == REC_OBJECTIVE && SDL_strcmp(level3_value_text(l->records[k].values, l->records[k].value_count, OBJ_ID), after) == 0;
        }
        if (!earlier) return level3_refuse(err, r->line, "'objective': 'after %s' names no objective above this line", after);
    }
    return true;
}

/* ---- The level: the draw side's own ------------------------------------------ */

/* The arrays the reader fills: the lab's, static, lent to g_level. */
enum { MAX_BRUSHES = 512, MAX_THINGS = 256, MAX_LIGHTS = 128, MAX_POINTS = 64, MAX_AREAS = 64, MAX_SETTINGS = 16, MAX_RECORDS = 32 };
static Brush3        g_brushes[MAX_BRUSHES];
static Level3Surface g_surfaces[MAX_BRUSHES];
static Level3Thing   g_things[MAX_THINGS];
static Level3Light   g_lights[MAX_LIGHTS];
static Level3Point   g_points[MAX_POINTS];
static Level3Area    g_areas[MAX_AREAS];
static Level3Setting g_settings[MAX_SETTINGS];
static Level3Record  g_records[MAX_RECORDS];
static Level3        g_level;

static bool      g_ready;                       /* the first load was tried */
static FileWatch g_watch;
static char      g_path[FILEWATCH_PATH_SIZE];   /* the file watched */
static char      g_error[LEVEL3_ERROR_SIZE];    /* the last mistake; "" after a good load */
static int       g_loads;                       /* good loads so far */
static Vec3      g_lo, g_hi;                    /* the box round every brush */

/* Lends the arrays to g_level (the counts are the reader's to fill). */
static void level_setup(void)
{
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

/* The box round the level's brushes, for the view from above. */
static void level_bounds(void)
{
    g_lo = g_hi = vec3(0.0f, 0.0f, 0.0f);
    for (int i = 0; i < g_level.brush_count; i++) {
        const Brush3 *b = &g_brushes[i];
        if (i == 0) {
            g_lo = b->mins;
            g_hi = b->maxs;
        }
        g_lo = vec3(SDL_min(g_lo.x, b->mins.x), SDL_min(g_lo.y, b->mins.y), SDL_min(g_lo.z, b->mins.z));
        g_hi = vec3(SDL_max(g_hi.x, b->maxs.x), SDL_max(g_hi.y, b->maxs.y), SDL_max(g_hi.z, b->maxs.z));
    }
}

/* Reads the file. A mistake leaves g_level as it was (the reader's promise)
 * and keeps the message for the HUD. */
static void level_read_file(void)
{
    Level3Error err;
    if (level3_load(&g_level, g_path, &WORDS, &err)) {
        g_error[0] = '\0';
        g_loads++;
        level_bounds();
    } else {
        SDL_strlcpy(g_error, err.message, sizeof g_error);
    }
}

/* The first load, and the watch on the file. */
static void level_first(void)
{
    g_ready = true;
    level_setup();
    if (!asset_path(g_path, sizeof g_path, LEVEL_FILE)) g_path[0] = '\0';
    level_read_file();
    if (g_loads == 0) {
        /* No file beside the program: the copy baked into it, so there is a level to look at. */
        if (level3_parse(&g_level, lab_level_file, &WORDS, NULL)) level_bounds();
    }
    (void)filewatch_init(&g_watch, g_path, WATCH_MS);
}

static bool lab_level_text_read_baked(int *brushes, int *things, int *records, char *error, size_t size)
{
    level_setup();
    Level3Error err;
    const bool ok = level3_parse(&g_level, lab_level_file, &WORDS, &err);
    if (ok) level_bounds();
    else if (error != NULL && size > 0) SDL_strlcpy(error, err.message, size);
    *brushes = g_level.brush_count;
    *things = g_level.thing_count;
    *records = g_level.record_count;
    return ok;
}

/* ---- The rules ------------------------------------------------------------- */

static void wrap_turn(float *now, float *prev)
{
    const float turn = 2.0f * SDL_PI_F;
    if (*now > turn)  { *now -= turn; *prev -= turn; }
    if (*now < -turn) { *now += turn; *prev += turn; }
}

static void lab_level_text_start(LabLevelText *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->yaw = s->prev_yaw = 0.5f;
    s->pitch = s->prev_pitch = PITCH_START;
    s->zoom = ZOOM_START;
}

static void lab_level_text_update(LabLevelText *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    s->prev_turn = s->turn;
    if (input_pressed(in, ACTION_FIRE)) {
        s->walk = !s->walk;
        s->turn = s->prev_turn = 0.0f;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->walk ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (s->walk) {
        s->turn += in->move_x * TURN_RATE * t->dt;
        wrap_turn(&s->turn, &s->prev_turn);
        return;
    }
    const bool held = in->move_x != 0.0f || in->move_y != 0.0f;
    s->yaw += (held ? in->move_x * TURN_RATE : DRIFT_RATE) * t->dt;
    s->pitch = SDL_clamp(s->pitch + in->move_y * TURN_RATE * t->dt, PITCH_MIN, PITCH_MAX);
    s->zoom = SDL_clamp(s->zoom * (1.0f - in->wheel * ZOOM_RATE), ZOOM_MIN, ZOOM_MAX);
    wrap_turn(&s->yaw, &s->prev_yaw);
}

/* ---- The drawing ----------------------------------------------------------- */

/* Every face of a brush in one colour and pattern. */
static void draw_solid(Depth3 *d, const Brush3 *b, Color color, float emissive, Depth3Pattern pattern)
{
    for (int p = 0; p < b->plane_count; p++) {
        Vec3 pts[BRUSH3_MAX_FACE_POINTS];   /* the face's corners: on the stack */
        const int n = brush3_face(b, p, pts);
        if (n >= 3) depth3_polygon(d, pts, n, b->planes[p].normal, color, emissive, pattern);
    }
}

/* A box standing on 'foot', as a marker. */
static void draw_marker(Depth3 *d, Vec3 foot, Vec3 size, Color color, float emissive)
{
    Brush3 b;
    brush3_box(&b, vec3(foot.x - size.x * 0.5f, foot.y, foot.z - size.z * 0.5f), vec3(foot.x + size.x * 0.5f, foot.y + size.y, foot.z + size.z * 0.5f), 0);
    draw_solid(d, &b, color, emissive, DEPTH3_PATTERN_PLAIN);
}

/* The level's brushes, each face in the material of its side, top or
 * bottom. 'roof' false leaves out what is made of 'plain' (the ceilings). */
static void draw_brushes(Depth3 *d, bool roof)
{
    for (int i = 0; i < g_level.brush_count; i++) {
        const Brush3 *b = &g_brushes[i];
        if (b->material == MAT_CLIP || (!roof && b->material == MAT_PLAIN)) continue;
        for (int p = 0; p < b->plane_count; p++) {
            Vec3 pts[BRUSH3_MAX_FACE_POINTS];
            const int n = brush3_face(b, p, pts);
            const int m = level3_surface_material(&g_level, i, b->planes[p].normal);
            if (n >= 3 && m >= 0 && m < MAT_COUNT && m != MAT_CLIP) depth3_polygon(d, pts, n, b->planes[p].normal, LOOKS[m].color, 0.0f, LOOKS[m].pattern);
        }
    }
}

/* Each thing as a marker of its kind: what a game would spawn a door, a
 * monster or a pickup from. A small nose shows the way it faces. */
static void draw_things(Depth3 *d)
{
    static const Color DOOR = { 0.30f, 0.80f, 0.85f, 1 }, LOCKED = { 0.90f, 0.15f, 0.10f, 1 }, WALKER = { 0.55f, 0.75f, 0.35f, 1 };
    static const Color HOUND = { 0.85f, 0.55f, 0.25f, 1 }, HEALTH = { 0.9f, 0.2f, 0.25f, 1 }, AMMO = { 0.9f, 0.8f, 0.3f, 1 }, BARREL = { 0.5f, 0.3f, 0.2f, 1 };
    static const Color CELL = { 0.3f, 0.6f, 1.0f, 1 }, SWITCH = { 0.2f, 0.9f, 0.5f, 1 };
    for (int i = 0; i < g_level.thing_count; i++) {
        const Level3Thing *t = &g_things[i];
        const Vec3 ahead = vec3(SDL_sinf(t->yaw), 0.0f, SDL_cosf(t->yaw));   /* yaw 0 faces north (+z) */
        switch (t->kind) {
        case KIND_DOOR: {
            /* 'size' takes one number (a square slab's side) or three (wide, tall, deep). */
            const float side = level3_thing_number(t, KEY_SIZE, 0, 2.0f);
            const Vec3 size = vec3(side, level3_thing_number(t, KEY_SIZE, 1, side), level3_thing_number(t, KEY_SIZE, 2, 0.2f));
            draw_marker(d, t->pos, size, level3_thing_number(t, KEY_LOCK, 0, 0.0f) > 0.0f ? LOCKED : DOOR, 0.0f);
            break;
        }
        case KIND_WALKER: {
            const bool hound = (int)level3_thing_number(t, KEY_BREED, 0, (float)BREED_SHAMBLER) == BREED_HOUND;
            const float tall = hound ? 0.9f : 1.8f;
            draw_marker(d, t->pos, vec3(0.6f, tall, 0.6f), hound ? HOUND : WALKER, 0.0f);
            draw_marker(d, vec3_add(vec3_add(t->pos, vec3(0.0f, tall - 0.35f, 0.0f)), vec3_scale(ahead, 0.4f)), vec3(0.25f, 0.25f, 0.25f), hound ? HOUND : WALKER, 0.6f);
            break;
        }
        case KIND_PICKUP: {
            const int holds = (int)level3_thing_number(t, KEY_HOLDS, 0, (float)HOLDS_HEALTH);
            draw_marker(d, vec3_add(t->pos, vec3(0.0f, 0.3f, 0.0f)), vec3(0.4f, 0.4f, 0.4f), holds == HOLDS_AMMO ? AMMO : (holds == HOLDS_CELL ? CELL : HEALTH), 0.8f);
            break;
        }
        case KIND_SWITCH:   /* a panel on a post, its face the way it looks */
            draw_marker(d, t->pos, vec3(0.15f, 1.0f, 0.15f), BARREL, 0.0f);
            draw_marker(d, vec3_add(vec3_add(t->pos, vec3(0.0f, 1.0f, 0.0f)), vec3_scale(ahead, 0.1f)), vec3(0.4f, 0.3f, 0.4f), SWITCH, 1.2f);
            break;
        default: {
            Brush3 b;
            brush3_prism(&b, t->pos, 0.35f, 0.9f, 10, 0);
            draw_solid(d, &b, BARREL, 0.0f, DEPTH3_PATTERN_STRIPES);
            break;
        }
        }
    }
}

/* The lights as lamps of the lit pass, each with a small glowing mark; the
 * spawn, the points and the areas as glowing marks (the areas see-through). */
static void draw_lights_and_places(Depth3 *d, float time)
{
    static const Color SPAWN = { 0.3f, 1.0f, 0.4f, 1 }, POINT = { 0.3f, 0.9f, 1.0f, 1 }, AREA = { 1.0f, 0.85f, 0.2f, 1 };
    for (int i = 0; i < g_level.light_count; i++) {
        const Level3Light *l = &g_lights[i];
        /* 'flicker <share>' is the lab's own key on a light: that share of
         * its strength comes and goes (two sines out of step, each light on
         * its own beat). */
        const float flicker = level3_value_number(l->values, l->value_count, KEY_FLICKER, 0, 0.0f);
        const float beat = 0.5f + 0.25f * (SDL_sinf(time * 13.0f + (float)i * 1.7f) + SDL_sinf(time * 31.0f + (float)i * 4.1f));
        const float strength = l->strength * (1.0f - SDL_clamp(flicker, 0.0f, 1.0f) * beat);
        const Color c = { l->r * strength, l->g * strength, l->b * strength, 1.0f };
        const Depth3Lamp lamp = l->spot ? depth3_spot(l->pos, l->dir, l->radius, c, l->cone_inner, l->cone_outer)
                                        : (Depth3Lamp){ .light = { l->pos, l->radius, c } };
        depth3_add_light(d, &lamp);
        draw_marker(d, vec3_sub(l->pos, vec3(0.0f, MARK, 0.0f)), vec3(MARK * 2.0f, MARK * 2.0f, MARK * 2.0f), (Color){ l->r, l->g, l->b, 1.0f }, 3.0f);
    }
    if (g_level.has_spawn) {
        Brush3 b;
        brush3_prism(&b, g_level.spawn, 0.3f, 0.08f, 12, 0);
        draw_solid(d, &b, SPAWN, 1.5f, DEPTH3_PATTERN_PLAIN);
        draw_marker(d, vec3_add(g_level.spawn, vec3(SDL_sinf(g_level.spawn_yaw) * 0.45f, 0.0f, SDL_cosf(g_level.spawn_yaw) * 0.45f)), vec3(0.15f, 0.08f, 0.15f), SPAWN, 1.5f);
    }
    for (int i = 0; i < g_level.point_count; i++) {
        Brush3 b;
        brush3_prism(&b, g_points[i].pos, 0.2f, 1.2f, 4, 0);
        draw_solid(d, &b, POINT, 1.5f, DEPTH3_PATTERN_PLAIN);
    }
    depth3_set_see_through(d, 0.6f);
    for (int i = 0; i < g_level.area_count; i++) {
        Brush3 b;
        brush3_box(&b, g_areas[i].lo, g_areas[i].hi, 0);
        draw_solid(d, &b, AREA, 1.0f, DEPTH3_PATTERN_PLAIN);
    }
    depth3_set_see_through(d, 0.0f);
}

/* The level in the lit pass, from above or from its spawn. */
static void draw_level(const LabLevelText *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const bool walk = s->walk && g_level.has_spawn;
    if (walk) {
        scene.eye = vec3_add(g_level.spawn, vec3(0.0f, EYE_HEIGHT, 0.0f));
        scene.view = basis3_from_yaw_pitch_roll(g_level.spawn_yaw + s->prev_turn + (s->turn - s->prev_turn) * alpha, 0.0f, 0.0f);
        scene.fov_x = WALK_FOV;
    } else {
        const Vec3 middle = vec3_scale(vec3_add(g_lo, g_hi), 0.5f);
        const float size = SDL_max(vec3_length(vec3_sub(g_hi, g_lo)), 4.0f);
        scene.view = basis3_from_yaw_pitch_roll(s->prev_yaw + (s->yaw - s->prev_yaw) * alpha, s->prev_pitch + (s->pitch - s->prev_pitch) * alpha, 0.0f);
        scene.eye = vec3_sub(middle, vec3_scale(scene.view.forward, size * s->zoom));
        scene.fov_x = OVER_FOV;
    }
    scene.time = time;
    /* The level's own settings, where its file has them. */
    const Level3Setting *sun = level3_setting(&g_level, SET_SUN);
    if (sun != NULL) scene.sun_dir = vec3_normalise(vec3(sun->v[0], sun->v[1], sun->v[2]), scene.sun_dir);
    scene.fog_density = level3_setting_number(&g_level, SET_FOG, 0, scene.fog_density);

    draw_brushes(d, walk);
    draw_things(d);
    depth3_end_casters(d);   /* the marks below cast no shadow */
    draw_lights_and_places(d, time);
    depth3_end(d, r, &scene);
}

/* A long message on as many lines as it needs, cut at spaces. Returns the y after it. */
static float draw_wrapped(Renderer *r, const char *text, float y, Color color)
{
    size_t left = SDL_strlen(text);
    while (left > 0) {
        size_t take = SDL_min(left, (size_t)HUD_WRAP);
        size_t shown = take;   /* the characters drawn; 'take' also passes the space the line breaks at */
        if (take < left) {
            size_t cut = take;
            while (cut > (size_t)HUD_WRAP / 2 && text[cut] != ' ') cut--;   /* back to a space, if one is near */
            if (text[cut] == ' ') {
                /* The space itself is not drawn: when it is the character just past a full line
                 * (cut == HUD_WRAP), drawing it too would write one byte past 'line'. */
                shown = cut;
                take = cut + 1;
            }
        }
        char line[HUD_WRAP + 1];   /* one line and its '\0' */
        SDL_memcpy(line, text, shown);
        line[shown] = '\0';
        font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, color);
        y += HUD_STEP;
        text += take;
        left -= take;
    }
    return y;
}

/* The HUD: what the level holds, the file watched, and the last mistake. */
static void draw_hud(const LabLevelText *s, Renderer *r, bool drawn)
{
    char line[FILEWATCH_PATH_SIZE + 64];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    const float panel = (float)GAME_HEIGHT - HUD_Y + HUD_STEP;   /* from above the first line to the screen's foot */
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT - panel * 0.5f), (float)GAME_WIDTH, panel, (Color){ 0, 0, 0, 0.6f });
    const Level3Setting *title = level3_setting(&g_level, SET_TITLE);
    snprintf(line, sizeof line, "%s   %d BRUSHES  %d THINGS  %d LIGHTS  %d POINTS  %d AREAS  %d RECORDS", title != NULL ? title->text : "NO TITLE",
             g_level.brush_count, g_level.thing_count, g_level.light_count, g_level.point_count, g_level.area_count, g_level.record_count);
    y = draw_wrapped(r, line, y, HUD_TEXT);
    /* The first objective: a record without a place, its words for a HUD. */
    const int first = level3_find_record(&g_level, REC_OBJECTIVE, 0);
    if (first >= 0) {
        const Level3Record *o = &g_records[first];
        snprintf(line, sizeof line, "OBJECTIVE '%s' (LINE %d): %s", level3_value_text(o->values, o->value_count, OBJ_ID), o->line,
                 level3_value_text(o->values, o->value_count, OBJ_TEXT));
        y = draw_wrapped(r, line, y, HUD_TEXT);
    }
    snprintf(line, sizeof line, "SAVE THIS FILE TO SEE IT CHANGE: %s", g_path);
    y = draw_wrapped(r, line, y, HUD_DIM);
    if (g_error[0] != '\0') {
        snprintf(line, sizeof line, "KEPT THE LEVEL BEFORE. %s", g_error);
        y = draw_wrapped(r, line, y, HUD_HOT);
    }
    snprintf(line, sizeof line, "READ %d TIME%s  %d DID NOT FIT   %s", g_loads, g_loads == 1 ? "" : "S", level3_dropped(&g_level),
             !drawn ? "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN" : s->walk ? "FIRE: FROM ABOVE  MOVE: LOOK ROUND" : "FIRE: THE SPAWN  MOVE: TURN, TILT  WHEEL: ZOOM");
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_level_text_draw(const LabLevelText *s, Renderer *r, float alpha, float time)
{
    /* The file is the draw side's business (see the header): loaded on the
     * first frame, read again when the watch says it was saved. */
    if (!g_ready) level_first();
    else if (filewatch_poll(&g_watch, SDL_GetTicks())) level_read_file();
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_level(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_level_text_bot(const LabLevelText *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 round = tick % 1200;   /* 20 seconds: from above, then 6 seconds at the spawn */
    in->down[ACTION_FIRE] = (round >= 780 && round < 783) || (round >= 1140 && round < 1143);
    in->axis[AXIS_MOVE_X] = (round >= 780 && round < 1140) ? (((round / 90) % 2 == 0) ? 0.5f : -0.5f) : 0.0f;
}

/* LEVEL TEXT: the level that ships with the lab reads with the lab's own
 * words (a mistake typed into labs/data/lab_level.level fails here, with
 * its line), and the bot stays above the level for the first ten seconds. */
static void lab_level_text_check(void)
{
    char error[256] = "";
    int brushes = 0, things = 0, records = 0;
    CHECK(lab_level_text_read_baked(&brushes, &things, &records, error, sizeof error));
    if (error[0] != '\0') fprintf(stderr, "  (%s)\n", error);
    /* 11 things on lines of their own and a barrel in each of the 5 placed crate stacks; 3 objectives and 2 links. */
    CHECK(brushes > 60 && things == 16 && records == 5);
    static LabRun run;
    run_lab(&run, lab_find("level_text"), 1, LAB_TEST_TICKS);
    CHECK(LAB_AS(LabLevelText, &run.state)->presses == 0 && !LAB_AS(LabLevelText, &run.state)->walk);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(level_text, LabLevelText, "LEVEL TEXT", "A LEVEL FROM A TEXT FILE - READ AGAIN WHEN THE FILE IS SAVED. FIRE: THE SPAWN", "world", lab_level_text_check);

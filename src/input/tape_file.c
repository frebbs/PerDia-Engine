/* =============================================================================
 * input/tape_file.c: a recorded run as a file (see tape_file.h)
 *
 * The head is written with kv_appendf (systems/kvfile.h) and read line by
 * line; the ticks go through two small cursors, a Put and a Get, that write
 * and read one field at a time little-endian, so the bytes on disk never
 * depend on the machine. tick_put and tick_get name every field of an
 * InputTick once each way, in input/agent.h's order: a field added there
 * comes here too, in both.
 * ============================================================================= */

#include "input/tape_file.h"

#include <SDL3/SDL.h>
#include "core/config.h"        /* GAME_TICK_RATE */
#include "core/describe.h"      /* desc_key: the World's description, kept with the print */
#include "core/players.h"       /* GAME_PLAYERS */
#include "core/world_open.h"    /* world_open_desc: the game's GAME_WORLD_DESC, or none */
#include "core/tuning.h"        /* tune, the table of its numbers */
#include "game/game_info.h"     /* GAME_SAVE_APP, GAME_WINDOW_NAME */
#include "game/world.h"         /* GameSetup */
#include "systems/kvfile.h"     /* kv_appendf, kv_write_file */
#include "perdia_version.h"     /* PERDIA_GAME_VERSION, PERDIA_ENGINE_VERSION (written by CMake) */

/* ---- The tuning's key ---------------------------------------------------------- */

/* FNV-1a over 'size' bytes, from 'h'. */
static Uint64 fnv(Uint64 h, const void *data, size_t size)
{
    const unsigned char *b = data;
    for (size_t i = 0; i < size; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

Uint64 tape_tuning_key(void)
{
    /* Through the table, value by value (each row knows its offset and type):
     * never the struct's raw bytes, which may hold padding. */
    Uint64 h = 0xcbf29ce484222325ull;
    const unsigned char *base = (const unsigned char *)&tune;
    for (int i = 0; i < tuning_count(); i++) {
        const TuneInfo *row = tuning_info(i);
        if (row == NULL || row->type == TUNE_SECTION) continue;
        const size_t each = row->type == TUNE_FLOAT ? sizeof(float) : sizeof(int);
        h = fnv(h, base + row->offset, each * (size_t)row->count);
    }
    return h;
}

/* ---- The head --------------------------------------------------------------------- */

/* Copies 'from' into 'to' ('size' bytes), cut short if it must be. */
static void copy_word(char *to, size_t size, const char *from)
{
    SDL_strlcpy(to, from != NULL ? from : "", size);
}

/* The bytes one tick of one player takes in the file. */
static int tick_bytes(void)
{
    const int bools = 4 * ACTION_COUNT + 3 * INPUT_MOUSE_BUTTONS + 2 + 2;   /* down, was_down, pressed, from_mouse; the mouse's; moved, seen; shift, ctrl */
    const int floats = ACTION_COUNT + (AXIS_COUNT + 1) + 2 + 2 + 3 + 2 + 4;  /* amount; axis; mouse x y; dx dy; wheel, wheel_x, pinch; look; move, menu */
    return bools + 4 * floats + 2 * INPUT_TYPED_MAX + 4;                    /* typed, typed_count */
}

void tape_info_here(TapeInfo *info, int players, const struct GameSetup *setup)
{
    SDL_zerop(info);
    info->format = TAPE_FORMAT;
    copy_word(info->engine, sizeof info->engine, PERDIA_ENGINE_VERSION);
    copy_word(info->game, sizeof info->game, GAME_SAVE_APP);
    copy_word(info->game_name, sizeof info->game_name, GAME_WINDOW_NAME);
    copy_word(info->game_version, sizeof info->game_version, PERDIA_GAME_VERSION);
    info->players = players;
    info->tick_rate = GAME_TICK_RATE;
    const int shape[TAPE_SHAPE] = { ACTION_COUNT, AXIS_COUNT, INPUT_MOUSE_BUTTONS, INPUT_TYPED_MAX, tick_bytes(), 0 };
    SDL_memcpy(info->shape, shape, sizeof info->shape);
    info->tuning = tape_tuning_key();
    info->world = desc_key(world_open_desc());
    info->faithful = true;
    if (setup == NULL) return;
    TapeSetup *s = &info->setup;
    s->mode = (int)setup->mode;
    s->difficulty = (int)setup->difficulty;
    s->seed = setup->seed;
    s->infinite_lives = setup->infinite_lives;
    s->demo = setup->demo;
    s->speed_percent = setup->speed_percent;
#ifndef GAME_FRONT_NO_LAUNCH
    s->ship = (int)setup->ship;
    s->cheat_ship = setup->cheat_ship;
#endif
}

void tape_setup_to(const TapeInfo *info, struct GameSetup *out)
{
    SDL_zerop(out);
    const TapeSetup *s = &info->setup;
    out->mode = (GameMode)s->mode;
    out->difficulty = (Difficulty)s->difficulty;
    out->seed = s->seed;
    out->infinite_lives = s->infinite_lives;
    out->demo = s->demo;
    out->speed_percent = s->speed_percent;
#ifndef GAME_FRONT_NO_LAUNCH
    out->ship = (ShipType)s->ship;
    out->cheat_ship = s->cheat_ship;
#endif
}

bool tape_fits(const TapeInfo *info, char *why, size_t size)
{
    TapeInfo here;
    tape_info_here(&here, info->players, NULL);
    if (SDL_strcmp(info->game, here.game) != 0) {
        SDL_snprintf(why, size, "the tape is of another game (%s, %s); this is %s (%s)", info->game_name, info->game, here.game_name, here.game);
    } else if (SDL_strcmp(info->game_version, here.game_version) != 0) {
        SDL_snprintf(why, size, "the tape was made with %s %s; this is version %s", info->game_name, info->game_version, here.game_version);
    } else if (SDL_strcmp(info->engine, here.engine) != 0) {
        SDL_snprintf(why, size, "the tape was made on engine %s; this program is on engine %s", info->engine, here.engine);
    } else if (info->players < 1 || info->players > GAME_PLAYERS) {
        SDL_snprintf(why, size, "the tape has %d players; this game seats 1 to %d", info->players, GAME_PLAYERS);
    } else if (info->tick_rate != here.tick_rate) {
        SDL_snprintf(why, size, "the tape ticks %d times a second; this program %d", info->tick_rate, here.tick_rate);
    } else if (SDL_memcmp(info->shape, here.shape, sizeof here.shape) != 0) {
        SDL_snprintf(why, size, "the tape's ticks are of another shape (%d actions, %d axes; here %d and %d)", info->shape[0], info->shape[1],
                     here.shape[0], here.shape[1]);
    } else if (info->tuning != here.tuning) {
        SDL_snprintf(why, size, "the tape was made with other tuning numbers (key %016llX; here %016llX)", (unsigned long long)info->tuning,
                     (unsigned long long)here.tuning);
    } else if (info->world != here.world) {
        SDL_snprintf(why, size, "the tape was made with another description of the World (key %016llX; here %016llX): its fingerprint "
                     "folds other fields", (unsigned long long)info->world, (unsigned long long)here.world);
    } else {
        return true;
    }
    return false;
}

/* "-" stands for an empty word in the head (a line needs a value). */
static const char *word_or_dash(const char *s)
{
    return (s != NULL && s[0] != '\0') ? s : "-";
}

/* The head's text into 'out' at *used. False: it did not fit. */
static bool head_write(const TapeInfo *i, char *out, size_t size, size_t *used)
{
    const TapeSetup *s = &i->setup;
    return kv_appendf(out, size, used, "PERDIA TAPE %d\nengine %s\ngame %s\ngame_name %s\ngame_version %s\n", TAPE_FORMAT,
                      i->engine, i->game, i->game_name, i->game_version) &&
           kv_appendf(out, size, used, "players %d\ntick_rate %d\ntick_shape %d %d %d %d %d %d\ntuning %016llX\nworld %016llX\n",
                      i->players, i->tick_rate, i->shape[0], i->shape[1], i->shape[2], i->shape[3], i->shape[4], i->shape[5],
                      (unsigned long long)i->tuning, (unsigned long long)i->world) &&
           kv_appendf(out, size, used, "mode %d\ndifficulty %d\nseed %llu\ninfinite_lives %d\ndemo %d\nspeed %d\nship %d\ncheat_ship %d\n",
                      s->mode, s->difficulty, (unsigned long long)s->seed, s->infinite_lives ? 1 : 0, s->demo ? 1 : 0,
                      s->speed_percent, s->ship, s->cheat_ship ? 1 : 0) &&
           kv_appendf(out, size, used, "level %s\ngoal %s\nagent %s\nticks %d\nprint %016llX\nfaithful %d\nnote %s\nbody\n",
                      word_or_dash(i->level), word_or_dash(i->goal), word_or_dash(i->agent), i->ticks,
                      (unsigned long long)i->print, i->faithful ? 1 : 0, word_or_dash(i->note));
}

/* One head line, "key value", into 'i'. False: a key it does not know. */
static bool head_line(TapeInfo *i, const char *key, const char *value)
{
    TapeSetup *s = &i->setup;
    const bool dash = SDL_strcmp(value, "-") == 0;
    char *const words[] = { i->engine, i->game, i->game_name, i->game_version, i->level, i->goal, i->agent, i->note };
    const size_t sizes[] = { sizeof i->engine, sizeof i->game, sizeof i->game_name, sizeof i->game_version,
                             sizeof i->level, sizeof i->goal, sizeof i->agent, sizeof i->note };
    static const char *const WORD_KEYS[] = { "engine", "game", "game_name", "game_version", "level", "goal", "agent", "note" };
    for (int k = 0; k < (int)SDL_arraysize(WORD_KEYS); k++) {
        if (SDL_strcmp(key, WORD_KEYS[k]) == 0) {
            copy_word(words[k], sizes[k], dash ? "" : value);
            return true;
        }
    }
    int *const ints[] = { &i->players, &i->tick_rate, &s->mode, &s->difficulty, &s->speed_percent, &s->ship, &i->ticks };
    static const char *const INT_KEYS[] = { "players", "tick_rate", "mode", "difficulty", "speed", "ship", "ticks" };
    for (int k = 0; k < (int)SDL_arraysize(INT_KEYS); k++) {
        if (SDL_strcmp(key, INT_KEYS[k]) == 0) {
            *ints[k] = SDL_atoi(value);
            return true;
        }
    }
    bool *const flags[] = { &s->infinite_lives, &s->demo, &s->cheat_ship, &i->faithful };
    static const char *const FLAG_KEYS[] = { "infinite_lives", "demo", "cheat_ship", "faithful" };
    for (int k = 0; k < (int)SDL_arraysize(FLAG_KEYS); k++) {
        if (SDL_strcmp(key, FLAG_KEYS[k]) == 0) {
            *flags[k] = SDL_atoi(value) != 0;
            return true;
        }
    }
    if (SDL_strcmp(key, "seed") == 0) s->seed = SDL_strtoull(value, NULL, 10);
    else if (SDL_strcmp(key, "tuning") == 0) i->tuning = SDL_strtoull(value, NULL, 16);
    else if (SDL_strcmp(key, "world") == 0) i->world = SDL_strtoull(value, NULL, 16);
    else if (SDL_strcmp(key, "print") == 0) i->print = SDL_strtoull(value, NULL, 16);
    else if (SDL_strcmp(key, "tick_shape") == 0) {
        const char *p = value;
        for (int k = 0; k < TAPE_SHAPE; k++) {
            char *end = NULL;
            i->shape[k] = (int)SDL_strtol(p, &end, 10);
            p = end;
        }
    } else {
        return false;
    }
    return true;
}

/* ---- The ticks, field by field ------------------------------------------------------- */

/* A cursor writing into a buffer; 'ok' turns false at its end (and stays). */
typedef struct Put {
    unsigned char *at, *end;
    bool           ok;
} Put;

static void put_byte(Put *p, unsigned v)
{
    if (p->at >= p->end) {
        p->ok = false;
        return;
    }
    *p->at++ = (unsigned char)v;
}

static void put_u32(Put *p, Uint32 v)
{
    for (int b = 0; b < 4; b++) put_byte(p, (v >> (8 * b)) & 0xFFu);   /* little-endian: the low byte first */
}

static void put_float(Put *p, float f)
{
    Uint32 bits;
    SDL_memcpy(&bits, &f, sizeof bits);   /* the float's bits, not its value turned into a whole number */
    put_u32(p, bits);
}

static void put_bools(Put *p, const bool *b, int n)
{
    for (int k = 0; k < n; k++) put_byte(p, b[k] ? 1u : 0u);
}

static void put_floats(Put *p, const float *f, int n)
{
    for (int k = 0; k < n; k++) put_float(p, f[k]);
}

static void tick_put(Put *p, const InputTick *t)
{
    put_bools(p, t->down, ACTION_COUNT);
    put_bools(p, t->was_down, ACTION_COUNT);
    put_bools(p, t->pressed, ACTION_COUNT);
    put_bools(p, t->from_mouse, ACTION_COUNT);
    put_floats(p, t->amount, ACTION_COUNT);
    put_floats(p, t->axis, AXIS_COUNT + 1);
    const float mouse[] = { t->mouse_x, t->mouse_y, t->mouse_dx, t->mouse_dy, t->wheel, t->wheel_x, t->pinch,
                            t->look_x, t->look_y, t->move_x, t->move_y, t->menu_y, t->menu_x };
    put_floats(p, mouse, (int)SDL_arraysize(mouse));
    put_bools(p, t->mouse_down, INPUT_MOUSE_BUTTONS);
    put_bools(p, t->mouse_was_down, INPUT_MOUSE_BUTTONS);
    put_bools(p, t->mouse_pressed, INPUT_MOUSE_BUTTONS);
    const bool flags[] = { t->mouse_moved, t->mouse_seen, t->shift, t->ctrl };
    put_bools(p, flags, (int)SDL_arraysize(flags));
    for (int k = 0; k < INPUT_TYPED_MAX; k++) {
        put_byte(p, t->typed[k] & 0xFFu);
        put_byte(p, (unsigned)(t->typed[k] >> 8) & 0xFFu);
    }
    put_u32(p, (Uint32)t->typed_count);
}

/* A cursor reading from bytes; 'ok' turns false past their end. */
typedef struct Get {
    const unsigned char *at, *end;
    bool                 ok;
} Get;

static unsigned get_byte(Get *g)
{
    if (g->at >= g->end) {
        g->ok = false;
        return 0;
    }
    return *g->at++;
}

static Uint32 get_u32(Get *g)
{
    Uint32 v = 0;
    for (int b = 0; b < 4; b++) v |= (Uint32)get_byte(g) << (8 * b);
    return v;
}

static float get_float(Get *g)
{
    const Uint32 bits = get_u32(g);
    float f;
    SDL_memcpy(&f, &bits, sizeof f);
    return f;
}

static void get_bools(Get *g, bool *b, int n)
{
    for (int k = 0; k < n; k++) b[k] = get_byte(g) != 0;
}

static void get_floats(Get *g, float *f, int n)
{
    for (int k = 0; k < n; k++) f[k] = get_float(g);
}

static void tick_get(Get *g, InputTick *t)
{
    SDL_zerop(t);   /* padding too: a tick read equals the tick written, byte for byte */
    get_bools(g, t->down, ACTION_COUNT);
    get_bools(g, t->was_down, ACTION_COUNT);
    get_bools(g, t->pressed, ACTION_COUNT);
    get_bools(g, t->from_mouse, ACTION_COUNT);
    get_floats(g, t->amount, ACTION_COUNT);
    get_floats(g, t->axis, AXIS_COUNT + 1);
    float mouse[13];
    get_floats(g, mouse, 13);
    float *const into[] = { &t->mouse_x, &t->mouse_y, &t->mouse_dx, &t->mouse_dy, &t->wheel, &t->wheel_x, &t->pinch,
                            &t->look_x, &t->look_y, &t->move_x, &t->move_y, &t->menu_y, &t->menu_x };
    for (int k = 0; k < 13; k++) *into[k] = mouse[k];
    get_bools(g, t->mouse_down, INPUT_MOUSE_BUTTONS);
    get_bools(g, t->mouse_was_down, INPUT_MOUSE_BUTTONS);
    get_bools(g, t->mouse_pressed, INPUT_MOUSE_BUTTONS);
    bool flags[4];
    get_bools(g, flags, 4);
    t->mouse_moved = flags[0];
    t->mouse_seen = flags[1];
    t->shift = flags[2];
    t->ctrl = flags[3];
    for (int k = 0; k < INPUT_TYPED_MAX; k++) {
        const unsigned lo = get_byte(g);
        t->typed[k] = (Uint16)(lo | (get_byte(g) << 8));
    }
    const int typed = (int)get_u32(g);   /* read ONCE: SDL_clamp is a macro that names its argument more than once */
    t->typed_count = SDL_clamp(typed, 0, INPUT_TYPED_MAX);
}

/* ---- Whole files ------------------------------------------------------------------------- */

enum { HEAD_MAX = 2048 };   /* the head's text at most */

size_t tape_encoded_max(const InputTape *tape)
{
    return HEAD_MAX + (size_t)SDL_max(tape->count, 0) * (size_t)SDL_max(tape->players, 1) * (size_t)(1 + tick_bytes());
}

size_t tape_encode(const TapeInfo *info, const InputTape *tape, unsigned char *out, size_t size)
{
    if (info->players != tape->players || info->ticks < 0 || info->ticks > tape->count) return 0;
    size_t used = 0;
    if (!head_write(info, (char *)out, size, &used)) return 0;
    Put p = { out + used, out + size, true };
    for (int k = 0; k < info->ticks; k++) {
        for (int pl = 0; pl < info->players; pl++) {
            const InputTick *t = input_tape_at(tape, k, pl);
            const InputTick *before = k > 0 ? input_tape_at(tape, k - 1, pl) : NULL;
            if (before != NULL && SDL_memcmp(t, before, sizeof *t) == 0) {   /* ticks are zeroed before they are filled: equal bytes, equal ticks */
                put_byte(&p, 1);
            } else {
                put_byte(&p, 0);
                tick_put(&p, t);
            }
        }
    }
    return p.ok ? (size_t)(p.at - out) : 0;
}

/* The head from 'bytes': its lines up to "body", the ticks' first byte in
 * '*body'. False with 'why' when it is not a tape's head. */
static bool head_parse(const char *bytes, size_t len, TapeInfo *info, size_t *body, char *why, size_t size)
{
    SDL_zerop(info);
    size_t at = 0;
    int line_no = 0;
    while (at < len && at < HEAD_MAX) {
        const char *nl = bytes + at;
        while (nl < bytes + len && *nl != '\n') nl++;   /* the line's end */
        if (nl == bytes + len) break;
        char line[TAPE_NOTE + 32];
        const size_t n = SDL_min((size_t)(nl - (bytes + at)), sizeof line - 1);
        SDL_memcpy(line, bytes + at, n);
        line[n] = '\0';
        at = (size_t)(nl - bytes) + 1;
        if (line_no++ == 0) {
            if (SDL_sscanf(line, "PERDIA TAPE %d", &info->format) != 1) break;
            if (info->format != TAPE_FORMAT) {
                SDL_snprintf(why, size, "the tape is of format %d; this program reads format %d", info->format, TAPE_FORMAT);
                return false;
            }
            continue;
        }
        if (SDL_strcmp(line, "body") == 0) {
            *body = at;
            return true;
        }
        char *space = SDL_strchr(line, ' ');
        if (space == NULL) continue;   /* a line with no value: skipped */
        *space = '\0';
        (void)head_line(info, line, space + 1);   /* a key this version does not know: skipped (a later format number would say) */
    }
    SDL_snprintf(why, size, "not a tape (no \"PERDIA TAPE\" head ending in \"body\")");
    return false;
}

bool tape_parse(const void *bytes, size_t len, TapeFile *out, char *why, size_t size)
{
    SDL_zerop(out);
    size_t body = 0;
    if (!head_parse(bytes, len, &out->info, &body, why, size)) return false;
    const TapeInfo *i = &out->info;
    if (i->players < 1 || i->players > 64 || i->ticks < 0) {
        SDL_snprintf(why, size, "the tape's head is damaged (players %d, ticks %d)", i->players, i->ticks);
        return false;
    }
    if (i->shape[4] != tick_bytes()) {   /* unreadable here: say the first thing that does not fit, the game before the shape */
        out->refused = true;
        if (tape_fits(i, why, size)) SDL_snprintf(why, size, "the tape's ticks are of another shape (%d bytes a tick; here %d)", i->shape[4], tick_bytes());
        return false;
    }
    const size_t count = (size_t)i->ticks * (size_t)i->players;
    out->ticks = SDL_calloc(SDL_max(count, (size_t)1), sizeof *out->ticks);   /* calloc: zeroed, so the padding of every tick is 0 */
    if (out->ticks == NULL) {
        SDL_snprintf(why, size, "no memory for %d ticks", i->ticks);
        return false;
    }
    input_tape_init(&out->tape, out->ticks, (int)count, i->players);
    Get g = { (const unsigned char *)bytes + body, (const unsigned char *)bytes + len, true };
    for (int k = 0; k < i->ticks && g.ok; k++) {
        for (int pl = 0; pl < i->players; pl++) {
            InputTick *t = &out->ticks[(size_t)k * (size_t)i->players + (size_t)pl];
            if (get_byte(&g) == 1 && k > 0) SDL_memcpy(t, t - i->players, sizeof *t);   /* the bytes, padding too (an assignment may skip it) */
            else tick_get(&g, t);
        }
    }
    if (!g.ok || g.at != g.end) {
        SDL_snprintf(why, size, "the tape's ticks are %s (the head says %d)", g.ok ? "longer than its head says" : "cut short", i->ticks);
        tape_free(out);
        return false;
    }
    out->tape.count = i->ticks;
    return true;
}

bool tape_write(const char *path, const TapeInfo *info, const InputTape *tape)
{
    const size_t max = tape_encoded_max(tape);
    unsigned char *buffer = SDL_malloc(max);   /* once, when a run is saved: not in the tick loop */
    if (buffer == NULL) return false;
    const size_t len = tape_encode(info, tape, buffer, max);
    const bool ok = len > 0 && kv_write_file(path, (const char *)buffer, len);
    if (len == 0) SDL_Log("Tape: %s could not be encoded", path);
    SDL_free(buffer);
    return ok;
}

bool tape_load(const char *path, TapeFile *out, char *why, size_t size)
{
    SDL_zerop(out);
    size_t len = 0;
    void *bytes = SDL_LoadFile(path, &len);
    if (bytes == NULL) {
        SDL_snprintf(why, size, "%s cannot be read (%s)", path, SDL_GetError());
        return false;
    }
    const bool ok = tape_parse(bytes, len, out, why, size);
    SDL_free(bytes);
    return ok;
}

void tape_free(TapeFile *file)
{
    SDL_free(file->ticks);
    SDL_zerop(file);
}

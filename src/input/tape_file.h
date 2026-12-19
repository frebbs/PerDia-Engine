/* =============================================================================
 * input/tape_file.h: a recorded run as a file: written, read back, and
 * refused when it does not fit the program reading it
 *
 * A TAPE (input/agent.h, InputTape) holds what every player was handed,
 * tick by tick. Played again from the same start, it gives the same run
 * (core/players.h). This file keeps one on disk, with what a faithful
 * replay needs to know written at its head.
 *
 * THE FILE: a head of text lines, one "key value" a line, that a person
 * or an agent can read with any text tool, then the ticks in binary:
 *
 *     PERDIA TAPE 1
 *     engine 0.162
 *     game perdia-halls
 *     game_name PerDia Halls
 *     game_version 0.162
 *     players 1
 *     tick_rate 60
 *     tick_shape 18 5 5 16 ...   (the InputTick's sizes: see below)
 *     tuning 7F3A...             (a key of every tuning number: core/tuning.h)
 *     world 5C01...              (a key of the World's description, 0: none: core/describe.h)
 *     mode 0 ... seed 4242 ...   (the GameSetup's engine fields)
 *     level halls  goal exit  agent seeker   (a playtest's, or "-")
 *     ticks 2478
 *     print 0123456789ABCDEF     (the run's fingerprint after its last tick on the tape)
 *     faithful 1
 *     note -
 *     body
 *     <the ticks>
 *
 * THE TICKS: for each tick, for each player, one byte: 1 "the same as this
 * player's tick before" (a person standing still, a bot holding a key), or
 * 0 followed by the tick, field by field in input/agent.h's order: a bool
 * as one byte, a float as its 32 bits, a Uint16 as 2 bytes and an int as 4,
 * always little-endian. So a tape means the same on every machine, and no
 * byte of padding (struct gaps) is ever written.
 *
 * WHAT MUST MATCH for a tape to be played (tape_fits says which did not,
 * in a sentence): the format, the game (GAME_SAVE_APP: its id), the game's
 * and the engine's versions, the tick rate, the shape of an InputTick (the
 * game's ACTION_COUNT and AXIS_COUNT and the engine's input sizes), the
 * tuning numbers, the World's description (its fingerprint folds every
 * described field: core/players.h, so a print made with another
 * description cannot be compared; a tape with no "world" line reads as
 * 0, a World described by nothing), and a player count the program has
 * seats for. A
 * different version may still play the same; it is refused on purpose,
 * because nothing then says it does.
 *
 * FAITHFUL: a tape recorded while a dev cheat was used, the tuning file was
 * reloaded or the game speed changed is kept, with faithful 0 and a note
 * saying which: its replay may end elsewhere, and tape_fits lets it play.
 *
 * Determinism: nothing here reads a clock. Writing is safe as the saves'
 * is (systems/kvfile.h, kv_write_file: a ".tmp" file, then a rename).
 *
 * Ownership: a TapeInfo is plain data. A TapeFile read from disk OWNS its
 * ticks (SDL_malloc'd by tape_parse or tape_load, freed by tape_free); its
 * 'tape' borrows them. tape_write only reads.
 *
 * Example (from halls/tests/test_playtest.c):
 *     TapeInfo info;
 *     tape_info_here(&info, 1, &setup);
 *     info.ticks = tape.count;
 *     info.print = played;
 *     REQUIRE(tape_write(path, &info, &tape));
 *     static TapeFile f;
 *     REQUIRE(tape_load(path, &f, why, sizeof why));
 *     CHECK(tape_fits(&f.info, why, sizeof why));
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "input/agent.h"

/* The format's number: raised when the layout changes. */
enum { TAPE_FORMAT = 1 };

/* Sizes of the text fields of a TapeInfo, with their ending NUL. */
enum { TAPE_WORD = 32, TAPE_NAME = 64, TAPE_NOTE = 96, TAPE_SHAPE = 6 };

/* The GameSetup fields the engine knows in every game (game/world.h's
 * "engine" fields): enough to start the run again. */
typedef struct TapeSetup {
    int    mode, difficulty;
    Uint64 seed;
    bool   infinite_lives, demo;
    int    speed_percent;
    int    ship;
    bool   cheat_ship;
} TapeSetup;

/* A tape's head: who made it, how, from what start, and how it ended. */
typedef struct TapeInfo {
    int       format;                 /* TAPE_FORMAT */
    char      engine[TAPE_WORD];      /* PERDIA_ENGINE_VERSION */
    char      game[TAPE_NAME];        /* GAME_SAVE_APP: the game's id */
    char      game_name[TAPE_NAME];   /* GAME_WINDOW_NAME, for a person */
    char      game_version[TAPE_WORD];/* PERDIA_GAME_VERSION */
    int       players;                /* InputTicks to a tick */
    int       tick_rate;              /* GAME_TICK_RATE */
    int       shape[TAPE_SHAPE];      /* ACTION_COUNT, AXIS_COUNT, INPUT_MOUSE_BUTTONS, INPUT_TYPED_MAX, bytes of a tick in the file, 0 */
    Uint64    tuning;                 /* tape_tuning_key() when the run began */
    Uint64    world;                  /* the World's description's key (core/describe.h, desc_key of GAME_WORLD_DESC); 0: none */
    TapeSetup setup;
    char      level[TAPE_WORD];       /* a playtest's level, goal and agent (core/playtest.h); "" for a person's run */
    char      goal[TAPE_WORD];
    char      agent[TAPE_WORD];
    int       ticks;                  /* ticks of the run on the tape */
    Uint64    print;                  /* the fingerprint after the tape's last tick (core/players.h, players_print) */
    bool      faithful;               /* false: see 'note' */
    char      note[TAPE_NOTE];        /* why not faithful, or "" */
} TapeInfo;

/* A tape read from disk: its head and its ticks, which it OWNS. */
typedef struct TapeFile {
    TapeInfo   info;
    InputTape  tape;      /* borrows 'ticks' */
    InputTick *ticks;     /* OWNED: SDL_malloc'd, freed by tape_free */
    bool       refused;   /* tape_parse failed because the tape does not fit this program (not because it is damaged): 'info' holds its head */
} TapeFile;

/* A key of every tuning number in use (core/tuning.h's 'tune'), value by
 * value through the table: equal numbers give an equal key. */
Uint64 tape_tuning_key(void);

/* The head of a tape this program would write for a run of 'players'
 * players started from 'setup' (the game's GameSetup, only read): its
 * names, versions, shape, the tuning key now; faithful, no playtest names,
 * no ticks, no print yet. 'setup' may be NULL (a zero setup). */
struct GameSetup;
void tape_info_here(TapeInfo *info, int players, const struct GameSetup *setup);

/* The tape's setup as the game's GameSetup ('out' zeroed first). */
void tape_setup_to(const TapeInfo *info, struct GameSetup *out);

/* True when this program can play the tape whose head is 'info'. False:
 * 'why' ('size' bytes) says what does not match, in a sentence. */
bool tape_fits(const TapeInfo *info, char *why, size_t size);

/* The bytes tape_encode needs for 'tape' at most. */
size_t tape_encoded_max(const InputTape *tape);

/* Writes the file for 'info' and 'tape' into 'out' ('size' bytes; only
 * info->ticks of the tape's ticks, and info->players must equal
 * tape->players). Returns the bytes written, 0 when they did not fit. */
size_t tape_encode(const TapeInfo *info, const InputTape *tape, unsigned char *out, size_t size);

/* Reads a tape file from 'bytes' ('len' bytes, only read) into 'out': its
 * head and its ticks (SDL_malloc'd: free with tape_free). False: the bytes
 * are not a tape this format reads, 'why' says why, and no tick is kept.
 * Ticks of another shape cannot be read: then the head is kept, out->refused
 * is set, and 'why' gives tape_fits's reason (another game, another
 * version...) before the shape's own. */
bool tape_parse(const void *bytes, size_t len, TapeFile *out, char *why, size_t size);

/* The exit codes of a tool or program that plays a tape (--replay, PERDIA_REPLAY):
 * a file that could not be read or written, and a tape this program refuses
 * (it does not fit: another game, another version, another shape). */
enum { TAPE_EXIT_FILES = 3, TAPE_EXIT_REFUSED = 4 };

/* tape_encode into a buffer of its own, then written to 'path' safely
 * (kv_write_file). False when it could not be written (logged). */
bool tape_write(const char *path, const TapeInfo *info, const InputTape *tape);

/* tape_parse of the file at 'path'. */
bool tape_load(const char *path, TapeFile *out, char *why, size_t size);

/* Frees what a TapeFile owns and zeroes it (a zeroed one: nothing to do). */
void tape_free(TapeFile *file);

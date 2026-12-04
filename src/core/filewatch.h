/* =============================================================================
 * core/filewatch.h: "has this file been saved?", asked a few times a second
 *
 * A level, a style or a script kept as a text file can be read again while
 * the game runs, so a change is seen the moment it is saved. This is the
 * part that says WHEN: it looks at ONE file's time of last change and its
 * size (SDL_GetPathInfo), at most once every 'interval_ms', and answers
 * "changed" ONCE for each save.
 *
 * An editor often saves in two steps (it empties the file, then writes it;
 * or writes a new file and renames it over the old one), so for a moment
 * the file is missing, empty or half written. Two rules keep that from
 * reaching the reader:
 *   - a change is reported only when the file looked THE SAME ON TWO LOOKS
 *     in a row (it has settled), so a save is heard one to two intervals
 *     after it happened;
 *   - a file that is missing is never "changed": there is nothing to read.
 *     When it is back, that is the change.
 * A change is a different time or a different size: two saves of the same
 * length within one tick of the disc's clock (milliseconds) look like one.
 * The reader still has to cope with a bad file (a mistake typed and
 * saved): keep what was loaded, show the mistake, and read again at the
 * next "changed".
 *
 * Polling, not the operating system's change notices: one small call a few
 * times a second, the same on every system, and nothing to set up or tear
 * down. It is a development aid: a shipped game need not watch anything.
 *
 * Who owns what: a FileWatch is plain data the CALLER owns (a static, or
 * a field of a drawing-side struct: not of a World, whose rules must not
 * depend on the disc or the clock). The path is COPIED into it. The clock
 * is handed in (SDL_GetTicks() in a game, made-up numbers in a test), so
 * nothing here reads one. Nothing is allocated and nothing needs closing.
 *
 * Example (from labs/game/lab_level_text.c):
 *     static FileWatch g_watch;
 *     (void)filewatch_init(&g_watch, path, 250);              // once: four looks a second
 *     ...each frame:
 *     if (filewatch_poll(&g_watch, SDL_GetTicks())) reload();   // true once for each save
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>

/* The longest path a FileWatch keeps, '\0' included. */
enum { FILEWATCH_PATH_SIZE = 1024 };

/* What one look at the file saw. */
typedef struct FileStamp {
    bool   exists;
    Sint64 modified;   /* its time of last change (SDL_Time: nanoseconds since 1970); 0 when missing */
    Uint64 size;       /* its bytes; 0 when missing */
} FileStamp;

/* One watched file. Set up by filewatch_init; read its fields freely,
 * change them only through the functions. */
typedef struct FileWatch {
    char      path[FILEWATCH_PATH_SIZE];   /* a copy of the path given */
    Uint32    interval_ms;                 /* the least time between two looks */
    Uint64    next_ms;                     /* no look before this time on the caller's clock */
    FileStamp heard;                       /* the file as the caller last heard of it */
    FileStamp last;                        /* the file at the last look (a change must repeat to count) */
} FileWatch;

/* Starts watching the file at 'path' (copied), looking at most every
 * 'interval_ms' milliseconds (0: at every poll). The file as it is NOW
 * (missing included) is what the caller is taken to know: the first
 * "changed" is the first save after this call. False, and '*w' watching
 * nothing, when the path is NULL or does not fit. */
bool filewatch_init(FileWatch *w, const char *path, Uint32 interval_ms);

/* Looks at the file if a look is due at time 'now_ms' (any clock in
 * milliseconds that only goes forward: SDL_GetTicks()). True ONCE after
 * each change that has settled: the file exists, differs (time or size)
 * from what the caller last heard of, and was the same at the look before.
 * False otherwise, and always while the file is missing. */
bool filewatch_poll(FileWatch *w, Uint64 now_ms);

/* What the file looks like right now (a missing file: all zeros). */
FileStamp filewatch_stamp(const char *path);

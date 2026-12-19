/* =============================================================================
 * tests/regions_test_util.h: what the region store's tests share: a clean
 * folder beside the test program, and a chunk's made-up blob by version
 *
 * Header-only (static functions): each test program that includes it gets
 * its own copy. A chunk's "version" is the number of edits made to its
 * made-up column (systems/chunk_sample.h), so a test keeps one int a chunk
 * and makes the expected bytes again when it reads one back.
 * ============================================================================= */
#pragma once

#include <SDL3/SDL.h>
#include "systems/chunk_sample.h"
#include "systems/savefs.h"

enum { TEST_SEED = 99 };

static Uint8 g_want[CHUNK_SAMPLE_MAX];
static Uint8 g_got[CHUNK_SAMPLE_MAX];

/* Removes every file in 'dir' (one level: the tests make no sub-folders). */
static inline SDL_EnumerationResult SDLCALL remove_one(void *data, const char *dir, const char *name)
{
    (void)data;
    char path[SAVE_PATH_MAX];
    if (SDL_snprintf(path, sizeof path, "%s%s", dir, name) < (int)sizeof path) (void)SDL_RemovePath(path);
    return SDL_ENUM_CONTINUE;
}

/* "<program's folder><test>/<name>", emptied (and made): a folder of its own. */
static inline const char *fresh_folder(const char *test, const char *name)
{
    static char path[SAVE_PATH_MAX];
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(path, sizeof path, "%s%s/%s", base != NULL ? base : "", test, name);
    (void)SDL_CreateDirectory(path);
    (void)SDL_EnumerateDirectory(path, remove_one, NULL);
    return path;
}

/* The made-up blob of chunk (cx, cz) at 'version' into g_want; its length. */
static inline size_t want_blob(int cx, int cz, int version)
{
    return chunk_sample_blob(TEST_SEED, cx, cz, version, g_want, sizeof g_want);
}

/* The path of a region file in 'folder'. */
static inline const char *region_file(const char *folder, int rx, int rz)
{
    static char path[SAVE_PATH_MAX];
    SDL_snprintf(path, sizeof path, "%s/r.%d.%d.region", folder, rx, rz);
    return path;
}

/* Flips one byte of a file at 'offset' (from the end when negative). */
static inline bool flip_byte(const char *path, long long offset)
{
    SaveFile f;
    if (!savefs_open(&f, path, false, NULL)) return false;
    Uint64 size = 0;
    Uint8 b = 0;
    bool ok = savefs_size(&f, &size, NULL);
    const Uint64 at = offset < 0 ? size - (Uint64)(-offset) : (Uint64)offset;
    ok = ok && savefs_read_at(&f, at, &b, 1, NULL);
    b ^= 0x40u;
    ok = ok && savefs_write_at(&f, at, &b, 1, NULL);
    savefs_close(&f);
    return ok;
}

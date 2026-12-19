/* =============================================================================
 * systems/savefs.h: the few file operations the binary saves are built on,
 * each forced onto the disk when it must be, each able to be stopped on
 * purpose to test what a crash leaves
 *
 * The binary saves (systems/binfile.h, systems/regions.h) never touch a file
 * except through this layer. It is small on purpose: open, read and write at
 * an offset, force to the disk (sync), shorten, close, rename, link, remove,
 * make a folder and force a folder's names to the disk. Two things come
 * from having it in one place:
 *
 *   DURABILITY. A write reaches the operating system at once (no buffer in
 *   the program), and savefs_sync makes it reach the disk: fsync on Linux;
 *   on macOS fcntl(F_FULLFSYNC), because macOS's fsync stops at the drive's
 *   own cache (decided 2026-12-19: slower, and the only call that says the
 *   bytes are on the disk). A rename is made lasting by syncing its folder
 *   (savefs_sync_dir). The order of these calls is what the crash-safety of
 *   the saves rests on (binfile.h, regions.h).
 *
 *   CRASH TESTS. savefs_fault_after(n, torn) lets the next n operations that
 *   change the disk succeed and makes every one after them fail, as if the
 *   program had stopped there; with 'torn', the first that fails, if it is
 *   a write, writes only the first half of its bytes before it fails (a
 *   write cut by a power cut). A test runs a save, stops it after 0, 1, 2 ...
 *   operations, opens the files again and checks what survived
 *   (tests/test_regions_crash.c). Reading is never stopped: a reader after
 *   the "crash" sees exactly what reached the files.
 *
 * WHOLE FILES. savefs_write_whole writes a small file SAFELY: to
 * "<path>.tmp", synced; the old file kept as "<path>.bak" (a hard link, so
 * "<path>" itself never goes missing); the new one renamed over it; the
 * folder synced. A crash at any point leaves "<path>" whole, old or new, and
 * "<path>.bak" the one before. (systems/kvfile.h's kv_write_file does not
 * sync yet: TECH_DEBT TD-033; it could be moved onto this.)
 *
 * ERRORS are reported, never swallowed: every call that can fail returns
 * false and, given a SaveWhy, writes a sentence saying what failed, on
 * which file, and the system's reason ("write r.0.0.region: No space left
 * on device").
 *
 * THREADS. The calls may be made from any thread (the chunk store's I/O
 * thread makes them); a SaveFile is used by one thread at a time. The fault
 * counter is shared by every thread (atomic): a test sets it, then runs.
 *
 * POSIX only (Linux and macOS, the machines the engine builds for).
 *
 * Example (from src/systems/regions.c):
 *     if (!savefs_write_at(&g->file, (Uint64)first * REGION_SECTOR, r->scratch, (size_t)sectors * REGION_SECTOR, why)) {
 *         return false;   // the sectors were never taken: nothing names them
 *     }
 *     ...
 *     if (!savefs_sync(&g->file, why) ||
 *         !savefs_write_at(&g->file, at, r->scratch, (size_t)REGION_INDEX_SECTORS * REGION_SECTOR, why) ||
 *         !savefs_sync(&g->file, why)) {
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>

enum { SAVE_WHY_MAX = 256, SAVE_PATH_MAX = 1024 };

/* A sentence saying why a call failed (or, for a read, what it refused).
 * Plain data: put one on the stack, hand its address in, print 'text'. */
typedef struct SaveWhy {
    char text[SAVE_WHY_MAX];
} SaveWhy;

/* Writes a sentence into 'why' (does nothing for NULL). printf's format. */
void savefs_why(SaveWhy *why, SDL_PRINTF_FORMAT_STRING const char *fmt, ...) SDL_PRINTF_VARARG_FUNC(2);

/* An open file: the system's handle (-1: closed) and its path, for the
 * sentences. Plain data, but not to be copied while open (two copies would
 * close one handle twice). */
typedef struct SaveFile {
    int  fd;
    char path[SAVE_PATH_MAX];
} SaveFile;

/* Opens 'path' to read and write. 'create': made if missing (empty), else
 * a missing file is a failure. 'f' is closed (fd -1) on failure. */
bool savefs_open(SaveFile *f, const char *path, bool create, SaveWhy *why);

/* Opens 'path' to read only (a file a newer build wrote, say). */
bool savefs_open_read(SaveFile *f, const char *path, SaveWhy *why);

/* Closes 'f' (safe on a closed one). Closing forces nothing to the disk. */
void savefs_close(SaveFile *f);

/* Reads exactly 'len' bytes at 'offset'. False at the end of the file
 * before 'len' bytes ("cut short") or on an error. */
bool savefs_read_at(const SaveFile *f, Uint64 offset, void *dst, size_t len, SaveWhy *why);

/* Writes exactly 'len' bytes at 'offset' (the file grows if needed). */
bool savefs_write_at(SaveFile *f, Uint64 offset, const void *src, size_t len, SaveWhy *why);

/* Forces every write made to 'f' so far onto the disk (see the top). */
bool savefs_sync(SaveFile *f, SaveWhy *why);

/* The file's length in bytes. */
bool savefs_size(const SaveFile *f, Uint64 *size, SaveWhy *why);

/* Cuts the file to 'size' bytes (or makes it longer, with zeros). */
bool savefs_truncate(SaveFile *f, Uint64 size, SaveWhy *why);

/* Renames 'from' to 'to', replacing 'to' in one step if it exists. */
bool savefs_rename(const char *from, const char *to, SaveWhy *why);

/* Removes the file 'path'; a missing one is not an error. */
bool savefs_remove(const char *path, SaveWhy *why);

/* True when 'path' names something that exists. */
bool savefs_exists(const char *path);

/* Makes the folder 'path' and the folders above it (made already: fine). */
bool savefs_make_dir(const char *path, SaveWhy *why);

/* Forces the folder's list of names (a rename, a new file) onto the disk. */
bool savefs_sync_dir(const char *path, SaveWhy *why);

/* The folder part of 'path' ("a/b/c.region" -> "a/b"; "c" -> ".") into
 * 'out' ('size' bytes). False if it did not fit. */
bool savefs_dir_of(const char *path, char *out, size_t size);

/* Writes 'len' bytes to 'path' SAFELY, keeping the old file as
 * "<path>.bak" when 'keep_backup' (see WHOLE FILES above). True when the
 * new file is in place; a backup that could not be made is logged and is
 * not a failure (the save itself is whole). */
bool savefs_write_whole(const char *path, const void *bytes, size_t len, bool keep_backup, SaveWhy *why);

/* Reads the whole file at 'path' into memory: '*bytes' is SDL_malloc'd and
 * OWNED by the caller (SDL_free it), '*len' its length. False for a missing
 * file, one longer than 'max' bytes, or an error ('*bytes' NULL). */
bool savefs_load(const char *path, size_t max, Uint8 **bytes, size_t *len, SaveWhy *why);

/* ---- Crash tests (see the top) ------------------------------------------------- */

/* The next 'ops' operations that change the disk succeed and every one after
 * them fails; 'torn': the first that fails writes half its bytes first, if
 * it is a write. 'ops' below 0: nothing is stopped (the default). */
void savefs_fault_after(int ops, bool torn);

/* How many operations that change the disk have been made (or refused) since
 * the program started: a test counts a save's operations with it. */
int savefs_ops_made(void);

/* True once a stop set by savefs_fault_after has refused an operation. */
bool savefs_fault_hit(void);

/* 'real' false: savefs_sync and savefs_sync_dir still pass the gate (they
 * count, and a stop refuses them, so every stop point is the same) but skip
 * the system's call. For tests that stop the program "by hand" (the bytes a
 * write made are in the operating system already, which is all such a crash
 * keeps) and would otherwise spend their time waiting for the disk:
 * thousands of syncs, slow on a machine whose sync empties the drive's
 * cache. Never in a game. true (the default): syncs are made. */
void savefs_real_syncs(bool real);

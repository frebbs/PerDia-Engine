/* =============================================================================
 * systems/savefs.c: the file operations of systems/savefs.h, on POSIX
 *
 * Every operation that changes the disk first passes the GATE (gate()):
 * it counts the operation and, when a crash test has set a stop
 * (savefs_fault_after), refuses it. The handles are the system's own file
 * descriptors: pread and pwrite take the offset with each call, so no
 * "current position" is shared and nothing is buffered in the program.
 * ============================================================================= */
#define _POSIX_C_SOURCE 200809L   /* pread, pwrite, fsync, ftruncate, link: POSIX, hidden by a strict C17 */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE 1        /* F_FULLFSYNC */
#endif
#include "systems/savefs.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>       /* rename */
#include <string.h>      /* strerror */
#include <sys/stat.h>
#include <unistd.h>
#include <SDL3/SDL.h>

#if !defined(__unix__) && !defined(__APPLE__)
#error "systems/savefs.c is written for POSIX (Linux and macOS)"
#endif

void savefs_why(SaveWhy *why, const char *fmt, ...)
{
    if (why == NULL) return;
    va_list args;
    va_start(args, fmt);
    (void)SDL_vsnprintf(why->text, sizeof why->text, fmt, args);
    va_end(args);
}

/* ---- The gate (crash tests) ------------------------------------------------------ */

static SDL_AtomicInt g_left = { -1 };   /* operations still allowed; below 0: no stop set */
static SDL_AtomicInt g_torn;            /* 1: the first refused write writes half */
static SDL_AtomicInt g_hit;             /* 1: a stop has refused an operation */
static SDL_AtomicInt g_ops;             /* operations made or refused */
static SDL_AtomicInt g_no_sync;         /* 1: syncs pass the gate and skip the system's call (savefs_real_syncs) */

typedef enum Gate { GATE_GO, GATE_STOP, GATE_TEAR } Gate;

/* Counts one operation that changes the disk and says whether it may run.
 * The compare-and-swap makes the count right when two threads pass at once. */
static Gate gate(void)
{
    (void)SDL_AddAtomicInt(&g_ops, 1);
    for (;;) {
        const int left = SDL_GetAtomicInt(&g_left);
        if (left < 0) return GATE_GO;
        if (left == 0) {
            SDL_SetAtomicInt(&g_hit, 1);
            return SDL_CompareAndSwapAtomicInt(&g_torn, 1, 0) ? GATE_TEAR : GATE_STOP;
        }
        if (SDL_CompareAndSwapAtomicInt(&g_left, left, left - 1)) return GATE_GO;
    }
}

void savefs_fault_after(int ops, bool torn)
{
    SDL_SetAtomicInt(&g_torn, torn ? 1 : 0);
    SDL_SetAtomicInt(&g_hit, 0);
    SDL_SetAtomicInt(&g_left, ops < 0 ? -1 : ops);
}

int savefs_ops_made(void) { return SDL_GetAtomicInt(&g_ops); }
bool savefs_fault_hit(void) { return SDL_GetAtomicInt(&g_hit) != 0; }
void savefs_real_syncs(bool real) { SDL_SetAtomicInt(&g_no_sync, real ? 0 : 1); }

/* The sentence for an operation the gate refused. */
static bool stopped(SaveWhy *why, const char *what, const char *path)
{
    savefs_why(why, "%s %s: stopped (a crash test)", what, path);
    return false;
}

/* The sentence for a failed system call: the system's own reason. */
static bool failed(SaveWhy *why, const char *what, const char *path)
{
    savefs_why(why, "%s %s: %s", what, path, strerror(errno));
    return false;
}

/* ---- Files ----------------------------------------------------------------------- */

static bool open_with(SaveFile *f, const char *path, int flags, bool counts, SaveWhy *why)
{
    f->fd = -1;
    SDL_strlcpy(f->path, path, sizeof f->path);
    if (SDL_strlen(path) >= sizeof f->path) {
        savefs_why(why, "open %s: the path is too long", path);
        return false;
    }
    if (counts && gate() != GATE_GO) return stopped(why, "open", path);
    int fd;
    do { fd = open(path, flags | O_CLOEXEC, 0644); } while (fd < 0 && errno == EINTR);
    if (fd < 0) return failed(why, "open", path);
    f->fd = fd;
    return true;
}

bool savefs_open(SaveFile *f, const char *path, bool create, SaveWhy *why)
{
    return open_with(f, path, O_RDWR | (create ? O_CREAT : 0), create, why);
}

bool savefs_open_read(SaveFile *f, const char *path, SaveWhy *why)
{
    return open_with(f, path, O_RDONLY, false, why);
}

void savefs_close(SaveFile *f)
{
    if (f->fd >= 0) (void)close(f->fd);
    f->fd = -1;
}

bool savefs_read_at(const SaveFile *f, Uint64 offset, void *dst, size_t len, SaveWhy *why)
{
    Uint8 *p = dst;
    size_t done = 0;
    while (done < len) {
        const ssize_t n = pread(f->fd, p + done, len - done, (off_t)(offset + done));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return failed(why, "read", f->path);
        if (n == 0) {
            savefs_why(why, "read %s: cut short at byte %llu", f->path, (unsigned long long)(offset + done));
            return false;
        }
        done += (size_t)n;
    }
    return true;
}

/* pwrite until every byte is written (a write may be cut short by a signal). */
static bool write_all(SaveFile *f, Uint64 offset, const Uint8 *p, size_t len, SaveWhy *why)
{
    size_t done = 0;
    while (done < len) {
        const ssize_t n = pwrite(f->fd, p + done, len - done, (off_t)(offset + done));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return failed(why, "write", f->path);
        done += (size_t)n;
    }
    return true;
}

bool savefs_write_at(SaveFile *f, Uint64 offset, const void *src, size_t len, SaveWhy *why)
{
    const Gate g = gate();
    if (g == GATE_TEAR) {
        (void)write_all(f, offset, src, len / 2, NULL);   /* half of it lands, then the "crash" */
        return stopped(why, "write", f->path);
    }
    if (g == GATE_STOP) return stopped(why, "write", f->path);
    return write_all(f, offset, src, len, why);
}

bool savefs_sync(SaveFile *f, SaveWhy *why)
{
    if (gate() != GATE_GO) return stopped(why, "sync", f->path);
    if (SDL_GetAtomicInt(&g_no_sync) != 0) return true;
#if defined(__APPLE__)
    /* F_FULLFSYNC asks the drive to empty its own cache too; a file system
     * that does not know it gets plain fsync. */
    if (fcntl(f->fd, F_FULLFSYNC) == 0) return true;
#endif
    if (fsync(f->fd) != 0) return failed(why, "sync", f->path);
    return true;
}

bool savefs_size(const SaveFile *f, Uint64 *size, SaveWhy *why)
{
    struct stat st;
    if (fstat(f->fd, &st) != 0) return failed(why, "size of", f->path);
    *size = (Uint64)st.st_size;
    return true;
}

bool savefs_truncate(SaveFile *f, Uint64 size, SaveWhy *why)
{
    if (gate() != GATE_GO) return stopped(why, "truncate", f->path);
    if (ftruncate(f->fd, (off_t)size) != 0) return failed(why, "truncate", f->path);
    return true;
}

/* ---- Names in folders -------------------------------------------------------------- */

bool savefs_rename(const char *from, const char *to, SaveWhy *why)
{
    if (gate() != GATE_GO) return stopped(why, "rename", to);
    if (rename(from, to) != 0) return failed(why, "rename to", to);
    return true;
}

bool savefs_remove(const char *path, SaveWhy *why)
{
    if (gate() != GATE_GO) return stopped(why, "remove", path);
    if (unlink(path) != 0 && errno != ENOENT) return failed(why, "remove", path);
    return true;
}

bool savefs_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

bool savefs_make_dir(const char *path, SaveWhy *why)
{
    if (gate() != GATE_GO) return stopped(why, "make folder", path);
    if (!SDL_CreateDirectory(path)) {   /* makes the folders above it too; one there already is fine */
        savefs_why(why, "make folder %s: %s", path, SDL_GetError());
        return false;
    }
    return true;
}

bool savefs_sync_dir(const char *path, SaveWhy *why)
{
    if (gate() != GATE_GO) return stopped(why, "sync folder", path);
    if (SDL_GetAtomicInt(&g_no_sync) != 0) return true;
    int fd;
    do { fd = open(path, O_RDONLY | O_CLOEXEC); } while (fd < 0 && errno == EINTR);
    if (fd < 0) return failed(why, "open folder", path);
    const bool ok = fsync(fd) == 0;
    if (!ok) (void)failed(why, "sync folder", path);
    (void)close(fd);
    return ok;
}

bool savefs_dir_of(const char *path, char *out, size_t size)
{
    const char *slash = SDL_strrchr(path, '/');
    if (slash == NULL) return SDL_strlcpy(out, ".", size) < size;
    const size_t n = slash == path ? 1 : (size_t)(slash - path);   /* "/x" -> "/" */
    if (n + 1 > size) return false;
    SDL_memcpy(out, path, n);
    out[n] = '\0';
    return true;
}

/* ---- Whole files --------------------------------------------------------------------- */

/* Keeps the current "<path>" as "<path>.bak": the old backup removed, then a
 * second NAME for the same file made (a hard link). "<path>" is never
 * missing on the way. */
static bool keep_backup_of(const char *path, SaveWhy *why)
{
    char bak[SAVE_PATH_MAX];
    if (SDL_snprintf(bak, sizeof bak, "%s.bak", path) >= (int)sizeof bak) {
        savefs_why(why, "backup of %s: the path is too long", path);
        return false;
    }
    if (!savefs_remove(bak, why)) return false;
    if (gate() != GATE_GO) return stopped(why, "link", bak);
    if (link(path, bak) != 0) return failed(why, "link", bak);
    return true;
}

bool savefs_write_whole(const char *path, const void *bytes, size_t len, bool keep_backup, SaveWhy *why)
{
    char tmp[SAVE_PATH_MAX], dir[SAVE_PATH_MAX];
    if (SDL_snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp || !savefs_dir_of(path, dir, sizeof dir)) {
        savefs_why(why, "write %s: the path is too long", path);
        return false;
    }
    SaveFile f;
    if (!open_with(&f, tmp, O_RDWR | O_CREAT | O_TRUNC, true, why)) return false;
    const bool written = savefs_write_at(&f, 0, bytes, len, why) && savefs_sync(&f, why);
    savefs_close(&f);
    if (!written) return false;
    if (keep_backup && savefs_exists(path)) {
        SaveWhy bwhy = { { 0 } };
        if (!keep_backup_of(path, &bwhy)) {
            if (savefs_fault_hit()) return stopped(why, "backup of", path);
            SDL_Log("No backup kept: %s", bwhy.text);   /* the save goes on: it is whole without one */
        }
    }
    return savefs_rename(tmp, path, why) && savefs_sync_dir(dir, why);
}

bool savefs_load(const char *path, size_t max, Uint8 **bytes, size_t *len, SaveWhy *why)
{
    *bytes = NULL;
    *len = 0;
    SaveFile f;
    if (!savefs_open_read(&f, path, why)) return false;
    Uint64 size = 0;
    bool ok = savefs_size(&f, &size, why);
    if (ok && size > (Uint64)max) {
        savefs_why(why, "read %s: %llu bytes, more than the %zu allowed", path, (unsigned long long)size, max);
        ok = false;
    }
    Uint8 *p = NULL;
    if (ok) {
        p = SDL_malloc(size > 0 ? (size_t)size : 1);   /* OWNED by the caller once returned */
        if (p == NULL) {
            savefs_why(why, "read %s: out of memory", path);
            ok = false;
        }
    }
    if (ok) ok = savefs_read_at(&f, 0, p, (size_t)size, why);
    savefs_close(&f);
    if (!ok) {
        SDL_free(p);
        return false;
    }
    *bytes = p;
    *len = (size_t)size;
    return true;
}

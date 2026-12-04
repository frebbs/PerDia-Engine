/* =============================================================================
 * core/filewatch.c: one file watched by polling (see filewatch.h)
 * ============================================================================= */
#include "core/filewatch.h"

#include <SDL3/SDL.h>

FileStamp filewatch_stamp(const char *path)
{
    FileStamp s = { false, 0, 0 };
    SDL_PathInfo info;
    /* False for a missing path (and SDL's error text is set: not ours to report). */
    if (path != NULL && path[0] != '\0' && SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE) {
        s.exists = true;
        s.modified = (Sint64)info.modify_time;
        s.size = info.size;
    }
    return s;
}

/* True if two looks saw the same file. */
static bool same_stamp(FileStamp a, FileStamp b)
{
    return a.exists == b.exists && a.modified == b.modified && a.size == b.size;
}

bool filewatch_init(FileWatch *w, const char *path, Uint32 interval_ms)
{
    SDL_zerop(w);   /* the whole FileWatch: a path of "" watches nothing */
    w->interval_ms = interval_ms;
    /* sizeof w->path is the array's size (it is an array inside the struct,
     * not a pointer); SDL_strlcpy returns the length it WANTED to copy. */
    if (path == NULL || SDL_strlcpy(w->path, path, sizeof w->path) >= sizeof w->path) {
        w->path[0] = '\0';
        return false;
    }
    w->heard = w->last = filewatch_stamp(w->path);
    return true;
}

bool filewatch_poll(FileWatch *w, Uint64 now_ms)
{
    if (w->path[0] == '\0' || now_ms < w->next_ms) return false;
    w->next_ms = now_ms + w->interval_ms;
    const FileStamp now = filewatch_stamp(w->path);
    const bool settled = same_stamp(now, w->last);   /* the same on two looks in a row */
    w->last = now;
    if (!settled || same_stamp(now, w->heard)) return false;
    w->heard = now;      /* a file gone missing is noted, so its return is a change ... */
    return now.exists;   /* ... but only a file that is there is worth reading */
}

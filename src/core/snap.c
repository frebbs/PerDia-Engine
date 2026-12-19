/* =============================================================================
 * core/snap.c: still frames of the game itself (see snap.h)
 * ============================================================================= */

#include "core/snap.h"
#include "render/layer.h"   /* which interface layers a captured frame takes */
#include "core/png_write.h"  /* stills as pictures */

#include <stdlib.h>   /* strtof, strtol */
#include "core/config.h"

/* The frame rate of 's' (a zeroed Snap has none yet: the default). */
static int rec_fps(const Snap *s)
{
    return s->rec_fps > 0 ? s->rec_fps : SNAP_REC_FPS;
}

int snap_parse_fps(const char *text)
{
    if (text == NULL) return SNAP_REC_FPS;
    char *end = NULL;
    const long fps = strtol(text, &end, 10);          /* 'end': where the number stopped */
    if (end == text || *end != '\0' || fps < 1 || fps > SNAP_FPS_MAX) {
        SDL_Log("Snap: PERDIA_SNAP_FPS='%s' is not 1..%d: %d it is", text, SNAP_FPS_MAX, SNAP_REC_FPS);
        return SNAP_REC_FPS;
    }
    return (int)fps;
}

bool snap_parse_size(const char *text, int *width, int *height)
{
    if (text == NULL) return false;
    /* strtol reads a whole number and says where it stopped ('end'):
     * the 'x' must stand there, and the text must end after the second. */
    char *end = NULL;
    const long w = strtol(text, &end, 10);
    const bool cross = end != text && (*end == 'x' || *end == 'X');
    const char *second = cross ? end + 1 : text;
    const long h = cross ? strtol(second, &end, 10) : 0;
    if (!cross || end == second || *end != '\0' || w < SNAP_SIZE_MIN || w > SNAP_SIZE_MAX || h < SNAP_SIZE_MIN || h > SNAP_SIZE_MAX) {
        SDL_Log("Snap: PERDIA_SNAP_SIZE='%s' is not a size (1280x720; each side %d .. %d): keeping %dx%d", text, SNAP_SIZE_MIN,
                SNAP_SIZE_MAX, GAME_WIDTH, GAME_HEIGHT);
        return false;
    }
    *width = (int)w;
    *height = (int)h;
    return true;
}

bool snap_parse_raw(const char *text)
{
    if (text == NULL || SDL_strcmp(text, "png") == 0) return false;
    if (SDL_strcmp(text, "raw") == 0) return true;
    SDL_Log("Snap: PERDIA_SNAP_FORMAT='%s' is not png or raw: png it is", text);
    return false;
}

const char *snap_view_name(void)
{
    /* The same builds as snap_requested: those with the scenes. */
#if !defined(NDEBUG) || defined(PERDIA_MEDIA)
    const char *v = SDL_getenv("PERDIA_VIEW");   /* borrowed: owned by the environment */
    return (v != NULL && v[0] != '\0') ? v : NULL;
#else
    return NULL;
#endif
}

bool snap_view_is(const char *name)
{
    const char *v = snap_view_name();
    return v != NULL && name != NULL && SDL_strcmp(v, name) == 0;
}

const char *snap_view_arg(const char *prefix)
{
    const char *v = snap_view_name();
    if (v == NULL || prefix == NULL) return NULL;
    const size_t n = SDL_strlen(prefix);
    return SDL_strncmp(v, prefix, n) == 0 ? v + n : NULL;   /* a pointer into the same string, past the prefix */
}

bool snap_asked(const char *prefix, const char *at, const char *rec)
{
    return prefix != NULL && (at != NULL || rec != NULL);
}

bool snap_requested(void)
{
    /* Only a build that has the scenes ever calls snap_start (PERDIA_DEV_SCENES,
     * core/app.h: every Debug build, a Release build with PERDIA_MEDIA). In
     * any other build the variables do nothing at all, so the run is an
     * ordinary one: it must read its input and be quittable. */
#if !defined(NDEBUG) || defined(PERDIA_MEDIA)
    return snap_asked(SDL_getenv("PERDIA_SNAP"), SDL_getenv("PERDIA_SNAP_AT"), SDL_getenv("PERDIA_SNAP_REC"));
#else
    return false;
#endif
}

bool snap_failed(const Snap *s)
{
    return s->failed;
}

bool snap_write(Snap *s, SDL_IOStream *out, const void *bytes, size_t size, const char *name)
{
    /* SDL_WriteIO returns how many bytes it wrote: fewer than asked means
     * the disk is full or the file went away. */
    const size_t written = out != NULL ? SDL_WriteIO(out, bytes, size) : 0;
    if (written == size) return true;
    SDL_Log("Snap: could not write %s in full (%llu of %llu bytes: %s)", name,
            (unsigned long long)written, (unsigned long long)size, SDL_GetError());
    s->failed = true;
    return false;
}

/* Closes 'out' (NULL: nothing to do). Closing writes what SDL still held
 * back, so it can fail like a write: then the file is not whole either. */
static void close_out(Snap *s, SDL_IOStream *out, const char *name)
{
    if (out == NULL || SDL_CloseIO(out)) return;
    SDL_Log("Snap: could not finish %s (%s)", name, SDL_GetError());
    s->failed = true;
}

void snap_start(Snap *s, Renderer *r)
{
    SDL_zero(*s);
    const char *prefix = SDL_getenv("PERDIA_SNAP");     /* borrowed: owned by the environment */
    const char *at = SDL_getenv("PERDIA_SNAP_AT");
    const char *rec = SDL_getenv("PERDIA_SNAP_REC");    /* "start,seconds": record video frames instead */
    if (!snap_asked(prefix, at, rec)) return;   /* no snapshot run: an ordinary one */
    SDL_strlcpy(s->prefix, prefix, sizeof s->prefix);
    Uint32 layers = RENDER_LAYERS_NONE;   /* PERDIA_SNAP_HUD: which interface layers the frames take (none: the world alone) */
    if (render_layers_parse(SDL_getenv("PERDIA_SNAP_HUD"), &layers)) renderer_set_capture_layers(r, layers);
    s->rec_fps = snap_parse_fps(SDL_getenv("PERDIA_SNAP_FPS"));
    s->raw = snap_parse_raw(SDL_getenv("PERDIA_SNAP_FORMAT"));
    const char *steady = SDL_getenv("PERDIA_SNAP_STEADY");   /* "1": stills on the game clock */
    s->steady = steady != NULL && SDL_strcmp(steady, "1") == 0;
    /* The frames' size: the game's own, or PERDIA_SNAP_SIZE's. Told to the
     * renderer before the capture is switched on (it makes its texture then). */
    s->width = GAME_WIDTH;
    s->height = GAME_HEIGHT;
    if (snap_parse_size(SDL_getenv("PERDIA_SNAP_SIZE"), &s->width, &s->height)) {
        renderer_capture_set_size(r, (Uint32)s->width, (Uint32)s->height);
    }
    if (rec != NULL) {
        char *comma = NULL;
        s->rec_start = strtof(rec, &comma);
        s->rec_seconds = (comma != NULL && *comma == ',') ? strtof(comma + 1, NULL) : 6.0f;
        char path[600];
        SDL_snprintf(path, sizeof path, "%s.raw", prefix);
        s->rec_out = SDL_IOFromFile(path, "wb");
        if (s->rec_out == NULL || !renderer_capture_enable(r)) {
            SDL_Log("Snap: can't record to %s", path);
            snap_stop(s);
            s->failed = true;   /* asked for, and nothing will be saved */
            return;
        }
        s->rec = true;
        s->active = true;
        SDL_Log("Snap: recording %g s from %g s to %s.raw, %dx%d at %d fps, byte order %s", (double)s->rec_seconds,
                (double)s->rec_start, prefix, s->width, s->height, s->rec_fps, renderer_capture_format(r));
        return;
    }
    /* "3,8,15": strtof reads a number and says where it stopped ('end'). */
    const char *p = at;
    while (*p != '\0' && s->count < SNAP_MAX) {
        char *end = NULL;
        float t = strtof(p, &end);
        if (end == p) break;                           /* not a number: stop */
        s->at[s->count++] = t;
        p = (*end == ',') ? end + 1 : end;
    }
    if (s->count == 0 || !renderer_capture_enable(r)) {
        SDL_Log("Snap: nothing to do (PERDIA_SNAP_AT='%s')", at);
        s->failed = true;   /* asked for, and nothing will be saved */
        return;
    }
    SDL_Log("Snap: %d frames to %s_<seconds>.%s, %dx%d, byte order %s, %s clock", s->count, s->prefix, s->raw ? "raw" : "png",
            s->width, s->height, renderer_capture_format(r), s->steady ? "game" : "wall");
    s->start_ns = SDL_GetTicksNS();
    s->active = true;
}

float snap_fixed_step(const Snap *s)
{
    return (s->rec || s->steady) ? 1.0f / (float)rec_fps(s) : 0.0f;
}

void snap_stop(Snap *s)
{
    close_out(s, s->rec_out, "the recording");
    s->rec_out = NULL;
    s->rec = false;
}

/* One frame of a recording: dropped until 'rec_start', written until the end. */
static bool record_frame(Snap *s, Renderer *r)
{
    const float t = (float)s->rec_frame++ / (float)rec_fps(s);
    if (t < s->rec_start) return true;
    if (t >= s->rec_start + s->rec_seconds) {
        snap_stop(s);
        return false;
    }
    const void *pixels = renderer_capture_map(r);     /* borrowed until unmap */
    if (pixels != NULL) {
        const bool whole = snap_write(s, s->rec_out, pixels, (size_t)s->width * (size_t)s->height * 4u, "a frame of the recording");
        renderer_capture_unmap(r);
        if (!whole) {   /* a recording with a hole in it is no use: stop here */
            snap_stop(s);
            return false;
        }
    }
    return true;
}

void snap_wait(Snap *s, SnapReadyFn ready, const void *ctx)
{
    if (!s->active || ready == NULL) return;
    s->waiting = true;
    s->ready = ready;
    s->ready_ctx = ctx;
    s->wait_frames = 0;
    s->wait_start_ns = SDL_GetTicksNS();
    SDL_Log("Snap: waiting for the game's moment (GAME_SNAP_READY)");
}

bool snap_waiting(const Snap *s)
{
    return s->active && s->waiting;
}

/* While waiting: has the moment come (or the wait been given up)? A
 * recording's give-up clock is game time (its frames are fixed steps), as
 * steady stills' is; other stills' the wall clock. On yes the run starts at this frame. */
static bool wait_over(Snap *s)
{
    bool over = s->ready(s->ready_ctx);
    s->wait_frames++;
    const bool too_long = (s->rec || s->steady) ? s->wait_frames >= SNAP_WAIT_MAX_SECONDS * rec_fps(s)
                                 : SDL_GetTicksNS() - s->wait_start_ns >= (Uint64)SNAP_WAIT_MAX_SECONDS * SDL_NS_PER_SECOND;
    if (!over && too_long) {
        SDL_Log("Snap: the game's moment did not come in %d s: starting now", SNAP_WAIT_MAX_SECONDS);
        over = true;
    }
    if (!over) return false;
    s->waiting = false;
    s->rec_frame = 0;
    s->start_ns = SDL_GetTicksNS();
    SDL_Log("Snap: the moment has come after %d frames", s->wait_frames);
    return true;
}

/* The still of the moment s->at[s->next]: 'pixels' (borrowed: the mapped
 * frame) as a PNG picture, or as the GPU's bytes when PERDIA_SNAP_FORMAT=raw.
 * A file that cannot be made or written in full marks the run failed. */
static void save_still(Snap *s, const Renderer *r, const void *pixels)
{
    char path[600];
    SDL_snprintf(path, sizeof path, "%s_%g.%s", s->prefix, (double)s->at[s->next], s->raw ? "raw" : "png");
    if (s->raw) {
        SDL_IOStream *out = SDL_IOFromFile(path, "wb");   /* NULL (a folder that is not there): snap_write says so */
        (void)snap_write(s, out, pixels, (size_t)s->width * (size_t)s->height * 4u, path);
        close_out(s, out, path);
        return;
    }
    /* renderer_capture_format is "bgra" or "rgba" here: snap_start checked
     * the capture could be switched on, which needs one of the two. */
    const PngOrder order = SDL_strcmp(renderer_capture_format(r), "bgra") == 0 ? PNG_BGRA : PNG_RGBA;
    if (!png_write_file(path, pixels, s->width, s->height, (size_t)s->width * 4u, order)) {
        SDL_Log("Snap: could not write %s in full (%s)", path, SDL_GetError());
        s->failed = true;
    }
}

bool snap_frame(Snap *s, Renderer *r)
{
    if (!s->active) return true;
    if (s->waiting && !wait_over(s)) return true;      /* held: this frame is not the run's */
    if (s->rec) return record_frame(s, r);
    /* Steady stills: frame k is k / fps seconds of game time (the first is 0),
     * whatever the wall clock says; other stills follow the wall clock. */
    const float now = s->steady ? (float)s->rec_frame++ / (float)rec_fps(s)
                                : (float)((double)(SDL_GetTicksNS() - s->start_ns) / 1e9);
    if (now < s->at[s->next]) return true;
    const void *pixels = renderer_capture_map(r);     /* borrowed until unmap */
    if (pixels != NULL) {
        save_still(s, r, pixels);
        renderer_capture_unmap(r);
    }
    s->next++;
    return !s->failed && s->next < s->count;   /* a frame that could not be saved ends the run */
}

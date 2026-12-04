/* =============================================================================
 * audio/music_stream.c: the music tracks' files, and the worker thread that
 * decodes them when they are wanted (see music_stream.h)
 * ============================================================================= */

#include "audio/music_stream.h"

/* The files' names without folder or ending, IN MusicId ORDER. */
static const char *const STEMS[MUSIC_COUNT] = {
    "menu",
#define GAME_MUSIC(id, stem) (stem),
#include "game/music.def"
#undef GAME_MUSIC
};

/* The mixer must have a slot for each. */
_Static_assert((int)MUSIC_COUNT <= (int)AUDIO_MAX_MUSIC, "a mixer slot per music track");

const char *music_track_path(MusicId id, bool calm)
{
    /* Two fixed tables of paths, built once: a returned pointer must stay
     * valid, so it can't point at a local array. Only the main thread and
     * the tests fill them in (the worker is given a copy: see below). */
    static char paths[2][MUSIC_COUNT][64];
    if (id < 0 || id >= MUSIC_COUNT) return "";
    char *path = paths[calm ? 1 : 0][id];
    if (path[0] == '\0') SDL_snprintf(path, sizeof paths[0][0], "assets/music/%s%s.ogg", STEMS[id], calm ? "_calm" : "");
    return path;
}

/* The worker: sleeps until there is a job, decodes that track and its calm
 * layer (the slow part: tenths of a second), and leaves them in 'done'. */
static int SDLCALL stream_thread(void *data)
{
    MusicStream *s = data;   /* the pointer we gave SDL_CreateThread */
    SDL_LockMutex(s->lock);
    while (!s->quit) {
        if (s->job < 0 || s->done >= 0) {       /* nothing to do, or the last result hasn't been taken yet */
            SDL_WaitCondition(s->wake, s->lock);   /* gives the lock up while asleep, has it again on waking */
            continue;
        }
        const int id = s->job;
        s->job  = -1;
        s->busy = true;
        SDL_UnlockMutex(s->lock);               /* decode WITHOUT the lock: the game must never wait for this */

        char full_path[64], calm_path[64];
        SDL_snprintf(full_path, sizeof full_path, "assets/music/%s.ogg", STEMS[id]);
        SDL_snprintf(calm_path, sizeof calm_path, "assets/music/%s_calm.ogg", STEMS[id]);
        Music full = { 0 }, calm = { 0 };
        const bool ok = music_load(&full, full_path);
        if (ok) music_load(&calm, calm_path);   /* (no calm layer: the track always plays in full) */

        SDL_LockMutex(s->lock);
        s->busy      = false;
        s->done      = id;
        s->done_ok   = ok;
        s->done_full = full;                    /* the buffers now belong to 'done' (struct copies: just the pointers) */
        s->done_calm = calm;
    }
    SDL_UnlockMutex(s->lock);
    return 0;
}

void music_stream_start(MusicStream *s, Audio *a)
{
    SDL_memset(s, 0, sizeof *s);
    s->job = s->done = -1;
    if (a->stream == NULL) return;              /* no sound device: no music, no thread */
    /* The menu's loop at once, so the title screen never opens in silence. */
    audio_load_music(a, MUSIC_MENU, music_track_path(MUSIC_MENU, false));
    audio_load_music_calm(a, MUSIC_MENU, music_track_path(MUSIC_MENU, true));
    s->lock = SDL_CreateMutex();
    s->wake = SDL_CreateCondition();
    if (s->lock != NULL && s->wake != NULL) s->thread = SDL_CreateThread(stream_thread, "music", s);
    if (s->thread == NULL) SDL_Log("Music streaming unavailable (only the menu's loop will play): %s", SDL_GetError());
}

void music_stream_update(MusicStream *s, Audio *a, const MusicId *want, int count)
{
    if (s->thread == NULL) return;
    bool wanted[MUSIC_COUNT] = { false };
    wanted[MUSIC_MENU] = true;
    for (int i = 0; i < count; i++) {
        if (want[i] >= 0 && want[i] < MUSIC_COUNT) wanted[want[i]] = true;
    }
    /* 1. Take what the worker finished (a quick swap under the lock). */
    SDL_LockMutex(s->lock);
    const int  done = s->done;
    const bool ok   = s->done_ok;
    Music full = s->done_full, calm = s->done_calm;   /* ours now */
    s->done = -1;
    SDL_memset(&s->done_full, 0, sizeof s->done_full);
    SDL_memset(&s->done_calm, 0, sizeof s->done_calm);
    const bool idle = s->job < 0 && !s->busy;
    SDL_UnlockMutex(s->lock);
    if (done >= 0 && ok && wanted[done]) {
        audio_adopt_music(a, done, &full, &calm);     /* the mixer owns the buffers from here */
    } else if (done >= 0) {
        if (!ok) s->failed[done] = true;
        music_free(&full);                            /* no longer wanted (or broken): throw it away */
        music_free(&calm);
    }
    /* 2. Free the tracks nobody wants any more (never the one playing). */
    for (int i = 0; i < MUSIC_COUNT; i++) {
        if (!wanted[i] && audio_music_loaded(a, i)) audio_drop_music(a, i);
    }
    /* 3. The next job: the most urgent wanted track that isn't there yet. */
    if (!idle) return;
    for (int i = 0; i < count; i++) {
        const int id = (int)want[i];
        if (id < 0 || id >= MUSIC_COUNT || s->failed[id] || audio_music_loaded(a, id)) continue;
        SDL_LockMutex(s->lock);
        s->job = id;
        SDL_SignalCondition(s->wake);
        SDL_UnlockMutex(s->lock);
        return;
    }
}

void music_stream_stop(MusicStream *s)
{
    if (s->thread != NULL) {
        SDL_LockMutex(s->lock);
        s->quit = true;
        SDL_SignalCondition(s->wake);
        SDL_UnlockMutex(s->lock);
        SDL_WaitThread(s->thread, NULL);   /* "join": wait until the worker has returned */
        s->thread = NULL;
    }
    music_free(&s->done_full);             /* a decode nobody collected */
    music_free(&s->done_calm);
    if (s->wake != NULL) SDL_DestroyCondition(s->wake);
    if (s->lock != NULL) SDL_DestroyMutex(s->lock);
    s->wake = NULL;
    s->lock = NULL;
}

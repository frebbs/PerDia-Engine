/* =============================================================================
 * render/art.c: loading and handing out a game's images (see art.h)
 * ============================================================================= */

#include "render/art.h"

#include "core/paths.h"

/* Where each image comes from (relative to the executable). The game's own
 * come from its game/art.def; the icons have fixed names; the dot has no
 * file (NULL: it is made in code). */
static const char *const ART_PATHS[ART_COUNT] = {
#define GAME_ART(id, path) [ART_##id] = (path),
#define GAME_ART_STREAMED(id, path, path_hires) [ART_##id] = (path),
#include "game/art.def"
#undef GAME_ART
#undef GAME_ART_STREAMED
    [ART_ICON_KILL]   = "assets/sprites/icon_kill.png",
    [ART_ICON_WAVE]   = "assets/sprites/icon_wave.png",
    [ART_ICON_SKILL]  = "assets/sprites/icon_skill.png",
    [ART_ICON_SCORE]  = "assets/sprites/icon_score.png",
    [ART_ICON_HARD]   = "assets/sprites/icon_hard.png",
    [ART_ICON_BOSS]   = "assets/sprites/icon_boss.png",
    [ART_ICON_POWER]  = "assets/sprites/icon_power.png",
    [ART_ICON_BONUS]  = "assets/sprites/icon_bonus.png",
    [ART_ICON_COSMOS] = "assets/sprites/icon_cosmos.png",
    [ART_ICON_SHIP]   = "assets/sprites/icon_ship.png",
};

/* True if the file 'relative' (to the executable) is there. Asked before
 * loading, so a game with no art does not log a line for every image it
 * could have. */
static bool file_exists(const char *relative)
{
    char full[1024];
    return asset_path(full, sizeof full, relative) && SDL_GetPathInfo(full, NULL);
}

/* The streamed images' 4K files (NULL for everything else). The extra
 * element keeps the array from being empty in a game that streams nothing:
 * C does not allow an array of no elements. */
static const char *const ART_PATHS_HIRES[ART_COUNT + 1] = {
#define GAME_ART(id, path)
#define GAME_ART_STREAMED(id, path, path_hires) [ART_##id] = (path_hires),
/* NOLINTNEXTLINE(readability-duplicate-include): on purpose, the same list read a second way */
#include "game/art.def"
#undef GAME_ART
#undef GAME_ART_STREAMED
    [ART_COUNT] = NULL,
};

bool art_is_streamed(ArtId id)
{
    /* (Through two variables: in a game that streams nothing the two ends
     * are the same number, and a compiler told so in one expression warns
     * that it can never be true.) */
    static const int first = ART_STREAMED_FIRST, end = ART_COUNT;
    return (int)id >= first && (int)id < end;
}

/* The file of streamed image 'id': its 4K one if asked, else its usual one. */
static const char *streamed_path(ArtId id, bool hires)
{
    return hires && ART_PATHS_HIRES[id] != NULL ? ART_PATHS_HIRES[id] : ART_PATHS[id];
}

/* The soft dot: a 64x64 white disc whose alpha falls off smoothly from the
 * centre (a Gaussian-like curve), premultiplied. Drawn small it's a round
 * mote at any resolution; stretched it's a streak. */
static void make_dot(Texture *out, SDL_GPUDevice *gpu)
{
    enum { N = 64 };
    /* SDL_malloc: the pixels live only until they're on the GPU, and
     * texture_pixels_free gives them back. This runs once at start-up,
     * never in the game loop (the house rule: no malloc in the loop). */
    TexturePixels px = { .pixels = SDL_malloc(N * N * 4), .width = N, .height = N };
    if (px.pixels == NULL) return;
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N; x++) {
            float dx = ((float)x + 0.5f) / (float)N * 2.0f - 1.0f, dy = ((float)y + 0.5f) / (float)N * 2.0f - 1.0f;
            float d2 = dx * dx + dy * dy;                       /* 0 centre .. 1 edge */
            float a  = d2 >= 1.0f ? 0.0f : SDL_expf(-d2 * 5.0f) * (1.0f - d2);
            Uint8 v  = (Uint8)(a * 255.0f + 0.5f);
            Uint8 *p = &px.pixels[(y * N + x) * 4];
            p[0] = p[1] = p[2] = p[3] = v;                      /* premultiplied white */
        }
    }
    texture_upload(out, gpu, &px);
    texture_pixels_free(&px);
}


#define ARRIVE_FADE_NS 500000000ull   /* half a second */

float art_fade_in(const Art *art, ArtId id)
{
    if (art == NULL || !art_is_streamed(id)) return 1.0f;
    Uint64 age = SDL_GetTicksNS() - art->loaded_at[id];
    return age >= ARRIVE_FADE_NS ? 1.0f : (float)age / (float)ARRIVE_FADE_NS;
}

/* --- the streaming thread -------------------------------------------------- */

/* Step 1 of art_stream (called with the lock held): the worker finished a
 * decode. Upload it if it's still wanted at the size we want now (asked
 * for 4K but only the 1080p file exists: fine; a 4K image after switching
 * down to 1080p is not: too much memory). */
static void take_finished_decode(Art *art, SDL_GPUDevice *gpu, const bool *wanted, bool hires)
{
    ArtStream *s = &art->stream;
    if (s->done < 0) return;
    int id = s->done;
    bool right_size = (s->done_requested == hires) && (s->done_hires == hires || hires);
    if (!s->done_ok) {
        /* Neither file decodes: stop asking for it (only if it was asked
         * for at the size we want now). */
        if (s->done_requested == hires) art->failed[id] = true;
    } else if (wanted[id] && right_size) {
        /* Upload into a NEW texture first and only then swap it in: if the
         * upload fails the old image stays, and 'failed' stops the worker
         * decoding it again and again. */
        Texture fresh;
        if (texture_upload(&fresh, gpu, &s->done_pixels)) {
            bool had = art->textures[id].gpu_texture != NULL;
            texture_release(&art->textures[id], gpu);   /* the old size, if any (released only now) */
            art->textures[id] = fresh;                 /* a struct copy: the slot now owns the GPU object */
            art->loaded_hires[id] = hires;             /* "the right size", even if it fell back */
            if (!had) art->loaded_at[id] = SDL_GetTicksNS();   /* a swap in place doesn't fade in again */
        } else {
            art->failed[id] = true;
        }
    }
    texture_pixels_free(&s->done_pixels);
    s->done = -1;
    SDL_SignalCondition(s->wake);   /* it may be waiting to hand over the next */
}

/* Decodes streamed image 'id' into *px (its 4K file if asked and present,
 * else its usual one). '*hires' says which it was. Runs on the worker. */
static bool decode_streamed(ArtId id, bool *hires, TexturePixels *px)
{
    if (*hires && texture_decode(px, streamed_path(id, true))) return true;
    *hires = false;   /* no 4K file: the usual one will do */
    return texture_decode(px, streamed_path(id, false));
}

/* The worker thread. It waits for a job, decodes it WITHOUT the lock held
 * (decoding is the slow part; the main thread must never wait for it), then
 * hands the pixels over. 'data' is the Art (passed through SDL_CreateThread). */
static int SDLCALL stream_thread(void *data)
{
    Art *art = data;
    ArtStream *s = &art->stream;
    SDL_LockMutex(s->lock);
    for (;;) {
        while (!s->quit && (s->job < 0 || s->done >= 0)) {
            SDL_WaitCondition(s->wake, s->lock);   /* unlocks while asleep, relocks on waking */
        }
        if (s->quit) break;
        int  id    = s->job;
        bool hires = s->job_hires;
        s->job_hires_taken = hires;
        s->job  = -1;
        s->busy = true;
        SDL_UnlockMutex(s->lock);

        TexturePixels px = { 0 };
        bool ok = decode_streamed((ArtId)id, &hires, &px);

        SDL_LockMutex(s->lock);
        s->busy = false;
        /* Hand the result back, success or not: a failure must be recorded
         * too, or the main thread would ask for the same file forever. */
        s->done           = id;
        s->done_hires     = hires;
        s->done_requested = s->job_hires_taken;
        s->done_ok        = ok;
        s->done_pixels    = ok ? px : (TexturePixels){ 0 };   /* ownership passes to the main thread */
    }
    SDL_UnlockMutex(s->lock);
    return 0;
}

void art_load(Art *art, SDL_GPUDevice *gpu)
{
    SDL_memset(art, 0, sizeof *art);   /* 'sizeof *art': the size of the Art it points at, not of the pointer */
    art->sprites_enabled    = true;
    art->background_enabled = true;
    art->stream.job  = -1;
    art->stream.done = -1;
    int listed = 0;
    for (int i = 0; i < ART_COUNT; i++) {
        if (ART_PATHS[i] == NULL || art_is_streamed((ArtId)i)) continue;
        listed++;
        if (file_exists(ART_PATHS[i]) && texture_load(&art->textures[i], gpu, ART_PATHS[i])) art->loaded++;
    }
    SDL_Log("Art: %d of %d images found (the rest are drawn as vectors)", art->loaded, listed);
    make_dot(&art->textures[ART_DOT], gpu);
    if ((int)ART_STREAMED_FIRST == (int)ART_COUNT) return;   /* nothing is streamed in this game: no thread */
    ArtStream *s = &art->stream;
    s->lock = SDL_CreateMutex();
    s->wake = SDL_CreateCondition();
    if (s->lock != NULL && s->wake != NULL) s->thread = SDL_CreateThread(stream_thread, "art stream", art);
    if (s->thread == NULL) SDL_Log("Streaming thread not started: %s (streamed images load on the main thread)", SDL_GetError());
}

void art_set_sprites_hires(Art *art, SDL_GPUDevice *gpu, bool hires)
{
    if (art == NULL || gpu == NULL || art->sprites_hires == hires) return;
    art->sprites_hires = hires;
    for (int i = 0; i < ART_COUNT; i++) {
        const char *path = ART_PATHS[i];
        if (art_is_streamed((ArtId)i) || path == NULL || art->textures[i].gpu_texture == NULL) continue;
        /* "assets/sprites/walker.png" -> "assets/sprites/4k/walker.png". */
        char big[160];
        const char *file = SDL_strrchr(path, '/');
        if (file == NULL) continue;
        SDL_snprintf(big, sizeof big, "%.*s/4k%s", (int)(file - path), path, file);
        Texture fresh;
        if (hires && !file_exists(big)) continue;                        /* no 4K file: keep what is there */
        if (!texture_load(&fresh, gpu, hires ? big : path)) continue;
        fresh.width  = art->textures[i].width;    /* drawn at the 1080p size: sharper, not bigger */
        fresh.height = art->textures[i].height;
        texture_release(&art->textures[i], gpu);
        art->textures[i] = fresh;
    }
}

/* No thread: load the first missing wanted image right here (a hitch, but it works). */
static void stream_without_thread(Art *art, SDL_GPUDevice *gpu, const ArtId *want, int count, bool hires)
{
    for (int i = 0; i < count; i++) {
        ArtId id = want[i];
        if (!art_is_streamed(id) || art->failed[id]) continue;
        if (art->textures[id].gpu_texture != NULL && art->loaded_hires[id] == hires) continue;
        TexturePixels px = { 0 };
        bool got_hires = hires;
        texture_release(&art->textures[id], gpu);
        if (!decode_streamed(id, &got_hires, &px) || !texture_upload(&art->textures[id], gpu, &px)) art->failed[id] = true;
        texture_pixels_free(&px);
        art->loaded_hires[id] = hires;
        art->loaded_at[id] = SDL_GetTicksNS();
        return;
    }
}

void art_stream(Art *art, SDL_GPUDevice *gpu, const ArtId *want, int count, bool hires)
{
    if (art == NULL || gpu == NULL) return;
    ArtStream *s = &art->stream;
    bool wanted[ART_COUNT] = { false };
    for (int i = 0; i < count; i++) {
        if (art_is_streamed(want[i])) wanted[want[i]] = true;
    }
    /* The resolution changed: each image is swapped for the new size as it
     * arrives (the old one stays on screen until then), and files that
     * failed get another chance. */
    if (hires != art->hires) {
        art->hires = hires;
        SDL_memset(art->failed, 0, sizeof art->failed);
    }
    /* Release the ones nobody needs (SDL_ReleaseGPUTexture waits until the
     * GPU is done with it, so this is safe mid-flight). */
    for (int i = ART_STREAMED_FIRST; i < ART_COUNT; i++) {
        if (!wanted[i] && art->textures[i].gpu_texture != NULL) texture_release(&art->textures[i], gpu);
    }
    if (s->thread == NULL) {
        stream_without_thread(art, gpu, want, count, hires);
        return;
    }
    SDL_LockMutex(s->lock);
    take_finished_decode(art, gpu, wanted, hires);
    /* Nothing in progress: ask for the first wanted one that's missing (in
     * the caller's order, so the most urgent comes first). */
    if (s->job < 0 && !s->busy && s->done < 0) {
        for (int i = 0; i < count; i++) {
            ArtId id = want[i];
            if (!art_is_streamed(id) || art->failed[id]) continue;
            if (art->textures[id].gpu_texture == NULL || art->loaded_hires[id] != hires) {
                s->job = (int)id;
                s->job_hires = hires;
                SDL_SignalCondition(s->wake);
                break;
            }
        }
    }
    SDL_UnlockMutex(s->lock);
}

void art_release(Art *art, SDL_GPUDevice *gpu)
{
    ArtStream *s = &art->stream;
    if (s->thread != NULL) {
        SDL_LockMutex(s->lock);
        s->quit = true;
        SDL_SignalCondition(s->wake);
        SDL_UnlockMutex(s->lock);
        SDL_WaitThread(s->thread, NULL);   /* it finishes its current decode, then exits */
        s->thread = NULL;
    }
    texture_pixels_free(&s->done_pixels);  /* a decode nobody collected */
    if (s->wake != NULL) SDL_DestroyCondition(s->wake);
    if (s->lock != NULL) SDL_DestroyMutex(s->lock);
    s->wake = NULL;
    s->lock = NULL;
    for (int i = 0; i < ART_COUNT; i++) {
        texture_release(&art->textures[i], gpu);   /* safe on an empty one */
    }
}

const Texture *art_get(const Art *art, ArtId id)
{
    if (art == NULL || id < 0 || id >= ART_COUNT) return NULL;
    /* GRAPHICS = VECTORS switches the sprites off; the streamed images
     * (backdrops) have their own setting (BACKGROUND). */
    const bool enabled = art_is_streamed(id) ? art->background_enabled : art->sprites_enabled;
    const Texture *t = &art->textures[id];
    return (enabled && t->gpu_texture != NULL) ? t : NULL;
}

const Texture *art_dot(const Art *art)
{
    if (art == NULL || art->textures[ART_DOT].gpu_texture == NULL) return NULL;
    return &art->textures[ART_DOT];
}

const char *art_path(ArtId id)
{
    return (id >= 0 && id < ART_COUNT) ? ART_PATHS[id] : NULL;
}

int art_strip_frame(float time, int frames, float fps, bool loop)
{
    if (frames <= 1 || fps <= 0.0f || time <= 0.0f) return 0;
    const int index = (int)(time * fps);          /* frames gone by since the start (the cast drops the fraction) */
    return loop ? index % frames : SDL_min(index, frames - 1);
}

void art_strip_draw(Renderer *r, const Texture *tex, int frames, int frame, Vec2 center, float w, float h, Color tint)
{
    if (tex == NULL || tex->gpu_texture == NULL || frames <= 0) return;
    frame = SDL_clamp(frame, 0, frames - 1);
    /* Texture coordinates run 0..1 across the WHOLE image: frame k is the
     * slice from k / frames to (k + 1) / frames. */
    const float u0 = (float)frame / (float)frames, u1 = (float)(frame + 1) / (float)frames;
    renderer_sprite_region(r, tex, center, w, h, u0, 0.0f, u1, 1.0f, tint);
}

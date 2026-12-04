/* =============================================================================
 * render/art.h: a game's images, by name, each with a vector fallback
 *
 * A game lists its images in ONE file, game/art.def (part of its manifest):
 *
 *     GAME_ART(WALKER, "assets/sprites/walker.png")   -> the id ART_WALKER
 *
 * and draws a thing as in the Example below.
 *
 * Example (from sample/game/world_draw.c):
 *     const Texture *tex = art_get(art, ART_POD);
 *     if (tex != NULL) {
 *         renderer_sprite(r, tex, pos, tune.pod_size, tune.pod_size, 0.0f, (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
 *     } else {
 *         neon_poly(r, shape, 4, pos, tune.vector_line_width, color_scale(POD_COLOR, pulse));   // its vector shape
 *     }
 *
 * art_get returns NULL when the file is not there, or when the player set
 * GRAPHICS to VECTOR, so EVERYTHING HAS A VECTOR SHAPE and a game runs with
 * no image files at all. That is how the engine and its example games ship;
 * a game adds pictures one at a time while it is being built, by dropping a
 * PNG at the listed path. The files are found next to the executable (the
 * build copies the game's assets/ folders there).
 *
 * Besides the game's own, every game has ten ACHIEVEMENT ICONS (optional
 * files assets/sprites/icon_<name>.png) and the soft DOT, made in code, that
 * particles and glows use.
 *
 * An image may be a STRIP of animation frames side by side: see art_strip.
 *
 * BIG images (backdrops, video atlases) can be STREAMED instead of loaded at
 * start-up: list one as
 *
 *     GAME_ART_STREAMED(FOREST_FAR, "assets/backgrounds/forest.png", "assets/backgrounds/4k/forest.jpg")
 *
 * (its file, and its 4K file or the same path again). Only the ones the
 * game says it wants now are kept on the GPU (see art_stream): a WORKER
 * THREAD decodes one file at a time, the main thread uploads it between
 * frames, and until it is there art_get returns NULL and that layer simply
 * is not drawn; when it arrives it fades in (art_fade_in).
 *
 * SPRITES may have 4K versions beside them in a 4k/ folder
 * (assets/sprites/4k/walker.png): art_set_sprites_hires swaps them in when
 * the scene is drawn bigger than 1080p.
 *
 * Ownership: the App owns the Art struct (embedded) and so every GPU texture
 * in it; art_release() must run before the GPU device is destroyed. A game
 * only BORROWS the Art through a const pointer while drawing, and may be
 * given NULL (the headless tests do): art_get then returns NULL.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/renderer.h"
#include "render/texture.h"

/* Every image's id: an index into Art.textures. Built from game/art.def
 * with the X-MACRO pattern: the list is #included twice with GAME_ART and
 * GAME_ART_STREAMED defined differently each time, so each pass picks the
 * lines it wants. ART_COUNT, last, is how many ids there are. */
typedef enum ArtId {
    /* The game's own images: each GAME_ART line of game/art.def becomes one id here. */
#define GAME_ART(id, path) ART_##id,
#define GAME_ART_STREAMED(id, path, path_hires)   /* (these come last: below) */
#include "game/art.def"
#undef GAME_ART
#undef GAME_ART_STREAMED
    /* Achievement icons, one per AchIcon, IN AchIcon ORDER: the achievements
     * screen finds one as ART_ICON_KILL + icon. */
    ART_ICON_KILL, ART_ICON_WAVE, ART_ICON_SKILL, ART_ICON_SCORE, ART_ICON_HARD,
    ART_ICON_BOSS, ART_ICON_POWER, ART_ICON_BONUS, ART_ICON_COSMOS, ART_ICON_SHIP,
    /* A soft round dot made in code (motes, sparks): not a file, and drawn
     * even with GRAPHICS = VECTOR. */
    ART_DOT,
    /* The STREAMED images, last and together: every id from here to
     * ART_COUNT is one (art_is_streamed). 'ART_STREAMED_FIRST' and the name
     * after it are the same number: an enum may give one number two names,
     * and the next id carries on from it. */
    ART_STREAMED_FIRST,
    ART_STREAMED_BEFORE_ = ART_STREAMED_FIRST - 1,
#define GAME_ART(id, path)
#define GAME_ART_STREAMED(id, path, path_hires) ART_##id,
#include "game/art.def"
#undef GAME_ART
#undef GAME_ART_STREAMED
    ART_COUNT
} ArtId;

/* What the worker thread and the main thread share. Every access to 'job'
 * and 'done' happens with 'lock' held (a MUTEX: only one thread at a time
 * can hold it), and the thread sleeps on 'wake' (a CONDITION variable)
 * until there is work, so it uses no CPU while idle. */
typedef struct ArtStream {
    SDL_Thread    *thread;      /* OWNED: joined in art_release; NULL = no thread (nothing streamed, or it could not start) */
    SDL_Mutex     *lock;        /* OWNED */
    SDL_Condition *wake;        /* OWNED */
    bool           quit;        /* main -> thread: stop (under lock) */
    int            job;         /* main -> thread: the ArtId to decode, or -1 */
    bool           job_hires;   /*   ...its 4K file? */
    bool           busy;        /* the thread is decoding right now */
    bool           job_hires_taken; /* the thread's copy of job_hires while it works */
    int            done;        /* thread -> main: the ArtId decoded, or -1 */
    bool           done_hires;  /*   ...which file it came from (a 4K request may fall back to 1080p) */
    bool           done_requested;  /*   ...and whether 4K had been asked for */
    bool           done_ok;     /*   ...false: neither file could be decoded */
    TexturePixels  done_pixels; /* OWNED until uploaded or dropped */
} ArtStream;

/* All of a game's images and their state. Embedded in the App, which owns
 * it (and every GPU texture in it) from art_load to art_release; the arrays
 * are indexed by ArtId, so they need no allocation. */
typedef struct Art {
    Texture textures[ART_COUNT];   /* OWNED GPU textures; empty if not loaded */
    bool    sprites_enabled;       /* false: draw everything as vectors (Settings > Graphics) */
    bool    background_enabled;    /* false: no backdrop images (the streamed ones) */
    int     loaded;                /* how many image files were found at start-up */
    bool    sprites_hires;         /* the sprites loaded are the 4K ones (art_set_sprites_hires) */
    bool    hires;                 /* streamed images come from their 4K files */
    bool    loaded_hires[ART_COUNT];   /* which file each streamed image came from */
    Uint64  loaded_at[ART_COUNT];      /* when each streamed image arrived (SDL_GetTicksNS): it fades in */
    bool    failed[ART_COUNT];         /* streamed files that could not be decoded: not asked for again */
    ArtStream stream;
} Art;

/* Loads every listed image that exists (a missing one is simply not there:
 * one log line says how many were found), makes the dot, and starts the
 * streaming thread if the game lists streamed images. */
void art_load(Art *art, SDL_GPUDevice *gpu);

/* Call once per frame on the main thread. 'want' lists the streamed images
 * needed now or soon, most urgent first ('count' entries; the others are
 * released); 'hires' picks the 4K files. Uploads a finished decode and asks
 * the thread for the next missing image. */
void art_stream(Art *art, SDL_GPUDevice *gpu, const ArtId *want, int count, bool hires);

/* How far a streamed image has faded in since it arrived, 0..1 (1 for
 * everything that is not streamed). */
float art_fade_in(const Art *art, ArtId id);

/* True for the streamed ids. */
bool art_is_streamed(ArtId id);

/* Switches the (not streamed) sprites between their files and the 4K ones
 * in a 4k/ folder beside them, to match the size the scene is drawn at.
 * Does nothing if 'hires' is already what is loaded; a sprite with no 4K
 * file keeps the one it has. The sprites keep their width / height, so
 * everything is drawn the same size, only sharper. Main thread; a short
 * hitch on the switch. */
void art_set_sprites_hires(Art *art, SDL_GPUDevice *gpu, bool hires);

/* Releases all textures. Safe on a partly loaded or zeroed Art. */
void art_release(Art *art, SDL_GPUDevice *gpu);

/* The texture for 'id', or NULL when the caller should draw its vector
 * shape (no file, not streamed in yet, switched off in the settings, or
 * 'art' is NULL). */
const Texture *art_get(const Art *art, ArtId id);

/* The soft dot (never NULL once art_load has run), or NULL for a NULL art. */
const Texture *art_dot(const Art *art);

/* The path art_load reads 'id' from ("assets/sprites/walker.png"), or NULL
 * for the dot and for an id out of range. For tools and tests. */
const char *art_path(ArtId id);

/* ---- Animation strips --------------------------------------------------------
 * An animated sprite is ONE image with its frames side by side, all the same
 * size, the first on the left. */

/* Which frame shows 'time' seconds into an animation of 'frames' frames
 * played at 'fps' frames a second: it comes round again if 'loop', else it
 * stops on the last frame. A pure function: the same time, the same frame. */
int art_strip_frame(float time, int frames, float fps, bool loop);

/* Draws frame 'frame' (0 = the leftmost) of a strip of 'frames' frames,
 * centred on 'center', 'w' x 'h' units, multiplied by 'tint'. Does nothing
 * if 'tex' is NULL or not loaded. */
void art_strip_draw(Renderer *r, const Texture *tex, int frames, int frame, Vec2 center, float w, float h, Color tint);

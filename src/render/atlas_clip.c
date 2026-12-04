/* =============================================================================
 * render/atlas_clip.c: video clips from frame atlases (see atlas_clip.h)
 * ============================================================================= */

#include "render/atlas_clip.h"

#include <SDL3/SDL.h>
#include "core/paths.h"

bool atlas_clip_parse(AtlasClip *out, const char *text)
{
    SDL_memset(out, 0, sizeof *out);
    int v[6] = { 0 };
    const char *p = text;
    for (int i = 0; i < 6; i++) {
        char *end = NULL;
        const long n = SDL_strtol(p, &end, 10);   /* 'end' is where the number stopped */
        if (end == p || n <= 0 || n > 8192) return false;   /* (small enough that cols * frame_w can not overflow an int) */
        v[i] = (int)n;
        p = end;
    }
    if (v[2] > v[0] * v[1]) return false;   /* more frames than cells */
    *out = (AtlasClip){ v[0], v[1], v[2], v[3], v[4], v[5] };
    return true;
}

bool atlas_clip_load(AtlasClip *out, const char *rel_path)
{
    SDL_memset(out, 0, sizeof *out);
    char full[1024];
    if (!asset_path(full, sizeof full, rel_path)) return false;
    char *text = SDL_LoadFile(full, NULL);   /* OWNED: freed below */
    if (text == NULL) return false;          /* the clip simply isn't there */
    const bool ok = atlas_clip_parse(out, text);
    if (!ok) SDL_Log("Atlas clip %s: bad grid file, not used", rel_path);
    SDL_free(text);
    return ok;
}

float atlas_clip_length(const AtlasClip *clip)
{
    return clip->fps > 0 ? (float)clip->frames / (float)clip->fps : 0.0f;
}

int atlas_clip_frame_at(const AtlasClip *clip, float seconds, bool loop, float *blend)
{
    *blend = 0.0f;
    if (clip->frames <= 0 || clip->fps <= 0) return 0;
    float pos = SDL_max(seconds, 0.0f) * (float)clip->fps;   /* frames in, with a fraction */
    if (loop) {
        pos = SDL_fmodf(pos, (float)clip->frames);
        const int i = (int)pos;
        *blend = pos - (float)i;
        return SDL_min(i, clip->frames - 1);
    }
    if (pos >= (float)(clip->frames - 1)) return clip->frames - 1;   /* held on the last frame */
    const int i = (int)pos;
    *blend = pos - (float)i;
    return i;
}

void atlas_clip_cell_uv(const AtlasClip *clip, int frame, float *u0, float *v0, float *u1, float *v1)
{
    /* An unloaded (or broken) clip has no cells: an empty rectangle, and no
     * division by its zero sizes. */
    if (clip->cols <= 0 || clip->rows <= 0 || clip->frame_w <= 0 || clip->frame_h <= 0) {
        *u0 = *v0 = *u1 = *v1 = 0.0f;
        return;
    }
    /* A frame outside the clip is clamped to its first or last (a negative
     * frame would give a negative column through '%'). */
    frame = SDL_clamp(frame, 0, SDL_max(clip->frames, 1) - 1);
    const float aw = (float)(clip->cols * clip->frame_w), ah = (float)(clip->rows * clip->frame_h);
    const int col = frame % clip->cols, row = frame / clip->cols;   /* whole-number cell position */
    *u0 = ((float)(col * clip->frame_w) + 0.5f) / aw;
    *v0 = ((float)(row * clip->frame_h) + 0.5f) / ah;
    *u1 = ((float)((col + 1) * clip->frame_w) - 0.5f) / aw;
    *v1 = ((float)((row + 1) * clip->frame_h) - 0.5f) / ah;
}

void atlas_clip_draw_cell(Renderer *r, const Texture *tex, const AtlasClip *clip, int frame, Vec2 centre, float w, float h, Color tint)
{
    if (clip->cols <= 0 || clip->rows <= 0) return;
    float u0, v0, u1, v1;
    atlas_clip_cell_uv(clip, frame, &u0, &v0, &u1, &v1);
    renderer_sprite_region(r, tex, centre, w, h, u0, v0, u1, v1, tint);
}

void atlas_clip_draw(Renderer *r, const Texture *tex, const AtlasClip *clip, float seconds, bool loop, Vec2 centre, float w, float h, Color tint)
{
    if (tex == NULL || clip->frames <= 0) return;
    float blend;
    const int frame = atlas_clip_frame_at(clip, seconds, loop, &blend);
    const int next = (frame + 1) % clip->frames;
    /* This frame at full strength, the next one over it by 'blend': a
     * crossfade (premultiplied colours: scaling alpha scales the whole colour). */
    atlas_clip_draw_cell(r, tex, clip, frame, centre, w, h, tint);
    if (blend > 0.0f) {
        tint.a *= blend;   /* 'tint' is a copy (passed by value): the caller's is unchanged */
        atlas_clip_draw_cell(r, tex, clip, next, centre, w, h, tint);
    }
}

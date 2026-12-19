/* =============================================================================
 * core/host_settings.c: a host's options, as text and in force (see host_settings.h)
 *
 * Three parts:
 *   THE TEXT    write and parse: the struct as "key = value" lines, through
 *               systems/kvfile.h (the parser calls on_entry once a line);
 *   THE FILE    load and save in the program's own folder;
 *   IN FORCE    the window (host.h), the renderer, the mixer and the interface.
 * ============================================================================= */

#include "core/host_settings.h"

#include <SDL3/SDL.h>
#include "systems/kvfile.h"   /* kv_parse, kv_appendf, kv_write_file, kv_pref_path_in */
#include "ui/ui.h"            /* ui_set_access */

static const char FILE_NAME[] = "settings.cfg";

/* The words of the file for the HostVsync and HostQuality values, in the
 * enums' order (the index IS the value). */
static const char *const VSYNC_KEYS[HOST_VSYNC_COUNT] = { "on", "off", "mailbox" };
static const char *const QUALITY_KEYS[HOST_QUALITY_COUNT] = { "low", "medium", "high", "ultra" };

const char *host_vsync_key(int vsync)
{
    return vsync >= 0 && vsync < HOST_VSYNC_COUNT ? VSYNC_KEYS[vsync] : NULL;
}

const char *host_quality_key(int quality)
{
    return quality >= 0 && quality < HOST_QUALITY_COUNT ? QUALITY_KEYS[quality] : NULL;
}

void host_settings_default(HostSettings *s)
{
    /* A compound literal: every field not named is zero (false, 0). */
    *s = (HostSettings){ .vsync = HOST_VSYNC_ON, .bloom = true, .quality = HOST_QUALITY_HIGH, .narration = true,
                         .volume_master = 80, .volume_voice = 100, .volume_sounds = 70, .volume_music = 60 };
}

float host_settings_gain(int percent)
{
    const float share = (float)SDL_clamp(percent, 0, 100) / 100.0f;
    return share * share;
}

/* ---- The text ------------------------------------------------------------------ */

size_t host_settings_write(const HostSettings *s, char *out, size_t size)
{
    size_t used = 0;
    const char *vsync = host_vsync_key(s->vsync);
    const char *quality = host_quality_key(s->quality);
    /* Each kv_appendf adds one piece; && stops at the first that does not fit. */
    const bool ok =
        kv_appendf(out, size, &used, "# PerDia host settings: \"key = value\"; a key not known is ignored\n") &&
        kv_appendf(out, size, &used, "fullscreen = %d\n", s->fullscreen ? 1 : 0) &&
        kv_appendf(out, size, &used, "vsync = %s\n", vsync != NULL ? vsync : VSYNC_KEYS[HOST_VSYNC_ON]) &&
        kv_appendf(out, size, &used, "display = %d\n", SDL_max(s->display, 0)) &&
        kv_appendf(out, size, &used, "cap_1080 = %d\n", s->cap_1080 ? 1 : 0) &&
        kv_appendf(out, size, &used, "bloom = %d\n", s->bloom ? 1 : 0) &&
        kv_appendf(out, size, &used, "quality = %s\n", quality != NULL ? quality : QUALITY_KEYS[HOST_QUALITY_HIGH]) &&
        kv_appendf(out, size, &used, "large_text = %d\n", s->large_text ? 1 : 0) &&
        kv_appendf(out, size, &used, "reduce_flashing = %d\n", s->reduce_flashing ? 1 : 0) &&
        kv_appendf(out, size, &used, "volume_master = %d\n", SDL_clamp(s->volume_master, 0, 100)) &&
        kv_appendf(out, size, &used, "volume_voice = %d\n", SDL_clamp(s->volume_voice, 0, 100)) &&
        kv_appendf(out, size, &used, "volume_sounds = %d\n", SDL_clamp(s->volume_sounds, 0, 100)) &&
        kv_appendf(out, size, &used, "volume_music = %d\n", SDL_clamp(s->volume_music, 0, 100)) &&
        kv_appendf(out, size, &used, "narration = %d\n", s->narration ? 1 : 0);
    if (!ok) {
        if (size > 0) out[0] = '\0';   /* never half a file */
        return 0;
    }
    return used;
}

/* What the parser carries from line to line: the settings being filled and
 * how many values it refused. */
typedef struct ParseCtx {
    HostSettings *s;
    int           refused;
} ParseCtx;

/* A yes/no: 1 / 0, true / false, yes / no, on / off. False when it is none. */
static bool parse_bool(const char *text, bool *out)
{
    if (SDL_strcasecmp(text, "1") == 0 || SDL_strcasecmp(text, "true") == 0 || SDL_strcasecmp(text, "yes") == 0 ||
        SDL_strcasecmp(text, "on") == 0) {
        *out = true;
        return true;
    }
    if (SDL_strcasecmp(text, "0") == 0 || SDL_strcasecmp(text, "false") == 0 || SDL_strcasecmp(text, "no") == 0 ||
        SDL_strcasecmp(text, "off") == 0) {
        *out = false;
        return true;
    }
    return false;
}

/* One of 'count' words (any case), or its number 0 .. count - 1. */
static bool parse_word(const char *text, const char *const *words, int count, int *out)
{
    for (int i = 0; i < count; i++) {
        if (SDL_strcasecmp(text, words[i]) == 0) {
            *out = i;
            return true;
        }
    }
    long n = 0;
    if (!kv_parse_int(text, &n) || n < 0 || n >= count) return false;
    *out = (int)n;
    return true;
}

/* The yes/no settings, by key: their place in the struct (offsetof, the
 * byte from the struct's start), so one loop reads them all. */
static const struct { const char *key; size_t offset; } BOOLS[] = {
    { "fullscreen", offsetof(HostSettings, fullscreen) },
    { "cap_1080", offsetof(HostSettings, cap_1080) },
    { "bloom", offsetof(HostSettings, bloom) },
    { "large_text", offsetof(HostSettings, large_text) },
    { "reduce_flashing", offsetof(HostSettings, reduce_flashing) },
    { "narration", offsetof(HostSettings, narration) },
};
enum { BOOL_COUNT = sizeof BOOLS / sizeof BOOLS[0] };

/* The volumes, the same way: whole numbers 0 .. 100. */
static const struct { const char *key; size_t offset; } VOLUMES[] = {
    { "volume_master", offsetof(HostSettings, volume_master) },
    { "volume_voice", offsetof(HostSettings, volume_voice) },
    { "volume_sounds", offsetof(HostSettings, volume_sounds) },
    { "volume_music", offsetof(HostSettings, volume_music) },
};
enum { VOLUME_COUNT = sizeof VOLUMES / sizeof VOLUMES[0] };

/* kv_parse's callback: one "key = value" line. 'key' and 'value' live only
 * during the call; nothing of them is kept but the value read. */
static void on_entry(void *ctx, const char *section, const char *key, const char *value)
{
    (void)section;   /* the file has none */
    ParseCtx *p = ctx;
    for (int i = 0; i < BOOL_COUNT; i++) {
        if (SDL_strcmp(key, BOOLS[i].key) != 0) continue;
        /* The field's address: the struct's first byte plus its offset, as a bool. */
        bool *field = (bool *)((char *)p->s + BOOLS[i].offset);
        if (!parse_bool(value, field)) p->refused++;
        return;
    }
    for (int i = 0; i < VOLUME_COUNT; i++) {
        if (SDL_strcmp(key, VOLUMES[i].key) != 0) continue;
        long n = 0;
        if (kv_parse_int(value, &n) && n >= 0 && n <= 100) {
            *(int *)((char *)p->s + VOLUMES[i].offset) = (int)n;   /* the field's address, as an int */
        } else {
            p->refused++;
        }
        return;
    }
    bool ok = true;
    if (SDL_strcmp(key, "vsync") == 0) {
        ok = parse_word(value, VSYNC_KEYS, HOST_VSYNC_COUNT, &p->s->vsync);
    } else if (SDL_strcmp(key, "quality") == 0) {
        ok = parse_word(value, QUALITY_KEYS, HOST_QUALITY_COUNT, &p->s->quality);
    } else if (SDL_strcmp(key, "display") == 0) {
        long n = 0;
        ok = kv_parse_int(value, &n) && n >= 0 && n <= 64;   /* no desk has more monitors */
        if (ok) p->s->display = (int)n;
    }   /* any other key: a newer program's, ignored */
    if (!ok) p->refused++;
}

bool host_settings_parse(HostSettings *s, const char *text)
{
    ParseCtx p = { .s = s, .refused = 0 };
    const int damaged = kv_parse(text, on_entry, &p);
    return damaged == 0 && p.refused == 0;
}

/* ---- The file ------------------------------------------------------------------- */

bool host_settings_load(HostSettings *s, const char *org, const char *app)
{
    host_settings_default(s);
    char path[1024];
    if (!kv_pref_path_in(org, app, FILE_NAME, path, sizeof path)) return false;
    size_t len = 0;
    char *text = SDL_LoadFile(path, &len);   /* OWNED here, '\0'-terminated by SDL; freed below */
    if (text == NULL) return false;          /* no file yet: the defaults */
    if (!host_settings_parse(s, text)) SDL_Log("host settings: %s has lines or values not understood (kept as they were)", path);
    SDL_free(text);
    return true;
}

bool host_settings_save(const HostSettings *s, const char *org, const char *app)
{
    char path[1024];
    char text[HOST_SETTINGS_TEXT_MAX];
    const size_t len = host_settings_write(s, text, sizeof text);
    if (len == 0 || !kv_pref_path_in(org, app, FILE_NAME, path, sizeof path)) {
        SDL_Log("host settings: no place to save them");
        return false;
    }
    return kv_write_file(path, text, len);
}

/* ---- In force -------------------------------------------------------------------- */

void host_settings_desc(const HostSettings *s, HostDesc *desc)
{
    desc->display = SDL_max(s->display, 0);
    const bool unattended = desc->frames > 0 || desc->rec_path != NULL;
    desc->fullscreen = s->fullscreen && !unattended;
}

void host_settings_apply(Host *h, const HostSettings *s, struct Ui *ui)
{
    const bool unattended = h->desc.frames > 0;   /* never takes over the screen */
    if (!unattended && h->window != NULL) {
        /* The monitor first, so a window going fullscreen does so there. */
        host_set_display(h, s->display);
        if (s->fullscreen != h->fullscreen) host_set_fullscreen(h, s->fullscreen);
    }
    host_set_vsync(h, s->vsync);   /* a no-op with no window or no device */
    Renderer *r = &h->renderer;
    renderer_set_cap_1080(r, s->cap_1080);
    renderer_set_bloom(r, s->bloom);
    r->style.hud_large = s->large_text;
    r->style.reduce_flashing = s->reduce_flashing;   /* colour_aid is the App's: left as it is */
    /* The mixer (nothing when the host has none: an off HostAudio ignores both). */
    host_audio_set_volumes(&h->audio, host_settings_gain(s->volume_master), host_settings_gain(s->volume_voice),
                           host_settings_gain(s->volume_sounds), host_settings_gain(s->volume_music));
    host_audio_set_narration(&h->audio, s->narration);
    if (ui != NULL) ui_set_access(ui, s->large_text, s->reduce_flashing);
}

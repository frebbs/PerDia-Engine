/* =============================================================================
 * core/host_settings.h: a host's options (display, graphics, sound,
 * accessibility), kept in a file and put into force
 *
 * What a person expects to find under OPTIONS in any program that draws:
 * fullscreen, vsync, which monitor, the picture's resolution, the quality of
 * the lit 3D pass, bloom, the volumes and whether the program speaks, larger
 * words and fewer flashes. A HOST (a program
 * that is not an arcade game: core/host.h) gets them here, as ONE plain
 * struct with four kinds of function:
 *   host_settings_default            the engine's values;
 *   host_settings_write / _parse     the struct as "key = value" text and
 *                                    back (systems/kvfile.h's format), pure;
 *   host_settings_load / _save       that text in the program's own folder
 *                                    (SDL_GetPrefPath(org, app), or under
 *                                    PERDIA_SAVE_DIR), "settings.cfg";
 *   host_settings_apply              into force: the window, the swapchain,
 *                                    the renderer, the mixer and the
 *                                    interface.
 * The pages a person changes them on are ui/ui_settings.h; the quality is
 * turned into a lit scene's numbers by depth3_scene_quality
 * (render3d/depth3d.h). The arcade App keeps its own settings in its save
 * file (systems/save.h): this is the host's.
 *
 * THE FILE, written by host_settings_write (a person may edit it):
 *     # PerDia host settings: "key = value"; a key not known is ignored
 *     fullscreen = 0
 *     vsync = on            (on, off or mailbox)
 *     display = 0           (0 the desktop's choice; 1 the first monitor ...)
 *     cap_1080 = 0
 *     bloom = 1
 *     quality = high        (low, medium, high or ultra)
 *     large_text = 0
 *     reduce_flashing = 0
 *     volume_master = 80    (0 .. 100, a share of full volume)
 *     volume_voice = 100    (the narration)
 *     volume_sounds = 70    (sounds and live sources)
 *     volume_music = 60     (the music)
 *     narration = 1         (the program speaks its explanations)
 * A yes/no takes 1 or 0 (also true / false, yes / no, on / off). A key it
 * does not know is ignored (a newer program's file read by an older one); a
 * value it cannot read leaves that setting as it was; a key that is not in
 * the file keeps its default (an older program's file, written before the
 * sound settings, reads as before with the default volumes).
 *
 * WHEN TO APPLY. host_settings_apply compares with what the Host already
 * has (h->fullscreen, h->display, h->present) and changes only what
 * differs, so it may be called on every change. Call it from the host's
 * update (or before host_run), not from its draw: the present mode cannot
 * change while the swapchain holds a frame. In an UNATTENDED run
 * (HostDesc.frames > 0: a snapshot, a recording, a test) it leaves the
 * window alone (no fullscreen, no move): such a run never takes over the
 * screen. With no window or no device (a test) the window's part is
 * skipped and the rest still applies.
 *
 * Ownership: a HostSettings is a plain value (no pointers): copy it, save
 * it, compare it with memcmp. Every function only reads what it is handed
 * as const; the org and app strings are BORROWED for the call. This file
 * depends on no game: it is in the library 'perdia'.
 *
 * Example (from labs/game/lab_host_settings.c; a whole host's use is in
 * docs/guide/09-engine-work.md, "A host's options"):
 *     char text[HOST_SETTINGS_TEXT_MAX];
 *     const size_t used = host_settings_write(&s->settings, text, sizeof text);
 *     HostSettings back;
 *     host_settings_default(&back);
 *     const bool same = used > 0 && host_settings_parse(&back, text) &&
 *                       SDL_memcmp(&back, &s->settings, sizeof back) == 0;
 *
 *     // A host (docs/guide/09-engine-work.md has the whole of it):
 *     static HostSettings settings;
 *     host_settings_load(&settings, "my-org", "my-host");   // the defaults when there is no file yet
 *     host_settings_desc(&settings, &desc);                  // the monitor, fullscreen
 *     if (!host_init(&host, &desc)) return 1;
 *     host_settings_apply(&host, &settings, &ui);            // vsync, bloom, 1080p, the access options
 *     ...                                                    // in the update, on a page's change:
 *     host_settings_apply(h, &settings, &ui);
 *     host_settings_save(&settings, "my-org", "my-host");
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include "core/host.h"

struct Ui;   /* ui/ui.h: named here only, so this header does not pull the interface in */

/* The quality presets of the lit 3D pass (depth3_scene_quality says what
 * each changes). HIGH is the engine's own look, unchanged. */
typedef enum HostQuality {
    HOST_QUALITY_LOW,
    HOST_QUALITY_MEDIUM,
    HOST_QUALITY_HIGH,
    HOST_QUALITY_ULTRA,
    HOST_QUALITY_COUNT
} HostQuality;

/* The most bytes host_settings_write needs (with room to spare). */
enum { HOST_SETTINGS_TEXT_MAX = 512 };

/* A host's options. A value: zeroed is not the default (host_settings_default is). */
typedef struct HostSettings {
    bool fullscreen;        /* the window fills its monitor (borderless, the desktop's own mode) */
    int  vsync;             /* a HostVsync (core/host.h): HOST_VSYNC_ON, _OFF (IMMEDIATE, else MAILBOX), _MAILBOX */
    int  display;           /* the monitor: 0 the desktop's choice, N the Nth SDL lists (1 = the first) */
    bool cap_1080;          /* the scene drawn at most 1920 x 1080, scaled up (renderer_set_cap_1080) */
    bool bloom;             /* the glow round bright things (renderer_set_bloom) */
    int  quality;           /* a HostQuality: the lit 3D pass's preset (depth3_scene_quality) */
    bool large_text;        /* the interface and the HUD drawn bigger (RenderStyle.hud_large, ui_set_access) */
    bool reduce_flashing;   /* no strobing, softer flashes, a focus mark that holds still */
    bool narration;         /* the voice speaks (host_audio_set_narration); off: the words are shown only */
    int  volume_master;     /* 0 .. 100: everything (host_settings_gain turns it into the mixer's gain) */
    int  volume_voice;      /* 0 .. 100: the narration */
    int  volume_sounds;     /* 0 .. 100: sounds and live sources */
    int  volume_music;      /* 0 .. 100: the music */
} HostSettings;

/* Fills '*s' (out) with the defaults: windowed, vsync on, the desktop's
 * monitor, the window's own pixels, bloom on, HIGH, normal words, flashes
 * as drawn; narration on, the volumes 80, 100, 70 and 60 (master, voice,
 * sounds, music: the voice above the rest, the music beneath). Today's look of a host that sets nothing. */
void host_settings_default(HostSettings *s);

/* Writes '*s' as the file's text (THE FILE above) into 'out' of 'size'
 * bytes, '\0'-terminated. Returns the bytes written without the '\0', or 0
 * when it did not fit (HOST_SETTINGS_TEXT_MAX always does). Pure. */
size_t host_settings_write(const HostSettings *s, char *out, size_t size);

/* Reads the file's text into '*s': each key found sets its setting; a key
 * not in the text leaves the setting as '*s' had it (start from
 * host_settings_default). Unknown keys are ignored; a value that cannot be
 * read (not a number, out of range, an unknown word) leaves its setting
 * alone. True when every line was understood: false after a damaged line or
 * a refused value (the rest is still read). 'text' is only read. Pure. */
bool host_settings_parse(HostSettings *s, const char *text);

/* The defaults, then the file "settings.cfg" in the program's own folder
 * (kv_pref_path_in: SDL_GetPrefPath(org, app), or <PERDIA_SAVE_DIR>/org/app/)
 * read over them. True when the file was there and read (false: no file
 * yet, or no folder; '*s' holds the defaults and what could be read). */
bool host_settings_load(HostSettings *s, const char *org, const char *app);

/* Writes '*s' to that file: a temporary file renamed over the old one
 * (kv_write_file), so a crash never leaves half a file. False, logged, when
 * it could not be written. */
bool host_settings_save(const HostSettings *s, const char *org, const char *app);

/* Fills the fields of '*desc' that open the window as '*s' says: the
 * monitor (display) and, unless the run is unattended (desc->frames > 0 or
 * a recording), fullscreen. Call it after the run's own fields are set,
 * before host_init. Pure. */
void host_settings_desc(const HostSettings *s, HostDesc *desc);

/* Puts '*s' into force (WHEN TO APPLY above): fullscreen (host_set_fullscreen),
 * the present mode (host_set_vsync), the monitor (host_set_display), the
 * renderer's cap_1080 and bloom (renderer_set_cap_1080, renderer_set_bloom)
 * and its RenderStyle's hud_large and reduce_flashing, the mixer's volumes
 * and narration (host_audio_set_volumes with host_settings_gain of each,
 * host_audio_set_narration: nothing when h->audio is off) and, when 'ui' is
 * not NULL, ui_set_access(ui, large_text, reduce_flashing). The quality is not
 * the Host's: the host hands it to depth3_scene_quality each frame. */
void host_settings_apply(Host *h, const HostSettings *s, struct Ui *ui);

/* The mixer's gain for a volume setting of 'percent' (clamped to 0 .. 100):
 * its share SQUARED, 0..1. The ear hears loudness in ratios, so a straight
 * line would do nearly all its work in the bottom quarter of a slider; the
 * square makes 50 sound about half as loud. Pure. */
float host_settings_gain(int percent);

/* The words the file uses for a HostVsync and a HostQuality ("on", "off",
 * "mailbox"; "low", "medium", "high", "ultra"); NULL out of range. */
const char *host_vsync_key(int vsync);
const char *host_quality_key(int quality);

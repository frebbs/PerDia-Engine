/* =============================================================================
 * ui/ui_settings.h: ready-made option pages for a host's settings
 *
 * Four pages of ordinary pieces (ui/ui.h) on a HostSettings
 * (core/host_settings.h), for a host's options screen (ui/ui_screen.h):
 *   DISPLAY    FULLSCREEN (a toggle), VSYNC (ON / OFF / MAILBOX), MONITOR
 *              (AUTO, 1, 2 ... with the chosen monitor's name under it) and
 *              RENDER AT MOST 1080P (a toggle);
 *   GRAPHICS   QUALITY (LOW / MEDIUM / HIGH / ULTRA) and BLOOM;
 *   SOUND      NARRATION (a toggle) and three sliders, 0 to 100 in fives:
 *              MASTER VOLUME, NARRATION VOLUME and SOUNDS VOLUME;
 *   ACCESS     LARGE TEXT and REDUCE FLASHING.
 * Each is a function that returns true on the tick something changed: the
 * host then calls host_settings_apply and host_settings_save. Like every
 * interface function it is called in both passes (the tick's, which acts,
 * and the frame's, which draws: ui/ui.h), inside an open panel.
 *
 * THE WORDS ARE THE CALLER'S, as on every screen of the engine: a page
 * prints only the words of the UiSettingsWords it is handed. NULL hands it
 * ui_settings_words_english, the engine's plain English set, offered as
 * ui_help's layout is: an optional, ready-made part a host may replace
 * whole (a copy of the English set with its own words). The words are in
 * the vector font's characters (printable ASCII, capitals).
 *
 * IN A SCREEN. A UiScreenPage's function takes (Ui *, void *ctx); the four
 * adapters ui_settings_*_page take a UiSettingsPages as their ctx and add
 * to its 'changed'. A screen whose pages are all of these hands
 * ui_screen a UiSettingsPages; a host with pages of its own as well calls
 * the bool functions from its own page functions instead.
 *
 * The monitors are SDL's (SDL_GetDisplays, at most UI_SETTINGS_MAX_DISPLAYS):
 * with no video (a test) the list is AUTO alone. A saved monitor that is not
 * there now is shown as AUTO and left as it is until another is chosen.
 *
 * Ownership: the pages keep nothing. The settings are the caller's, read in
 * every pass and written only in a tick's pass on a change; the words are
 * BORROWED for the call. This header depends on no game: it is in the
 * library 'perdia'.
 *
 * Example (from labs/game/lab_host_settings.c):
 *     static const UiScreenPage PAGES[] = { { "DISPLAY", ui_settings_display_page },
 *                                           { "GRAPHICS", ui_settings_graphics_page },
 *                                           { "ACCESS", ui_settings_access_page } };
 *     ...
 *     UiSettingsPages pages = { .settings = &s->settings, .words = NULL };   // NULL: the English words
 *     ui_screen(&s->screen, &s->ui, &desc, &pages);
 *     if (pages.changed) s->changes++;   // a host: host_settings_apply, then host_settings_save
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/host_settings.h"
#include "ui/ui.h"

/* The most monitors the MONITOR choice lists (more are not offered), and
 * how far one push moves a volume's slider. */
enum { UI_SETTINGS_MAX_DISPLAYS = 8, UI_SETTINGS_VOLUME_STEP = 5 };

/* Every word the four pages print. Each a BORROWED string (literals,
 * usually); a note left NULL is not shown. */
typedef struct UiSettingsWords {
    const char *fullscreen;                          /* "FULLSCREEN" */
    const char *vsync;                               /* "VSYNC" */
    const char *vsync_items[HOST_VSYNC_COUNT];       /* in HostVsync's order: "ON", "OFF", "MAILBOX" */
    const char *monitor;                             /* "MONITOR" */
    const char *monitor_auto;                        /* the desktop's choice: "AUTO" */
    const char *cap_1080;                            /* "RENDER AT MOST 1080P" */
    const char *display_note;                        /* under the display page */
    const char *quality;                             /* "QUALITY" */
    const char *quality_items[HOST_QUALITY_COUNT];   /* in HostQuality's order: "LOW" .. "ULTRA" */
    const char *bloom;                               /* "BLOOM" */
    const char *graphics_note;                       /* under the graphics page */
    const char *narration;                           /* "NARRATION" */
    const char *volume_master;                       /* "MASTER VOLUME" */
    const char *volume_voice;                        /* "NARRATION VOLUME" */
    const char *volume_sounds;                       /* "SOUNDS VOLUME" */
    const char *volume_music;                        /* "MUSIC VOLUME" */
    const char *sound_note;                          /* under the sound page */
    const char *large_text;                          /* "LARGE TEXT" */
    const char *reduce_flashing;                     /* "REDUCE FLASHING" */
    const char *access_note;                         /* under the access page */
} UiSettingsWords;

/* The engine's plain English words (above). */
extern const UiSettingsWords ui_settings_words_english;

/* The DISPLAY page's pieces on '*s'. True on the tick one changed. 'words'
 * NULL: the English set. */
bool ui_settings_display(Ui *ui, HostSettings *s, const UiSettingsWords *words);

/* The GRAPHICS page's pieces on '*s'. True on the tick one changed. */
bool ui_settings_graphics(Ui *ui, HostSettings *s, const UiSettingsWords *words);

/* The SOUND page's pieces on '*s': the narration's toggle and the four
 * volumes as sliders from 0 to 100, in steps of UI_SETTINGS_VOLUME_STEP.
 * True on the tick one changed. */
bool ui_settings_sound(Ui *ui, HostSettings *s, const UiSettingsWords *words);

/* The ACCESS page's pieces on '*s'. True on the tick one changed. */
bool ui_settings_access(Ui *ui, HostSettings *s, const UiSettingsWords *words);

/* What the page adapters below are handed as their 'ctx': the settings
 * (BORROWED), the words (NULL: English), and 'changed', set true by a page
 * on the tick it changed something (the caller clears it, or makes a fresh
 * one for each pass). */
typedef struct UiSettingsPages {
    HostSettings          *settings;
    const UiSettingsWords *words;
    bool                   changed;
} UiSettingsPages;

/* The four pages as UiScreenPage functions (ui/ui_screen.h): 'ctx' is a
 * UiSettingsPages. */
void ui_settings_display_page(Ui *ui, void *ctx);
void ui_settings_graphics_page(Ui *ui, void *ctx);
void ui_settings_sound_page(Ui *ui, void *ctx);
void ui_settings_access_page(Ui *ui, void *ctx);

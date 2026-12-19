/* =============================================================================
 * ui/ui_settings.c: the option pages of a host's settings (see ui_settings.h)
 *
 * Each page is a few calls of the interface's pieces on the HostSettings'
 * fields, through locals where a piece needs an int it can point at; a
 * value is written back only when the piece says it changed (a tick's
 * pass), so the frame's pass never writes the caller's settings.
 * ============================================================================= */

#include "ui/ui_settings.h"

#include <SDL3/SDL.h>

const UiSettingsWords ui_settings_words_english = {
    .fullscreen = "FULLSCREEN",
    .vsync = "VSYNC",
    .vsync_items = { "ON", "OFF", "MAILBOX" },
    .monitor = "MONITOR",
    .monitor_auto = "AUTO",
    .cap_1080 = "RENDER AT MOST 1080P",
    .display_note = "VSYNC OFF MAY TEAR. MAILBOX DRAWS AS FAST AS IT CAN WITHOUT TEARING.",
    .quality = "QUALITY",
    .quality_items = { "LOW", "MEDIUM", "HIGH", "ULTRA" },
    .bloom = "BLOOM",
    .graphics_note = "QUALITY SETS THE SHADOWS, REFLECTIONS AND GROUND DETAIL OF THE 3D PICTURE.",
    .narration = "NARRATION",
    .volume_master = "MASTER VOLUME",
    .volume_voice = "NARRATION VOLUME",
    .volume_sounds = "SOUNDS VOLUME",
    .volume_music = "MUSIC VOLUME",
    .sound_note = "WHILE THE NARRATION SPEAKS, THE MUSIC AND THE OTHER SOUNDS ARE LOWERED.",
    .large_text = "LARGE TEXT",
    .reduce_flashing = "REDUCE FLASHING",
    .access_note = "LARGE TEXT DRAWS THE INTERFACE BIGGER. REDUCE FLASHING STOPS BLINKS AND SOFTENS FLASHES.",
};

/* The MONITOR choice's items after AUTO: the monitors' numbers. */
static const char *const NUMBERS[UI_SETTINGS_MAX_DISPLAYS] = { "1", "2", "3", "4", "5", "6", "7", "8" };

/* The words to print: the caller's, or English. */
static const UiSettingsWords *words_or_english(const UiSettingsWords *w)
{
    return w != NULL ? w : &ui_settings_words_english;
}

/* 'v' kept inside 0 .. count - 1 (a damaged value shows as the first). */
static int in_range(int v, int count)
{
    return v >= 0 && v < count ? v : 0;
}

/* A monitor's name as the vector font can draw it: capitals, anything not
 * printable ASCII as '?', cut to 'size' - 1 chars. */
static void display_name(char *out, size_t size, const char *name)
{
    size_t n = 0;
    for (; name != NULL && name[n] != '\0' && n + 1 < size; n++) {
        const unsigned char c = (unsigned char)name[n];
        out[n] = c >= 32 && c < 127 ? (char)SDL_toupper(c) : '?';
    }
    out[n] = '\0';
}

/* The MONITOR choice: AUTO, then a number for each monitor SDL lists, and
 * the chosen one's name under it. True on the tick it changed. */
static bool monitor_choice(Ui *ui, HostSettings *s, const UiSettingsWords *w)
{
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);   /* a NEW array, OWNED here: freed below */
    if (displays == NULL) count = 0;
    count = SDL_min(count, UI_SETTINGS_MAX_DISPLAYS);
    const char *items[UI_SETTINGS_MAX_DISPLAYS + 1];   /* borrowed words: AUTO and the numbers */
    items[0] = w->monitor_auto;
    for (int i = 0; i < count; i++) items[i + 1] = NUMBERS[i];
    int chosen = s->display >= 0 && s->display <= count ? s->display : 0;   /* a monitor not there now: AUTO */
    const bool changed = ui_choice(ui, w->monitor, items, count + 1, &chosen);
    if (changed) s->display = chosen;
    if (chosen > 0) {
        char name[64];
        display_name(name, sizeof name, SDL_GetDisplayName(displays[chosen - 1]));   /* SDL's, borrowed */
        ui_note(ui, name, UI_ROLE_DIM);
    }
    SDL_free(displays);   /* safe on NULL */
    return changed;
}

bool ui_settings_display(Ui *ui, HostSettings *s, const UiSettingsWords *words)
{
    const UiSettingsWords *w = words_or_english(words);
    bool changed = ui_toggle(ui, w->fullscreen, &s->fullscreen);
    int vsync = in_range(s->vsync, HOST_VSYNC_COUNT);   /* an int the piece can point at */
    if (ui_choice(ui, w->vsync, w->vsync_items, HOST_VSYNC_COUNT, &vsync)) {
        s->vsync = vsync;
        changed = true;
    }
    changed = monitor_choice(ui, s, w) || changed;   /* the piece first: || would skip it once changed is true */
    changed = ui_toggle(ui, w->cap_1080, &s->cap_1080) || changed;
    if (w->display_note != NULL) ui_note(ui, w->display_note, UI_ROLE_DIM);
    return changed;
}

bool ui_settings_graphics(Ui *ui, HostSettings *s, const UiSettingsWords *words)
{
    const UiSettingsWords *w = words_or_english(words);
    bool changed = false;
    int quality = in_range(s->quality, HOST_QUALITY_COUNT);
    if (ui_choice(ui, w->quality, w->quality_items, HOST_QUALITY_COUNT, &quality)) {
        s->quality = quality;
        changed = true;
    }
    changed = ui_toggle(ui, w->bloom, &s->bloom) || changed;
    if (w->graphics_note != NULL) ui_note(ui, w->graphics_note, UI_ROLE_DIM);
    return changed;
}

/* One volume as a slider: the piece wants a float it can point at, the
 * setting is a whole number 0 .. 100. True on the tick it changed. */
static bool volume_slider(Ui *ui, const char *label, int *volume)
{
    float v = (float)SDL_clamp(*volume, 0, 100);
    if (!ui_slider(ui, label, &v, 0.0f, 100.0f, (float)UI_SETTINGS_VOLUME_STEP)) return false;
    *volume = (int)(v + 0.5f);   /* the nearest whole number: v is never negative */
    return true;
}

bool ui_settings_sound(Ui *ui, HostSettings *s, const UiSettingsWords *words)
{
    const UiSettingsWords *w = words_or_english(words);
    bool changed = ui_toggle(ui, w->narration, &s->narration);
    changed = volume_slider(ui, w->volume_master, &s->volume_master) || changed;   /* the piece first, as above */
    changed = volume_slider(ui, w->volume_voice, &s->volume_voice) || changed;
    changed = volume_slider(ui, w->volume_sounds, &s->volume_sounds) || changed;
    changed = volume_slider(ui, w->volume_music, &s->volume_music) || changed;
    if (w->sound_note != NULL) ui_note(ui, w->sound_note, UI_ROLE_DIM);
    return changed;
}

bool ui_settings_access(Ui *ui, HostSettings *s, const UiSettingsWords *words)
{
    const UiSettingsWords *w = words_or_english(words);
    bool changed = ui_toggle(ui, w->large_text, &s->large_text);
    changed = ui_toggle(ui, w->reduce_flashing, &s->reduce_flashing) || changed;
    if (w->access_note != NULL) ui_note(ui, w->access_note, UI_ROLE_DIM);
    return changed;
}

void ui_settings_display_page(Ui *ui, void *ctx)
{
    UiSettingsPages *p = ctx;   /* 'void *' turns into any object pointer without a cast in C */
    if (ui_settings_display(ui, p->settings, p->words)) p->changed = true;
}

void ui_settings_graphics_page(Ui *ui, void *ctx)
{
    UiSettingsPages *p = ctx;
    if (ui_settings_graphics(ui, p->settings, p->words)) p->changed = true;
}

void ui_settings_sound_page(Ui *ui, void *ctx)
{
    UiSettingsPages *p = ctx;
    if (ui_settings_sound(ui, p->settings, p->words)) p->changed = true;
}

void ui_settings_access_page(Ui *ui, void *ctx)
{
    UiSettingsPages *p = ctx;
    if (ui_settings_access(ui, p->settings, p->words)) p->changed = true;
}

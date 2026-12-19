/* =============================================================================
 * audio/sound_events.c: event -> sound table (see sound_events.h)
 * ============================================================================= */

#include "audio/sound_events.h"
#include "game/game_info.h"   /* the game's optional hooks (GAME_...) are named there */

#include "audio/audio.h"
#include "audio/audio3d.h"   /* audio_play_at: an event at a world point */
#include "core/config.h"
#include "core/math.h"

/* One row per event type that makes a sound. Events not listed (score
 * changes, missed shots...) are silent. */
typedef struct EventSound {
    bool  has_sound;
    SfxId id;
    float volume;
} EventSound;

/* Which sound each event plays, and how loud: the mix, kept with the
 * sounds themselves rather than in the tuning file. */
static const EventSound EVENT_SOUNDS[EVT_COUNT] = {
    [EVT_SHOT_FIRED]    = { true, SFX_SHOT,           0.7f },
    [EVT_PLAYER_HIT]    = { true, SFX_PLAYER_EXPLODE, 1.0f },
    [EVT_WAVE_STARTED]  = { true, SFX_WAVE_START,     0.8f },
    [EVT_WAVE_CLEARED]  = { true, SFX_WAVE_CLEAR,     0.9f },
    [EVT_COMBO_CHANGED] = { true, SFX_COMBO_UP,       0.8f },   /* silent when it breaks (value 1): see below */
    [EVT_EXTRA_LIFE]    = { true, SFX_EXTRA_LIFE,     1.0f },
    [EVT_MENU_MOVE]     = { true, SFX_MENU_MOVE,      1.0f },   /* the engine's own screens' sounds, for a World's own menus */
    [EVT_MENU_PICK]     = { true, SFX_MENU_SELECT,    1.0f },
    [EVT_MENU_DENIED]   = { true, SFX_DENIED,         1.0f },
    [EVT_MENU_BACK]     = { true, SFX_MENU_BACK,      1.0f },
    /* ...and the game's own events (game/sounds.def). */
#define GAME_EVENT_SOUND(event, sound, volume) [EVT_##event] = { true, SFX_##sound, volume },
#include "game/sounds.def"
#undef GAME_EVENT_SOUND
};

/* The outputs of a silent event: sound 0 at volume 0, centred, so a
 * caller that reads them anyway hears nothing. */
static bool silent(SfxId *id, float *volume, float *pan)
{
    *id     = (SfxId)0;
    *volume = 0.0f;
    *pan    = 0.0f;
    return false;
}

bool sound_for_event(const GameEvent *e, SfxId *id, float *volume, float *pan)
{
    if (e->type < 0 || e->type >= EVT_COUNT || !EVENT_SOUNDS[e->type].has_sound) {
        return silent(id, volume, pan);
    }
    if (e->type == EVT_COMBO_CHANGED && e->value <= 1) {
        return silent(id, volume, pan);   /* only a RISING combo chimes; a broken chain is silent */
    }
    *id     = EVENT_SOUNDS[e->type].id;
    *volume = EVENT_SOUNDS[e->type].volume;
#ifdef GAME_SOUND_FOR_EVENT
    /* The game's last word (optional: named in game/game_info.h): it may
     * pick another sound or loudness by the event's value, or return
     * false for silence. */
    if (!GAME_SOUND_FOR_EVENT(e, id, volume)) return silent(id, volume, pan);
#endif
    /* On the screen: x 0..GAME_WIDTH -> pan -1..+1. At a world point the
     * mixer pans it from the listener (audio_play_at); nowhere: centred. */
    *pan = e->place == EVENT_PLACE_SCREEN ? clampf(e->screen_x / (float)GAME_WIDTH * 2.0f - 1.0f, -1.0f, 1.0f) : 0.0f;
    return true;
}

void sound_events_listener(void *ctx, const GameEvent *e)
{
    /* The bus gives us back the pointer we subscribed with. We KNOW it's
     * the App's Audio, so converting 'void *' back to 'Audio *' is safe. */
    Audio *audio = ctx;
    SfxId id;
    float volume, pan;
    if (!sound_for_event(e, &id, &volume, &pan)) return;
    if (e->place == EVENT_PLACE_WORLD) {
        /* A compound literal: a nameless AudioSpot that lives until the end
         * of this block; audio_play_at only reads it. */
        audio_play_at(audio, id, &(AudioSpot){ .at = e->at, .volume = volume });
    } else {
        audio_play(audio, id, volume, pan);
    }
}

/* =============================================================================
 * game/lab_tones.c: the TONES lab: a plucked note of twelve pure tones
 *
 * What it shows: audio/tone_note.h, a NOTE of a few pure tones played live
 * through a host's mixer. FIRE plucks a string: a note of 12 tones, the
 * harmonics of 220 Hz, each n times the frequency and 1/n of the size, the
 * higher ones dying faster (as a plucked string's do). The bars show each
 * tone's size now, falling as e^(-fade t) from the moment of the pluck; the
 * mixer plays the same numbers. The bot plucks every two seconds.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, nothing
 * from outside the LabTick in start or update. The state is the world of a
 * sounding thing: the STRIKE count (raised by every pluck: that is how a
 * TonePlayer knows a new note began) and the time since the last. The note
 * itself is worked out from that by ONE pure function (make_note), which the
 * draw hands to the player and the bars read.
 *
 * SOUND, outside the state. Update and start stay pure, so no sound is made
 * there. The draw side (as lab_host_audio.c) opens a host's mixer
 * (audio/host_audio.h) in the first frame drawn on a real renderer, never in
 * a test, which has no device and must make no noise; each frame the draw
 * hands the note to the TonePlayer (tone_player_tick), which makes its one
 * live source in the mixer the first time and passes the numbers to the
 * audio thread with no lock. The TonePlayer is a file-scope static: it must
 * outlive the mixer, whose thread calls it. The mixer is closed when the lab
 * is left (lab_on_leave), the player zeroed after it (a zeroed one has no
 * source, so the next visit makes one in the new mixer) and the run count
 * raised (a lab started again counts its strikes from zero, which the
 * player must take as a new note). With no mixer (no device) every call is a
 * silent no-op.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "audio/host_audio.h"
#include "audio/tone_note.h"
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"

enum { HARMONICS = 12 };

typedef struct LabTones {
    unsigned strikes;   /* plucks so far: the note's strike count */
    float    since;     /* seconds since the last pluck (the first note's age counts from the start) */
    bool     struck;    /* a pluck has happened: before it, the string is silent */
} LabTones;

/* Starts the lab: the string at rest, nothing struck. */
static void lab_tones_start(LabTones *s, Uint64 seed);

/* One tick: the note ages; FIRE plucks the string again. */
static void lab_tones_update(LabTones *s, const LabTick *t);

/* The mixer fed the note, and the twelve tones as bars. */
static void lab_tones_draw(const LabTones *s, Renderer *r, float alpha, float time);

/* Plucks the string every two seconds. */
static void lab_tones_bot(const LabTones *s, Input *in, Uint64 tick);

/* The lab's numbers: Hz, seconds, screen units. */
static const float BASE_HZ     = 220.0f;   /* the fundamental: the harmonics are whole multiples of it */
static const float TOTAL_SIZE  = 0.6f;     /* the tones together at the pluck: a share of full scale (under 0.7) */
static const float FADE_FIRST  = 0.9f;     /* the fundamental dies as e^(-0.9 t) ... */
static const float FADE_EXTRA  = 0.5f;     /* ... each harmonic n this much faster for every step up: 0.9 + 0.5 (n - 1) */
static const float BAR_LEFT    = 300.0f;   /* the first bar's middle */
static const float BAR_STEP    = 110.0f;
static const float BAR_WIDTH   = 70.0f;
static const float BAR_BASE_Y  = 760.0f;   /* the bars' bottom */
static const float BAR_HEIGHT  = 440.0f;   /* a tone as big as the fundamental at the pluck */
static const float TEXT_SIZE   = 24.0f;

/* Colours: art direction, so they stay in code. */
static const Color BAR_COLOUR  = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color BAR_GHOST   = { 0.15f, 0.2f, 0.3f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The pure parts ----------------------------------------------------------------- */

/* The note the string sounds: the 12 harmonics, size 1/n of a common unit that makes the sum TOTAL_SIZE. */
static void make_note(const LabTones *s, ToneNote *note)
{
    float sum = 0.0f;
    for (int n = 1; n <= HARMONICS; n++) sum += 1.0f / (float)n;
    note->strike = s->strikes;
    note->count = HARMONICS;
    for (int n = 1; n <= HARMONICS; n++) {
        note->tone[n - 1] = (TonePartial){ .hz = BASE_HZ * (float)n, .amp = TOTAL_SIZE / sum / (float)n,
                                           .fade = FADE_FIRST + FADE_EXTRA * (float)(n - 1) };
    }
}

/* Tone 'index' of 'note' as it stands 'age' seconds after the pluck (amp e^(-fade t)). */
static float size_at(const ToneNote *note, int index, float age)
{
    return note->tone[index].amp * SDL_expf(-note->tone[index].fade * age);
}

/* ---- The rules ---------------------------------------------------------------------- */

static void lab_tones_start(LabTones *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    (void)s;      /* a zeroed state is the start */
}

static void lab_tones_update(LabTones *s, const LabTick *t)
{
    s->since += t->dt;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->strikes++;
        s->struck = true;
        s->since = 0.0f;
        lab_emit(t, EVT_LAB_PING, (int)s->strikes, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The draw side: the mixer ------------------------------------------------------- */

static HostAudio  g_audio;    /* the host's mixer; zeroed = off (every call a no-op) */
static TonePlayer g_player;   /* zeroed = no source yet; it outlives the mixer's thread (see the top) */
static bool       g_opened;   /* the draw tried to open the mixer (once for each visit of the lab) */
static int        g_run;      /* visits so far: the player's "run" */

/* lab_on_leave: the mixer closed (its thread stopped), then the player forgotten, and a new run. */
static void close_audio(void)
{
    host_audio_shutdown(&g_audio);
    SDL_memset(&g_player, 0, sizeof g_player);
    g_opened = false;
    g_run++;
}

/* Opens the mixer once a visit; no device: it stays off and the lab is silent. */
static void open_audio(void)
{
    if (g_opened) return;
    g_opened = true;
    lab_on_leave(close_audio);
    (void)host_audio_init(&g_audio);
}

/* ---- The draw side: the bars -------------------------------------------------------- */

static void draw_bars(const LabTones *s, Renderer *r, const ToneNote *note)
{
    for (int n = 0; n < HARMONICS; n++) {
        const float x = BAR_LEFT + BAR_STEP * (float)n;
        const float full = note->tone[0].amp;
        const float now = s->struck ? size_at(note, n, s->since) : 0.0f;
        const float ghost = BAR_HEIGHT * note->tone[n].amp / full;      /* the size at the pluck */
        const float height = BAR_HEIGHT * now / full;
        renderer_rect(r, vec2(x, BAR_BASE_Y - ghost * 0.5f), BAR_WIDTH, ghost, BAR_GHOST);
        if (height > 0.5f) renderer_rect(r, vec2(x, BAR_BASE_Y - height * 0.5f), BAR_WIDTH, height, BAR_COLOUR);
        char hz[16];   /* snprintf never writes past 'sizeof hz' bytes */
        snprintf(hz, sizeof hz, "%.0f", (double)note->tone[n].hz);
        font_draw_text(r, hz, vec2(x, BAR_BASE_Y + 14.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HUD_DIM);
    }
}

static void lab_tones_draw(const LabTones *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between two ticks but the bars, which follow the tick's age */
    (void)time;
    ToneNote note;
    make_note(s, &note);
    if (!renderer_is_collecting(r)) {   /* a real frame: somebody may be listening */
        open_audio();
        tone_player_tick(&g_player, &g_audio, s->struck ? &note : NULL, g_run);
    }
    draw_bars(s, r, &note);
    char line[96];   /* snprintf never writes past 'sizeof line' bytes */
    snprintf(line, sizeof line, "STRIKE %u   %.1f S SINCE THE PLUCK   %s", s->strikes, (double)s->since,
             host_audio_on(&g_audio) ? "THE MIXER IS OPEN" : "NO SOUND DEVICE: THE BARS ONLY");
    const float mid = (float)GAME_WIDTH * 0.5f;
    font_draw_text(r, line, vec2(mid, 160.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HUD_TEXT);
    font_draw_text(r, "TWELVE TONES, THE HARMONICS OF 220 HZ: 1/N THE SIZE, THE HIGHER FADING FASTER", vec2(mid, 200.0f), TEXT_SIZE,
                   FONT_ALIGN_CENTER, HUD_DIM);
    font_draw_text(r, "FIRE: PLUCK THE STRING", vec2(mid, 900.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HUD_DIM);
}

static void lab_tones_bot(const LabTones *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % 120) < 3;   /* every two seconds */
}

/* The biggest sample of the next 'frames' a player gives (pulled by hand, as the audio thread would). */
static float peak_of(TonePlayer *p, int frames)
{
    static float mono[AUDIO_MIX_FRAMES];
    float peak = 0.0f;
    while (frames > 0) {
        const int n = SDL_min(frames, AUDIO_MIX_FRAMES);
        SDL_memset(mono, 0, sizeof mono);   /* the pull ADDS to what is there, as the mixer's buffer is zeroed before it */
        tone_player_pull(p, mono, n);
        for (int i = 0; i < n; i++) peak = SDL_max(peak, SDL_fabsf(mono[i]));
        frames -= n;
    }
    return peak;
}

/* TONES: the bot's plucks raised the strike count and the note is the 12 harmonics falling as 1/n; the
 * tests open no mixer. Then on an offline mixer (no device) a player is pulled by hand: silent before a pluck,
 * sounding after it, and dying away as the tones fade. */
static void lab_tones_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("tones"), 1, LAB_TEST_TICKS);
    const LabTones *s = LAB_AS(LabTones, &run.state);
    CHECK(s->strikes == (unsigned)((LAB_TEST_TICKS + 119) / 120) && s->struck && !host_audio_on(&g_audio));
    ToneNote note;
    make_note(s, &note);
    CHECK(note.count == HARMONICS && note.strike == s->strikes);
    CHECK(SDL_fabsf(note.tone[11].hz - 12.0f * BASE_HZ) < 1e-3f && SDL_fabsf(note.tone[11].amp * 12.0f - note.tone[0].amp) < 1e-6f);

    static HostAudio offline;
    static TonePlayer player;
    SDL_memset(&player, 0, sizeof player);
    host_audio_init_offline(&offline);
    tone_player_tick(&player, &offline, NULL, 0);
    CHECK(!player.added && peak_of(&player, AUDIO_SAMPLE_RATE / 10) == 0.0f);   /* nothing sounded yet: no source, silence */
    tone_player_tick(&player, &offline, &note, 0);
    CHECK(player.added);
    const float first = peak_of(&player, AUDIO_SAMPLE_RATE / 4);
    CHECK(first > 0.05f && first <= 1.0f);                                      /* the pluck sounds */
    (void)peak_of(&player, AUDIO_SAMPLE_RATE * 2);
    const float later = peak_of(&player, AUDIO_SAMPLE_RATE / 4);
    CHECK(later > 0.0f && later < first * 0.5f);                                /* and dies away */
    host_audio_shutdown(&offline);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(tones, LabTones, "TONES", "A PLUCKED NOTE OF TWELVE PURE TONES THROUGH THE MIXER. FIRE: PLUCK", "sound", lab_tones_check);

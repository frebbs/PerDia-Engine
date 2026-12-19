/* =============================================================================
 * audio/mixer_music.h: the MUSIC channel of the mixer core (audio/mixer.h):
 * tracks that loop, crossfade, pause and duck under the voice
 *
 * A TRACK is one of three sources (MixerTrack):
 *   a FILE       Ogg Vorbis (the decoder the engine has: stb_vorbis), any
 *                rate, mono or stereo, STREAMED: decoded a little ahead of
 *                where it plays by a worker thread (audio/music_file.h),
 *                never loaded whole;
 *   SAMPLES      interleaved stereo floats at AUDIO_SAMPLE_RATE that the
 *                caller keeps (a tone made at start-up; a test);
 *   GENERATED    a callback the mix pulls stereo samples from, on the audio
 *                thread (audio/music_synth.h makes one), so a program needs
 *                no music file at all.
 * A file or samples may LOOP: play to 'loop_end' (0: the end), then go on
 * from 'loop_start', counted in the source's own frames, so the loop an
 * editor marks in the file is the loop heard, exact to the sample. A file
 * or samples may have a LAYER, a second track of the same length and rate
 * played at the same frame (a calm version without drums): what sounds is
 * layer + (track - layer) x the channel's LAYER MIX (0: the layer alone,
 * 1: the track alone), which glides at a set speed.
 *
 * DECKS. A track plays on one of MIXER_MUSIC_DECKS decks. mixer_music_play
 * starts the new one on a free deck and fades every other out over the same
 * span: a CROSSFADE. Each deck's level is a POWER p in 0..1 and its gain
 * sqrt(p); the new deck's p rises 0 -> 1 along the smooth curve s(u) =
 * u^2 (3 - 2u) while an old deck at full falls 1 -> 0 along 1 - s(u), so
 * the two powers always add up to 1: two unrelated tracks are as loud
 * together half-way as either alone (an "equal-power" crossfade). u counts
 * frames, k / length, so a crossfade lasts exactly its frames whatever the
 * chunks, with no sine or cosine (a square root is rounded the same way by
 * every IEEE machine). A FILE's crossfade starts on the frame its first samples
 * arrive (the old tracks hold their level until then), so a slow disk never
 * makes a dip. With every deck busy the quietest is cut for the new track.
 *
 * PAUSE holds every deck where it is after a fade of MIXER_MUSIC_PAUSE_FADE
 * (nothing is skipped: it resumes on the next frame). The VOLUME is the
 * mixer's music volume; the voice DUCKS the music with the sounds.
 *
 * Threads: these functions run on the main thread and change the decks
 * under the mixer's lock; the mix (audio thread) moves them on. A deck that
 * has ended is freed by the next mixer_update or mixer_music_ call. This
 * file depends on no game: it is in the library 'perdia'.
 *
 * Example (from audio/audio.c, a game's track and its calm layer):
 *     const MixerTrack t = {
 *         .path = music_track_path((MusicId)track, false),
 *         .layer_path = music_track_path((MusicId)track, true),
 *         .loop = true,
 *         .gain = track_gain(track),
 *         .layer_gain = AUDIO_CALM_GAIN,
 *     };
 *     if (!mixer_music_play(&a->mix, &t, AUDIO_MUSIC_CROSSFADE)) return;   // no file: the one playing goes on
 *     mixer_music_set_layer(&a->mix, a->music_target, tune.music_intensity_rise, tune.music_intensity_fall);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "audio/audio_out.h"
#include "audio/music_file.h"

typedef struct Mixer Mixer;   /* audio/mixer.h (which includes this file) */

enum {
    MIXER_MUSIC_DECKS = 3,   /* one coming in and two going out at once */
};

/* The shortest fade (a crossfade, a stop) and the pause's, in seconds:
 * shorter is heard as a click. */
#define MIXER_MUSIC_MIN_FADE   0.012f
#define MIXER_MUSIC_PAUSE_FADE 0.012f

/* A generated track's callback: ADD 'frames' stereo frames (2 x frames
 * floats, zeroed when handed over) to 'stereo', the track's frames 'at' ..
 * at + frames - 1 (counted from 0 when the deck started). The DECK keeps the
 * place, so a generator may be a pure function of 'at' and 'ctx' read-only:
 * then one generator may sound on two decks at once (a crossfade back to
 * it), and a pause resumes it exactly. On the AUDIO thread, inside the
 * lock: the rules of a live source (audio/mixer.h). */
typedef void (*MixerMusicFn)(void *ctx, float *stereo, int frames, Sint64 at);

/* What to play: ONE of 'path', 'samples' or 'generate'. */
typedef struct MixerTrack {
    const char  *path;          /* an Ogg Vorbis file (only read; absolute, or beside the executable) */
    const char  *layer_path;    /* its layer (optional; missing or a different rate: none) */
    const float *samples;       /* BORROWED until the deck ends: interleaved stereo at AUDIO_SAMPLE_RATE */
    const float *layer_samples; /* its layer, 'frames' long too (optional) */
    int          frames;        /* the samples' length in frames */
    MixerMusicFn generate;      /* BORROWED with 'ctx' until the deck ends (generated: never on its own) */
    void        *ctx;
    bool         loop;          /* a file or samples: go on from 'loop_start' at 'loop_end' */
    int          loop_start;    /* source frames (the file's own rate) */
    int          loop_end;      /* source frames; 0 or past the end: the end */
    float        gain;          /* the track's own gain (set it: 0 is silent) */
    float        layer_gain;    /* the layer's (set it when there is a layer) */
} MixerTrack;

/* One deck. Changed by the main thread under the lock; moved on by the mix. */
typedef struct MixerDeck {
    int           kind;         /* MIXER_DECK_* in mixer_music.c; 0: free */
    const float  *samples, *layer_samples;   /* BORROWED (samples) */
    int           frames, pos, loop_start, loop_end;
    bool          loop;
    MusicFile    *file;         /* a file: its slot in the decoder (OWNED by MixerMusic.files) */
    MixerMusicFn  generate;     /* BORROWED (generated) */
    void         *ctx;
    Sint64        played;       /* generated: frames handed out so far (its 'at') */
    bool          layered;
    float         gain, layer_gain;
    float         p_from, p_to; /* the fade: power from .. to */
    int           fade_pos, fade_len;   /* frames into it, and its length */
    bool          outgoing;     /* fading out: freed at the end of the fade */
    bool          done;         /* the mix is finished with it: the main thread frees it */
} MixerDeck;

/* The channel: embedded in the Mixer. */
typedef struct MixerMusic {
    MixerDeck  deck[MIXER_MUSIC_DECKS];
    int        incoming;        /* a FILE deck whose first samples start the fades; -1: the clock runs */
    bool       paused;          /* held (under the lock) */
    float      pause_gain;      /* the pause's fade: 1 playing .. 0 held (audio thread) */
    float      layer, layer_target, layer_up, layer_down;   /* the layer mix: now, where to, a frame's steps */
    MusicFiles files;           /* the streaming decoder and its rings */
    float      level[MIXER_MUSIC_DECKS];          /* each deck's gain at the end of the last chunk */
    float      source[AUDIO_MIX_FRAMES * 4];      /* a deck's chunk: track L R, layer L R (audio thread) */
    float      pause_ramp[AUDIO_MIX_FRAMES];      /* the pause's gain at each frame of the chunk */
    float      layer_ramp[AUDIO_MIX_FRAMES];      /* the layer mix at each frame */
} MixerMusic;

/* Plays 'track' (only read: a path is copied, samples and a callback are
 * borrowed) on a free deck, fading in over 'fade' seconds (at least
 * MIXER_MUSIC_MIN_FADE) while every other deck fades out: a crossfade. A
 * new track always plays, also when paused (the pause is lifted). False,
 * and nothing changes, when off, when 'track' names no source or two, when
 * the file is not there (one question to the file system), or with no free
 * slot in the decoder (logged). */
bool mixer_music_play(Mixer *m, const MixerTrack *track, float fade);

/* Fades every deck out over 'fade' seconds (at least MIXER_MUSIC_MIN_FADE). */
void mixer_music_stop(Mixer *m, float fade);

/* Holds the music where it is ('paused' true, after a short fade) or lets
 * it go on from the same frame. */
void mixer_music_pause(Mixer *m, bool paused);

/* Is a track playing that is not fading out (paused counts)? */
bool mixer_music_playing(Mixer *m);

/* Is it held by mixer_music_pause? */
bool mixer_music_paused(Mixer *m);

/* The gain of the track playing (not one fading out): a front's tuned
 * level, changed at once. */
void mixer_music_set_gain(Mixer *m, float gain);

/* Where the LAYER MIX goes ('target' clamped to 0..1: 0 the layer, 1 the
 * track), gliding a whole 0 -> 1 in 'rise' seconds and 1 -> 0 in 'fall'
 * (0 or less: at once). A track with no layer plays as it is. */
void mixer_music_set_layer(Mixer *m, float target, float rise, float fall);

/* Each deck's gain at the end of the last chunk mixed, into 'level'
 * (MIXER_MUSIC_DECKS floats, the caller's): a meter of a crossfade. */
void mixer_music_levels(Mixer *m, float *level);

/* THE MIXER's side (audio/mixer.c). mixer_music_start / _end: the decoder
 * (a thread with a device; none offline), called by mixer_open and
 * mixer_close. mixer_music_reap: frees ended decks (main thread, the lock
 * NOT held). mixer_music_mix: ADDS the music of 'frames' frames (at most
 * AUDIO_MIX_FRAMES) times 'volume' to 'out' (audio thread, inside the lock). */
bool mixer_music_start(MixerMusic *mm, bool thread);
void mixer_music_end(MixerMusic *mm);
void mixer_music_reap(Mixer *m);
void mixer_music_mix(MixerMusic *mm, float *out, int frames, float volume);

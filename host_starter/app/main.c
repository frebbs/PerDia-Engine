/* =============================================================================
 * app/main.c: perdia_starter_host, the program (viewer.h)
 *
 *     perdia_starter_host [--check [N]] [--frames N] [--snap FILE.bmp] [--capture WORD]
 *                         [--rec PREFIX] [--rec-start F] [--rec-frames N] [--rec-fps N]
 *
 * Four parts: the COMMAND LINE; the CALLBACKS the host's loop calls (a
 * tick: Esc and F11, then the viewer's own tick; a frame: the lit pass with
 * the object, then the readout on top; the GPU's shutdown); a quiet generated MUSIC
 * tune on the host's music channel; and MAIN (the
 * host and the lit pass made, the loop run, everything released in order).
 *
 * UNATTENDED RUNS, so the program can be checked with nobody at the screen
 * (core/host.h, "UNATTENDED RUNS" and "HIDDEN RUNS"): --check N draws N
 * frames (120 if no N is given) and quits, exit code 0 when the computer
 * can run it; --frames N with --snap FILE saves the last frame as a
 * 1920 x 1080 .bmp; --rec records numbered frames, as the engine's
 * tools/capture_media.py asks a host to. Every such run is hidden (no window
 * on any screen; PERDIA_HIDDEN=0 shows it), reads no input and runs on a
 * FIXED clock (1 / --rec-fps seconds a frame, 30 by default), so the same
 * command gives the same picture on every run.
 *
 * Exit codes: 0 done; 1 the window, the GPU, a snapshot or a recorded frame
 * failed; 2 bad arguments; GPU_LEDGER_EXIT_LEAK (3) when GPU objects were
 * left alive.
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>   /* SDL adapts main() to the platform: included where main is */
#include "viewer.h"
#include "render/gpu_ledger.h"
#include "render/layer.h"    /* which interface layers a saved frame takes */
#include "audio/music_synth.h"   /* a tune made with no file */
#include "core/host_settings.h"  /* host_settings_default, host_settings_gain */

/* A --check with no number draws this many frames (as the App's --check). */
enum { CHECK_FRAMES = 120, UNATTENDED_FPS = 30 };

/* ---- The command line ------------------------------------------------------------------- */

typedef struct Args {
    int         frames;           /* 0: run until Esc or the window closes */
    const char *snap;             /* BORROWED from argv */
    Uint32      capture_layers;   /* which interface layers a saved frame takes (render/layer.h); 0: none */
    const char *rec;              /* BORROWED from argv: the recording's prefix */
    int         rec_start, rec_frames, rec_fps;
} Args;

static void usage(FILE *to)
{
    fprintf(to, "perdia_starter_host [--check [N]] [--frames N] [--snap FILE.bmp] [--capture WORD] [--rec PREFIX]\n"
                "  " VIEWER_TITLE ": one object lit by a sun, a camera round it, a clock.\n"
                "  --check [N]    draw N frames (default %d) and quit: exit code 0 when this computer runs it\n"
                "  --frames N     draw N frames and quit (an unattended run: hidden, no input read)\n"
                "  --snap FILE    save the last frame (of --frames) as a 1920x1080 .bmp\n"
                "  --capture W    what a saved frame takes besides the world: none (the default), ui, show, all\n"
                "  --rec PREFIX   record frames as PREFIX_00000.bmp ... (a fixed clock: the same frames every run)\n"
                "  --rec-start F  the first frame recorded, from 0 (default 0)\n"
                "  --rec-frames N how many frames are recorded (default 1)\n"
                "  --rec-fps N    frames a second of the fixed clock (default %d)\n",
            CHECK_FRAMES, UNATTENDED_FPS);
}

/* A whole number from 'lo' to 'hi', all of the text: false for anything else. */
static bool read_int(const char *text, int lo, int hi, int *out)
{
    if (text == NULL || text[0] < '0' || text[0] > '9') return false;
    char *end = NULL;
    const long n = SDL_strtol(text, &end, 10);
    if (*end != '\0' || n < lo || n > hi) return false;
    *out = (int)n;
    return true;
}

/* One option 'k' with its value 'v'. Returns how many of the two it used
 * (1: --check with no number after it; 2: the rest), or 0 when it is wrong. */
static int read_option(const char *k, const char *v, Args *a)
{
    if (SDL_strcmp(k, "--check") == 0) {
        a->frames = CHECK_FRAMES;
        return read_int(v, 1, 10000000, &a->frames) ? 2 : 1;   /* the number is optional */
    }
    bool ok = false;
    if (SDL_strcmp(k, "--frames") == 0) {
        ok = read_int(v, 1, 10000000, &a->frames);
    } else if (SDL_strcmp(k, "--snap") == 0) {
        ok = v != NULL && v[0] != '\0';
        a->snap = v;
    } else if (SDL_strcmp(k, "--capture") == 0) {
        ok = render_layers_parse(v, &a->capture_layers);
    } else if (SDL_strcmp(k, "--rec") == 0) {
        ok = v != NULL && v[0] != '\0';
        a->rec = v;
    } else if (SDL_strcmp(k, "--rec-start") == 0) {
        ok = read_int(v, 0, 10000000, &a->rec_start);
    } else if (SDL_strcmp(k, "--rec-frames") == 0) {
        ok = read_int(v, 1, 1000000, &a->rec_frames);
    } else if (SDL_strcmp(k, "--rec-fps") == 0) {
        ok = read_int(v, 1, 1000, &a->rec_fps);
    } else {
        fprintf(stderr, "perdia_starter_host: unknown argument '%s'\n", k);
        return 0;
    }
    if (!ok) fprintf(stderr, "perdia_starter_host: %s needs a valid value (got '%s')\n", k, v != NULL ? v : "nothing");
    return ok ? 2 : 0;
}

static bool read_args(int argc, char **argv, Args *a)
{
    *a = (Args){ 0 };
    for (int i = 1; i < argc;) {
        const int used = read_option(argv[i], i + 1 < argc ? argv[i + 1] : NULL, a);
        if (used == 0) return false;
        i += used;
    }
    return true;
}

/* ---- The callbacks ------------------------------------------------------------------------ */

/* What lives beside the Viewer for the run: the lit pass (big: a static). */
typedef struct App {
    Viewer viewer;
    Depth3 depth;
    bool   depth_made;      /* false: no lit pass (logged), only the readout is drawn */
    Uint64 last_frame_ns;   /* when the last frame began, for the frame's time */
} App;

static void app_update(void *ctx, Host *h, float dt)
{
    App *app = ctx;
    const HostInput *in = &h->input;
    if (host_pressed(in, SDL_SCANCODE_ESCAPE)) host_quit(h);
    if (host_pressed(in, SDL_SCANCODE_F11)) host_set_fullscreen(h, !h->fullscreen);
    viewer_tick(&app->viewer, in, dt);
}

static void app_draw(void *ctx, Host *h, float alpha)
{
    App *app = ctx;
    Viewer *v = &app->viewer;
    const Uint64 now = SDL_GetTicksNS();
    if (app->last_frame_ns != 0) v->frame_ms += ((float)(now - app->last_frame_ns) / 1e6f - v->frame_ms) * 0.1f;
    app->last_frame_ns = now;
    if (app->depth_made && depth3_begin(&app->depth, &h->renderer)) {
        Depth3Scene scene;
        viewer_scene(v, alpha, &scene);
        viewer_draw_object(&app->depth, v, alpha);
        depth3_end(&app->depth, &h->renderer, &scene);
    }
    if (!v->hud) return;
    ui_begin(&v->ui, &h->renderer, NULL, 0.0f);   /* the frame's pass, after the lit pass: on top of it */
    viewer_hud(v, &v->ui);
    ui_end(&v->ui);
}

/* The lit pass's GPU objects: called by host_shutdown while the device lives. */
static void app_gpu_shutdown(void *ctx, Host *h)
{
    (void)h;
    App *app = ctx;
    if (app->depth_made) depth3_shutdown(&app->depth);
    app->depth_made = false;
}

/* ---- Music --------------------------------------------------------------------------------- */

/* A quiet loop of notes, made as it plays (audio/music_synth.h): the host's music channel with
 * no music file. A real viewer replaces it with its own track (a file, or a tune of its own).
 * Static: the mixer reads it from the sound card's thread for as long as the music plays. */
static const MusicSynth TUNE = {
    .steps = 8, .step_frames = MUSIC_SYNTH_EIGHTH(72), .level = 0.10f, .bright = 0.2f,
    .note = { { 57, 64 }, { 60 }, { 64 }, { 60 }, { 53, 60 }, { 57 }, { 60 }, { 64 } },
};

/* Starts the tune. A hidden or unattended run has no mixer (host_init: HostDesc.audio is ignored
 * there), so this does nothing and the run stays silent. The volumes are the host settings'
 * defaults, the music beneath the rest; a viewer with a settings screen calls host_settings_apply. */
static void start_music(Host *h)
{
    HostSettings s;
    host_settings_default(&s);
    host_audio_set_volumes(&h->audio, host_settings_gain(s.volume_master), host_settings_gain(s.volume_voice),
                           host_settings_gain(s.volume_sounds), host_settings_gain(s.volume_music));
    const MixerTrack track = { .generate = music_synth_pull, .ctx = (void *)&TUNE, .gain = 1.0f };   /* only read: the cast drops const */
    (void)host_audio_music_play(&h->audio, &track, 1.0f);
}

/* ---- Main ------------------------------------------------------------------------------- */

int main(int argc, char *argv[])
{
    for (int i = 1; i < argc; i++) {
        if (SDL_strcmp(argv[i], "--help") == 0 || SDL_strcmp(argv[i], "-h") == 0) {
            usage(stdout);
            return 0;
        }
    }
    Args args;
    if (!read_args(argc, argv, &args)) {
        usage(stderr);
        return 2;
    }
    static App app;     /* static: the Depth3 in it is big */
    static Host host;   /* static: the Renderer in it is big */
    const bool unattended = args.frames > 0 || args.rec != NULL;
    const HostDesc desc = { .title = VIEWER_TITLE, .frames = args.frames, .snap_path = args.snap,
                            .rec_path = args.rec, .rec_start_frame = args.rec_start, .rec_frames = args.rec_frames,
                            .rec_fps = args.rec_fps > 0 ? args.rec_fps : (unattended ? UNATTENDED_FPS : 0),
                            .capture_layers = args.capture_layers, .hidden = unattended, .audio = true };
    if (!host_init(&host, &desc)) return 1;
    viewer_start(&app.viewer);
    start_music(&host);   /* silent when the host opened no mixer: an unattended run, or no sound device */
    app.depth_made = depth3_init(&app.depth, host.gpu);   /* false: logged, and only the readout is drawn */
    const HostCallbacks callbacks = { .update = app_update, .draw = app_draw, .event = NULL,
                                      .gpu_shutdown = app_gpu_shutdown };
    host_run(&host, &callbacks, &app);
    const bool failed = host.snap_failed || host.rec_failed;
    host_shutdown(&host, &callbacks, &app);
    if (gpu_ledger_leaked() > 0) return GPU_LEDGER_EXIT_LEAK;
    return failed ? 1 : 0;
}

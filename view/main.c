/* =============================================================================
 * view/main.c: perdia_view, a window onto a generated world (see view.h)
 *
 *     perdia_view [planet] [--seed N] [--radius R] [--relief H] [--height M] [--frames N] [--snap FILE]
 *               [--tour NAME] [--lat D] [--lon D] [--heading D] [--sun D] [--capture WORD]
 *               [--rec PREFIX] [--rec-start F] [--rec-frames N] [--rec-fps 30]
 *
 * Four parts: the COMMAND LINE; the TICK (the keys and the mouse move the
 * camera, change the seed or the relief, ask for an export; a tour reads
 * no keys but Esc and F); the FRAME (the subject made again if asked, the
 * shot of the god camera or the tour, the lit pass with the space sky and
 * a sun, the subject drawn for the shot, the interface); and MAIN (the host, the
 * job queue and the pass made, run, and released in order).
 *
 * NOT DETERMINISTIC, on purpose, when played by hand: the viewer is a tool,
 * not a world. R takes its seed from the clock (SDL_GetTicksNS), and which
 * patches are on the screen depends on when the worker threads finish. The
 * world itself is still a pure function of its seed: the same seed is the
 * same planet. A TOUR run unattended (--frames, or --rec: core/host.h's
 * recorder) is repeatable: the host's clock is fixed (1 / --rec-fps
 * seconds a frame), so the same command puts the camera in the same place
 * at every frame, and every frame waits until the planet has the detail
 * its shot asks for (Viewer.settle). Only where the shot asks for more
 * patches than the pool holds (a low flight) may the patches kept differ
 * a little between runs, with the threads' timing.
 *
 * Exit codes: 0 done; 1 the window, the GPU, a snapshot or a recorded frame failed; 2 bad
 * arguments; GPU_LEDGER_EXIT_LEAK (3) when GPU objects were left alive.
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>   /* SDL adapts main() to the platform: included where main is */
#include "view.h"
#include "render/layer.h"   /* which interface layers a saved frame takes */
#include "gen_planet.h"          /* GEN_PLANET_RADIUS, GEN_PLANET_RELIEF: the same defaults as perdia_gen */
#include "render/gpu_ledger.h"

/* The subjects, by name: a new one is a file and a row. */
static const ViewSubject *const VIEW_SUBJECTS[] = { &VIEW_PLANET };
enum { SUBJECT_COUNT = (int)(sizeof VIEW_SUBJECTS / sizeof VIEW_SUBJECTS[0]) };

static const double START_TOPS = 2.0;      /* the first height: twice the top, the whole body in view */
static const float  FOV = 70.0f * SDL_PI_F / 180.0f;
static const double KEY_ORBIT = 0.6;       /* W A S D: radians a second at a height of one top (less lower down) */
static const double KEY_TURN = 1.2;        /* Q E: radians a second */
static const float  SUN_RATE = 0.8f;       /* T: radians a second */
static const double RELIEF_STEP = 1.1;     /* [ and ]: relief times or over this (10 %), between 1 m and 0.45 radius */
static const Color  AMBIENT = { 0.03f, 0.03f, 0.04f, 1.0f };

/* ---- The command line ------------------------------------------------------------------- */

typedef struct ViewArgs {
    const char *subject;   /* BORROWED from argv */
    ViewParams  params;
    double      height;    /* 0: START_TOPS tops */
    int         frames;
    const char *snap;      /* BORROWED from argv */
    const char *tour;      /* BORROWED from argv; NULL: the god camera */
    ViewPlace   place;     /* degrees; place_set says which were given */
    int         place_set;
    Uint32      capture_layers;   /* which interface layers a saved frame takes (render/layer.h); 0: none */
    const char *rec;       /* BORROWED from argv: the recording's prefix */
    int         rec_start, rec_frames, rec_fps;
} ViewArgs;

static void usage(FILE *to)
{
    fprintf(to, "perdia_view [planet] [--seed N] [--radius R] [--relief H] [--height M] [--frames N] [--snap FILE.bmp]\n"
                "  A window onto a generated planet (view/README.md has the keys).\n"
                "  --seed N     the planet's seed, default 1977\n"
                "  --radius R   metres to the sea, 10..1000000, default %g\n"
                "  --relief H   metres from the sea to the highest ground, under half the radius, default %g\n"
                "  --height M   the camera's first height above the highest ground, metres (default twice the top)\n"
                "  --frames N   draw N frames and quit (an unattended run: no input read)\n"
                "  --snap FILE  save the last frame (of --frames) as a 1920x1080 .bmp\n"
                "  --tour NAME  a scripted camera, no keys: %s\n"
                "  --lat D      the tour's (or the camera's) starting latitude, degrees\n"
                "  --lon D      and longitude, degrees\n"
                "  --heading D  the tour's heading along the ground, degrees from north towards east\n"
                "  --sun D      the sun, degrees round the planet from the starting point (0: noon there)\n"
                "  --capture W  what a saved frame (--snap, --rec) takes besides the world: none (the default),\n"
                "               ui (the panels as on screen), show, all\n"
                "  --rec PREFIX record frames as PREFIX_00000.bmp ... (a fixed clock: the same frames every run)\n"
                "  --rec-start F  the first frame recorded, from 0 (default 0)\n"
                "  --rec-frames N how many frames are recorded (default 1)\n"
                "  --rec-fps N    frames a second of the fixed clock (default 30)\n",
            GEN_PLANET_RADIUS, GEN_PLANET_RELIEF, view_tour_names());
}

/* A number, all of the text: false for anything else. */
static bool read_number(const char *text, double lo, double hi, double *out)
{
    if (text == NULL || text[0] == '\0') return false;
    char *end = NULL;
    *out = SDL_strtod(text, &end);
    return end != text && *end == '\0' && *out >= lo && *out <= hi;   /* (a NaN fails both comparisons) */
}

/* The tour's and the recording's options. False when 'k' is none of them;
 * else true, and *ok says whether its value 'v' was good. */
static bool read_tour_option(const char *k, const char *v, ViewArgs *a, bool *ok)
{
    static const char *const PLACE[] = { "--lat", "--lon", "--heading", "--sun" };
    double *const where[] = { &a->place.lat, &a->place.lon, &a->place.heading, &a->place.sun };
    static const double LIMIT[] = { 89.0, 360.0, 360.0, 360.0 };   /* lat: not quite a pole */
    for (int i = 0; i < 4; i++) {
        if (SDL_strcmp(k, PLACE[i]) != 0) continue;
        *ok = read_number(v, -LIMIT[i], LIMIT[i], where[i]);
        a->place_set |= 1 << i;   /* VIEW_PLACE_LAT, _LON, _HEADING, _SUN in that order */
        return true;
    }
    double n = 0.0;
    if (SDL_strcmp(k, "--tour") == 0) {
        *ok = v != NULL && view_find_tour(v) != NULL;
        a->tour = v;
    } else if (SDL_strcmp(k, "--rec") == 0) {
        *ok = v != NULL && v[0] != '\0';
        a->rec = v;
    } else if (SDL_strcmp(k, "--rec-start") == 0) {
        *ok = read_number(v, 0.0, 1e7, &n);
        a->rec_start = (int)n;
    } else if (SDL_strcmp(k, "--rec-frames") == 0) {
        *ok = read_number(v, 1.0, 1e6, &n);
        a->rec_frames = (int)n;
    } else if (SDL_strcmp(k, "--rec-fps") == 0) {
        *ok = read_number(v, 1.0, 1000.0, &n);
        a->rec_fps = (int)n;
    } else {
        return false;
    }
    return true;
}

static bool read_args(int argc, char **argv, ViewArgs *a)
{
    *a = (ViewArgs){ .subject = "planet", .params = { 1977u, GEN_PLANET_RADIUS, GEN_PLANET_RELIEF } };
    for (int i = 1; i < argc; i++) {
        const char *k = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        double n = 0.0;
        bool ok = true;
        if (k[0] != '-') { a->subject = k; continue; }
        if (read_tour_option(k, v, a, &ok)) {
            /* (read there) */
        } else if (SDL_strcmp(k, "--capture") == 0) {
            ok = render_layers_parse(v, &a->capture_layers);
        } else if (SDL_strcmp(k, "--seed") == 0) {
            char *end = NULL;
            ok = v != NULL && v[0] >= '0' && v[0] <= '9' && (a->params.seed = SDL_strtoull(v, &end, 10), *end == '\0');
        } else if (SDL_strcmp(k, "--radius") == 0) {
            ok = read_number(v, 10.0, 1e6, &a->params.radius);
        } else if (SDL_strcmp(k, "--relief") == 0) {
            ok = read_number(v, 0.0, 1e6, &a->params.relief);
        } else if (SDL_strcmp(k, "--height") == 0) {
            ok = read_number(v, VIEW_HEIGHT_MIN, 1e8, &a->height);
        } else if (SDL_strcmp(k, "--frames") == 0) {
            ok = read_number(v, 1.0, 1e7, &n);
            a->frames = (int)n;
        } else if (SDL_strcmp(k, "--snap") == 0) {
            ok = v != NULL && v[0] != '\0';
            a->snap = v;
        } else {
            fprintf(stderr, "perdia_view: unknown argument '%s'\n", k);
            return false;
        }
        if (!ok) {
            fprintf(stderr, "perdia_view: %s needs a valid value (got '%s')\n", k, v != NULL ? v : "nothing");
            return false;
        }
        i++;   /* the value */
    }
    if (a->params.relief >= a->params.radius * 0.5) {
        fprintf(stderr, "perdia_view: --relief must be less than half of --radius\n");
        return false;
    }
    return true;
}

static const ViewSubject *find_subject(const char *name)
{
    for (int s = 0; s < SUBJECT_COUNT; s++) {
        if (SDL_strcmp(VIEW_SUBJECTS[s]->name, name) == 0) return VIEW_SUBJECTS[s];
    }
    return NULL;
}

/* ---- The tick ---------------------------------------------------------------------------- */

/* N, P, R, [ and ]: new numbers, and the subject made again before the next draw. */
static void change_params(Viewer *v, const HostInput *in)
{
    ViewParams *p = &v->params;
    const ViewParams before = *p;
    if (host_pressed(in, SDL_SCANCODE_N)) p->seed++;
    if (host_pressed(in, SDL_SCANCODE_P)) p->seed--;
    if (host_pressed(in, SDL_SCANCODE_R)) p->seed = SDL_GetTicksNS() % 1000000u;   /* a tool's random: short, readable */
    if (host_pressed(in, SDL_SCANCODE_LEFTBRACKET)) p->relief = SDL_max(p->relief / RELIEF_STEP, 1.0);
    if (host_pressed(in, SDL_SCANCODE_RIGHTBRACKET)) p->relief = SDL_min(p->relief * RELIEF_STEP, p->radius * 0.45);
    if (p->seed != before.seed || p->relief != before.relief) v->remake = true;
}

/* The mouse and W A S D Q E move the camera; the wheel its height. */
static void move_camera(Viewer *v, const HostInput *in, float dt)
{
    ViewCamera *c = &v->camera;
    const double top = v->params.radius + v->params.relief;
    /* A press on the world grabs the ground, which then follows the pointer
     * until the button is let go; a press on a panel is the interface's. */
    if (host_button_pressed(in, SDL_BUTTON_LEFT)) v->grab = !ui_wants_pointer(&v->ui);
    if (!host_button(in, SDL_BUTTON_LEFT)) v->grab = false;
    if (v->grab) {
        view_camera_orbit(c, view_camera_drag_angle(c, top, in->mouse_dy), -view_camera_drag_angle(c, top, in->mouse_dx));
    }
    const double rate = KEY_ORBIT * SDL_min(c->height / top, 1.0) * (double)dt;
    const double ahead = (host_key(in, SDL_SCANCODE_W) ? 1.0 : 0.0) - (host_key(in, SDL_SCANCODE_S) ? 1.0 : 0.0);
    const double aside = (host_key(in, SDL_SCANCODE_D) ? 1.0 : 0.0) - (host_key(in, SDL_SCANCODE_A) ? 1.0 : 0.0);
    const double turn = (host_key(in, SDL_SCANCODE_E) ? 1.0 : 0.0) - (host_key(in, SDL_SCANCODE_Q) ? 1.0 : 0.0);
    view_camera_orbit(c, ahead * rate, aside * rate);
    view_camera_turn(c, turn * KEY_TURN * (double)dt);
    if (in->wheel != 0.0f && !ui_wants_pointer(&v->ui)) view_camera_zoom(c, (double)in->wheel, top);
}

/* The interface's tick: its pieces are laid out for this tick's pointer,
 * and nothing is drawn (ui/ui.h, "THE TICK AND THE FRAME"). The viewer's
 * panels only read out, so all that comes of it is ui_wants_pointer. */
static void hud_tick(Viewer *v, const HostInput *in, float dt)
{
    if (!v->hud) return;
    UiInput ui_in;
    ui_input_from_host(&ui_in, in, false);   /* false: W A S D are the camera's */
    ui_begin(&v->ui, NULL, &ui_in, dt);
    view_hud(v, &v->ui);
    ui_end(&v->ui);
}

static void view_update(void *ctx, Host *h, float dt)
{
    Viewer *v = ctx;
    const HostInput *in = &h->input;
    if (host_pressed(in, SDL_SCANCODE_ESCAPE)) host_quit(h);
    if (host_pressed(in, SDL_SCANCODE_F)) host_set_fullscreen(h, !h->fullscreen);
    v->time += dt;
    if (v->tour != NULL) {   /* a tour: no keys move anything; its time runs once the planet settled */
        if (v->tour_started) v->tour_ticks++;
        return;
    }
    view_export_step(v, h->frames);   /* an export asked for last tick, now its line is on the screen */
    if (host_pressed(in, SDL_SCANCODE_X)) view_export_ask(v, h->frames);
    if (host_key(in, SDL_SCANCODE_T)) v->sun_angle += SUN_RATE * dt;
    change_params(v, in);
    hud_tick(v, in, dt);
    move_camera(v, in, dt);
    if (v->subject->update != NULL) v->subject->update(v, dt);
}

/* ---- The frame --------------------------------------------------------------------------- */

/* The scene round the eye: camera-relative (the eye at the origin), the
 * space sky, a sun, a near plane half the way to the highest ground. */
static void make_scene(const Viewer *v, Depth3Scene *scene, Basis3 view, double clearance)
{
    depth3_scene_default(scene);
    scene->eye = vec3(0.0f, 0.0f, 0.0f);
    scene->view = view;
    scene->fov_x = FOV;
    scene->near = (float)SDL_clamp(clearance * 0.5, 0.05, 10000.0);   /* reversed depth: a far near plane costs nothing */
    scene->time = v->time;
    scene->sky = DEPTH3_SKY_SPACE;
    scene->planet_radius = 0.0f;   /* no painted planet in the sky: the real one is solid */
    scene->fog_density = 0.0f;
    scene->fog_falloff = 0.0f;
    scene->sky_up = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    scene->ambient = AMBIENT;
    scene->sun_dir = dvec3_to_vec3(v->shot.sun);
}

/* This frame's shot: the tour's at its time, or the god camera's. */
static ViewShot current_shot(const Viewer *v, double tick_seconds)
{
    if (v->tour != NULL) return view_tour_shot(v, (double)v->tour_ticks * tick_seconds);
    const double top = v->params.radius + v->params.relief;
    const Basis3 b = view_camera_basis(&v->camera, top);
    return (ViewShot){ .eye = view_camera_eye(&v->camera, top), .forward = dvec3_from_vec3(b.forward),
                       .up = dvec3_from_vec3(b.up),
                       .sun = dvec3(SDL_cos(v->sun_angle), 0.3, SDL_sin(v->sun_angle)) };
}

/* The shot's basis for the lit pass (right = up x forward, as every
 * basis of the engine's: render3d/orient3d.h). */
static Basis3 shot_basis(const ViewShot *s)
{
    const DVec3 right = dvec3_cross(s->up, s->forward);
    const Basis3 rough = { .right = dvec3_to_vec3(right), .up = dvec3_to_vec3(s->up), .forward = dvec3_to_vec3(s->forward) };
    return basis3_orthonormalise(&rough);
}

/* The 3D half: the subject made (again) if need be, then drawn for the camera. */
static void draw_world(Viewer *v, Renderer *r, double tick_seconds)
{
    if (v->remake) {
        v->remake = false;
        (void)v->subject->make(v);   /* releases the old one first (its jobs out of the queue) */
    }
    v->shot = current_shot(v, tick_seconds);
    if (!v->depth_made || !depth3_begin(&v->depth, r)) return;
    const double top = v->params.radius + v->params.relief;
    const DVec3 eye = v->shot.eye;
    const Basis3 view = shot_basis(&v->shot);
    Depth3Scene scene;
    make_scene(v, &scene, view, dvec3_length(eye) - top);
    const float wide = (float)(renderer_scene_width(r) > 0 ? renderer_scene_width(r) : 1920u);
    const float tan_x = SDL_tanf(FOV * 0.5f), tan_y = tan_x * (1080.0f / 1920.0f);
    const ViewFrame frame = {
        .eye = eye,
        .forward = dvec3_from_vec3(view.forward),
        .cone = SDL_atanf(SDL_sqrtf(tan_x * tan_x + tan_y * tan_y)) + 0.1f,   /* the view's corners, and a margin */
        .pixels = wide * 0.5f / tan_x,
    };
    v->subject->draw(v, &v->depth, &frame);   /* (settles first, for a tour's first frame) */
    v->tour_started = true;
    depth3_end(&v->depth, r, &scene);
}

static void view_draw(void *ctx, Host *h, float alpha)
{
    (void)alpha;   /* the camera moves by ticks; its small steps need no blending */
    Viewer *v = ctx;
    const Uint64 now = SDL_GetTicksNS();
    if (v->last_frame_ns != 0) v->frame_ms += ((float)(now - v->last_frame_ns) / 1e6f - v->frame_ms) * 0.1f;
    v->last_frame_ns = now;
    draw_world(v, &h->renderer, h->tick_seconds);
    if (!v->hud) return;
    /* The frame's pass, after the lit pass (on top of it): the same pieces, drawing. */
    ui_begin(&v->ui, &h->renderer, NULL, 0.0f);
    view_hud(v, &v->ui);
    ui_end(&v->ui);
}

/* The subject's GPU objects and jobs, then the pass, then the queue (the
 * subject borrows both): called by host_shutdown while the device lives. */
static void view_gpu_shutdown(void *ctx, Host *h)
{
    (void)h;
    Viewer *v = ctx;
    v->subject->release(v);
    depth3_shutdown(&v->depth);
    v->depth_made = false;
    jobs_shutdown(&v->jobs);   /* before SDL_Quit: its threads and semaphores are SDL's */
}

/* ---- Main -------------------------------------------------------------------------------- */

/* The viewer's first state from the command line: the numbers, the god
 * camera (over --lat / --lon if given) and its sun (--sun degrees round
 * the planet from the camera's longitude, as a tour's), the tour, the HUD. */
static void start_viewer(Viewer *v, const ViewArgs *a, const Host *h)
{
    v->params = a->params;
    const double top = a->params.radius + a->params.relief;
    const double deg = SDL_PI_D / 180.0;
    DVec3 dir = dvec3(0.25, 0.35, -1.0);
    if (a->place_set & (VIEW_PLACE_LAT | VIEW_PLACE_LON)) {
        const double lat = a->place.lat * deg, lon = a->place.lon * deg;   /* (0 for the one not given) */
        dir = dvec3(SDL_cos(lat) * SDL_sin(lon), SDL_sin(lat), SDL_cos(lat) * SDL_cos(lon));
    }
    view_camera_init(&v->camera, dir, a->height > 0.0 ? a->height : START_TOPS * top);
    view_camera_zoom(&v->camera, 0.0, top);   /* (the height kept inside its range) */
    v->sun_angle = -0.6f * SDL_PI_F;          /* from behind the camera's left: a terminator in view */
    if (a->place_set & VIEW_PLACE_SUN) {
        /* The sun's angle a is measured from +x towards +z (make_scene);
         * a longitude from +z towards +x: a = 90 degrees - longitude. */
        const double lon = SDL_atan2(dir.x, dir.z) + a->place.sun * deg;
        v->sun_angle = (float)(SDL_PI_D * 0.5 - lon);
    }
    v->tour = a->tour != NULL ? view_find_tour(a->tour) : NULL;
    v->place = a->place;
    v->place_set = a->place_set;
    v->settle = h->fixed_clock;   /* a fixed clock is in no hurry: every frame complete */
    v->hud = true;
    const UiStyle clean = ui_style_clean();
    ui_init(&v->ui, &clean);
}

int main(int argc, char *argv[])
{
    for (int i = 1; i < argc; i++) {
        if (SDL_strcmp(argv[i], "--help") == 0 || SDL_strcmp(argv[i], "-h") == 0) {
            usage(stdout);
            return 0;
        }
    }
    ViewArgs args;
    static Viewer viewer;   /* static: big (the Depth3), and the Jobs must not move */
    if (!read_args(argc, argv, &args)) {
        usage(stderr);
        return 2;
    }
    viewer.subject = find_subject(args.subject);
    if (viewer.subject == NULL) {
        fprintf(stderr, "perdia_view: nothing called '%s' to view (there is: planet)\n", args.subject);
        return 2;
    }
    static Host host;   /* static: the Renderer in it is big */
    /* An unattended tour runs on the fixed clock even with no recording, so
     * --frames 76 --snap shows the very frame 75 of a recording. */
    const int fps = args.rec_fps > 0 ? args.rec_fps : (args.tour != NULL && args.frames > 0 ? 30 : 0);
    const HostDesc desc = { .title = "PerDia View", .frames = args.frames, .snap_path = args.snap,
                            .rec_path = args.rec, .rec_start_frame = args.rec_start,
                            .rec_frames = args.rec_frames, .rec_fps = fps,
                            .capture_layers = args.capture_layers,
                            .hidden = args.frames > 0 || args.rec != NULL };   /* unattended: no window shown (core/host.h) */
    if (!host_init(&host, &desc)) return 1;
    start_viewer(&viewer, &args, &host);
    if (!jobs_init(&viewer.jobs, VIEW_WORKERS, "perdia_view")) (void)jobs_init(&viewer.jobs, 0, "perdia_view");
    viewer.depth_made = depth3_init(&viewer.depth, host.gpu);   /* false: logged, and only the interface is drawn */
    viewer.remake = true;   /* the subject is made in the first frame */
    const HostCallbacks callbacks = { .update = view_update, .draw = view_draw, .event = NULL,
                                      .gpu_shutdown = view_gpu_shutdown };
    host_run(&host, &callbacks, &viewer);
    const bool failed = host.snap_failed || host.rec_failed;
    host_shutdown(&host, &callbacks, &viewer);
    if (gpu_ledger_leaked() > 0) return GPU_LEDGER_EXIT_LEAK;
    return failed ? 1 : 0;
}

/* =============================================================================
 * view/view.h: perdia_view, a window onto what the generators make
 *
 * The second host of PLAN.md that is not a game, and the first with a
 * window: it links the engine's library (perdia) and runs on the host
 * runtime (core/host.h), with the lit pass (render3d/depth3d.h), a job queue
 * (core/jobs.h) and the interface's pieces (ui/ui.h). No menus, no saves, no game.
 *
 * SUBJECTS. What is viewed is a SUBJECT: a row of VIEW_SUBJECTS (view/main.c)
 * with a name and its functions (make, update, draw, release, the ground's
 * height for the camera and the rows it adds to the readout). The planet (view/view_planet.c) is
 * the only one now; a lathed shape or a station is one more file and one
 * more row. Every subject is seen from the same god camera
 * (view/view_camera.h), round a body centred at the origin whose ground lies
 * between params.radius and params.radius + params.relief.
 *
 * THE FILES:
 *   main.c          the command line, the host, the keys, the frame
 *   view_camera.c   the god camera: pure, doubles
 *   view_planet.c   the planet subject (render3d/planet3d.h on the viewer's jobs)
 *   view_export.c   writing the subject to a file (the planet: gen/gen_planet.h)
 *   view_hud.c      the readout and the keys over the picture, from ui/ui.h's pieces
 *   view_tour.c     the tours: scripted cameras, a pure function of time
 *
 * TOURS (--tour NAME). The camera is either the god camera, moved by the
 * keys, or a tour's: a row of VIEW_TOURS (view/view_tour.c) whose function
 * gives a ViewShot for a time. Each frame draws from one ViewShot either
 * way (Viewer.shot). A tour's time starts once the planet has settled for
 * its first shot; while the host's clock is fixed (a recording, or an
 * unattended tour) the planet settles for EVERY frame, on a pool twice
 * the size, so each frame has its detail (as much as the pool holds)
 * whatever the time it takes.
 *
 * Ownership: one Viewer, a static in main.c (the Depth3 and the Jobs in it
 * are big, and the Jobs must not move: its threads hold its address). It
 * OWNS the queue's threads and the pass's GPU objects; a subject's own
 * (the planet's meshes) live in its file and borrow both, so they are
 * released first (view_gpu_shutdown in main.c).
 *
 * Example (from view/main.c):
 *     static Viewer viewer;
 *     viewer.subject = find_subject(args.subject);
 *     host_run(&host, &callbacks, &viewer);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/host.h"
#include "core/jobs.h"
#include "render3d/depth3d.h"
#include "render3d/dvec3.h"
#include "ui/ui.h"
#include "view_camera.h"

/* The viewer's job queue: its worker threads. */
enum { VIEW_WORKERS = 4, VIEW_EXPORT_LEVEL = 4 };

/* What the subject is made from (a value): the seed and its size. */
typedef struct ViewParams {
    Uint64 seed;
    double radius;   /* metres, the ground's lowest (the sea) */
    double relief;   /* metres from there to the highest ground */
} ViewParams;

/* Where the export stands: asked for (the WRITING line is shown first),
 * then written on the next tick, blocking. */
typedef enum ViewExport { VIEW_EXPORT_NONE, VIEW_EXPORT_ASKED } ViewExport;

struct ViewSubject;
struct ViewTour;

/* What one frame is seen from (a value): the eye from the subject's centre,
 * where it looks, the picture's up (both length 1, at right angles) and
 * the sun (towards it, any length). */
typedef struct ViewShot {
    DVec3 eye;
    DVec3 forward;
    DVec3 up;
    DVec3 sun;
} ViewShot;

/* Where a tour starts (a value, DEGREES in a row and on the command line):
 * latitude, longitude (round from +z towards +x), the heading along the
 * ground (0 north, 90 east) and the sun's angle round the planet's axis
 * from that longitude (0: noon there; 90: setting in the east). */
typedef struct ViewPlace {
    double lat, lon, heading, sun;
} ViewPlace;

/* Which of a ViewPlace's numbers the command line gave (bits). */
enum { VIEW_PLACE_LAT = 1, VIEW_PLACE_LON = 2, VIEW_PLACE_HEADING = 4, VIEW_PLACE_SUN = 8 };

/* The viewer: everything but the subject's own GPU objects. */
typedef struct Viewer {
    const struct ViewSubject *subject;   /* BORROWED: a row of the table in main.c */
    ViewParams params;
    ViewCamera camera;
    Jobs       jobs;            /* OWNED threads: the subject's builds run here */
    Depth3     depth;           /* OWNED GPU objects: the lit pass */
    bool       depth_made;
    bool       remake;          /* the subject is to be made again (new params) before the next draw */
    float      sun_angle;       /* radians round the y axis (the god camera's sun; a tour has its own) */
    const struct ViewTour *tour;   /* BORROWED: a row of VIEW_TOURS; NULL: the god camera and the keys */
    ViewPlace  place;           /* the command line's place, degrees: the bits of place_set say which */
    int        place_set;
    bool       tour_started;    /* the planet settled for the tour's first shot: its time runs */
    Uint64     tour_ticks;      /* ticks since then: the tour's time is tour_ticks * the tick's length */
    bool       settle;          /* every frame waits for its detail (the host's clock is fixed) */
    bool       hud;             /* the readout and the keys are drawn over the picture */
    Ui         ui;              /* the interface's state (ui/ui.h), in the clean style */
    bool       grab;            /* the left button went down on the world, not on a panel: it drags the ground */
    ViewShot   shot;            /* this frame's camera, from the god camera or the tour */
    float      frame_ms;        /* the frame's length, smoothed */
    Uint64     last_frame_ns;
    float      time;            /* seconds of ticks, for the sky's animation */
    ViewExport export_state;
    Uint64     export_frame;    /* the frame count when the export was asked for */
    char       export_name[64];
    char       status[192];     /* the last export's line (empty: none) */
} Viewer;

/* What a subject is given each frame to choose its detail (a value). */
typedef struct ViewFrame {
    DVec3 eye;       /* the eye from the subject's centre, metres */
    DVec3 forward;   /* where the camera looks, length 1 */
    float cone;      /* half the angle of a cone holding the whole view, radians */
    float pixels;    /* real pixels across one metre seen one metre away */
} ViewFrame;

/* One thing to view: a row of the table. Every function takes the Viewer;
 * 'make' and 'release' are called inside a frame (the planet's meshes are
 * made on the lit pass). */
typedef struct ViewSubject {
    const char *name;
    const char *title;                                          /* its name as the readout's heading */
    bool (*make)(Viewer *v);                                    /* for v->params, on v->depth and v->jobs; false: logged */
    void (*update)(Viewer *v, float dt);                        /* one tick (may be NULL) */
    void (*draw)(Viewer *v, Depth3 *d, const ViewFrame *f);     /* chooses its detail for 'f' and adds it to the frame */
    void (*release)(Viewer *v);                                 /* its GPU objects and jobs; safe when not made */
    double (*ground)(const Viewer *v, DVec3 dir);               /* metres from the centre to the ground at 'dir' */
    void (*readout)(const Viewer *v, Ui *ui);                   /* its own rows of the readout (ui_value...), in the open panel */
    bool (*export_file)(Viewer *v, char *line, int size);       /* writes it to v->export_name (NULL: no export) */
} ViewSubject;

/* The planet subject (view/view_planet.c). */
extern const ViewSubject VIEW_PLANET;

/* Writes the planet as shown to v->export_name, at VIEW_EXPORT_LEVEL; one
 * line about it into 'line'. Blocks (view/view_export.c). */
bool view_export_planet(Viewer *v, char *line, int size);

/* The export's two halves: asked for (a key), then done a frame later so
 * the WRITING line is on the screen while it blocks (view/view_export.c). */
void view_export_ask(Viewer *v, Uint64 frames);
void view_export_step(Viewer *v, Uint64 frames);

/* A tour: a name, the shot at a time, and its place by default (a row of
 * VIEW_TOURS in view/view_tour.c). 'at' is the place in RADIANS. */
typedef struct ViewTour {
    const char *name;
    ViewShot (*shot)(const Viewer *v, const ViewPlace *at, double seconds);
    ViewPlace place;
} ViewTour;

/* The tour called 'name', or NULL; and every name, for the usage line. */
const ViewTour *view_find_tour(const char *name);
const char *view_tour_names(void);

/* The shot of v->tour 'seconds' after it began, from its place with the
 * command line's over it. Pure: the same numbers, the same shot. */
ViewShot view_tour_shot(const Viewer *v, double seconds);

/* The viewer's interface (view/view_hud.c): a readout panel and a keys
 * panel, as calls of ui/ui.h's pieces. Called between ui_begin and ui_end,
 * once in every tick (the pointer over a panel is not also a drag of the
 * ground) and once in every frame (the drawing). */
void view_hud(const Viewer *v, Ui *ui);

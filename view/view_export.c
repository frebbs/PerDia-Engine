/* =============================================================================
 * view/view_export.c: writing what is shown to a file (X)
 *
 * BLOCKING, on purpose: the export runs on the main thread and the window
 * stands still while it writes (about a second for a level-4 planet of
 * 85 MB). So the person sees why, the key only ASKS (view_export_ask); the
 * next frame draws a "WRITING ..." line, and the tick after it writes
 * (view_export_step), then leaves one line with the file's name and size.
 * The export makes its own job queue for the build (gen/gen_planet.h), so
 * the viewer's planet and its jobs are left as they are.
 * ============================================================================= */

#include "view.h"

#include <stdio.h>   /* snprintf */
#include "gen_planet.h"

bool view_export_planet(Viewer *v, char *line, int size)
{
    const ViewParams *p = &v->params;
    const GenPlanetOptions o = { .seed = p->seed, .level = VIEW_EXPORT_LEVEL, .radius = p->radius, .relief = p->relief,
                                 .workers = GEN_PLANET_WORKERS, .color = true, .out = v->export_name };
    const bool ok = gen_planet_export(&o, line, (int)size);
    SDL_Log("perdia_view: %s", line);
    return ok;
}

void view_export_ask(Viewer *v, Uint64 frames)
{
    if (v->subject->export_file == NULL) {
        snprintf(v->status, sizeof v->status, "No export for a %s", v->subject->name);
        return;
    }
    if (v->export_state != VIEW_EXPORT_NONE) return;   /* one at a time */
    snprintf(v->export_name, sizeof v->export_name, "%s-%llu.glb", v->subject->name, (unsigned long long)v->params.seed);
    snprintf(v->status, sizeof v->status, "Writing %s ...", v->export_name);
    v->export_state = VIEW_EXPORT_ASKED;
    v->export_frame = frames;
}

void view_export_step(Viewer *v, Uint64 frames)
{
    if (v->export_state != VIEW_EXPORT_ASKED || frames <= v->export_frame) return;   /* the WRITING line not drawn yet */
    v->export_state = VIEW_EXPORT_NONE;
    char line[512];
    if (!v->subject->export_file(v, line, (int)sizeof line)) {
        snprintf(v->status, sizeof v->status, "Could not write %s (see the log)", v->export_name);
        return;
    }
    SDL_PathInfo info;   /* the file as written: its size on the disk */
    const Sint64 bytes = SDL_GetPathInfo(v->export_name, &info) ? (Sint64)info.size : -1;
    snprintf(v->status, sizeof v->status, "Wrote %s   %.1f MB (%lld bytes)", v->export_name, (double)bytes / 1e6,
             (long long)bytes);
}

/* =============================================================================
 * view/view_hud.c: the viewer's interface: a readout and the keys
 *
 * Two panels of the engine's interface pieces (ui/ui.h), in its clean
 * style, at the bottom of the picture: on the left what is shown and from
 * where (the subject's numbers, its own rows, the frame's time, the last
 * export's line); on the right the keys, each a prompt.
 *
 * view_hud only CALLS pieces; the pass round it decides what they do. The
 * viewer runs it twice (view/main.c): in every tick with the tick's input
 * and no renderer, so the interface knows the pointer is over a panel, and
 * in every frame with the renderer, which draws it. It keeps nothing: the
 * numbers are the Viewer's, the texts are built on the stack for one call.
 * ============================================================================= */

#include "view.h"

#include <stdio.h>   /* snprintf */

static const float MARGIN = 24.0f;          /* from the picture's edges, logical units */
static const float READOUT_WIDTH = 380.0f;
static const float KEYS_WIDTH = 780.0f;
enum { KEY_COLUMNS = 3 };

/* The keys of the god camera: a key's name, and what it does. */
static const char *const KEYS[][2] = {
    { "Drag  W A S D", "Orbit" }, { "Wheel", "Height" },   { "Q  E", "Turn" },
    { "N  P  R", "Seed" },        { "[  ]", "Relief" },    { "X", "Export" },
    { "T", "Sun" },               { "F", "Full screen" },  { "Esc", "Quit" },
};
enum { KEY_COUNT = sizeof KEYS / sizeof KEYS[0] };   /* bytes of the table / bytes of one row */

/* What is shown and from where. */
static void readout_panel(const Viewer *v, Ui *ui)
{
    char text[64];   /* snprintf never writes past 'sizeof text' bytes */
    const ViewSubject *s = v->subject;
    const DVec3 eye = v->shot.eye;
    /* Above the ground straight below. (Before the first frame there is no shot yet: 0.) */
    const double above = dvec3_length(eye) > 0.0 ? dvec3_length(eye) - s->ground(v, eye) : 0.0;
    ui_panel_begin(ui, HUD_BOTTOM_LEFT, MARGIN, MARGIN, READOUT_WIDTH, s->title);
    snprintf(text, sizeof text, "%llu", (unsigned long long)v->params.seed);
    ui_value(ui, "Seed", text);
    snprintf(text, sizeof text, "%.0f m", v->params.radius);
    ui_value(ui, "Radius", text);
    snprintf(text, sizeof text, "%.1f m", v->params.relief);
    ui_value(ui, "Relief", text);
    snprintf(text, sizeof text, "%.1f m", above);
    ui_value(ui, "Height", text);
    s->readout(v, ui);
    snprintf(text, sizeof text, "%.1f ms", (double)v->frame_ms);
    ui_value(ui, "Frame", text);
    if (v->status[0] != '\0') ui_note(ui, v->status, UI_ROLE_WARN);   /* the last export's line */
    ui_panel_end(ui);
}

/* The keys: a tour reads none but two. */
static void keys_panel(const Viewer *v, Ui *ui)
{
    ui_panel_begin(ui, HUD_BOTTOM_RIGHT, MARGIN, MARGIN, KEYS_WIDTH, NULL);
    if (v->tour != NULL) {
        ui_note(ui, "A tour: no keys move the camera", UI_ROLE_DIM);
        ui_row(ui, KEY_COLUMNS);
        ui_prompt(ui, "F", "Full screen");
        ui_prompt(ui, "Esc", "Quit");
    } else {
        for (int i = 0; i < KEY_COUNT; i++) {
            if (i % KEY_COLUMNS == 0) ui_row(ui, KEY_COLUMNS);
            ui_prompt(ui, KEYS[i][0], KEYS[i][1]);
        }
    }
    ui_panel_end(ui);
}

void view_hud(const Viewer *v, Ui *ui)
{
    readout_panel(v, ui);
    keys_panel(v, ui);
}

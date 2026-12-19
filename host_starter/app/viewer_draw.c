/* =============================================================================
 * app/viewer_draw.c: what one frame shows: the scene, the object, the
 * readout (viewer.h)
 *
 * THE SCENE: the orbit camera's eye and view, black space round it (the lit
 * pass's own sky box, with its stars), one sun and a little ambient light.
 * THE OBJECT: a box with chamfered edges (render3d/shape3d.h), turning
 * round its upright axis with the clock: each face has its own normal, so
 * the sun shows which way every face looks, and a turn shows the clock
 * running. It stands for whatever the viewer is made to show.
 * THE READOUT: two panels of the engine's interface (ui/ui.h, its clean
 * style): the clock and the camera on the left, the keys on the right.
 *
 * Nothing is allocated: the faces go straight into the Depth3 the caller
 * began, the readout's texts are built on the stack for one call.
 * ============================================================================= */

#include "viewer.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "render3d/shape3d.h"

/* The object: its half size, the chamfer on its edges, and the time it
 * takes to turn once at real time (the object's units and seconds). */
static const Vec3  OBJECT_HALF = { 1.0f, 1.0f, 1.0f };
static const float OBJECT_BEVEL = 0.18f;
static const double TURN_SECONDS = 60.0;

/* The view and the light. Colours are art direction, so they stay in code. */
static const float FOV = 0.9f;             /* the horizontal field of view, radians */
static const float NEAR = 0.05f;           /* nothing nearer than this is drawn */
static const float SKY_BOX = 1000.0f;      /* the sky's box round the eye: beyond anything drawn */
static const Vec3  SUN_TOWARDS = { 0.35f, 0.75f, 0.55f };  /* high, from the first camera's right: three faces, three shades */
static const Color SUN = { 1.0f, 0.96f, 0.9f, 1.0f };
static const Color AMBIENT = { 0.1f, 0.105f, 0.12f, 1.0f };
static const Paint OBJECT_PAINT = { { 0.62f, 0.66f, 0.72f, 1.0f }, 0.0f };

/* The readout's place and size, logical units (1920 x 1080). */
static const float MARGIN = 24.0f;
static const float READOUT_WIDTH = 340.0f;
static const float KEYS_WIDTH = 620.0f;
enum { KEY_COLUMNS = 3 };

/* The keys: a key's name, and what it does. */
static const char *const KEYS[][2] = {
    { "Drag  Arrows", "Turn" },  { "Wheel  + -", "Zoom" },     { "Space", "Pause" },
    { ",  .", "Slower, faster" }, { "H", "Readout" },          { "F11", "Full screen" },
    { "Esc", "Quit" },
};
enum { KEY_COUNT = sizeof KEYS / sizeof KEYS[0] };   /* bytes of the table / bytes of one row */

float viewer_object_turn(const Viewer *v, float alpha)
{
    const double turns = viewer_clock_at(&v->clock, alpha) / TURN_SECONDS;
    return (float)((turns - SDL_floor(turns)) * 2.0 * SDL_PI_D);   /* only the part of a turn: a float keeps it exact */
}

void viewer_scene(const Viewer *v, float alpha, Depth3Scene *scene)
{
    depth3_scene_default(scene);
    orbitcam3_pose(&v->cam, alpha, &scene->eye, &scene->view);
    scene->fov_x = FOV;
    scene->near = NEAR;
    scene->time = (float)viewer_clock_at(&v->clock, alpha);
    scene->sky = DEPTH3_SKY_SPACE;
    scene->sky_box = SKY_BOX;
    scene->fog_density = 0.0f;
    scene->fog_falloff = 0.0f;
    scene->sky_up = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };   /* no sky light from above: space */
    scene->sun_dir = SUN_TOWARDS;
    scene->sun = SUN;
    scene->ambient = AMBIENT;
}

void viewer_draw_object(Depth3 *d, const Viewer *v, float alpha)
{
    const Frame3 f = frame3_yaw(vec3(0.0f, 0.0f, 0.0f), viewer_object_turn(v, alpha));
    shape_chamfer_box_in(d, &f, vec3(0.0f, 0.0f, 0.0f), OBJECT_HALF, OBJECT_BEVEL, OBJECT_PAINT);
}

/* The clock and the camera. */
static void readout_panel(const Viewer *v, Ui *ui)
{
    char text[48];   /* snprintf never writes past 'sizeof text' bytes */
    ui_panel_begin(ui, HUD_BOTTOM_LEFT, MARGIN, MARGIN, READOUT_WIDTH, VIEWER_TITLE);
    snprintf(text, sizeof text, "%.1f s", v->clock.seconds);
    ui_value(ui, "Time", text);
    viewer_rate_text(&v->clock, text, sizeof text);
    ui_value(ui, "Rate", text);
    snprintf(text, sizeof text, "%.2f", (double)v->cam.distance);
    ui_value(ui, "Distance", text);
    snprintf(text, sizeof text, "%.1f ms", (double)v->frame_ms);
    ui_value(ui, "Frame", text);
    ui_panel_end(ui);
}

/* The keys, each a prompt. */
static void keys_panel(Ui *ui)
{
    ui_panel_begin(ui, HUD_BOTTOM_RIGHT, MARGIN, MARGIN, KEYS_WIDTH, NULL);
    for (int i = 0; i < KEY_COUNT; i++) {
        if (i % KEY_COLUMNS == 0) ui_row(ui, KEY_COLUMNS);
        ui_prompt(ui, KEYS[i][0], KEYS[i][1]);
    }
    ui_panel_end(ui);
}

void viewer_hud(const Viewer *v, Ui *ui)
{
    readout_panel(v, ui);
    keys_panel(ui);
}
